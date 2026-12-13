#include "wad3d_core.h"

#include <stddef.h>

#define MAX_TEXTURES  96u
#define MAX_NEED_LUMPS 224u
#define DIR_CHUNK_ENTRIES 128u

/* Packed on-disk WAD structs read via helpers (zero unaligned derefs) */
typedef struct {
  int16_t x, y;
} WadVert;

typedef struct {
  uint16_t v1, v2;
  uint16_t flags;
  int16_t front_side;
  int16_t back_side;
  int16_t minx, maxx, miny, maxy;
} WadLine;

typedef struct {
  int16_t xoff, yoff;
  int16_t tex_top;
  int16_t tex_bot;
  int16_t tex_mid;
  uint16_t sector;
} WadSide;

typedef struct {
  uint16_t v1, v2;
  uint16_t linedef;
  uint16_t side;
  int16_t offset;
} WadSeg;

typedef struct {
  uint16_t numsegs;
  uint16_t firstseg;
} WadSubsector;

typedef struct {
  int16_t x, y, dx, dy;
  int16_t bbox[2][4]; /* [0]=right/front, [1]=left/back: top,bot,left,right */
  uint16_t children[2];
} WadNode;

typedef struct {
  int16_t floorh, ceilh;
  uint8_t floor_col;
  uint8_t ceil_col;
  uint8_t light;
  uint8_t ceil_is_sky;
} WadSector;

typedef struct {
  char name[8];
  uint16_t w, h;
  uint8_t avg_col;
  uint8_t has_pixels;
  uint32_t pool_off; /* column-major [w * h] inside tex_pool */
} WadTex;

typedef struct {
  char name[8];
  uint32_t pos;
  uint32_t size;
  int16_t kind; /* 1=patch, 2=flat */
} NeededLump;

typedef struct {
  char name[8];
  uint32_t pos;
  uint32_t size;
} RawDirEnt;

/* Runtime pointers inside geom_arena */
typedef struct {
  const WadFileOps *ops;
  uint8_t *geom_arena;
  uint32_t geom_cap;
  uint32_t geom_used;
  uint8_t *tex_pool;
  uint32_t tex_cap;
  uint32_t tex_used;

  uint8_t colormap[32 * 256];
  uint8_t hud_bg;
  uint8_t hud_fg;
  uint8_t sky_col[4];

  WadVert *verts;
  WadLine *lines;
  WadSide *sides;
  WadSeg *segs;
  WadSubsector *ssectors;
  WadNode *nodes;
  WadSector *sectors;
  WadTex *texs;
} WadRuntime;

static WadRuntime g_rt;

/* 256-entry quarter-wave sine LUT in 16.16 fixed-point (index 0..255 = 0..90 deg) */
static const int32_t SIN_Q16[257] = {
      0,   402,   804,  1206,  1608,  2010,  2412,  2813,
   3215,  3617,  4018,  4420,  4821,  5222,  5622,  6023,
   6423,  6823,  7223,  7623,  8022,  8421,  8819,  9218,
   9616, 10013, 10410, 10807, 11204, 11600, 11995, 12390,
  12785, 13179, 13573, 13966, 14358, 14750, 15142, 15533,
  15923, 16313, 16702, 17091, 17479, 17866, 18252, 18638,
  19023, 19408, 19792, 20175, 20557, 20938, 21319, 21699,
  22078, 22456, 22833, 23210, 23585, 23960, 24334, 24707,
  25079, 25450, 25820, 26189, 26557, 26924, 27290, 27655,
  28019, 28382, 28744, 29105, 29465, 29823, 30181, 30537,
  30892, 31246, 31599, 31951, 32302, 32651, 32999, 33346,
  33691, 34035, 34379, 34720, 35061, 35400, 35737, 36074,
  36409, 36742, 37075, 37406, 37735, 38063, 38390, 38715,
  39039, 39361, 39682, 40001, 40319, 40635, 40950, 41263,
  41575, 41885, 42193, 42500, 42805, 43109, 43411, 43712,
  44010, 44307, 44603, 44897, 45189, 45479, 45768, 46055,
  46340, 46623, 46905, 47185, 47463, 47739, 48014, 48287,
  48558, 48827, 49094, 49360, 49623, 49885, 50145, 50403,
  50659, 50913, 51165, 51415, 51664, 51910, 52155, 52397,
  52638, 52876, 53113, 53348, 53580, 53811, 54039, 54265,
  54490, 54712, 54932, 55151, 55367, 55581, 55793, 56003,
  56211, 56416, 56620, 56821, 57021, 57218, 57413, 57606,
  57797, 57986, 58173, 58357, 58539, 58720, 58898, 59074,
  59247, 59419, 59588, 59756, 59921, 60084, 60245, 60403,
  60560, 60714, 60866, 61016, 61163, 61308, 61451, 61592,
  61731, 61867, 62001, 62133, 62262, 62390, 62515, 62638,
  62758, 62877, 62993, 63106, 63218, 63327, 63434, 63539,
  63641, 63741, 63839, 63934, 64027, 64118, 64207, 64293,
  64377, 64459, 64538, 64615, 64690, 64762, 64833, 64900,
  64966, 65029, 65090, 65148, 65205, 65259, 65310, 65359,
  65406, 65451, 65493, 65533, 65536, 65536, 65536, 65536,
  65536, 65536, 65536, 65536, 65536, 65536, 65536, 65536,
  65536
};

static inline int32_t lut_sin(uint32_t a) {
  a &= 1023u;
  if (a < 256u) return SIN_Q16[a];
  if (a < 512u) return SIN_Q16[512u - a];
  if (a < 768u) return -SIN_Q16[a - 512u];
  return -SIN_Q16[1024u - a];
}

static inline int32_t lut_cos(uint32_t a) {
  return lut_sin(a + 256u);
}

