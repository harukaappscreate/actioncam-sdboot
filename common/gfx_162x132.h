#ifndef GFX_162X132_H
#define GFX_162X132_H

#include <stdint.h>

#define UI_W 162
#define UI_H 132

enum {
  COL_BLACK  = 0,
  COL_DBLUE  = 1,
  COL_PURPLE = 2,
  COL_TEAL   = 3,
  COL_BROWN  = 4,
  COL_SLATE  = 5,
  COL_LBLUE  = 6,
  COL_WHITE  = 7,
  COL_RED    = 8,
  COL_ORANGE = 9,
  COL_YELLOW = 10,
  COL_MINT   = 11,
  COL_SKY    = 12,
  COL_GREY   = 13,
  COL_PINK   = 14,
  COL_CREAM  = 15
};

void gfx_init_lcd_palette(void);
void gfx_clear(uint8_t *fb, uint8_t col);
void gfx_rect(uint8_t *fb, int x, int y, int w, int h, uint8_t col);
void gfx_hline(uint8_t *fb, int x, int y, int w, uint8_t col);
void gfx_char(uint8_t *fb, int x, int y, char c, uint8_t fg);
void gfx_text(uint8_t *fb, int x, int y, const char *s, uint8_t fg);
int  gfx_fmt_u32_dec(char *out, uint32_t v);
int  gfx_fmt_u32_hex(char *out, uint32_t v, int width);
void gfx_present(const uint8_t *ui_fb);
void gfx_clear_osd_transparent(void);

uint32_t poll_key_raw(void);
uint32_t read_battery_mv(uint32_t *out_adc9, uint32_t *out_adc11);

#endif /* GFX_162X132_H */
