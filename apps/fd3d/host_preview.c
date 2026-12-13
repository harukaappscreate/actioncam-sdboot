#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>

#include "wad3d_core.h"

static uint8_t g_geom[WAD3D_GEOM_ARENA_CAP];
static uint8_t g_tex[WAD3D_TEX_POOL_CAP];
static uint8_t g_sfx[WAD3D_SFX_POOL_CAP];
static uint8_t g_fb[WAD3D_W * WAD3D_H];

typedef struct {
  FILE *fp;
  uint32_t size;
} HostCtx;

static int host_seek(void *ctx, uint32_t offset) {
  return fseek(((HostCtx *)ctx)->fp, (long)offset, SEEK_SET);
}

static int host_read(void *ctx, void *dst, uint32_t len) {
  size_t n = fread(dst, 1, len, ((HostCtx *)ctx)->fp);
  return (int)n;
}

static uint32_t host_size(void *ctx) {
  return ((HostCtx *)ctx)->size;
}

static void host_wdt(void *ctx) {
  (void)ctx;
}

static void save_ppm(const char *path, const Wad3dState *st, const uint8_t *fb) {
  FILE *f = fopen(path, "wb");
  if (!f) { perror(path); exit(1); }
  fprintf(f, "P6\n%d %d\n255\n", WAD3D_W, WAD3D_H);
  for (int i = 0; i < WAD3D_W * WAD3D_H; i++) {
    uint32_t rgb = st->pal_rgb[fb[i]];
    uint8_t b[3] = {(uint8_t)(rgb >> 16), (uint8_t)(rgb >> 8), (uint8_t)rgb};
    fwrite(b, 1, 3, f);
  }
  fclose(f);
}

int main(int argc, char **argv) {
  if (argc < 2) {
    fprintf(stderr, "Usage: %s <file.wad>\n", argv[0]);
    return 2;
  }
  FILE *fp = fopen(argv[1], "rb");
  if (!fp) { perror(argv[1]); return 1; }
  fseek(fp, 0, SEEK_END);
  long sz = ftell(fp);
  fseek(fp, 0, SEEK_SET);

  HostCtx hctx = { fp, (uint32_t)sz };
  WadFileOps ops = { host_seek, host_read, host_size, host_wdt, &hctx };

  Wad3dState st;
  char err[64] = {0};
  if (!wad3d_load(&st, &ops, g_geom, sizeof(g_geom), g_tex, sizeof(g_tex), err, sizeof(err))) {
    fprintf(stderr, "wad3d_load failed: %s\n", err);
    fclose(fp);
    return 1;
  }
  wad3d_load_sfx(&st, &ops, g_sfx, sizeof(g_sfx));
  fclose(fp);

  int sfx_cnt = 0;
  for (int i = 0; i < WAD3D_MAX_SFX; i++) {
    if (st.sfx[i].pcm && st.sfx[i].length > 0u) sfx_cnt++;
  }
  printf("Loaded %s [%s]: start=(%d, %d, z=%d, ang=%u) geom=%u/%u tex=%u/%u ntex=%u sfx=%d (%u B)\n",
         argv[1], st.map_name, st.px >> 16, st.py >> 16, st.pz, st.angle,
         st.geom_used, (unsigned)sizeof(g_geom), st.tex_used, (unsigned)sizeof(g_tex),
         st.num_textures, sfx_cnt, st.sfx_used);
  for (int i = 0; i < WAD3D_MAX_SFX; i++) {
    if (st.sfx[i].pcm) {
      printf("  sfx[%d]: rate=%u Hz len=%u B\n", i, st.sfx[i].sample_rate, st.sfx[i].length);
    }
  }

  wad3d_render(&st, g_fb, 30u);
  int f9_cnt = 0;
  for (int i = 0; i < WAD3D_W * WAD3D_H; i++) {
    if (g_fb[i] == 0xf9u) f9_cnt++;
  }
  printf("view0 transparency-index (0xf9) pixels: %d\n", f9_cnt);
  if (f9_cnt != 0) return 1;
  save_ppm("out/view0.ppm", &st, g_fb);

  for (int s = 0; s < 15; s++) {
    wad3d_step_player(&st, 1, (s < 5) ? 1 : 0, 50u);
  }
  wad3d_render(&st, g_fb, 30u);
  save_ppm("out/view1.ppm", &st, g_fb);
  printf("Saved out/view0.ppm and out/view1.ppm\n");
  return 0;
}
