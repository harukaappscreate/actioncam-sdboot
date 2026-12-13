#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "gfx_162x132.h"
#include "hw_d600d.h"

extern uint32_t __bss_start;
extern uint32_t __bss_end;

#define MAX_APPS 16
#define VISIBLE_ROWS 7

typedef struct {
  char name[14];
  uint32_t size;
  bool is_stock_cam;
} AppEntry;

static uint8_t g_ui_fb[UI_W * UI_H];
static AppEntry g_apps[MAX_APPS + 1];
static int g_app_count;
static int g_cursor;
static int g_scroll;
static char g_status_msg[28];

static void zero_bytes(void *p, uint32_t n) {
  uint8_t *b = (uint8_t *)p;
  for (uint32_t i = 0; i < n; i++) b[i] = 0u;
}

static void copy_bytes(void *dst, const void *src, uint32_t n) {
  uint8_t *d = (uint8_t *)dst;
  const uint8_t *s = (const uint8_t *)src;
  for (uint32_t i = 0; i < n; i++) d[i] = s[i];
}

static int str_cmp(const char *a, const char *b) {
  while (*a && (*a == *b)) {
    a++;
    b++;
  }
  return (int)(uint8_t)*a - (int)(uint8_t)*b;
}

static void str_copy(char *dst, const char *src, int cap) {
  int i = 0;
  while (i + 1 < cap && src[i]) {
    dst[i] = src[i];
    i++;
  }
  dst[i] = '\0';
}

static void ensure_sd_mounted(void) {
  int mrc = HW_FS_MOUNT(0u);
  if (mrc < 0) {
    (void)HW_SD_INIT_A(0u);
    if (HW_SD_INIT_B(0u) >= 0) {
      (void)HW_FS_MOUNT(0u);
    }
  }
}

static void scan_apps(void) {
  g_app_count = 0;
  uint8_t dp[80];
  uint8_t fno[64];
  zero_bytes(dp, sizeof(dp));
  zero_bytes(fno, sizeof(fno));

  int rc = HW_F_FINDFIRST(dp, fno, "APPS", "*.BIN");
  while (rc == 0 && fno[9] != '\0' && g_app_count < MAX_APPS) {
    HW_WDT_CLEAR();
    uint8_t attr = fno[8];
    const char *fname = (const char *)&fno[9];
    if ((attr & 0x10u) == 0u && fname[0] != '.') {
      uint32_t fsz = (uint32_t)fno[0] | ((uint32_t)fno[1] << 8) |
                     ((uint32_t)fno[2] << 16) | ((uint32_t)fno[3] << 24);
      str_copy(g_apps[g_app_count].name, fname, (int)sizeof(g_apps[0].name));
      g_apps[g_app_count].size = fsz;
      g_apps[g_app_count].is_stock_cam = false;
      g_app_count++;
    }
    zero_bytes(fno, sizeof(fno));
    rc = HW_F_FINDNEXT(dp, fno);
  }
  (void)HW_F_CLOSEDIR(dp);

  /* Sort entries alphabetically by name */
  for (int i = 0; i < g_app_count; i++) {
    for (int j = i + 1; j < g_app_count; j++) {
      if (str_cmp(g_apps[j].name, g_apps[i].name) < 0) {
        AppEntry tmp = g_apps[i];
        g_apps[i] = g_apps[j];
        g_apps[j] = tmp;
      }
    }
  }

  /* Append virtual exit item to boot stock camera firmware */
  str_copy(g_apps[g_app_count].name, "[STOCK CAMERA]", (int)sizeof(g_apps[0].name));
  g_apps[g_app_count].size = 0u;
  g_apps[g_app_count].is_stock_cam = true;
  g_app_count++;

  if (g_cursor >= g_app_count) g_cursor = 0;
  if (g_scroll > g_cursor) g_scroll = g_cursor;
}

static void fmt_bat(char *out, uint32_t mv) {
  if (mv == 0u) {
    str_copy(out, "-.--V", 8);
    return;
  }
  uint32_t volts = mv / 1000u;
  uint32_t centi = (mv % 1000u) / 10u;
  out[0] = (char)('0' + (volts % 10u));
  out[1] = '.';
  out[2] = (char)('0' + (centi / 10u));
  out[3] = (char)('0' + (centi % 10u));
  out[4] = 'V';
  out[5] = '\0';
}

static void fmt_size_k(char *out, uint32_t bytes) {
  if (bytes == 0u) {
    str_copy(out, "EXIT", 8);
    return;
  }
  uint32_t kb = (bytes + 1023u) / 1024u;
  int n = gfx_fmt_u32_dec(out, kb);
  out[n] = 'K';
  out[n + 1] = '\0';
}

