#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "hw_d600d.h"
#include "sdboot_proto.h"
#include "pyxel_mml.h"
#include "songs_builtin.h"
#include "ui_162x132.h"

extern uint32_t __bss_start;
extern uint32_t __bss_end;

#define DAC_RING_SLOTS  8u
#define DAC_SLOT_STRIDE 4096u
#define DAC_CHUNK_BYTES (PMML_STEP_SAMPLES * 2u)
#define PMML_STEP_SAMPLES 2016u

static PyMmlEngine g_eng;
static PyUiState g_ui;
static uint8_t g_ui_fb[UI_W * UI_H];
static uint32_t g_pal_active[256] __attribute__((aligned(32)));
static uint8_t *g_osd_fb;
static uint8_t g_saved_keysound;

static bool g_has_sd_song;
static PyMmlSongBank g_sd_bank;
static uint32_t g_track_idx;
static uint32_t g_track_count;

static volatile uint32_t g_dac_rd;
static volatile uint32_t g_dac_wr;
static volatile uint32_t g_dac_irq_count;
static volatile uint32_t g_dac_need_restart;

static int16_t g_render_pcm[PMML_STEP_SAMPLES];

static inline uint8_t *dac_slot_ptr(uint32_t idx) {
  return (uint8_t *)(uintptr_t)(SDBOOT_DAC_RING_ADDR + (idx & (DAC_RING_SLOTS - 1u)) * DAC_SLOT_STRIDE);
}

static inline uint8_t *dac_silence_ptr(void) {
  return (uint8_t *)(uintptr_t)(SDBOOT_DAC_RING_ADDR + DAC_RING_SLOTS * DAC_SLOT_STRIDE);
}

static void zero_mem(void *p, uint32_t bytes) {
  uint8_t *b = (uint8_t *)p;
  for (uint32_t i = 0; i < bytes; i++) b[i] = 0u;
}

static void copy_mem(void *dst, const void *src, uint32_t bytes) {
  uint8_t *d = (uint8_t *)dst;
  const uint8_t *s = (const uint8_t *)src;
  for (uint32_t i = 0; i < bytes; i++) d[i] = s[i];
}

static uint32_t rgb565_pal_word(uint32_t rgb) {
  uint32_t r = (rgb >> 16) & 0xffu;
  uint32_t g = (rgb >> 8) & 0xffu;
  uint32_t b = rgb & 0xffu;
  return 0x001f0000u | ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3);
}

static void init_palette_rgb565(void) {
  for (int i = 0; i < 256; i++) g_pal_active[i] = 0u;
  for (int i = 0; i < 16; i++) g_pal_active[i] = rgb565_pal_word(PYXEL_PALETTE_RGB[i]);
  g_pal_active[0xf9] = 0x00000000u;
  HW_DE_WAIT();
  HW_OSD_SET_PAL(0u, g_pal_active);
  HW_LCD_COMMIT();
}

static void present_rotated(void) {
  uint8_t *fb = g_osd_fb;
  if (!fb) return;

  for (int x = 0; x < UI_W; x++) {
    uint8_t *dst = fb + x * HW_OSD_PHYS_W;
    for (int y = 0; y < UI_H; y++) {
      dst[131 - y] = g_ui_fb[y * UI_W + x];
    }
  }
  for (int x = UI_W; x < HW_OSD_PHYS_H; x++) {
    uint8_t *dst = fb + x * HW_OSD_PHYS_W;
    for (int c = 0; c < HW_OSD_PHYS_W; c++) dst[c] = 0u;
  }
  HW_DCACHE_WB(fb, (uint32_t)(HW_OSD_PHYS_W * HW_OSD_PHYS_H));

  void *disp = HW_OSD_GET_FREE_BUF(1u);
  if (disp) {
    HW_DE_DMA_COPY(disp, fb, (uint32_t)(HW_OSD_PHYS_W * HW_OSD_PHYS_H));
    HW_OSD_SWAP_BUF(1u, disp);
    HW_LCD_COMMIT();
  }
}

