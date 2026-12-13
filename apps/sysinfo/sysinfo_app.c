#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "gfx_162x132.h"
#include "hw_d600d.h"

extern uint32_t __bss_start;
extern uint32_t __bss_end;

static uint8_t g_ui_fb[UI_W * UI_H];
static uint32_t g_spi_id;
static int g_gs_rc;
static char g_gs_name[14];
static uint32_t g_cmos_ptr;
static uint32_t g_cmos_w;
static uint32_t g_cmos_h;
static uint32_t g_app_cnt;
static int g_page;

static void zero_bytes(void *p, uint32_t n) {
  uint8_t *b = (uint8_t *)p;
  for (uint32_t i = 0; i < n; i++) b[i] = 0u;
}

static char *append_str(char *p, const char *s) {
  while (*s) *p++ = *s++;
  *p = '\0';
  return p;
}

static void run_hw_probe(void) {
  gfx_clear(g_ui_fb, COL_BLACK);
  gfx_rect(g_ui_fb, 0, 0, UI_W, 13, COL_DBLUE);
  gfx_text(g_ui_fb, 4, 3, "HW DIAGNOSTICS", COL_WHITE);
  gfx_text(g_ui_fb, 18, 56, "PROBING I2C / SPI...", COL_YELLOW);
  gfx_present(g_ui_fb);

  HW_WDT_CLEAR();
  g_spi_id = HW_SPI_READ_ID();

  HW_WDT_CLEAR();
  g_gs_rc = HW_GSENSOR_PROBE();
  uint32_t gp = HW_GSENSOR_DEV_PTR;
  if (g_gs_rc >= 0 && gp >= 0x02000000u && gp < 0x02200000u) {
    const volatile char *nm = (const volatile char *)(uintptr_t)gp;
    int i = 0;
    while (i < 12 && nm[i] >= 32 && nm[i] < 127) {
      g_gs_name[i] = nm[i];
      i++;
    }
    g_gs_name[i] = '\0';
  } else {
    g_gs_name[0] = 'N'; g_gs_name[1] = 'O'; g_gs_name[2] = 'N';
    g_gs_name[3] = 'E'; g_gs_name[4] = '\0';
  }

  g_cmos_ptr = HW_CMOS_DEV_PTR;
  g_cmos_w = 0u;
  g_cmos_h = 0u;
  if (g_cmos_ptr >= 0x02000000u && g_cmos_ptr < 0x02200000u) {
    const volatile uint32_t *cm = (const volatile uint32_t *)(uintptr_t)g_cmos_ptr;
    g_cmos_w = cm[6];
    g_cmos_h = cm[7];
  }

  uint8_t dp[80];
  uint8_t fno[64];
  zero_bytes(dp, sizeof(dp));
  zero_bytes(fno, sizeof(fno));
  g_app_cnt = 0u;
  int rc = HW_F_FINDFIRST(dp, fno, "APPS", "*.BIN");
  while (rc == 0 && fno[9] != '\0') {
    if ((fno[8] & 0x10u) == 0u && fno[9] != '.') g_app_cnt++;
    zero_bytes(fno, sizeof(fno));
    rc = HW_F_FINDNEXT(dp, fno);
  }
  (void)HW_F_CLOSEDIR(dp);
}