static void render_ui(void) {
  gfx_clear(g_ui_fb, COL_BLACK);

  /* Header */
  gfx_rect(g_ui_fb, 0, 0, UI_W, 13, COL_DBLUE);
  gfx_text(g_ui_fb, 4, 3, "AX3295B APPS", COL_WHITE);
  char btxt[8];
  fmt_bat(btxt, read_battery_mv(NULL, NULL));
  gfx_text(g_ui_fb, UI_W - 32, 3, btxt, COL_MINT);
  gfx_hline(g_ui_fb, 0, 13, UI_W, COL_SLATE);

  if (g_app_count <= 1) {
    gfx_text(g_ui_fb, 4, 18, "NO /APPS/*.BIN", COL_ORANGE);
  }

  if (g_cursor < g_scroll) g_scroll = g_cursor;
  if (g_cursor >= g_scroll + VISIBLE_ROWS) g_scroll = g_cursor - VISIBLE_ROWS + 1;

  for (int row = 0; row < VISIBLE_ROWS; row++) {
    int idx = g_scroll + row;
    if (idx >= g_app_count) break;
    int y = 16 + row * 14;
    bool sel = (idx == g_cursor);
    if (sel) {
      gfx_rect(g_ui_fb, 2, y, UI_W - 4, 12, COL_SLATE);
      gfx_text(g_ui_fb, 4, y + 2, ">", COL_YELLOW);
    }
    uint8_t fg = sel ? COL_WHITE : (g_apps[idx].is_stock_cam ? COL_MINT : COL_LBLUE);
    gfx_text(g_ui_fb, 12, y + 2, g_apps[idx].name, fg);

    char stxt[8];
    fmt_size_k(stxt, g_apps[idx].size);
    int slen = 0;
    while (stxt[slen]) slen++;
    gfx_text(g_ui_fb, UI_W - 6 - slen * 6, y + 2, stxt, sel ? COL_YELLOW : COL_GREY);
  }

  /* Status bar & Footer */
  gfx_hline(g_ui_fb, 0, 114, UI_W, COL_SLATE);
  if (g_status_msg[0]) {
    gfx_text(g_ui_fb, 4, 117, g_status_msg, COL_YELLOW);
  } else {
    gfx_text(g_ui_fb, 4, 117, "+/-:SEL OK:RUN PWR:CAM", COL_CREAM);
  }
  gfx_present(g_ui_fb);
}