static void dac_user_cb(uint8_t flag) {
  g_dac_irq_count++;
  if (flag & 1u) {
    HW_DAC_SET_CNT(DAC_CHUNK_BYTES);
  } else if (flag & 2u) {
    if (g_eng.playing && g_dac_rd != g_dac_wr) {
      uint32_t idx = g_dac_rd;
      g_dac_rd = idx + 1u;
      HW_DAC_RELOAD_BUF(dac_slot_ptr(idx), DAC_CHUNK_BYTES);
    } else {
      HW_DAC_RELOAD_BUF(dac_silence_ptr(), DAC_CHUNK_BYTES);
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
  if (g_eng.playing && g_dac_rd != g_dac_wr) {
    uint32_t idx = g_dac_rd;
    g_dac_rd = idx + 1u;
    start_buf = dac_slot_ptr(idx);
  }
  HW_DAC_START_RAW(start_buf, DAC_CHUNK_BYTES);
}

static uint32_t poll_keys_raw(void) {
  uint32_t adc = HW_ADC_READ(3u);
  if (HW_PWR_GPIO(1u, 1u) != 0u) {
    return 0x1eu;
  }
  const volatile uint16_t *tbl = HW_ADKEY_TABLE;
  for (int i = 0; i < HW_ADKEY_COUNT; i++) {
    uint32_t kid = tbl[i * 4 + 0];
    uint32_t kmin = tbl[i * 4 + 2];
    uint32_t kmax = tbl[i * 4 + 3];
    if (adc >= kmin && adc <= kmax) {
      return kid;
    }
  }
  return 0u;
}

static void try_load_sd_song(void) {
  g_has_sd_song = false;
  int fd = HW_FS_OPEN("SONG.PMML", 1);
  if (fd < 0) return;
  int sz = HW_FS_SIZE(fd);
  if (sz > 0 && (uint32_t)sz <= SDBOOT_PMML_BUF_CAP) {
    uint8_t *buf = (uint8_t *)(uintptr_t)SDBOOT_PMML_BUF_ADDR;
    HW_DCACHE_INV(buf, SDBOOT_PMML_BUF_CAP);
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
    if (total == fsize) {
      HW_DCACHE_WB(buf, total);
      if (pm_load_pmml_buffer(&g_sd_bank, buf, total)) {
        g_has_sd_song = true;
      }
    }
  }
  (void)HW_FS_CLOSE(fd);
}

static void select_track(uint32_t idx) {
  g_dac_rd = g_dac_wr;
  g_track_idx = idx % g_track_count;
  if (g_has_sd_song && g_track_idx < (uint32_t)g_sd_bank.song_count) {
    pm_set_song_bank(&g_eng, &g_sd_bank);
    pm_load_song(&g_eng, (int)g_track_idx);
  } else {
    uint32_t bi = g_has_sd_song ? (g_track_idx - (uint32_t)g_sd_bank.song_count) : g_track_idx;
    PyMmlSongBank bank = pm_builtin_bank();
    pm_set_song_bank(&g_eng, &bank);
    pm_load_song(&g_eng, (int)(bi % bank.song_count));
  }
  g_eng.playing = true;
  g_eng.loop_enabled = true;
}

__attribute__((section(".text.entry")))
uint32_t _start(void) {
  for (uint32_t *p = &__bss_start; p < &__bss_end; p++) {
    *p = 0u;
  }

  g_saved_keysound = HW_SYSCTRL_KEYSOUND;
  HW_SYSCTRL_KEYSOUND = 0u;

  g_osd_fb = (uint8_t *)(uintptr_t)HW_OSD_DRAW_FB_PTR;
  int lcd_fd = (int)HW_BOARD_FDS[HW_FD_OFF_LCD];
  if (lcd_fd >= 0) {
    HW_DEV_IOCTL(lcd_fd, HW_IOCTL_LCD_BL, (void *)1u);
  }
  HW_OSD_ENABLE(0u, 1u);
  init_palette_rgb565();

  try_load_sd_song();
  PyMmlSongBank builtin_bank = pm_builtin_bank();
  g_track_count = (uint32_t)builtin_bank.song_count + (g_has_sd_song ? (uint32_t)g_sd_bank.song_count : 0u);

  uint32_t sr = 22050u;
  if (g_has_sd_song && g_sd_bank.songs && g_sd_bank.songs[0].chCount > 8u) {
    sr = 16000u;
  }

  pm_init(&g_eng, g_has_sd_song ? &g_sd_bank : &builtin_bank, sr);
  g_ui.full_scope = false;
  g_ui.volume_pct = 85u;
  g_ui.spk_on = true;
  select_track(0u);

  uint8_t *silence = dac_silence_ptr();
  zero_mem(silence, DAC_SLOT_STRIDE);
  HW_DCACHE_WB(silence, DAC_SLOT_STRIDE);

  HW_DAC_INIT();
  HW_DAC_SET_VOL(85u);
  HW_DAC_HAL_ISR_SLOT = HW_DAC_ISR_ADDR;
  HW_DAC_USER_CB_SLOT = (uint32_t)(uintptr_t)dac_user_cb;
  (void)HW_DAC_PLAY_START(sr, silence, DAC_CHUNK_BYTES);

  ui_render_162x132(g_ui_fb, &g_eng, &g_ui);
  present_rotated();

  uint32_t prev_key = poll_keys_raw();
  uint32_t last_key_irq = g_dac_irq_count;
  uint32_t last_ui_irq = g_dac_irq_count;
  bool quit = false;

  while (!quit) {
    HW_WDT_CLEAR();
    HW_SYSCTRL_KEYSOUND = 0u;

    if (g_eng.playing && (uint32_t)(g_dac_wr - g_dac_rd) < 4u) {
      pm_render_pcm(&g_eng, g_render_pcm, (int)PMML_STEP_SAMPLES);
      uint32_t widx = g_dac_wr;
      uint8_t *slot = dac_slot_ptr(widx);
      copy_mem(slot, g_render_pcm, DAC_CHUNK_BYTES);
      HW_DCACHE_WB(slot, DAC_CHUNK_BYTES);
      g_dac_wr = widx + 1u;
    }

    if (g_dac_need_restart || HW_DAC_USER_CB_SLOT != (uint32_t)(uintptr_t)dac_user_cb) {
      dac_restart_raw();
    }

    uint32_t cur_irq = g_dac_irq_count;
    uint32_t k_held = poll_keys_raw();
    bool ui_dirty = false;
    if (k_held != 0u && k_held != prev_key && (uint32_t)(cur_irq - last_key_irq) >= 2u) {
      last_key_irq = cur_irq;
      if (k_held == 0x1eu) {
        quit = true;
      } else if (k_held == 0x19u) {
        g_eng.playing = !g_eng.playing;
        if (!g_eng.playing) g_dac_rd = g_dac_wr;
        ui_dirty = true;
      } else if (k_held == 0x1au) {
        select_track(g_track_idx + 1u);
        ui_dirty = true;
      } else if (k_held == 0x1bu) {
        g_ui.full_scope = !g_ui.full_scope;
        ui_dirty = true;
      }
    }
    prev_key = k_held;

    if (ui_dirty || (uint32_t)(cur_irq - last_ui_irq) >= 2u) {
      last_ui_irq = cur_irq;
      ui_render_162x132(g_ui_fb, &g_eng, &g_ui);
      present_rotated();
    }
  }

  HW_DAC_STOP();
  HW_DAC_USER_CB_SLOT = 0u;
  HW_SYSCTRL_KEYSOUND = g_saved_keysound;

  if (g_osd_fb) {
    for (int i = 0; i < HW_OSD_PHYS_W * HW_OSD_PHYS_H; i++) {
      g_osd_fb[i] = 0xf9u;
    }
    HW_DCACHE_WB(g_osd_fb, (uint32_t)(HW_OSD_PHYS_W * HW_OSD_PHYS_H));
    void *disp = HW_OSD_GET_FREE_BUF(1u);
    if (disp) {
      HW_DE_DMA_COPY(disp, g_osd_fb, (uint32_t)(HW_OSD_PHYS_W * HW_OSD_PHYS_H));
      HW_OSD_SWAP_BUF(1u, disp);
      HW_LCD_COMMIT();
    }
  }

  return 0x53485554u; /* 'SHUT' */
}