static void render_page1(void) {
  char line[32];
  char *p;

  gfx_clear(g_ui_fb, COL_BLACK);
  gfx_rect(g_ui_fb, 0, 0, UI_W, 13, COL_DBLUE);
  gfx_text(g_ui_fb, 4, 3, "SYSINFO 1/2", COL_WHITE);
  gfx_text(g_ui_fb, UI_W - 38, 3, "OR1KND", COL_MINT);
  gfx_hline(g_ui_fb, 0, 13, UI_W, COL_SLATE);

  gfx_text(g_ui_fb, 4, 17, "SOC  : AX3295B 2MB", COL_LBLUE);

  p = append_str(line, "SPI  : ");
  p += gfx_fmt_u32_hex(p, g_spi_id & 0xffffffu, 6);
  if ((g_spi_id & 0xffffffu) == 0x856014u) append_str(p, " P25Q80H");
  gfx_text(g_ui_fb, 4, 30, line, COL_WHITE);

  p = append_str(line, "GSENS: ");
  p = append_str(p, g_gs_name);
  if (g_gs_rc >= 0) {
    p = append_str(p, " RC=");
    gfx_fmt_u32_dec(p, (uint32_t)g_gs_rc);
  }
  gfx_text(g_ui_fb, 4, 43, line, (g_gs_rc >= 0) ? COL_MINT : COL_ORANGE);

  p = append_str(line, "CMOS : ");
  p += gfx_fmt_u32_dec(p, g_cmos_w);
  p = append_str(p, "X");
  p += gfx_fmt_u32_dec(p, g_cmos_h);
  append_str(p, g_cmos_ptr ? " OK" : " NONE");
  gfx_text(g_ui_fb, 4, 56, line, COL_WHITE);

  uint32_t a9 = 0u, a11 = 0u;
  uint32_t mv = read_battery_mv(&a9, &a11);
  p = append_str(line, "BAT  : ");
  p += gfx_fmt_u32_dec(p, mv);
  p = append_str(p, "MV A11=");
  gfx_fmt_u32_dec(p, a11);
  gfx_text(g_ui_fb, 4, 69, line, COL_YELLOW);

  uint32_t adc3 = HW_ADC_READ(3u);
  uint32_t key = poll_key_raw();
  p = append_str(line, "KEY  : A3=");
  p += gfx_fmt_u32_dec(p, adc3);
  p = append_str(p, " ID=");
  gfx_fmt_u32_hex(p, key, 2);
  gfx_text(g_ui_fb, 4, 82, line, COL_CREAM);

  p = append_str(line, "SYS  : U=");
  p += gfx_fmt_u32_dec(p, HW_SYSCTRL_USB);
  p = append_str(p, " S=");
  p += gfx_fmt_u32_dec(p, HW_SYSCTRL_SD);
  p = append_str(p, " APP=");
  gfx_fmt_u32_dec(p, g_app_cnt);
  gfx_text(g_ui_fb, 4, 95, line, COL_GREY);

  gfx_hline(g_ui_fb, 0, 114, UI_W, COL_SLATE);
  gfx_text(g_ui_fb, 4, 117, "+/-:PG OK:PROBE PWR:RET", COL_CREAM);
  gfx_present(g_ui_fb);
}

static void render_page2(void) {
  char cell[16];
  char *p;

  gfx_clear(g_ui_fb, COL_BLACK);
  gfx_rect(g_ui_fb, 0, 0, UI_W, 13, COL_DBLUE);
  gfx_text(g_ui_fb, 4, 3, "ADC CH 0..11  2/2", COL_WHITE);
  gfx_hline(g_ui_fb, 0, 13, UI_W, COL_SLATE);

  for (uint32_t ch = 0; ch < 12u; ch++) {
    uint32_t v = HW_ADC_READ(ch);
    int col = (int)(ch / 6u);
    int row = (int)(ch % 6u);
    int x = (col == 0) ? 4 : 84;
    int y = 17 + row * 14;
    p = append_str(cell, "A");
    if (ch < 10u) *p++ = ' ';
    p += gfx_fmt_u32_dec(p, ch);
    p = append_str(p, ":");
    gfx_fmt_u32_dec(p, v);
    gfx_text(g_ui_fb, x, y, cell, (ch == 3u || ch == 9u || ch == 11u) ? COL_YELLOW : COL_LBLUE);
  }

  p = append_str(cell, "PWR_GPIO=");
  gfx_fmt_u32_dec(p, HW_PWR_GPIO(1u, 1u));
  gfx_text(g_ui_fb, 4, 102, cell, COL_MINT);

  gfx_hline(g_ui_fb, 0, 114, UI_W, COL_SLATE);
  gfx_text(g_ui_fb, 4, 117, "+/-:PG OK:PROBE PWR:RET", COL_CREAM);
  gfx_present(g_ui_fb);
}

__attribute__((section(".text.entry")))
uint32_t _start(void) {
  for (uint32_t *p = &__bss_start; p < &__bss_end; p++) {
    *p = 0u;
  }

  HW_SYSCTRL_KEYSOUND = 0u;
  gfx_init_lcd_palette();
  run_hw_probe();

  uint32_t prev_key = poll_key_raw();
  uint32_t last_key_ms = HW_XOS_TIME_MS();
  uint32_t last_ui_ms = last_key_ms - 100u;

  for (;;) {
    HW_WDT_CLEAR();
    HW_SYSCTRL_KEYSOUND = 0u;

    uint32_t now = HW_XOS_TIME_MS();
    uint32_t k = poll_key_raw();
    bool redraw = false;

    if (k != 0u && k != prev_key && (uint32_t)(now - last_key_ms) >= 140u) {
      last_key_ms = now;
      if (k == 0x1eu) {
        break;
      } else if (k == 0x1au || k == 0x1bu) {
        g_page ^= 1;
        redraw = true;
      } else if (k == 0x19u) {
        run_hw_probe();
        redraw = true;
      }
    }
    prev_key = k;

    if (redraw || (uint32_t)(now - last_ui_ms) >= 100u) {
      last_ui_ms = now;
      if (g_page == 0) render_page1();
      else render_page2();
    }
  }

  return 0u;
}