static bool launch_app(const AppEntry *ent) {
  char path[24];
  path[0] = 'A'; path[1] = 'P'; path[2] = 'P'; path[3] = 'S'; path[4] = '/';
  str_copy(path + 5, ent->name, (int)sizeof(path) - 5);

  str_copy(g_status_msg, "LOADING...", (int)sizeof(g_status_msg));
  render_ui();

  int fd = HW_FS_OPEN(path, 1);
  if (fd < 0) {
    str_copy(g_status_msg, "OPEN FAILED", (int)sizeof(g_status_msg));
    return false;
  }

  int sz_i = HW_FS_SIZE(fd);
  if (sz_i < 16) {
    (void)HW_FS_CLOSE(fd);
    str_copy(g_status_msg, "FILE TOO SMALL", (int)sizeof(g_status_msg));
    return false;
  }
  uint32_t fsize = (uint32_t)sz_i;

  uint8_t hdr_raw[16];
  zero_bytes(hdr_raw, sizeof(hdr_raw));
  int hn = HW_FS_READ(fd, hdr_raw, 16u);
  if (hn != 16) {
    (void)HW_FS_CLOSE(fd);
    str_copy(g_status_msg, "READ HDR ERR", (int)sizeof(g_status_msg));
    return false;
  }

  uint32_t magic = (uint32_t)hdr_raw[0] | ((uint32_t)hdr_raw[1] << 8) |
                   ((uint32_t)hdr_raw[2] << 16) | ((uint32_t)hdr_raw[3] << 24);
  uint32_t load_addr = SDBOOT_APP_ADDR;
  uint32_t entry_addr = SDBOOT_APP_ADDR;
  uint32_t payload_sz = fsize;
  uint32_t total = 0u;

  if (magic == AXAP_MAGIC) {
    load_addr = (uint32_t)hdr_raw[4] | ((uint32_t)hdr_raw[5] << 8) |
                ((uint32_t)hdr_raw[6] << 16) | ((uint32_t)hdr_raw[7] << 24);
    entry_addr = (uint32_t)hdr_raw[8] | ((uint32_t)hdr_raw[9] << 8) |
                 ((uint32_t)hdr_raw[10] << 16) | ((uint32_t)hdr_raw[11] << 24);
    payload_sz = (uint32_t)hdr_raw[12] | ((uint32_t)hdr_raw[13] << 8) |
                 ((uint32_t)hdr_raw[14] << 16) | ((uint32_t)hdr_raw[15] << 24);
    if (load_addr < SDBOOT_CHILD_MIN_ADDR || load_addr >= SDBOOT_CHILD_LIMIT_ADDR ||
        (load_addr & 3u) != 0u || payload_sz == 0u ||
        payload_sz > (SDBOOT_CHILD_LIMIT_ADDR - load_addr) ||
        fsize < 16u + payload_sz ||
        entry_addr < load_addr || entry_addr >= load_addr + payload_sz) {
      (void)HW_FS_CLOSE(fd);
      str_copy(g_status_msg, "BAD AXAP HDR", (int)sizeof(g_status_msg));
      return false;
    }
  } else {
    if (payload_sz > (SDBOOT_CHILD_LIMIT_ADDR - SDBOOT_APP_ADDR)) {
      (void)HW_FS_CLOSE(fd);
      str_copy(g_status_msg, "RAW >512K ERR", (int)sizeof(g_status_msg));
      return false;
    }
  }

  uint8_t *dst = (uint8_t *)(uintptr_t)load_addr;
  HW_DCACHE_INV(dst, payload_sz);

  if (magic != AXAP_MAGIC) {
    copy_bytes(dst, hdr_raw, 16u);
    total = 16u;
  }

  while (total < payload_sz) {
    HW_WDT_CLEAR();
    uint32_t want = payload_sz - total;
    if (want > 4096u) want = 4096u;
    int n = HW_FS_READ(fd, dst + total, want);
    if (n <= 0) break;
    total += (uint32_t)n;
  }

  (void)HW_FS_CLOSE(fd);

  if (total != payload_sz) {
    str_copy(g_status_msg, "READ PAYLOAD ERR", (int)sizeof(g_status_msg));
    return false;
  }

  HW_DCACHE_WB(dst, payload_sz);
  HW_ICACHE_INV_ALL();

  g_status_msg[0] = '\0';
  (void)((uint32_t (*)(void))(uintptr_t)entry_addr)();
  return true;
}

__attribute__((section(".text.entry")))
uint32_t _start(void) {
  for (uint32_t *p = &__bss_start; p < &__bss_end; p++) {
    *p = 0u;
  }

  uint8_t saved_keysound = HW_SYSCTRL_KEYSOUND;
  HW_SYSCTRL_KEYSOUND = 0u;

  gfx_init_lcd_palette();
  ensure_sd_mounted();
  scan_apps();
  render_ui();

  uint32_t prev_key = poll_key_raw();
  uint32_t last_key_ms = HW_XOS_TIME_MS();
  uint32_t last_ui_ms = last_key_ms;

  for (;;) {
    HW_WDT_CLEAR();
    HW_SYSCTRL_KEYSOUND = 0u;

    uint32_t now = HW_XOS_TIME_MS();
    uint32_t k = poll_key_raw();
    bool redraw = false;

    if (k != 0u && k != prev_key && (uint32_t)(now - last_key_ms) >= 140u) {
      last_key_ms = now;
      g_status_msg[0] = '\0';
      if (k == 0x1eu) {
        break;
      } else if (k == 0x1au) {
        g_cursor = (g_cursor + 1) % g_app_count;
        redraw = true;
      } else if (k == 0x1bu) {
        g_cursor = (g_cursor + g_app_count - 1) % g_app_count;
        redraw = true;
      } else if (k == 0x19u) {
        if (g_apps[g_cursor].is_stock_cam) {
          break;
        }
        (void)launch_app(&g_apps[g_cursor]);
        /* Restore launcher environment cleanly after child app returns */
        HW_SYSCTRL_KEYSOUND = 0u;
        gfx_init_lcd_palette();
        while (poll_key_raw() != 0u) {
          HW_WDT_CLEAR();
        }
        prev_key = 0u;
        last_key_ms = HW_XOS_TIME_MS();
        last_ui_ms = last_key_ms;
        redraw = true;
        render_ui();
        continue;
      }
    }
    prev_key = k;

    if (redraw || (uint32_t)(now - last_ui_ms) >= 500u) {
      last_ui_ms = now;
      render_ui();
    }
  }

  gfx_clear_osd_transparent();
  HW_SYSCTRL_KEYSOUND = saved_keysound;
  return 0u;
}
