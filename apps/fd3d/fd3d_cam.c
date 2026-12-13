#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "gfx_162x132.h"
#include "hw_d600d.h"
#include "pyxel_mml.h"
#include "songs_builtin.h"
#include "wad3d_core.h"

extern uint32_t __bss_start;
extern uint32_t __bss_end;

#define GEOM_ARENA_ADDR      0x020e0000u
#define TEX_POOL_ADDR        0x02160000u

/* Verified free SDRAM 0x020c0000..0x020dffff (128 KiB) */
#define FD3D_SFX_POOL_ADDR   0x020c0000u
#define FD3D_PMML_BUF_ADDR   0x020d0000u
#define FD3D_PMML_BUF_CAP    56320u
#define FD3D_DAC_RING_ADDR   0x020ddc00u
#define FD3D_DAC_SLOTS       8u
#define FD3D_DAC_CHUNK_BYTES 1024u /* 512 mono int16 samples @ 11025 Hz (46.4 ms) */
#define FD3D_AUDIO_RATE      11025u
#define FD3D_SFX_VOICES      4

typedef struct {
  const uint8_t *pcm;
  uint32_t length;
  uint32_t pos_q16;
  uint32_t step_q16;
  bool active;
} SfxVoice;

static Wad3dState g_st;
static uint8_t g_fb[WAD3D_W * WAD3D_H];
static uint32_t g_pal256[256] __attribute__((aligned(32)));

static PyMmlEngine g_mml;
static PyMmlSongBank g_sd_bank;
static SfxVoice g_sfx_voices[FD3D_SFX_VOICES];
static int16_t g_mix_buf[512];
static volatile uint32_t g_dac_rd;
static volatile uint32_t g_dac_wr;
static volatile uint32_t g_dac_irq_count;
static volatile uint32_t g_dac_need_restart;

static inline uint8_t *dac_slot_ptr(uint32_t idx) {
  return (uint8_t *)(uintptr_t)(FD3D_DAC_RING_ADDR + (idx & (FD3D_DAC_SLOTS - 1u)) * FD3D_DAC_CHUNK_BYTES);
}

static inline uint8_t *dac_silence_ptr(void) {
  return (uint8_t *)(uintptr_t)(FD3D_DAC_RING_ADDR + FD3D_DAC_SLOTS * FD3D_DAC_CHUNK_BYTES);
}

static void dac_user_cb(uint8_t flag) {
  g_dac_irq_count++;
  if (flag & 1u) {
    HW_DAC_SET_CNT(FD3D_DAC_CHUNK_BYTES);
  } else if (flag & 2u) {
    if (g_dac_rd != g_dac_wr) {
      uint32_t idx = g_dac_rd;
      g_dac_rd = idx + 1u;
      HW_DAC_RELOAD_BUF(dac_slot_ptr(idx), FD3D_DAC_CHUNK_BYTES);
    } else {
      HW_DAC_RELOAD_BUF(dac_silence_ptr(), FD3D_DAC_CHUNK_BYTES);
    }
  } else if (flag & 4u) {
    HW_DAC_STOP_RAW();
    g_dac_need_restart = 1u;
  }
}

static void dac_restart_raw(void) {
  g_dac_need_restart = 0u;
  HW_DAC_STOP_RAW();
  HW_SYSCTRL_KEYSOUND = 0u;
  HW_DAC_HAL_ISR_SLOT = HW_DAC_ISR_ADDR;
  HW_DAC_USER_CB_SLOT = (uint32_t)(uintptr_t)dac_user_cb;
  void *start_buf = dac_silence_ptr();
  if (g_dac_rd != g_dac_wr) {
    uint32_t idx = g_dac_rd;
    g_dac_rd = idx + 1u;
    start_buf = dac_slot_ptr(idx);
  }
  HW_DAC_START_RAW(start_buf, FD3D_DAC_CHUNK_BYTES);
}

