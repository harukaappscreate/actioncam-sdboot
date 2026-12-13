#include <stdint.h>

#include "hw_d600d.h"
#include "sdboot_proto.h"

static void zero_mem(void *p, uint32_t bytes) {
  uint8_t *b = (uint8_t *)p;
  for (uint32_t i = 0; i < bytes; i++) {
    b[i] = 0u;
  }
}

static uint32_t fnv1a_32(const uint8_t *data, uint32_t len) {
  uint32_t h = 0x811c9dc5u;
  for (uint32_t i = 0; i < len; i++) {
    h ^= (uint32_t)data[i];
    h *= 0x01000193u;
  }
  return h;
}

static void handle_load(void *dst, uint32_t len) {
  SdLoadReply *rep = (SdLoadReply *)dst;
  if (len >= (uint32_t)sizeof(*rep)) {
    zero_mem(rep, (uint32_t)sizeof(*rep));
  } else {
    zero_mem(dst, len);
  }

  uint32_t sys_sd = (uint32_t)HW_SYSCTRL_SD;
  int mrc = HW_FS_MOUNT(0u);
  if (mrc < 0) {
    (void)HW_SD_INIT_A(0u);
    int brc = HW_SD_INIT_B(0u);
    if (brc >= 0) {
      mrc = HW_FS_MOUNT(0u);
    } else {
      mrc = brc;
    }
  }

  int fd = -1;
  uint32_t fsize = 0u;
  uint32_t total = 0u;
  uint32_t ok = 0u;
  uint32_t first_word = 0u;
  uint32_t hash = 0u;

  if (mrc >= 0) {
    fd = HW_FS_OPEN("APP.BIN", 1);
    if (fd >= 0) {
      int sz = HW_FS_SIZE(fd);
      if (sz > 0 && (uint32_t)sz <= SDBOOT_APP_MAX_BYTES) {
        fsize = (uint32_t)sz;
        uint8_t *app = (uint8_t *)(uintptr_t)SDBOOT_APP_ADDR;
        HW_DCACHE_INV(app, SDBOOT_APP_MAX_BYTES);
        while (total < fsize) {
          HW_WDT_CLEAR();
          uint32_t want = fsize - total;
          if (want > 4096u) want = 4096u;
          int n = HW_FS_READ(fd, app + total, want);
          if (n <= 0) break;
          total += (uint32_t)n;
        }
        if (total == fsize) {
          HW_DCACHE_WB(app, total);
          HW_ICACHE_INV_ALL();
          first_word = *(const volatile uint32_t *)app;
          hash = fnv1a_32(app, total);
          ok = 1u;
        }
      }
      (void)HW_FS_CLOSE(fd);
    }
  }

  if (len >= (uint32_t)sizeof(*rep)) {
    rep->magic = SDBOOT_MAGIC_LOAD;
    rep->ok = ok;
    rep->mount_rc = (int32_t)mrc;
    rep->open_rc = (int32_t)fd;
    rep->file_size = fsize;
    rep->read_bytes = total;
    rep->first_word = first_word;
    rep->fnv32 = hash;
    rep->sysctrl_sd = sys_sd;
  }
}

typedef uint32_t (*fn_app_entry_t)(void);

static void handle_exec(void *dst, uint32_t len) {
  HW_ICACHE_INV_ALL();
  uint32_t rc = ((fn_app_entry_t)(uintptr_t)SDBOOT_APP_ADDR)();
  uint32_t *out = (uint32_t *)dst;
  zero_mem(out, (len < 64u) ? len : 64u);
  if (len >= 8u) {
    out[0] = SDBOOT_MAGIC_EXIT;
    out[1] = rc;
  }
}

__attribute__((section(".text.entry")))
void _start(void *dst, uint32_t len, uint32_t param24) {
  HW_WDT_CLEAR();
  if (param24 == SDBOOT_OP_LOAD) {
    handle_load(dst, len);
  } else if (param24 == SDBOOT_OP_EXEC) {
    handle_exec(dst, len);
  } else {
    zero_mem(dst, (len < 64u) ? len : 64u);
  }
  HW_DCACHE_WB(dst, len);
}
