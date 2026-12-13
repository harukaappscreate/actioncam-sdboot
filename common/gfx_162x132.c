#include "gfx_162x132.h"
#include "hw_d600d.h"

static const uint32_t PYXEL_PALETTE_RGB[16] = {
  0x000000u, /* 0: Black */
  0x2B335Fu, /* 1: Dark Blue */
  0x7E2072u, /* 2: Dark Purple */
  0x19959Cu, /* 3: Teal */
  0x8B4852u, /* 4: Brown */
  0x395C98u, /* 5: Slate Blue */
  0xA9C1FFu, /* 6: Light Cyan-Blue */
  0xEEEEEEu, /* 7: White */
  0xD4186Cu, /* 8: Red-Pink */
  0xD38441u, /* 9: Orange */
  0xE9C35Bu, /* 10: Yellow */
  0x70C6A9u, /* 11: Mint Green */
  0x7696DEu, /* 12: Sky Blue */
  0xA3A3A3u, /* 13: Grey */
  0xFF9798u, /* 14: Peach Pink */
  0xEDC7B0u  /* 15: Cream */
};

static const uint8_t FONT5X7[64][5] = {
  {0x00,0x00,0x00,0x00,0x00}, /* ' ' */
  {0x00,0x00,0x5F,0x00,0x00}, /* '!' */
  {0x00,0x07,0x00,0x07,0x00}, /* '"' */
  {0x14,0x7F,0x14,0x7F,0x14}, /* '#' */
  {0x24,0x2A,0x7F,0x2A,0x12}, /* '$' */
  {0x23,0x13,0x08,0x64,0x62}, /* '%' */
  {0x36,0x49,0x55,0x22,0x50}, /* '&' */
  {0x00,0x05,0x03,0x00,0x00}, /* ''' */
  {0x00,0x1C,0x22,0x41,0x00}, /* '(' */
  {0x00,0x41,0x22,0x1C,0x00}, /* ')' */
  {0x08,0x2A,0x1C,0x2A,0x08}, /* '*' */
  {0x08,0x08,0x3E,0x08,0x08}, /* '+' */
  {0x00,0x50,0x30,0x00,0x00}, /* ',' */
  {0x08,0x08,0x08,0x08,0x08}, /* '-' */
  {0x00,0x60,0x60,0x00,0x00}, /* '.' */
  {0x20,0x10,0x08,0x04,0x02}, /* '/' */
  {0x3E,0x51,0x49,0x45,0x3E}, /* '0' */
  {0x00,0x42,0x7F,0x40,0x00}, /* '1' */
  {0x42,0x61,0x51,0x49,0x46}, /* '2' */
  {0x21,0x41,0x45,0x4B,0x31}, /* '3' */
  {0x18,0x14,0x12,0x7F,0x10}, /* '4' */
  {0x27,0x45,0x45,0x45,0x39}, /* '5' */
  {0x3C,0x4A,0x49,0x49,0x30}, /* '6' */
  {0x01,0x71,0x09,0x05,0x03}, /* '7' */
  {0x36,0x49,0x49,0x49,0x36}, /* '8' */
  {0x06,0x49,0x49,0x29,0x1E}, /* '9' */
  {0x00,0x36,0x36,0x00,0x00}, /* ':' */
  {0x00,0x56,0x36,0x00,0x00}, /* ';' */
  {0x08,0x14,0x22,0x41,0x00}, /* '<' */
  {0x14,0x14,0x14,0x14,0x14}, /* '=' */
  {0x00,0x41,0x22,0x14,0x08}, /* '>' */
  {0x02,0x01,0x51,0x09,0x06}, /* '?' */
  {0x32,0x49,0x79,0x41,0x3E}, /* '@' */
  {0x7E,0x11,0x11,0x11,0x7E}, /* 'A' */
  {0x7F,0x49,0x49,0x49,0x36}, /* 'B' */
  {0x3E,0x41,0x41,0x41,0x22}, /* 'C' */
  {0x7F,0x41,0x41,0x22,0x1C}, /* 'D' */
  {0x7F,0x49,0x49,0x49,0x41}, /* 'E' */
  {0x7F,0x09,0x09,0x09,0x01}, /* 'F' */
  {0x3E,0x41,0x49,0x49,0x7A}, /* 'G' */
  {0x7F,0x08,0x08,0x08,0x7F}, /* 'H' */
  {0x00,0x41,0x7F,0x41,0x00}, /* 'I' */
  {0x20,0x40,0x41,0x3F,0x01}, /* 'J' */
  {0x7F,0x08,0x14,0x22,0x41}, /* 'K' */
  {0x7F,0x40,0x40,0x40,0x40}, /* 'L' */
  {0x7F,0x02,0x04,0x02,0x7F}, /* 'M' */
  {0x7F,0x04,0x08,0x10,0x7F}, /* 'N' */
  {0x3E,0x41,0x41,0x41,0x3E}, /* 'O' */
  {0x7F,0x09,0x09,0x09,0x06}, /* 'P' */
  {0x3E,0x41,0x51,0x21,0x5E}, /* 'Q' */
  {0x7F,0x09,0x19,0x29,0x46}, /* 'R' */
  {0x46,0x49,0x49,0x49,0x31}, /* 'S' */
  {0x01,0x01,0x7F,0x01,0x01}, /* 'T' */
  {0x3F,0x40,0x40,0x40,0x3F}, /* 'U' */
  {0x1F,0x20,0x40,0x20,0x1F}, /* 'V' */
  {0x3F,0x40,0x38,0x40,0x3F}, /* 'W' */
  {0x63,0x14,0x08,0x14,0x63}, /* 'X' */
  {0x07,0x08,0x70,0x08,0x07}, /* 'Y' */
  {0x61,0x51,0x49,0x45,0x43}, /* 'Z' */
  {0x00,0x7F,0x41,0x41,0x00}, /* '[' */
  {0x02,0x04,0x08,0x10,0x20}, /* '\' */
  {0x00,0x41,0x41,0x7F,0x00}, /* ']' */
  {0x04,0x02,0x01,0x02,0x04}, /* '^' */
  {0x40,0x40,0x40,0x40,0x40}  /* '_' */
};