static void sfx_play(int id) {
  if (id < 0 || id >= WAD3D_MAX_SFX) return;
  const WadSfxClip *clip = &g_st.sfx[id];
  if (!clip->pcm || clip->length == 0u) return;

  int slot = -1;
  uint32_t max_pos = 0u;
  for (int i = 0; i < FD3D_SFX_VOICES; i++) {
    if (!g_sfx_voices[i].active) {
      slot = i;
      break;
    }
    if (g_sfx_voices[i].pos_q16 >= max_pos) {
      max_pos = g_sfx_voices[i].pos_q16;
      slot = i;
    }
  }
  if (slot < 0) slot = 0;

  uint32_t step_q16 = ((uint32_t)clip->sample_rate << 16) / FD3D_AUDIO_RATE;
  if (step_q16 == 0u) step_q16 = 65536u;
  g_sfx_voices[slot].pcm = clip->pcm;
  g_sfx_voices[slot].length = clip->length;
  g_sfx_voices[slot].pos_q16 = 0u;
  g_sfx_voices[slot].step_q16 = step_q16;
  g_sfx_voices[slot].active = true;
}

static bool try_load_sd_pmml(PyMmlSongBank *bank_out) {
  int fd = HW_FS_OPEN("SONG.PMML", 1);
  if (fd < 0) return false;
  int sz = HW_FS_SIZE(fd);
  if (sz <= 0 || (uint32_t)sz > FD3D_PMML_BUF_CAP) {
    (void)HW_FS_CLOSE(fd);
    return false;
  }
  uint8_t *buf = (uint8_t *)(uintptr_t)FD3D_PMML_BUF_ADDR;
  uint32_t total = 0u;
  uint32_t fsize = (uint32_t)sz;
  while (total < fsize) {
    HW_WDT_CLEAR();
    uint32_t want = fsize - total;
    if (want > 4096u) want = 4096u;
    int n = HW_FS_READ(fd, buf + total, want);
    if (n <= 0) break;
    total += (uint32_t)n;
  }
  (void)HW_FS_CLOSE(fd);
  if (total != fsize) return false;
  HW_DCACHE_WB(buf, total);
  return pm_load_pmml_buffer(bank_out, buf, total);
}

static void audio_init_start(void) {
  for (int i = 0; i < FD3D_SFX_VOICES; i++) g_sfx_voices[i].active = false;

  PyMmlSongBank bank;
  if (try_load_sd_pmml(&g_sd_bank)) {
    bank = g_sd_bank;
  } else {
    bank = pm_builtin_bank();
  }
  pm_init(&g_mml, &bank, FD3D_AUDIO_RATE);
  g_mml.loop_enabled = true;
  g_mml.playing = true;

  uint8_t *sil = dac_silence_ptr();
  for (uint32_t i = 0; i < FD3D_DAC_CHUNK_BYTES; i++) sil[i] = 0u;
  HW_DCACHE_WB(sil, FD3D_DAC_CHUNK_BYTES);

  g_dac_rd = 0u;
  g_dac_wr = 0u;
  g_dac_irq_count = 0u;
  g_dac_need_restart = 0u;

  HW_DAC_INIT();
  HW_DAC_SET_VOL(90u);
  HW_DAC_HAL_ISR_SLOT = HW_DAC_ISR_ADDR;
  HW_DAC_USER_CB_SLOT = (uint32_t)(uintptr_t)dac_user_cb;
  (void)HW_DAC_PLAY_START(FD3D_AUDIO_RATE, sil, FD3D_DAC_CHUNK_BYTES);
}

static void audio_pump(void) {
  if (g_dac_need_restart || HW_DAC_USER_CB_SLOT != (uint32_t)(uintptr_t)dac_user_cb) {
    dac_restart_raw();
  }
  while ((uint32_t)(g_dac_wr - g_dac_rd) < 6u) {
    pm_render_pcm(&g_mml, g_mix_buf, 512);
    uint32_t widx = g_dac_wr;
    int16_t *dst = (int16_t *)(void *)dac_slot_ptr(widx);
    for (int i = 0; i < 512; i++) {
      int32_t s = ((int32_t)g_mix_buf[i] * 5) >> 3;
      for (int v = 0; v < FD3D_SFX_VOICES; v++) {
        SfxVoice *vc = &g_sfx_voices[v];
        if (!vc->active) continue;
        uint32_t idx = vc->pos_q16 >> 16;
        if (idx >= vc->length) {
          vc->active = false;
          continue;
        }
        s += ((int32_t)vc->pcm[idx] - 128) * 180;
        vc->pos_q16 += vc->step_q16;
      }
      if (s > 32767) s = 32767;
      else if (s < -32768) s = -32768;
      dst[i] = (int16_t)s;
    }
    HW_DCACHE_WB(dst, FD3D_DAC_CHUNK_BYTES);
    g_dac_wr = widx + 1u;
  }
}