static uint16_t rd_u16(const uint8_t *p) {
  return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static int16_t rd_s16(const uint8_t *p) {
  return (int16_t)rd_u16(p);
}

static uint32_t rd_u32(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
         ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void zero_mem(void *p, uint32_t n) {
  uint8_t *b = (uint8_t *)p;
  for (uint32_t i = 0; i < n; i++) b[i] = 0u;
}

static void copy_mem(void *dst, const void *src, uint32_t n) {
  uint8_t *d = (uint8_t *)dst;
  const uint8_t *s = (const uint8_t *)src;
  for (uint32_t i = 0; i < n; i++) d[i] = s[i];
}

static char upper_c(char c) {
  return (c >= 'a' && c <= 'z') ? (char)(c - 'a' + 'A') : c;
}

static void norm_name8(char out[8], const uint8_t raw[8]) {
  bool ended = false;
  for (int i = 0; i < 8; i++) {
    if (ended || raw[i] == 0u) {
      out[i] = '\0';
      ended = true;
    } else {
      out[i] = upper_c((char)raw[i]);
    }
  }
}

static bool eq_name8(const char a[8], const char b[8]) {
  for (int i = 0; i < 8; i++) {
    if (a[i] != b[i]) return false;
    if (a[i] == '\0') return true;
  }
  return true;
}

static bool eq_name_cstr(const char a[8], const char *s) {
  for (int i = 0; i < 8; i++) {
    char sc = upper_c(s[i]);
    if (a[i] != sc) return false;
    if (sc == '\0') return true;
  }
  return true;
}

static void set_err(char *err_out, int cap, const char *msg) {
  if (!err_out || cap <= 0) return;
  int i = 0;
  while (i + 1 < cap && msg[i]) {
    err_out[i] = msg[i];
    i++;
  }
  err_out[i] = '\0';
}

static void *arena_alloc(uint32_t bytes) {
  bytes = (bytes + 3u) & ~3u;
  if (g_rt.geom_used + bytes > g_rt.geom_cap) return NULL;
  void *p = g_rt.geom_arena + g_rt.geom_used;
  g_rt.geom_used += bytes;
  zero_mem(p, bytes);
  return p;
}

static bool read_at(uint32_t offset, void *dst, uint32_t len) {
  if (len == 0u) return true;
  if (g_rt.ops->seek(g_rt.ops->ctx, offset) < 0) return false;
  uint8_t *out = (uint8_t *)dst;
  uint32_t got = 0u;
  while (got < len) {
    if (g_rt.ops->wdt) g_rt.ops->wdt(g_rt.ops->ctx);
    uint32_t want = len - got;
    if (want > 4096u) want = 4096u;
    int n = g_rt.ops->read(g_rt.ops->ctx, out + got, want);
    if (n <= 0) return false;
    got += (uint32_t)n;
  }
  return true;
}

static uint8_t nearest_pal_idx(const uint32_t pal[256], uint32_t r, uint32_t g, uint32_t b) {
  uint32_t best_d = 0xffffffffu;
  uint8_t best_i = 0u;
  for (int i = 0; i < 256; i++) {
    if (i == 0xf9) continue; /* never emit OSD transparency index */
    int32_t dr = (int32_t)((pal[i] >> 16) & 0xffu) - (int32_t)r;
    int32_t dg = (int32_t)((pal[i] >> 8) & 0xffu) - (int32_t)g;
    int32_t db = (int32_t)(pal[i] & 0xffu) - (int32_t)b;
    uint32_t d = (uint32_t)(dr * dr + dg * dg + db * db);
    if (d < best_d) {
      best_d = d;
      best_i = (uint8_t)i;
    }
  }
  return best_i;
}

/* Check every index the renderer and the collision code follow, so a broken or
 * hand-made WAD is refused at load time instead of reading outside the arrays.
 * Node children must point to lower node numbers (as node builders write them);
 * this also rules out loops in the BSP tree. */
static bool map_indices_ok(const Wad3dState *st) {
  const uint32_t nv = st->num_vertexes, nl = st->num_linedefs, nsd = st->num_sidedefs;
  const uint32_t nsg = st->num_segs, nss = st->num_ssectors, nn = st->num_nodes;
  const uint32_t nsc = st->num_sectors;
  if (nv == 0u || nl == 0u || nsd == 0u || nsg == 0u || nss == 0u || nn == 0u || nsc == 0u) {
    return false;
  }
  for (uint32_t i = 0; i < nl; i++) {
    const WadLine *ld = &g_rt.lines[i];
    if (ld->v1 >= nv || ld->v2 >= nv) return false;
    if (ld->front_side < -1 || (int32_t)ld->front_side >= (int32_t)nsd) return false;
    if (ld->back_side < -1 || (int32_t)ld->back_side >= (int32_t)nsd) return false;
  }
  for (uint32_t i = 0; i < nsd; i++) {
    if (g_rt.sides[i].sector >= nsc) return false;
  }
  for (uint32_t i = 0; i < nsg; i++) {
    const WadSeg *sg = &g_rt.segs[i];
    if (sg->v1 >= nv || sg->v2 >= nv || sg->linedef >= nl) return false;
  }
  for (uint32_t i = 0; i < nss; i++) {
    const WadSubsector *ss = &g_rt.ssectors[i];
    if ((uint32_t)ss->firstseg + (uint32_t)ss->numsegs > nsg) return false;
  }
  for (uint32_t i = 0; i < nn; i++) {
    for (int k = 0; k < 2; k++) {
      uint16_t c = g_rt.nodes[i].children[k];
      if (c & 0x8000u) {
        if ((uint32_t)(c & 0x7fffu) >= nss) return false;
      } else if ((uint32_t)c >= i) {
        return false;
      }
    }
  }
  return true;
}

static int find_or_add_tex(Wad3dState *st, const uint8_t raw_name[8]) {
  char nm[8];
  norm_name8(nm, raw_name);
  if (nm[0] == '\0' || (nm[0] == '-' && nm[1] == '\0')) return -1;
  for (uint16_t i = 0; i < st->num_textures; i++) {
    if (eq_name8(g_rt.texs[i].name, nm)) return (int)i;
  }
  if (st->num_textures >= MAX_TEXTURES) return -1;
  int idx = (int)st->num_textures++;
  copy_mem(g_rt.texs[idx].name, nm, 8u);
  g_rt.texs[idx].w = 64u;
  g_rt.texs[idx].h = 64u;
  g_rt.texs[idx].avg_col = g_rt.hud_fg;
  g_rt.texs[idx].has_pixels = 0u;
  g_rt.texs[idx].pool_off = 0u;
  return idx;
}

static int add_needed_lump(NeededLump *list, int *cnt, const char nm[8], int16_t kind) {
  for (int i = 0; i < *cnt; i++) {
    if (list[i].kind == kind && eq_name8(list[i].name, nm)) return i;
  }
  if (*cnt >= (int)MAX_NEED_LUMPS) return -1;
  int idx = (*cnt)++;
  copy_mem(list[idx].name, nm, 8u);
  list[idx].pos = 0u;
  list[idx].size = 0u;
  list[idx].kind = kind;
  return idx;
}

static void parse_texture_lump(const uint8_t *buf, uint32_t sz,
                               Wad3dState *st,
                               const uint8_t *pnames, uint32_t num_pnames,
                               NeededLump *need, int *need_cnt,
                               uint16_t *patch_map_tex, uint16_t *patch_map_idx,
                               int16_t *patch_ox, int16_t *patch_oy,
                               int *pm_cnt, int pm_cap) {
  if (!buf || sz < 4u) return;
  uint32_t ntex = rd_u32(buf);
  if (4u + ntex * 4u > sz) return;
  for (uint32_t ti = 0; ti < ntex; ti++) {
    if (g_rt.ops->wdt && (ti & 63u) == 0u) g_rt.ops->wdt(g_rt.ops->ctx);
    uint32_t toff = rd_u32(buf + 4u + ti * 4u);
    if (toff + 22u > sz) continue;
    char nm[8];
    norm_name8(nm, buf + toff);

    int slot = -1;
    for (uint16_t j = 0; j < st->num_textures; j++) {
      if (eq_name8(g_rt.texs[j].name, nm)) {
        slot = (int)j;
        break;
      }
    }
    if (slot < 0) continue;

    uint16_t w = rd_u16(buf + toff + 12u);
    uint16_t h = rd_u16(buf + toff + 14u);
    uint16_t np = rd_u16(buf + toff + 20u);
    if (w == 0u || h == 0u) continue;
    g_rt.texs[slot].w = w;
    g_rt.texs[slot].h = h;

    for (uint16_t pi = 0; pi < np; pi++) {
      uint32_t poff = toff + 22u + (uint32_t)pi * 10u;
      if (poff + 10u > sz) break;
      int16_t ox = rd_s16(buf + poff + 0u);
      int16_t oy = rd_s16(buf + poff + 2u);
      uint16_t pidx = rd_u16(buf + poff + 4u);
      if (pidx >= num_pnames) continue;
      char pnm[8];
      norm_name8(pnm, pnames + 4u + (uint32_t)pidx * 8u);
      int nidx = add_needed_lump(need, need_cnt, pnm, 1);
      if (nidx >= 0 && *pm_cnt < pm_cap) {
        int k = (*pm_cnt)++;
        patch_map_tex[k] = (uint16_t)slot;
        patch_map_idx[k] = (uint16_t)nidx;
        patch_ox[k] = ox;
        patch_oy[k] = oy;
      }
    }
  }
}

static void draw_patch_colmajor(uint8_t *tex_buf, uint16_t tw, uint16_t th,
                                const uint8_t *patch, uint32_t psz,
                                int16_t ox, int16_t oy) {
  if (psz < 8u) return;
  uint16_t pw = rd_u16(patch + 0u);
  if (pw == 0u || 8u + (uint32_t)pw * 4u > psz) return;
  for (uint16_t c = 0; c < pw; c++) {
    int dst_x = (int)ox + (int)c;
    if (dst_x < 0 || dst_x >= (int)tw) continue;
    uint32_t col_ofs = rd_u32(patch + 8u + (uint32_t)c * 4u);
    if (col_ofs >= psz) continue;
    uint8_t *dst_col = tex_buf + (uint32_t)dst_x * th;
    uint32_t p = col_ofs;
    while (p < psz) {
      uint8_t topdelta = patch[p++];
      if (topdelta == 0xffu) break;
      if (p + 2u > psz) break;
      uint8_t len = patch[p++];
      p++; /* skip dummy pre-byte */
      if (p + len > psz) break;
      for (uint8_t r = 0; r < len; r++) {
        int dst_y = (int)oy + (int)topdelta + (int)r;
        uint8_t px = patch[p + r];
        if (px == 0xf9u) px = g_rt.colormap[0xf9];
        if (dst_y >= 0 && dst_y < (int)th) {
          dst_col[dst_y] = px;
        }
      }
      p += len + 1u; /* skip post-byte */
    }
  }
}

bool wad3d_load(Wad3dState *st,
                const WadFileOps *ops,
                uint8_t *geom_arena,
                uint32_t geom_cap,
                uint8_t *tex_pool,
                uint32_t tex_cap,
                char *err_out,
                int err_cap) {
  zero_mem(st, sizeof(*st));
  zero_mem(&g_rt, sizeof(g_rt));
  g_rt.ops = ops;
  g_rt.geom_arena = geom_arena;
  g_rt.geom_cap = geom_cap;
  g_rt.tex_pool = tex_pool;
  g_rt.tex_cap = tex_cap;

  uint32_t fsize = ops->size(ops->ctx);
  if (fsize < 16u) {
    set_err(err_out, err_cap, "WAD TOO SMALL");
    return false;
  }

  uint8_t hdr[12];
  if (!read_at(0u, hdr, 12u)) {
    set_err(err_out, err_cap, "WAD READ HDR ERR");
    return false;
  }
  if (!((hdr[0] == 'I' || hdr[0] == 'P') && hdr[1] == 'W' && hdr[2] == 'A' && hdr[3] == 'D')) {
    set_err(err_out, err_cap, "NOT IWAD/PWAD");
    return false;
  }

  uint32_t numlumps = rd_u32(hdr + 4u);
  uint32_t dirofs = rd_u32(hdr + 8u);
  if (numlumps == 0u || dirofs + numlumps * 16u > fsize) {
    set_err(err_out, err_cap, "BAD WAD DIR");
    return false;
  }

  /* Pass 1: stream directory to locate globals + E1M1 / MAP01 */
  RawDirEnt playpal = {0}, colormap = {0}, pnames = {0}, tex1 = {0}, tex2 = {0};
  RawDirEnt e1m1_sub[9];
  RawDirEnt map01_sub[9];
  zero_mem(e1m1_sub, sizeof(e1m1_sub));
  zero_mem(map01_sub, sizeof(map01_sub));
  int e1m1_state = -1, map01_state = -1;

  uint8_t dir_buf[DIR_CHUNK_ENTRIES * 16u];
  for (uint32_t i = 0; i < numlumps; ) {
    uint32_t batch = numlumps - i;
    if (batch > DIR_CHUNK_ENTRIES) batch = DIR_CHUNK_ENTRIES;
    if (!read_at(dirofs + i * 16u, dir_buf, batch * 16u)) {
      set_err(err_out, err_cap, "DIR READ ERR");
      return false;
    }
    for (uint32_t b = 0; b < batch; b++) {
      const uint8_t *e = dir_buf + b * 16u;
      RawDirEnt ent;
      ent.pos = rd_u32(e + 0u);
      ent.size = rd_u32(e + 4u);
      norm_name8(ent.name, e + 8u);

      if (eq_name_cstr(ent.name, "PLAYPAL") && playpal.size == 0u) playpal = ent;
      else if (eq_name_cstr(ent.name, "COLORMAP") && colormap.size == 0u) colormap = ent;
      else if (eq_name_cstr(ent.name, "PNAMES") && pnames.size == 0u) pnames = ent;
      else if (eq_name_cstr(ent.name, "TEXTURE1") && tex1.size == 0u) tex1 = ent;
      else if (eq_name_cstr(ent.name, "TEXTURE2") && tex2.size == 0u) tex2 = ent;

      if (e1m1_state >= 0 && e1m1_state < 9) {
        e1m1_sub[e1m1_state++] = ent;
      } else if (eq_name_cstr(ent.name, "E1M1") && e1m1_state < 0) {
        e1m1_state = 0;
      }

      if (map01_state >= 0 && map01_state < 9) {
        map01_sub[map01_state++] = ent;
      } else if (eq_name_cstr(ent.name, "MAP01") && map01_state < 0) {
        map01_state = 0;
      }
    }
    i += batch;
  }

  RawDirEnt *map_sub = NULL;
  if (e1m1_state >= 8) {
    map_sub = e1m1_sub;
    copy_mem(st->map_name, "E1M1", 5u);
  } else if (map01_state >= 8) {
    map_sub = map01_sub;
    copy_mem(st->map_name, "MAP01", 6u);
  } else {
    set_err(err_out, err_cap, "NO E1M1/MAP01");
    return false;
  }

  if (playpal.size < 768u || colormap.size < 256u) {
    set_err(err_out, err_cap, "NO PLAYPAL/CMAP");
    return false;
  }

  /* Load PLAYPAL (first 768 bytes) */
  uint8_t raw_pal[768];
  if (!read_at(playpal.pos, raw_pal, 768u)) {
    set_err(err_out, err_cap, "READ PLAYPAL ERR");
    return false;
  }
  uint32_t best_white_lum = 0u;
  uint32_t best_dark_lum = 0xffffffffu;
  for (int i = 0; i < 256; i++) {
    uint32_t r = raw_pal[i * 3 + 0];
    uint32_t g = raw_pal[i * 3 + 1];
    uint32_t b = raw_pal[i * 3 + 2];
    st->pal_rgb[i] = (r << 16) | (g << 8) | b;
    if (i != 0xf9) {
      uint32_t lum = r * 3u + g * 6u + b;
      if (lum > best_white_lum) { best_white_lum = lum; g_rt.hud_fg = (uint8_t)i; }
      if (lum < best_dark_lum) { best_dark_lum = lum; g_rt.hud_bg = (uint8_t)i; }
    }
  }

  /* Load COLORMAP (first 32*256 bytes) & remap any 0xf9 entry away from OSD key */
  uint32_t cm_read = colormap.size < 8192u ? colormap.size : 8192u;
  if (!read_at(colormap.pos, g_rt.colormap, cm_read)) {
    set_err(err_out, err_cap, "READ CMAP ERR");
    return false;
  }
  uint8_t pal_r_f9 = raw_pal[0xf9 * 3 + 0];
  uint8_t pal_g_f9 = raw_pal[0xf9 * 3 + 1];
  uint8_t pal_b_f9 = raw_pal[0xf9 * 3 + 2];
  uint8_t safe_f9 = nearest_pal_idx(st->pal_rgb, pal_r_f9, pal_g_f9, pal_b_f9);
  for (uint32_t i = 0; i < 8192u; i++) {
    if (g_rt.colormap[i] == 0xf9u) {
      g_rt.colormap[i] = safe_f9;
    }
  }
  g_rt.sky_col[0] = nearest_pal_idx(st->pal_rgb, 40u, 70u, 140u);
  g_rt.sky_col[1] = nearest_pal_idx(st->pal_rgb, 65u, 105u, 175u);
  g_rt.sky_col[2] = nearest_pal_idx(st->pal_rgb, 105u, 140u, 195u);
  g_rt.sky_col[3] = nearest_pal_idx(st->pal_rgb, 150u, 170u, 200u);

  /* Locate exact map sub-lumps by name */
  RawDirEnt l_things = {0}, l_lines = {0}, l_sides = {0}, l_verts = {0};
  RawDirEnt l_segs = {0}, l_ssec = {0}, l_nodes = {0}, l_sec = {0};
  for (int i = 0; i < 9; i++) {
    if (eq_name_cstr(map_sub[i].name, "THINGS")) l_things = map_sub[i];
    else if (eq_name_cstr(map_sub[i].name, "LINEDEFS")) l_lines = map_sub[i];
    else if (eq_name_cstr(map_sub[i].name, "SIDEDEFS")) l_sides = map_sub[i];
    else if (eq_name_cstr(map_sub[i].name, "VERTEXES")) l_verts = map_sub[i];
    else if (eq_name_cstr(map_sub[i].name, "SEGS")) l_segs = map_sub[i];
    else if (eq_name_cstr(map_sub[i].name, "SSECTORS")) l_ssec = map_sub[i];
    else if (eq_name_cstr(map_sub[i].name, "NODES")) l_nodes = map_sub[i];
    else if (eq_name_cstr(map_sub[i].name, "SECTORS")) l_sec = map_sub[i];
  }

  st->num_vertexes = (uint16_t)(l_verts.size / 4u);
  st->num_linedefs = (uint16_t)(l_lines.size / 14u);
  st->num_sidedefs = (uint16_t)(l_sides.size / 30u);
  st->num_segs = (uint16_t)(l_segs.size / 12u);
  st->num_ssectors = (uint16_t)(l_ssec.size / 4u);
  st->num_nodes = (uint16_t)(l_nodes.size / 28u);
  st->num_sectors = (uint16_t)(l_sec.size / 26u);

  g_rt.verts = (WadVert *)arena_alloc(st->num_vertexes * sizeof(WadVert));
  g_rt.lines = (WadLine *)arena_alloc(st->num_linedefs * sizeof(WadLine));
  g_rt.sides = (WadSide *)arena_alloc(st->num_sidedefs * sizeof(WadSide));
  g_rt.segs = (WadSeg *)arena_alloc(st->num_segs * sizeof(WadSeg));
  g_rt.ssectors = (WadSubsector *)arena_alloc(st->num_ssectors * sizeof(WadSubsector));
  g_rt.nodes = (WadNode *)arena_alloc(st->num_nodes * sizeof(WadNode));
  g_rt.sectors = (WadSector *)arena_alloc(st->num_sectors * sizeof(WadSector));
  g_rt.texs = (WadTex *)arena_alloc(MAX_TEXTURES * sizeof(WadTex));

  if (!g_rt.verts || !g_rt.lines || !g_rt.sides || !g_rt.segs ||
      !g_rt.ssectors || !g_rt.nodes || !g_rt.sectors || !g_rt.texs) {
    set_err(err_out, err_cap, "MAP ARENA FULL");
    return false;
  }

  /* Temporarily load raw map lumps into free tail of geom_arena or stream chunks */
  uint32_t scratch_start = g_rt.geom_used;
  uint8_t *scratch = g_rt.geom_arena + scratch_start;
  uint32_t scratch_cap = g_rt.geom_cap - scratch_start;

  /* THINGS: locate P1 start (1) or DM start (11) */
  int32_t start_x = 0, start_y = 0;
  uint32_t start_ang = 0u;
  bool found_p1 = false, found_dm = false;
  if (l_things.size > 0u && l_things.size <= scratch_cap && read_at(l_things.pos, scratch, l_things.size)) {
    for (uint32_t o = 0; o + 10u <= l_things.size; o += 10u) {
      int16_t tx = rd_s16(scratch + o + 0u);
      int16_t ty = rd_s16(scratch + o + 2u);
      uint16_t tang = rd_u16(scratch + o + 4u);
      uint16_t typ = rd_u16(scratch + o + 6u);
      if (typ == 1u && !found_p1) {
        start_x = tx; start_y = ty;
        start_ang = ((uint32_t)tang * 1024u) / 360u;
        found_p1 = true;
      } else if (typ == 11u && !found_p1 && !found_dm) {
        start_x = tx; start_y = ty;
        start_ang = ((uint32_t)tang * 1024u) / 360u;
        found_dm = true;
      }
    }
  }
  st->px = start_x * 65536;
  st->py = start_y * 65536;
  st->angle = start_ang & 1023u;

  /* VERTEXES */
  if (l_verts.size > scratch_cap || !read_at(l_verts.pos, scratch, l_verts.size)) {
    set_err(err_out, err_cap, "READ VERTS ERR");
    return false;
  }
  for (uint16_t i = 0; i < st->num_vertexes; i++) {
    g_rt.verts[i].x = rd_s16(scratch + (uint32_t)i * 4u + 0u);
    g_rt.verts[i].y = rd_s16(scratch + (uint32_t)i * 4u + 2u);
  }

  /* LINEDEFS */
  if (l_lines.size > scratch_cap || !read_at(l_lines.pos, scratch, l_lines.size)) {
    set_err(err_out, err_cap, "READ LINES ERR");
    return false;
  }
  for (uint16_t i = 0; i < st->num_linedefs; i++) {
    const uint8_t *p = scratch + (uint32_t)i * 14u;
    uint16_t v1 = rd_u16(p + 0u);
    uint16_t v2 = rd_u16(p + 2u);
    g_rt.lines[i].v1 = v1;
    g_rt.lines[i].v2 = v2;
    g_rt.lines[i].flags = rd_u16(p + 4u);
    g_rt.lines[i].front_side = rd_s16(p + 10u);
    g_rt.lines[i].back_side = rd_s16(p + 12u);
    int16_t x1 = (v1 < st->num_vertexes) ? g_rt.verts[v1].x : 0;
    int16_t y1 = (v1 < st->num_vertexes) ? g_rt.verts[v1].y : 0;
    int16_t x2 = (v2 < st->num_vertexes) ? g_rt.verts[v2].x : 0;
    int16_t y2 = (v2 < st->num_vertexes) ? g_rt.verts[v2].y : 0;
    g_rt.lines[i].minx = x1 < x2 ? x1 : x2;
    g_rt.lines[i].maxx = x1 > x2 ? x1 : x2;
    g_rt.lines[i].miny = y1 < y2 ? y1 : y2;
    g_rt.lines[i].maxy = y1 > y2 ? y1 : y2;
  }

  /* SIDEDEFS (collect unique texture names) */
  if (l_sides.size > scratch_cap || !read_at(l_sides.pos, scratch, l_sides.size)) {
    set_err(err_out, err_cap, "READ SIDES ERR");
    return false;
  }
  for (uint16_t i = 0; i < st->num_sidedefs; i++) {
    const uint8_t *p = scratch + (uint32_t)i * 30u;
    g_rt.sides[i].xoff = rd_s16(p + 0u);
    g_rt.sides[i].yoff = rd_s16(p + 2u);
    g_rt.sides[i].tex_top = (int16_t)find_or_add_tex(st, p + 4u);
    g_rt.sides[i].tex_bot = (int16_t)find_or_add_tex(st, p + 12u);
    g_rt.sides[i].tex_mid = (int16_t)find_or_add_tex(st, p + 20u);
    g_rt.sides[i].sector = rd_u16(p + 28u);
  }

  /* SEGS */
  if (l_segs.size > scratch_cap || !read_at(l_segs.pos, scratch, l_segs.size)) {
    set_err(err_out, err_cap, "READ SEGS ERR");
    return false;
  }
  for (uint16_t i = 0; i < st->num_segs; i++) {
    const uint8_t *p = scratch + (uint32_t)i * 12u;
    g_rt.segs[i].v1 = rd_u16(p + 0u);
    g_rt.segs[i].v2 = rd_u16(p + 2u);
    g_rt.segs[i].linedef = rd_u16(p + 6u);
    g_rt.segs[i].side = rd_u16(p + 8u);
    g_rt.segs[i].offset = rd_s16(p + 10u);
  }

  /* SSECTORS */
  if (l_ssec.size > scratch_cap || !read_at(l_ssec.pos, scratch, l_ssec.size)) {
    set_err(err_out, err_cap, "READ SSECS ERR");
    return false;
  }
  for (uint16_t i = 0; i < st->num_ssectors; i++) {
    const uint8_t *p = scratch + (uint32_t)i * 4u;
    g_rt.ssectors[i].numsegs = rd_u16(p + 0u);
    g_rt.ssectors[i].firstseg = rd_u16(p + 2u);
  }

  /* NODES */
  if (l_nodes.size > scratch_cap || !read_at(l_nodes.pos, scratch, l_nodes.size)) {
    set_err(err_out, err_cap, "READ NODES ERR");
    return false;
  }
  for (uint16_t i = 0; i < st->num_nodes; i++) {
    const uint8_t *p = scratch + (uint32_t)i * 28u;
    g_rt.nodes[i].x = rd_s16(p + 0u);
    g_rt.nodes[i].y = rd_s16(p + 2u);
    g_rt.nodes[i].dx = rd_s16(p + 4u);
    g_rt.nodes[i].dy = rd_s16(p + 6u);
    for (int k = 0; k < 4; k++) {
      g_rt.nodes[i].bbox[0][k] = rd_s16(p + 8u + (uint32_t)k * 2u);
      g_rt.nodes[i].bbox[1][k] = rd_s16(p + 16u + (uint32_t)k * 2u);
    }
    g_rt.nodes[i].children[0] = rd_u16(p + 24u);
    g_rt.nodes[i].children[1] = rd_u16(p + 26u);
  }

  /* SECTORS + track needed flats */
  NeededLump need[MAX_NEED_LUMPS];
  int need_cnt = 0;
  int sec_floor_flat[256];
  int sec_ceil_flat[256];
  if (l_sec.size > scratch_cap || !read_at(l_sec.pos, scratch, l_sec.size)) {
    set_err(err_out, err_cap, "READ SECS ERR");
    return false;
  }
  for (uint16_t i = 0; i < st->num_sectors; i++) {
    const uint8_t *p = scratch + (uint32_t)i * 26u;
    g_rt.sectors[i].floorh = rd_s16(p + 0u);
    g_rt.sectors[i].ceilh = rd_s16(p + 2u);
    uint16_t lv = rd_u16(p + 20u);
    if (lv > 255u) lv = 255u;
    g_rt.sectors[i].light = (uint8_t)lv;

    char fn[8], cn[8];
    norm_name8(fn, p + 4u);
    norm_name8(cn, p + 12u);
    g_rt.sectors[i].ceil_is_sky = eq_name_cstr(cn, "F_SKY1") ? 1u : 0u;
    g_rt.sectors[i].floor_col = nearest_pal_idx(st->pal_rgb, 80u, 80u, 80u);
    g_rt.sectors[i].ceil_col = nearest_pal_idx(st->pal_rgb, 60u, 60u, 60u);
    if (i < 256u) {
      sec_floor_flat[i] = add_needed_lump(need, &need_cnt, fn, 2);
      sec_ceil_flat[i] = g_rt.sectors[i].ceil_is_sky ? -1 : add_needed_lump(need, &need_cnt, cn, 2);
    }
  }

  if (!map_indices_ok(st)) {
    set_err(err_out, err_cap, "BAD MAP DATA");
    return false;
  }

  /* Collect needed wall patches from PNAMES + TEXTURE1/TEXTURE2 */
  uint16_t patch_map_tex[256];
  uint16_t patch_map_idx[256];
  int16_t patch_ox[256];
  int16_t patch_oy[256];
  int pm_cnt = 0;

  if (pnames.size >= 4u && pnames.size + 65536u <= scratch_cap && read_at(pnames.pos, scratch, pnames.size)) {
    uint32_t num_pnames = rd_u32(scratch);
    if (4u + num_pnames * 8u > pnames.size) num_pnames = (pnames.size - 4u) / 8u;
    uint32_t tex_off = (pnames.size + 3u) & ~3u;
    uint8_t *tex_buf = scratch + tex_off;
    uint32_t tex_buf_cap = scratch_cap - tex_off;

    if (tex1.size > 0u && tex1.size <= tex_buf_cap && read_at(tex1.pos, tex_buf, tex1.size)) {
      parse_texture_lump(tex_buf, tex1.size, st, scratch, num_pnames,
                         need, &need_cnt, patch_map_tex, patch_map_idx, patch_ox, patch_oy, &pm_cnt, 256);
    }
    if (tex2.size > 0u && tex2.size <= tex_buf_cap && read_at(tex2.pos, tex_buf, tex2.size)) {
      parse_texture_lump(tex_buf, tex2.size, st, scratch, num_pnames,
                         need, &need_cnt, patch_map_tex, patch_map_idx, patch_ox, patch_oy, &pm_cnt, 256);
    }
  }

  /* Allocate column-major slots in tex_pool for resolved textures */
  for (uint16_t i = 0; i < st->num_textures; i++) {
    uint32_t need_bytes = (uint32_t)g_rt.texs[i].w * (uint32_t)g_rt.texs[i].h;
    if (need_bytes > 0u && g_rt.tex_used + need_bytes <= g_rt.tex_cap) {
      g_rt.texs[i].pool_off = g_rt.tex_used;
      g_rt.texs[i].has_pixels = 1u;
      zero_mem(g_rt.tex_pool + g_rt.tex_used, need_bytes);
      g_rt.tex_used += need_bytes;
    }
  }

  /* Pass 2: stream WAD directory to resolve needed patch/flat offsets */
  for (uint32_t i = 0; i < numlumps; ) {
    uint32_t batch = numlumps - i;
    if (batch > DIR_CHUNK_ENTRIES) batch = DIR_CHUNK_ENTRIES;
    if (!read_at(dirofs + i * 16u, dir_buf, batch * 16u)) break;
    for (uint32_t b = 0; b < batch; b++) {
      const uint8_t *e = dir_buf + b * 16u;
      uint32_t lpos = rd_u32(e + 0u);
      uint32_t lsz = rd_u32(e + 4u);
      char nm[8];
      norm_name8(nm, e + 8u);
      for (int k = 0; k < need_cnt; k++) {
        if (need[k].size == 0u && eq_name8(need[k].name, nm)) {
          if (need[k].kind == 2 && lsz != 4096u) continue;
          need[k].pos = lpos;
          need[k].size = lsz;
        }
      }
    }
    i += batch;
  }

  /* Compute flat average colors + composite patches into tex_pool */
  uint8_t flat_avg[MAX_NEED_LUMPS];
  zero_mem(flat_avg, sizeof(flat_avg));
  for (int k = 0; k < need_cnt; k++) {
    if (need[k].size == 0u || need[k].size > scratch_cap) continue;
    if (!read_at(need[k].pos, scratch, need[k].size)) continue;
    if (need[k].kind == 2 && need[k].size == 4096u) {
      uint32_t sr = 0u, sg = 0u, sb = 0u;
      for (int p = 0; p < 4096; p += 4) {
        uint32_t rgb = st->pal_rgb[scratch[p]];
        sr += (rgb >> 16) & 0xffu;
        sg += (rgb >> 8) & 0xffu;
        sb += rgb & 0xffu;
      }
      flat_avg[k] = nearest_pal_idx(st->pal_rgb, sr >> 10, sg >> 10, sb >> 10);
    } else if (need[k].kind == 1) {
      for (int m = 0; m < pm_cnt; m++) {
        if ((int)patch_map_idx[m] == k) {
          WadTex *tx = &g_rt.texs[patch_map_tex[m]];
          if (tx->has_pixels) {
            draw_patch_colmajor(g_rt.tex_pool + tx->pool_off, tx->w, tx->h,
                                scratch, need[k].size, patch_ox[m], patch_oy[m]);
          }
        }
      }
    }
  }

  for (uint16_t i = 0; i < st->num_sectors && i < 256u; i++) {
    if (sec_floor_flat[i] >= 0) g_rt.sectors[i].floor_col = flat_avg[sec_floor_flat[i]];
    if (sec_ceil_flat[i] >= 0) g_rt.sectors[i].ceil_col = flat_avg[sec_ceil_flat[i]];
  }
  for (uint16_t i = 0; i < st->num_textures; i++) {
    if (!g_rt.texs[i].has_pixels) continue;
    uint32_t npix = (uint32_t)g_rt.texs[i].w * (uint32_t)g_rt.texs[i].h;
    const uint8_t *px = g_rt.tex_pool + g_rt.texs[i].pool_off;
    uint32_t sr = 0u, sg = 0u, sb = 0u, cnt = 0u;
    uint32_t step = npix > 256u ? (npix >> 7) : 1u;
    for (uint32_t p = 0; p < npix; p += step) {
      uint32_t rgb = st->pal_rgb[px[p]];
      sr += (rgb >> 16) & 0xffu;
      sg += (rgb >> 8) & 0xffu;
      sb += rgb & 0xffu;
      cnt++;
    }
    if (cnt > 0u) g_rt.texs[i].avg_col = nearest_pal_idx(st->pal_rgb, sr / cnt, sg / cnt, sb / cnt);
  }

  st->geom_used = g_rt.geom_used;
  st->tex_used = g_rt.tex_used;

  /* Place eye on exact initial subsector floor */
  wad3d_step_player(st, 0, 0, 0u);
  return true;
}

void wad3d_load_sfx(Wad3dState *st,
                    const WadFileOps *ops,
                    uint8_t *sfx_pool,
                    uint32_t sfx_cap) {
  if (!st) return;
  zero_mem(st->sfx, sizeof(st->sfx));
  st->sfx_used = 0u;
  if (!ops || !sfx_pool || sfx_cap < 64u) return;

  g_rt.ops = ops;
  uint32_t fsize = ops->size(ops->ctx);
  if (fsize < 16u) return;

  uint8_t hdr[12];
  if (!read_at(0u, hdr, 12u)) return;
  if (!((hdr[0] == 'I' || hdr[0] == 'P') && hdr[1] == 'W' && hdr[2] == 'A' && hdr[3] == 'D')) {
    return;
  }

  uint32_t numlumps = rd_u32(hdr + 4u);
  uint32_t dirofs = rd_u32(hdr + 8u);
  if (numlumps == 0u || dirofs + numlumps * 16u > fsize) return;

  static const char * const SFX_NAMES[WAD3D_MAX_SFX] = {
    "DSOOF",
    "DSPISTOL",
    "DSITEMUP",
    "DSSWTCHN"
  };

  RawDirEnt found[WAD3D_MAX_SFX];
  zero_mem(found, sizeof(found));

  uint8_t dir_buf[DIR_CHUNK_ENTRIES * 16u];
  for (uint32_t i = 0; i < numlumps; ) {
    uint32_t batch = numlumps - i;
    if (batch > DIR_CHUNK_ENTRIES) batch = DIR_CHUNK_ENTRIES;
    if (!read_at(dirofs + i * 16u, dir_buf, batch * 16u)) break;
    for (uint32_t b = 0; b < batch; b++) {
      const uint8_t *e = dir_buf + b * 16u;
      RawDirEnt ent;
      ent.pos = rd_u32(e + 0u);
      ent.size = rd_u32(e + 4u);
      norm_name8(ent.name, e + 8u);
      for (int s = 0; s < WAD3D_MAX_SFX; s++) {
        if (found[s].size == 0u && eq_name_cstr(ent.name, SFX_NAMES[s])) {
          found[s] = ent;
        }
      }
    }
    i += batch;
  }

  uint32_t used = 0u;
  for (int s = 0; s < WAD3D_MAX_SFX; s++) {
    if (found[s].size <= 8u || found[s].pos + found[s].size > fsize) continue;
    uint8_t dmx[8];
    if (!read_at(found[s].pos, dmx, 8u)) continue;
    uint16_t fmt = rd_u16(dmx + 0u);
    if (fmt != 3u) continue;
    uint16_t sr = rd_u16(dmx + 2u);
    if (sr < 4000u || sr > 48000u) sr = 11025u;
    uint32_t count = rd_u32(dmx + 4u);
    uint32_t max_avail = found[s].size - 8u;
    uint32_t pcm_len = (count > 0u && count <= max_avail) ? count : max_avail;
    uint32_t lead_skip = 0u;
    if (pcm_len > 32u) {
      lead_skip = 16u;
      pcm_len -= 32u;
    }

    used = (used + 3u) & ~3u;
    if (used >= sfx_cap) break;
    uint32_t avail = sfx_cap - used;
    if (pcm_len > avail) pcm_len = avail;
    if (pcm_len == 0u) continue;

    if (!read_at(found[s].pos + 8u + lead_skip, sfx_pool + used, pcm_len)) continue;
    st->sfx[s].pcm = sfx_pool + used;
    st->sfx[s].length = pcm_len;
    st->sfx[s].sample_rate = sr;
    used += pcm_len;
  }
  st->sfx_used = used;
}

static int find_subsector(int32_t wx, int32_t wy) {
  if (g_rt.geom_used == 0u || g_rt.nodes == NULL) return 0;
  uint16_t node_idx = 0u;
  /* Root node is last entry in NODES */
  extern uint16_t g_num_nodes_cached;
  node_idx = (uint16_t)(g_num_nodes_cached - 1u);
  while ((node_idx & 0x8000u) == 0u) {
    const WadNode *nd = &g_rt.nodes[node_idx];
    int64_t cross = (int64_t)(wx - nd->x) * (int64_t)nd->dy -
                    (int64_t)(wy - nd->y) * (int64_t)nd->dx;
    int side = (cross >= 0) ? 0 : 1;
    node_idx = nd->children[side];
  }
  return (int)(node_idx & 0x7fffu);
}

uint16_t g_num_nodes_cached;

static int32_t isqrt_u64(uint64_t x) {
  uint64_t op = x, res = 0, one = (uint64_t)1 << 62;
  while (one > op) one >>= 2;
  while (one != 0) {
    if (op >= res + one) {
      op -= res + one;
      res += 2 * one;
    }
    res >>= 1;
    one >>= 2;
  }
  return (int32_t)res;
}

static bool seg_circle_push(const Wad3dState *st, int32_t *x, int32_t *y, int32_t cur_floorh) {
  const int32_t R = 16;
  bool hit = false;
  for (uint16_t i = 0; i < st->num_linedefs; i++) {
    const WadLine *ld = &g_rt.lines[i];
    if (*x + R < ld->minx || *x - R > ld->maxx || *y + R < ld->miny || *y - R > ld->maxy) continue;

    bool blocking = false;
    if (ld->back_side < 0 || (ld->flags & 0x0001u)) {
      blocking = true;
    } else if ((uint16_t)ld->front_side < st->num_sidedefs &&
               (uint16_t)ld->back_side < st->num_sidedefs) {
      const WadSector *s0 = &g_rt.sectors[g_rt.sides[ld->front_side].sector];
      const WadSector *s1 = &g_rt.sectors[g_rt.sides[ld->back_side].sector];
      int16_t max_f = s0->floorh > s1->floorh ? s0->floorh : s1->floorh;
      int16_t min_c = s0->ceilh < s1->ceilh ? s0->ceilh : s1->ceilh;
      if (min_c - max_f < 54 || max_f - cur_floorh > 24) blocking = true;
    }
    if (!blocking) continue;

    int32_t x1 = g_rt.verts[ld->v1].x;
    int32_t y1 = g_rt.verts[ld->v1].y;
    int32_t x2 = g_rt.verts[ld->v2].x;
    int32_t y2 = g_rt.verts[ld->v2].y;
    int32_t dx = x2 - x1;
    int32_t dy = y2 - y1;
    int64_t len2 = (int64_t)dx * dx + (int64_t)dy * dy;
    if (len2 == 0) continue;

    int64_t proj = (int64_t)(*x - x1) * dx + (int64_t)(*y - y1) * dy;
    int32_t cx, cy;
    if (proj <= 0) {
      cx = x1; cy = y1;
    } else if (proj >= len2) {
      cx = x2; cy = y2;
    } else {
      cx = x1 + (int32_t)((proj * dx) / len2);
      cy = y1 + (int32_t)((proj * dy) / len2);
    }

    int32_t px = *x - cx;
    int32_t py = *y - cy;
    int64_t d2 = (int64_t)px * px + (int64_t)py * py;
    if (d2 < (int64_t)R * R) {
      int32_t dist = isqrt_u64((uint64_t)d2);
      if (dist > 0) {
        int32_t push = R - dist;
        *x += (px * push + dist - 1) / dist;
        *y += (py * push + dist - 1) / dist;
      } else {
        *x += 1;
      }
      hit = true;
    }
  }
  return hit;
}

void wad3d_step_player(Wad3dState *st, int move_fwd, int turn_dir, uint32_t dt_ms) {
  st->last_step_events = 0u;
  g_num_nodes_cached = st->num_nodes;
  if (dt_ms > 100u) dt_ms = 100u;

  if (turn_dir != 0 && dt_ms > 0u) {
    /* ~160 deg/sec -> ~455 steps/sec -> ~dt_ms * 455 / 1000 */
    int32_t da = (int32_t)((dt_ms * 455u) / 1000u);
    if (da < 1) da = 1;
    if (turn_dir > 0) {
      st->angle = (st->angle - (uint32_t)da) & 1023u;
    } else {
      st->angle = (st->angle + (uint32_t)da) & 1023u;
    }
  }

  int ss = find_subsector(st->px >> 16, st->py >> 16);
  int32_t cur_floor = 0;
  if ((uint16_t)ss < st->num_ssectors) {
    uint16_t fs = g_rt.ssectors[ss].firstseg;
    if (fs < st->num_segs) {
      const WadSeg *sg = &g_rt.segs[fs];
      const WadLine *ld = &g_rt.lines[sg->linedef];
      int16_t sidx = (sg->side == 0u) ? ld->front_side : ld->back_side;
      if (sidx >= 0) cur_floor = g_rt.sectors[g_rt.sides[sidx].sector].floorh;
    }
  }
  int32_t prev_floor = cur_floor;

  if (move_fwd > 0 && dt_ms > 0u) {
    /* ~220 map units/sec */
    int32_t step = (int32_t)((dt_ms * 220u) / 1000u);
    if (step < 1) step = 1;
    int32_t fx = lut_cos(st->angle);
    int32_t fy = lut_sin(st->angle);
    int32_t nx = (st->px + fx * step) >> 16;
    int32_t ny = (st->py + fy * step) >> 16;

    bool wall_hit = false;
    for (int pass = 0; pass < 2; pass++) {
      if (!seg_circle_push(st, &nx, &ny, cur_floor)) break;
      wall_hit = true;
    }
    if (wall_hit) {
      st->last_step_events |= WAD3D_EVT_WALL_HIT;
    }

    st->px = nx * 65536;
    st->py = ny * 65536;

    ss = find_subsector(nx, ny);
    if ((uint16_t)ss < st->num_ssectors) {
      uint16_t fs = g_rt.ssectors[ss].firstseg;
      if (fs < st->num_segs) {
        const WadSeg *sg = &g_rt.segs[fs];
        const WadLine *ld = &g_rt.lines[sg->linedef];
        int16_t sidx = (sg->side == 0u) ? ld->front_side : ld->back_side;
        if (sidx >= 0) cur_floor = g_rt.sectors[g_rt.sides[sidx].sector].floorh;
      }
    }
    if (cur_floor != prev_floor) {
      st->last_step_events |= WAD3D_EVT_FLOOR_STEP;
    }
  }

  st->pz = cur_floor + 41;
}

/* ---------------- Fixed-Point 2.5D BSP Renderer ---------------- */

#define FOCAL_X 81
#define FOCAL_Y 81
#define HORIZ_Y 66
#define NEAR_Z  4

typedef struct {
  int32_t cam_x;
  int32_t cam_y;
  int32_t viewz;
  int32_t fx, fy;
  int32_t rx, ry;
  int16_t top[WAD3D_W];
  int16_t bot[WAD3D_W];
  int16_t solid_cols;
  uint8_t *fb;
} RenderCtx;

static void draw_sky_span(RenderCtx *rc, int x, int y0, int y1) {
  for (int y = y0; y <= y1; y++) {
    int band = (y * 4) / HORIZ_Y;
    if (band < 0) band = 0;
    if (band > 3) band = 3;
    rc->fb[y * WAD3D_W + x] = g_rt.sky_col[band];
  }
}

static uint8_t shade_color(uint8_t col, uint8_t light, int32_t z) {
  int cm = ((int)(255 - light) >> 4) + (int)(z >> 7);
  if (cm < 0) cm = 0;
  if (cm > 24) cm = 24;
  return g_rt.colormap[cm * 256 + col];
}

static void draw_flat_span(RenderCtx *rc, int x, int y0, int y1,
                           int32_t world_h, uint8_t base_col, uint8_t light) {
  int base_cm = (int)(255 - light) >> 4;
  int32_t dh = world_h - rc->viewz;
  if (dh < 0) dh = -dh;
  if (dh == 0) dh = 1;
  for (int y = y0; y <= y1; y++) {
    int dy = y - HORIZ_Y;
    if (dy < 0) dy = -dy;
    if (dy == 0) dy = 1;
    int32_t z = (dh * FOCAL_Y) / dy;
    int cm = base_cm + (int)(z >> 7);
    if (cm < 0) cm = 0;
    if (cm > 24) cm = 24;
    rc->fb[y * WAD3D_W + x] = g_rt.colormap[cm * 256 + base_col];
  }
}

static void draw_tex_span(RenderCtx *rc, int x, int y0, int y1,
                          int16_t tex_idx, int32_t u_col, int32_t tex_top_world,
                          int32_t z_col, uint8_t light) {
  if (y0 > y1) return;
  if (tex_idx < 0 || !g_rt.texs[tex_idx].has_pixels) {
    uint8_t c = (tex_idx >= 0) ? g_rt.texs[tex_idx].avg_col : g_rt.hud_fg;
    uint8_t sc = shade_color(c, light, z_col);
    for (int y = y0; y <= y1; y++) {
      rc->fb[y * WAD3D_W + x] = sc;
    }
    return;
  }

  const WadTex *tx = &g_rt.texs[tex_idx];
  uint32_t w = tx->w;
  uint32_t h = tx->h;
  int32_t uu = u_col % (int32_t)w;
  if (uu < 0) uu += (int32_t)w;
  const uint8_t *col_px = g_rt.tex_pool + tx->pool_off + (uint32_t)uu * h;

  int cm = ((int)(255 - light) >> 4) + (int)(z_col >> 7);
  if (cm < 0) cm = 0;
  if (cm > 24) cm = 24;
  const uint8_t *cmap = g_rt.colormap + cm * 256;

  /* world_z at pixel y: viewz + ((HORIZ_Y - y) * z_col) / FOCAL_Y */
  int32_t dv_q16 = (z_col * 65536) / FOCAL_Y;
  int32_t v0_world_q16 = (tex_top_world - rc->viewz) * 65536 - (HORIZ_Y - y0) * dv_q16;
  int32_t v_q16 = v0_world_q16;

  for (int y = y0; y <= y1; y++) {
    int32_t vi = (v_q16 >> 16) % (int32_t)h;
    if (vi < 0) vi += (int32_t)h;
    rc->fb[y * WAD3D_W + x] = cmap[col_px[vi]];
    v_q16 += dv_q16;
  }
}

static void render_seg(RenderCtx *rc, const WadSeg *sg) {
  if (rc->solid_cols >= WAD3D_W) return;

  const WadVert *va = &g_rt.verts[sg->v1];
  const WadVert *vb = &g_rt.verts[sg->v2];

  int32_t dax = (int32_t)va->x - rc->cam_x;
  int32_t day = (int32_t)va->y - rc->cam_y;
  int32_t dbx = (int32_t)vb->x - rc->cam_x;
  int32_t dby = (int32_t)vb->y - rc->cam_y;

  int32_t x1 = (int32_t)(((int64_t)dax * rc->rx + (int64_t)day * rc->ry) >> 16);
  int32_t z1 = (int32_t)(((int64_t)dax * rc->fx + (int64_t)day * rc->fy) >> 16);
  int32_t x2 = (int32_t)(((int64_t)dbx * rc->rx + (int64_t)dby * rc->ry) >> 16);
  int32_t z2 = (int32_t)(((int64_t)dbx * rc->fx + (int64_t)dby * rc->fy) >> 16);

  if (z1 < NEAR_Z && z2 < NEAR_Z) return;

  const WadLine *ld = &g_rt.lines[sg->linedef];
  int16_t fs_idx = (sg->side == 0u) ? ld->front_side : ld->back_side;
  if (fs_idx < 0) return;
  const WadSide *fs = &g_rt.sides[fs_idx];
  const WadSector *fsec = &g_rt.sectors[fs->sector];

  int32_t u1 = (int32_t)sg->offset + (int32_t)fs->xoff;
  int32_t sdx = (int32_t)vb->x - (int32_t)va->x;
  int32_t sdy = (int32_t)vb->y - (int32_t)va->y;
  int32_t seg_len = isqrt_u64((uint64_t)((int64_t)sdx * sdx + (int64_t)sdy * sdy));
  int32_t u2 = u1 + seg_len;

  /* Near-plane clip */
  if (z1 < NEAR_Z) {
    int32_t num = NEAR_Z - z1;
    int32_t den = z2 - z1;
    x1 = x1 + (int32_t)(((int64_t)(x2 - x1) * num) / den);
    u1 = u1 + (int32_t)(((int64_t)(u2 - u1) * num) / den);
    z1 = NEAR_Z;
  } else if (z2 < NEAR_Z) {
    int32_t num = NEAR_Z - z2;
    int32_t den = z1 - z2;
    x2 = x2 + (int32_t)(((int64_t)(x1 - x2) * num) / den);
    u2 = u2 + (int32_t)(((int64_t)(u1 - u2) * num) / den);
    z2 = NEAR_Z;
  }

  /* Project endpoints to screen columns; backface cull if sx1 >= sx2 */
  int32_t sx1 = (int32_t)81 + (int32_t)(((int64_t)x1 * FOCAL_X) / z1);
  int32_t sx2 = (int32_t)81 + (int32_t)(((int64_t)x2 * FOCAL_X) / z2);
  if (sx1 >= sx2 || sx2 < 0 || sx1 >= WAD3D_W) return;

  int16_t bs_idx = (sg->side == 0u) ? ld->back_side : ld->front_side;
  const WadSector *bsec = (bs_idx >= 0) ? &g_rt.sectors[g_rt.sides[bs_idx].sector] : NULL;

  int c_start = (int)(sx1 < 0 ? 0 : sx1);
  int c_end = (int)(sx2 >= WAD3D_W ? (WAD3D_W - 1) : sx2);
  int32_t dx_cam = x2 - x1;
  int32_t dz_cam = z2 - z1;

  for (int x = c_start; x <= c_end; x++) {
    int16_t yt = rc->top[x];
    int16_t yb = rc->bot[x];
    if (yt > yb) continue;

    int32_t c = x - 81;
    int64_t den = (int64_t)c * dz_cam - (int64_t)FOCAL_X * dx_cam;
    int64_t num = (int64_t)FOCAL_X * x1 - (int64_t)c * z1;
    int32_t t_q16;
    if (den == 0) {
      t_q16 = 0;
    } else {
      int64_t t64 = (num * 65536) / den;
      if (t64 < 0) t64 = 0;
      if (t64 > 65536) t64 = 65536;
      t_q16 = (int32_t)t64;
    }

    int32_t z_col = z1 + (int32_t)(((int64_t)dz_cam * t_q16) >> 16);
    if (z_col < NEAR_Z) z_col = NEAR_Z;
    int32_t u_col = u1 + (int32_t)(((int64_t)(u2 - u1) * t_q16) >> 16);

    int32_t fc_y = HORIZ_Y - (int32_t)(((int64_t)(fsec->ceilh - rc->viewz) * FOCAL_Y) / z_col);
    int32_t ff_y = HORIZ_Y - (int32_t)(((int64_t)(fsec->floorh - rc->viewz) * FOCAL_Y) / z_col);

    /* Draw ceiling from yt .. min(yb, fc_y - 1) */
    int cy_end = (int)(fc_y - 1);
    if (cy_end > yb) cy_end = yb;
    if (cy_end >= yt) {
      if (fsec->ceil_is_sky) {
        draw_sky_span(rc, x, yt, cy_end);
      } else {
        draw_flat_span(rc, x, yt, cy_end, fsec->ceilh, fsec->ceil_col, fsec->light);
      }
      yt = (int16_t)(cy_end + 1);
    }

    /* Draw floor from max(yt, ff_y + 1) .. yb */
    int fy_start = (int)(ff_y + 1);
    if (fy_start < yt) fy_start = yt;
    if (fy_start <= yb) {
      draw_flat_span(rc, x, fy_start, yb, fsec->floorh, fsec->floor_col, fsec->light);
      yb = (int16_t)(fy_start - 1);
    }

    if (yt > yb) {
      rc->top[x] = yt;
      rc->bot[x] = yb;
      rc->solid_cols++;
      continue;
    }

    if (!bsec) {
      /* 1-sided solid wall */
      int wy0 = (int)(fc_y < yt ? yt : fc_y);
      int wy1 = (int)(ff_y > yb ? yb : ff_y);
      int16_t tex = fs->tex_mid;
      int32_t tex_top = fsec->ceilh + fs->yoff;
      if ((ld->flags & 0x0010u) && tex >= 0) {
        tex_top = fsec->floorh + (int32_t)g_rt.texs[tex].h + fs->yoff;
      }
      draw_tex_span(rc, x, wy0, wy1, tex, u_col, tex_top, z_col, fsec->light);
      rc->top[x] = 1;
      rc->bot[x] = 0;
      rc->solid_cols++;
    } else {
      /* 2-sided portal wall: upper + lower */
      if (fsec->ceilh > bsec->ceilh && !(fsec->ceil_is_sky && bsec->ceil_is_sky)) {
        int32_t bc_y = HORIZ_Y - (int32_t)(((int64_t)(bsec->ceilh - rc->viewz) * FOCAL_Y) / z_col);
        int uy0 = (int)(fc_y < yt ? yt : fc_y);
        int uy1 = (int)(bc_y > yb ? yb : bc_y);
        if (uy0 <= uy1) {
          int16_t tex = fs->tex_top;
          int32_t tex_top = (ld->flags & 0x0008u)
                              ? (fsec->ceilh + fs->yoff)
                              : (bsec->ceilh + ((tex >= 0) ? (int32_t)g_rt.texs[tex].h : 64) + fs->yoff);
          draw_tex_span(rc, x, uy0, uy1, tex, u_col, tex_top, z_col, fsec->light);
          yt = (int16_t)(uy1 + 1);
        }
      }

      if (bsec->floorh > fsec->floorh) {
        int32_t bf_y = HORIZ_Y - (int32_t)(((int64_t)(bsec->floorh - rc->viewz) * FOCAL_Y) / z_col);
        int ly0 = (int)(bf_y < yt ? yt : bf_y);
        int ly1 = (int)(ff_y > yb ? yb : ff_y);
        if (ly0 <= ly1) {
          int16_t tex = fs->tex_bot;
          int32_t tex_top = (ld->flags & 0x0010u)
                              ? (fsec->ceilh + fs->yoff)
                              : (bsec->floorh + fs->yoff);
          draw_tex_span(rc, x, ly0, ly1, tex, u_col, tex_top, z_col, fsec->light);
          yb = (int16_t)(ly0 - 1);
        }
      }

      rc->top[x] = yt;
      rc->bot[x] = yb;
      if (yt > yb) rc->solid_cols++;
    }
  }
}

static void render_bsp_node(RenderCtx *rc, uint16_t node_idx) {
  if (rc->solid_cols >= WAD3D_W) return;
  if (node_idx & 0x8000u) {
    uint16_t ss = node_idx & 0x7fffu;
    const WadSubsector *s = &g_rt.ssectors[ss];
    for (uint16_t i = 0; i < s->numsegs; i++) {
      render_seg(rc, &g_rt.segs[s->firstseg + i]);
    }
    return;
  }

  const WadNode *nd = &g_rt.nodes[node_idx];
  int64_t cross = (int64_t)(rc->cam_x - nd->x) * (int64_t)nd->dy -
                  (int64_t)(rc->cam_y - nd->y) * (int64_t)nd->dx;
  int side = (cross >= 0) ? 0 : 1;
  render_bsp_node(rc, nd->children[side]);
  if (rc->solid_cols < WAD3D_W) {
    render_bsp_node(rc, nd->children[side ^ 1]);
  }
}

/* Tiny 5x7 font for HUD overlay */
static const uint8_t HUD_FONT[64][5] = {
  {0x00,0x00,0x00,0x00,0x00},{0x00,0x00,0x5F,0x00,0x00},{0x00,0x07,0x00,0x07,0x00},{0x14,0x7F,0x14,0x7F,0x14},
  {0x24,0x2A,0x7F,0x2A,0x12},{0x23,0x13,0x08,0x64,0x62},{0x36,0x49,0x55,0x22,0x50},{0x00,0x05,0x03,0x00,0x00},
  {0x00,0x1C,0x22,0x41,0x00},{0x00,0x41,0x22,0x1C,0x00},{0x08,0x2A,0x1C,0x2A,0x08},{0x08,0x08,0x3E,0x08,0x08},
  {0x00,0x50,0x30,0x00,0x00},{0x08,0x08,0x08,0x08,0x08},{0x00,0x60,0x60,0x00,0x00},{0x20,0x10,0x08,0x04,0x02},
  {0x3E,0x51,0x49,0x45,0x3E},{0x00,0x42,0x7F,0x40,0x00},{0x42,0x61,0x51,0x49,0x46},{0x21,0x41,0x45,0x4B,0x31},
  {0x18,0x14,0x12,0x7F,0x10},{0x27,0x45,0x45,0x45,0x39},{0x3C,0x4A,0x49,0x49,0x30},{0x01,0x71,0x09,0x05,0x03},
  {0x36,0x49,0x49,0x49,0x36},{0x06,0x49,0x49,0x29,0x1E},{0x00,0x36,0x36,0x00,0x00},{0x00,0x56,0x36,0x00,0x00},
  {0x08,0x14,0x22,0x41,0x00},{0x14,0x14,0x14,0x14,0x14},{0x00,0x41,0x22,0x14,0x08},{0x02,0x01,0x51,0x09,0x06},
  {0x32,0x49,0x79,0x41,0x3E},{0x7E,0x11,0x11,0x11,0x7E},{0x7F,0x49,0x49,0x49,0x36},{0x3E,0x41,0x41,0x41,0x22},
  {0x7F,0x41,0x41,0x22,0x1C},{0x7F,0x49,0x49,0x49,0x41},{0x7F,0x09,0x09,0x09,0x01},{0x3E,0x41,0x49,0x49,0x7A},
  {0x7F,0x08,0x08,0x08,0x7F},{0x00,0x41,0x7F,0x41,0x00},{0x20,0x40,0x41,0x3F,0x01},{0x7F,0x08,0x14,0x22,0x41},
  {0x7F,0x40,0x40,0x40,0x40},{0x7F,0x02,0x04,0x02,0x7F},{0x7F,0x04,0x08,0x10,0x7F},{0x3E,0x41,0x41,0x41,0x3E},
  {0x7F,0x09,0x09,0x09,0x06},{0x3E,0x41,0x51,0x21,0x5E},{0x7F,0x09,0x19,0x29,0x46},{0x46,0x49,0x49,0x49,0x31},
  {0x01,0x01,0x7F,0x01,0x01},{0x3F,0x40,0x40,0x40,0x3F},{0x1F,0x20,0x40,0x20,0x1F},{0x3F,0x40,0x38,0x40,0x3F},
  {0x63,0x14,0x08,0x14,0x63},{0x07,0x08,0x70,0x08,0x07},{0x61,0x51,0x49,0x45,0x43},{0x00,0x7F,0x41,0x41,0x00},
  {0x02,0x04,0x08,0x10,0x20},{0x00,0x41,0x41,0x7F,0x00},{0x04,0x02,0x01,0x02,0x04},{0x40,0x40,0x40,0x40,0x40}
};

static void hud_text(uint8_t *fb, int x, int y, const char *s, uint8_t fg) {
  while (*s) {
    char c = upper_c(*s++);
    if (c < 0x20 || c > 0x5f) c = '?';
    const uint8_t *cols = HUD_FONT[(int)(c - 0x20)];
    for (int cx = 0; cx < 5; cx++) {
      for (int cy = 0; cy < 7; cy++) {
        if (cols[cx] & (1u << cy)) fb[(y + cy) * WAD3D_W + (x + cx)] = fg;
      }
    }
    x += 6;
  }
}

void wad3d_render(const Wad3dState *st, uint8_t *fb_out, uint32_t fps) {
  RenderCtx rc;
  rc.cam_x = st->px >> 16;
  rc.cam_y = st->py >> 16;
  rc.viewz = st->pz;
  rc.fx = lut_cos(st->angle);
  rc.fy = lut_sin(st->angle);
  rc.rx = rc.fy;
  rc.ry = -rc.fx;
  rc.solid_cols = 0;
  rc.fb = fb_out;

  for (int x = 0; x < WAD3D_W; x++) {
    rc.top[x] = 0;
    rc.bot[x] = WAD3D_H - 1;
  }
  for (int i = 0; i < WAD3D_W * WAD3D_H; i++) {
    fb_out[i] = g_rt.hud_bg;
  }

  if (st->num_nodes > 0u) {
    render_bsp_node(&rc, (uint16_t)(st->num_nodes - 1u));
  }

  /* Compact top-left & bottom HUD */
  for (int y = 0; y < 10; y++) {
    for (int x = 0; x < WAD3D_W; x++) {
      fb_out[y * WAD3D_W + x] = g_rt.hud_bg;
    }
  }
  for (int y = WAD3D_H - 10; y < WAD3D_H; y++) {
    for (int x = 0; x < WAD3D_W; x++) {
      fb_out[y * WAD3D_W + x] = g_rt.hud_bg;
    }
  }

  char hdr[28];
  int p = 0;
  for (int i = 0; st->map_name[i] && p < 8; i++) hdr[p++] = st->map_name[i];
  hdr[p++] = ' '; hdr[p++] = ' ';
  hdr[p++] = 'F'; hdr[p++] = 'P'; hdr[p++] = 'S'; hdr[p++] = ':';
  if (fps >= 100u) fps = 99u;
  hdr[p++] = (char)('0' + (fps / 10u));
  hdr[p++] = (char)('0' + (fps % 10u));
  hdr[p] = '\0';

  hud_text(fb_out, 3, 2, hdr, g_rt.hud_fg);
  hud_text(fb_out, 3, WAD3D_H - 8, "OK:FWD +/-:TURN PWR:EXIT", g_rt.hud_fg);
}
