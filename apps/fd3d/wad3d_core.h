#ifndef WAD3D_CORE_H
#define WAD3D_CORE_H

#include <stdbool.h>
#include <stdint.h>

#define WAD3D_W 162
#define WAD3D_H 132

#define WAD3D_GEOM_ARENA_CAP (384u * 1024u)
#define WAD3D_TEX_POOL_CAP   (384u * 1024u)
#define WAD3D_SFX_POOL_CAP   (64u * 1024u)
#define WAD3D_MAX_SFX        4

enum {
  WAD3D_SFX_OOF    = 0, /* DSOOF    (wall bump) */
  WAD3D_SFX_PISTOL = 1, /* DSPISTOL (short tap OK / action) */
  WAD3D_SFX_ITEMUP = 2, /* DSITEMUP (startup / floor step) */
  WAD3D_SFX_SWTCHN = 3  /* DSSWTCHN (switch / fallback) */
};

enum {
  WAD3D_EVT_WALL_HIT   = 1u << 0,
  WAD3D_EVT_FLOOR_STEP = 1u << 1
};

typedef struct {
  const uint8_t *pcm;    /* unsigned 8-bit PCM (centered at 128) */
  uint32_t length;       /* sample count */
  uint16_t sample_rate;  /* from DMX header (e.g. 11025 or 22050) */
  uint16_t _pad;
} WadSfxClip;

typedef struct {
  int (*seek)(void *ctx, uint32_t offset);
  int (*read)(void *ctx, void *dst, uint32_t len);
  uint32_t (*size)(void *ctx);
  void (*wdt)(void *ctx);
  void *ctx;
} WadFileOps;

typedef struct {
  int32_t px;      /* 16.16 fixed-point world X */
  int32_t py;      /* 16.16 fixed-point world Y */
  int32_t pz;      /* integer eye Z */
  uint32_t angle;  /* 0..1023 (0 = +X, 256 = +Y) */

  char map_name[10];
  uint32_t pal_rgb[256]; /* 0x00RRGGBB from PLAYPAL */
  uint32_t geom_used;
  uint32_t tex_used;
  uint32_t sfx_used;
  uint32_t last_step_events;
  WadSfxClip sfx[WAD3D_MAX_SFX];
  uint16_t num_vertexes;
  uint16_t num_linedefs;
  uint16_t num_sidedefs;
  uint16_t num_segs;
  uint16_t num_ssectors;
  uint16_t num_nodes;
  uint16_t num_sectors;
  uint16_t num_textures;
} Wad3dState;

/* Initialize and load E1M1 (preferred) or MAP01 from WAD stream.
 * geom_arena must be WAD3D_GEOM_ARENA_CAP bytes (384 KiB),
 * tex_pool must be WAD3D_TEX_POOL_CAP bytes (384 KiB).
 */
bool wad3d_load(Wad3dState *st,
                const WadFileOps *ops,
                uint8_t *geom_arena,
                uint32_t geom_cap,
                uint8_t *tex_pool,
                uint32_t tex_cap,
                char *err_out,
                int err_cap);

/* Optional: load DMX DS* sound effects from the same open WAD stream. */
void wad3d_load_sfx(Wad3dState *st,
                    const WadFileOps *ops,
                    uint8_t *sfx_pool,
                    uint32_t sfx_cap);

/* Manual 4-button movement step (turn_dir: -1/0/+1, move_fwd: 0/1). */
void wad3d_step_player(Wad3dState *st, int move_fwd, int turn_dir, uint32_t dt_ms);

/* Render 162x132 indexed PLAYPAL view into fb_out (never emits 0xf9). */
void wad3d_render(const Wad3dState *st, uint8_t *fb_out, uint32_t fps);

#endif /* WAD3D_CORE_H */