static void audio_stop(void) {
  HW_DAC_STOP();
  HW_DAC_USER_CB_SLOT = 0u;
}

typedef struct {
  int fd;
  uint32_t size;
} CamWadCtx;

static int cam_seek(void *ctx, uint32_t offset) {
  CamWadCtx *c = (CamWadCtx *)ctx;
  return HW_FS_SEEK(c->fd, offset, 0);
}

static int cam_read(void *ctx, void *dst, uint32_t len) {
  CamWadCtx *c = (CamWadCtx *)ctx;
  return HW_FS_READ(c->fd, dst, len);
}

static uint32_t cam_size(void *ctx) {
  return ((CamWadCtx *)ctx)->size;
}

static void cam_wdt(void *ctx) {
  (void)ctx;
  HW_WDT_CLEAR();
}

static uint32_t rgb565_word(uint32_t rgb) {
  uint32_t r = (rgb >> 16) & 0xffu;
  uint32_t g = (rgb >> 8) & 0xffu;
  uint32_t b = rgb & 0xffu;
  return 0x001f0000u | ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3);
}

static void show_message_and_wait(const char *title, const char *l1, const char *l2) {
  gfx_init_lcd_palette();
  gfx_clear(g_fb, COL_BLACK);
  gfx_rect(g_fb, 0, 0, UI_W, 13, COL_DBLUE);
  gfx_text(g_fb, 4, 3, title, COL_WHITE);
  gfx_text(g_fb, 4, 38, l1, COL_ORANGE);
  gfx_text(g_fb, 4, 54, l2, COL_LBLUE);
  gfx_text(g_fb, 4, 117, "PWR:BACK TO LAUNCHER", COL_CREAM);
  gfx_present(g_fb);

  uint32_t prev = poll_key_raw();
  for (;;) {
    HW_WDT_CLEAR();
    uint32_t k = poll_key_raw();
    if (k == 0x1eu && prev != 0x1eu) break;
    prev = k;
  }
}

