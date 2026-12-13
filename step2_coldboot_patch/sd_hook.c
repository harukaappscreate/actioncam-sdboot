#include <stdint.h>

#include "hw_d600d.h"

__attribute__((section(".text.entry")))
int sd_hook_entry(void) {
  /* 1. Always run stock DestBin.bin updater first so factory restore works. */
  (void)HW_DESTBIN_UPGRADE();

  /* 2. If connected to a PC/Mac USB host, continue normal USB Mass Storage boot. */
  if (HW_SYSCTRL_USB == 2u) {
    return 0;
  }

  /* 3. No microSD inserted -> normal stock camera boot. */
  if (HW_SYSCTRL_SD == 0u) {
    return 0;
  }

  /*
   * 4. Optional bypass if OK/Shutter (0x19, adc < 120) is pressed after splash.
   *    Note: holding 0x19 *before* pressing Power prevents power-on on hardware;
   *    use microSD removal or exit APP.BIN with Power (0x1e) for stock mode.
   */
  if (HW_ADC_READ(3u) < 120u) {
    return 0;
  }

  /* 5. Mount microSD (try mounted FS first, then re-probe SD PHY if needed). */
  int mrc = HW_FS_MOUNT(0u);
  if (mrc < 0) {
    (void)HW_SD_INIT_A(0u);
    if (HW_SD_INIT_B(0u) >= 0) {
      mrc = HW_FS_MOUNT(0u);
    }
  }
  if (mrc < 0) {
    return 0;
  }

  /* 6. Open APP.BIN in microSD root; absent -> normal stock camera boot. */
  int fd = HW_FS_OPEN("APP.BIN", 1);
  if (fd < 0) {
    return 0;
  }

  /* 7. Read APP.BIN into SDRAM (0x02140000), close fd before exec, launch. */
  int sz = HW_FS_SIZE(fd);
  if (sz > 0 && (uint32_t)sz <= SDBOOT_APP_MAX_BYTES) {
    uint32_t fsize = (uint32_t)sz;
    uint8_t *app = (uint8_t *)(uintptr_t)SDBOOT_APP_ADDR;
    HW_DCACHE_INV(app, SDBOOT_APP_MAX_BYTES);

    uint32_t total = 0u;
    while (total < fsize) {
      HW_WDT_CLEAR();
      uint32_t want = fsize - total;
      if (want > 4096u) {
        want = 4096u;
      }
      int n = HW_FS_READ(fd, app + total, want);
      if (n <= 0) {
        break;
      }
      total += (uint32_t)n;
    }

    (void)HW_FS_CLOSE(fd);

    if (total == fsize) {
      HW_DCACHE_WB(app, total);
      HW_ICACHE_INV_ALL();
      (void)((uint32_t (*)(void))(uintptr_t)SDBOOT_APP_ADDR)();
    }
  } else {
    (void)HW_FS_CLOSE(fd);
  }

  /* 8. Return cleanly to main()+0x24 (0x02000554) -> stock camera dual-boot. */
  return 0;
}