static uint32_t g_pal_active[256] __attribute__((aligned(32)));

static uint32_t rgb565_pal_word(uint32_t rgb) {
  uint32_t r = (rgb >> 16) & 0xffu;
  uint32_t g = (rgb >> 8) & 0xffu;
  uint32_t b = rgb & 0xffu;
  return 0x001f0000u | ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3);
}

void gfx_init_lcd_palette(void) {
  int lcd_fd = (int)HW_BOARD_FDS[HW_FD_OFF_LCD];
  if (lcd_fd >= 0) {
    HW_DEV_IOCTL(lcd_fd, HW_IOCTL_LCD_BL, (void *)1u);
  }
  HW_OSD_ENABLE(0u, 1u);

  for (int i = 0; i < 256; i++) {
    g_pal_active[i] = 0u;
  }
  for (int i = 0; i < 16; i++) {
    g_pal_active[i] = rgb565_pal_word(PYXEL_PALETTE_RGB[i]);
  }
  g_pal_active[0xf9] = 0x00000000u;

  HW_DE_WAIT();
  HW_OSD_SET_PAL(0u, g_pal_active);
  HW_LCD_COMMIT();
}

void gfx_clear(uint8_t *fb, uint8_t col) {
  for (int i = 0; i < UI_W * UI_H; i++) {
    fb[i] = col;
  }
}

void gfx_rect(uint8_t *fb, int x, int y, int w, int h, uint8_t col) {
  if (x < 0) { w += x; x = 0; }
  if (y < 0) { h += y; y = 0; }
  if (x + w > UI_W) w = UI_W - x;
  if (y + h > UI_H) h = UI_H - y;
  if (w <= 0 || h <= 0) return;
  for (int yy = y; yy < y + h; yy++) {
    uint8_t *row = fb + yy * UI_W + x;
    for (int xx = 0; xx < w; xx++) {
      row[xx] = col;
    }
  }
}

void gfx_hline(uint8_t *fb, int x, int y, int w, uint8_t col) {
  gfx_rect(fb, x, y, w, 1, col);
}