__attribute__((section(".text.entry")))
uint32_t _start(void) {
  for (uint32_t *p = &__bss_start; p < &__bss_end; p++) {
    *p = 0u;
  }

  uint8_t saved_keysound = HW_SYSCTRL_KEYSOUND;
  HW_SYSCTRL_KEYSOUND = 0u;
  gfx_init_lcd_palette();
  gfx_clear(g_fb, COL_BLACK);
  gfx_rect(g_fb, 0, 0, UI_W, 13, COL_DBLUE);
  gfx_text(g_fb, 4, 3, "FD3D ENGINE", COL_WHITE);
  gfx_text(g_fb, 18, 56, "LOADING WAD...", COL_YELLOW);
  gfx_present(g_fb);

  static const char * const WAD_NAMES[] = {
    "FREEDOOM.WAD",
    "FREEDO~1.WAD",
    "FREEDM.WAD",
    "FREEDOM2.WAD",
    "FREEDO~2.WAD",
    "DOOM1.WAD",
    "DOOM.WAD"
  };

  int fd = -1;
  for (int i = 0; i < (int)(sizeof(WAD_NAMES) / sizeof(WAD_NAMES[0])); i++) {
    HW_WDT_CLEAR();
    fd = HW_FS_OPEN(WAD_NAMES[i], 1);
    if (fd >= 0) break;
  }

  if (fd < 0) {
    show_message_and_wait("FD3D: NO WAD", "PUT FREEDM.WAD OR", "FREEDOOM.WAD IN ROOT");
    return 0u;
  }

  CamWadCtx wctx;
  wctx.fd = fd;
  int sz = HW_FS_SIZE(fd);
  wctx.size = (sz > 0) ? (uint32_t)sz : 0u;

  WadFileOps ops;
  ops.seek = cam_seek;
  ops.read = cam_read;
  ops.size = cam_size;
  ops.wdt = cam_wdt;
  ops.ctx = &wctx;

  char err[32];
  err[0] = '\0';
  bool ok = wad3d_load(&g_st, &ops,
                       (uint8_t *)(uintptr_t)GEOM_ARENA_ADDR, WAD3D_GEOM_ARENA_CAP,
                       (uint8_t *)(uintptr_t)TEX_POOL_ADDR, WAD3D_TEX_POOL_CAP,
                       err, (int)sizeof(err));
  if (ok) {
    wad3d_load_sfx(&g_st, &ops, (uint8_t *)(uintptr_t)FD3D_SFX_POOL_ADDR, WAD3D_SFX_POOL_CAP);
  }
  (void)HW_FS_CLOSE(fd);

  if (!ok) {
    HW_SYSCTRL_KEYSOUND = saved_keysound;
    show_message_and_wait("FD3D: LOAD ERR", err[0] ? err : "WAD PARSE FAILED", "CHECK MAP01 / E1M1");
    return 0u;
  }

  for (int i = 0; i < 256; i++) {
    g_pal256[i] = rgb565_word(g_st.pal_rgb[i]);
  }
  g_pal256[0xf9] = 0x00000000u;

  HW_DE_WAIT();
  HW_OSD_SET_PAL(0u, g_pal256);
  HW_LCD_COMMIT();

  audio_init_start();
  if (g_st.sfx[WAD3D_SFX_ITEMUP].pcm) sfx_play(WAD3D_SFX_ITEMUP);
  else sfx_play(WAD3D_SFX_SWTCHN);

  uint32_t prev_t = HW_XOS_TIME_MS();
  uint32_t fps_t0 = prev_t;
  uint32_t frames = 0u;
  uint32_t fps = 0u;
  uint32_t prev_key = poll_key_raw();
  uint32_t ok_down_ms = 0u;
  uint32_t last_oof_ms = prev_t;
  uint32_t last_step_ms = prev_t;
  uint32_t last_pistol_ms = prev_t;

  for (;;) {
    HW_WDT_CLEAR();
    HW_SYSCTRL_KEYSOUND = 0u;

    uint32_t now = HW_XOS_TIME_MS();
    uint32_t dt = now - prev_t;
    prev_t = now;

    uint32_t k = poll_key_raw();
    if (k == 0x1eu && prev_key != 0x1eu) {
      break;
    }
    if (k == 0x19u && prev_key != 0x19u) {
      ok_down_ms = now;
    } else if (k != 0x19u && prev_key == 0x19u) {
      if ((uint32_t)(now - ok_down_ms) < 200u && (uint32_t)(now - last_pistol_ms) >= 300u) {
        sfx_play(WAD3D_SFX_PISTOL);
        last_pistol_ms = now;
      }
    }
    prev_key = k;

    int move_fwd = (k == 0x19u) ? 1 : 0;
    int turn_dir = (k == 0x1au) ? 1 : ((k == 0x1bu) ? -1 : 0);

    wad3d_step_player(&g_st, move_fwd, turn_dir, dt);
    if ((g_st.last_step_events & WAD3D_EVT_WALL_HIT) && (uint32_t)(now - last_oof_ms) >= 450u) {
      sfx_play(WAD3D_SFX_OOF);
      last_oof_ms = now;
    }
    if ((g_st.last_step_events & WAD3D_EVT_FLOOR_STEP) && (uint32_t)(now - last_step_ms) >= 350u) {
      sfx_play(WAD3D_SFX_ITEMUP);
      last_step_ms = now;
    }

    audio_pump();
    wad3d_render(&g_st, g_fb, fps);
    audio_pump();
    gfx_present(g_fb);

    frames++;
    if ((uint32_t)(now - fps_t0) >= 1000u) {
      fps = frames;
      frames = 0u;
      fps_t0 = now;
    }
  }

  audio_stop();
  HW_SYSCTRL_KEYSOUND = saved_keysound;
  return 0u;
}