void gfx_char(uint8_t *fb, int x, int y, char c, uint8_t fg) {
  if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
  if (c < 0x20 || c > 0x5f) c = '?';
  const uint8_t *cols = FONT5X7[(int)(c - 0x20)];
  for (int cx = 0; cx < 5; cx++) {
    int px = x + cx;
    if (px < 0 || px >= UI_W) continue;
    uint8_t bits = cols[cx];
    for (int cy = 0; cy < 7; cy++) {
      if (bits & (1u << cy)) {
        int py = y + cy;
        if (py >= 0 && py < UI_H) {
          fb[py * UI_W + px] = fg;
        }
      }
    }
  }
}

void gfx_text(uint8_t *fb, int x, int y, const char *s, uint8_t fg) {
  while (*s) {
    gfx_char(fb, x, y, *s++, fg);
    x += 6;
  }
}

int gfx_fmt_u32_dec(char *out, uint32_t v) {
  char tmp[12];
  int n = 0;
  if (v == 0u) {
    out[0] = '0';
    out[1] = '\0';
    return 1;
  }
  while (v > 0u && n < 11) {
    tmp[n++] = (char)('0' + (v % 10u));
    v /= 10u;
  }
  for (int i = 0; i < n; i++) {
    out[i] = tmp[n - 1 - i];
  }
  out[n] = '\0';
  return n;
}

int gfx_fmt_u32_hex(char *out, uint32_t v, int width) {
  static const char HEX[] = "0123456789ABCDEF";
  for (int i = 0; i < width; i++) {
    int shift = (width - 1 - i) * 4;
    out[i] = HEX[(v >> shift) & 0xfu];
  }
  out[width] = '\0';
  return width;
}

void gfx_present(const uint8_t *ui_fb) {
  uint8_t *osd_fb = (uint8_t *)(uintptr_t)HW_OSD_DRAW_FB_PTR;
  if (!osd_fb) return;

  for (int x = 0; x < UI_W; x++) {
    uint8_t *dst = osd_fb + x * HW_OSD_PHYS_W;
    for (int y = 0; y < UI_H; y++) {
      dst[131 - y] = ui_fb[y * UI_W + x];
    }
  }
  for (int x = UI_W; x < HW_OSD_PHYS_H; x++) {
    uint8_t *dst = osd_fb + x * HW_OSD_PHYS_W;
    for (int c = 0; c < HW_OSD_PHYS_W; c++) dst[c] = 0u;
  }
  HW_DCACHE_WB(osd_fb, (uint32_t)(HW_OSD_PHYS_W * HW_OSD_PHYS_H));

  void *disp = HW_OSD_GET_FREE_BUF(1u);
  if (disp) {
    HW_DE_DMA_COPY(disp, osd_fb, (uint32_t)(HW_OSD_PHYS_W * HW_OSD_PHYS_H));
    HW_OSD_SWAP_BUF(1u, disp);
    HW_LCD_COMMIT();
  }
}

void gfx_clear_osd_transparent(void) {
  uint8_t *osd_fb = (uint8_t *)(uintptr_t)HW_OSD_DRAW_FB_PTR;
  if (!osd_fb) return;
  for (int i = 0; i < HW_OSD_PHYS_W * HW_OSD_PHYS_H; i++) {
    osd_fb[i] = 0xf9u;
  }
  HW_DCACHE_WB(osd_fb, (uint32_t)(HW_OSD_PHYS_W * HW_OSD_PHYS_H));
  void *disp = HW_OSD_GET_FREE_BUF(1u);
  if (disp) {
    HW_DE_DMA_COPY(disp, osd_fb, (uint32_t)(HW_OSD_PHYS_W * HW_OSD_PHYS_H));
    HW_OSD_SWAP_BUF(1u, disp);
    HW_LCD_COMMIT();
  }
}

uint32_t poll_key_raw(void) {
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

uint32_t read_battery_mv(uint32_t *out_adc9, uint32_t *out_adc11) {
  uint32_t sum9 = 0u;
  uint32_t sum11 = 0u;
  for (int i = 0; i < 8; i++) {
    sum9 += HW_ADC_READ(9u);
    sum11 += HW_ADC_READ(11u);
  }
  uint32_t a9 = sum9 >> 3;
  uint32_t a11 = sum11 >> 3;
  if (out_adc9) *out_adc9 = a9;
  if (out_adc11) *out_adc11 = a11;
  if (a9 == 0u) return 0u;
  return HW_ADC_TO_MV(a9, a11) + 20u;
}
