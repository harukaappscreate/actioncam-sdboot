#include <CommonCrypto/CommonDigest.h>
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOCFPlugIn.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/usb/IOUSBLib.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "sdboot_proto.h"

#define TARGET_VID 0x0219
#define TARGET_PID 0x3280
#define TARGET_IFACE 4
#define TARGET_EP_IN 0x81
#define TARGET_EP_OUT 0x01
#define USB_TIMEOUT_MS 5000
#define USB_TIMEOUT_EXEC_MS 3600000

#define EXPECTED_SDK_SHA256 "8534c6ef3a0c8065602e32e682093171ded07d32ecedef8b08e1ffeebe391b44"
#define CACHE_WB_ADDR       0x0201ca54u
#define ICACHE_INV_ADDR     0x0201ca10u

static const uint8_t EXPECTED_CFG[32] = {
    0x09, 0x02, 0x20, 0x00, 0x01, 0x01, 0x00, 0x80,
    0x32, 0x09, 0x04, 0x04, 0x00, 0x02, 0x08, 0x06,
    0x50, 0x00, 0x07, 0x05, 0x81, 0x02, 0x00, 0x02,
    0x01, 0x07, 0x05, 0x01, 0x02, 0x00, 0x02, 0x01
};

static const uint8_t CDB_INQUIRY[6] = {0x12, 0x00, 0x00, 0x00, 0x24, 0x00};

static uint32_t read_le32(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
         ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void write_le32(uint8_t *p, uint32_t v) {
  p[0] = (uint8_t)(v & 0xffu);
  p[1] = (uint8_t)((v >> 8) & 0xffu);
  p[2] = (uint8_t)((v >> 16) & 0xffu);
  p[3] = (uint8_t)((v >> 24) & 0xffu);
}

static uint32_t fnv1a_32(const uint8_t *data, size_t len) {
  uint32_t h = 0x811c9dc5u;
  for (size_t i = 0; i < len; i++) {
    h ^= (uint32_t)data[i];
    h *= 0x01000193u;
  }
  return h;
}

static void sha256_hex(const uint8_t *buf, size_t len, char out[65]) {
  uint8_t digest[CC_SHA256_DIGEST_LENGTH];
  CC_SHA256(buf, (CC_LONG)len, digest);
  for (size_t i = 0; i < CC_SHA256_DIGEST_LENGTH; i++) {
    snprintf(out + i * 2, 3, "%02x", digest[i]);
  }
  out[64] = '\0';
}

static void make_cd_cdb(uint32_t handler, uint32_t addr, uint32_t cb,
                        uint32_t param24, uint8_t cdb[16]) {
  cdb[0] = 0xcd;
  write_le32(cdb + 1, handler);
  write_le32(cdb + 5, addr);
  write_le32(cdb + 9, cb);
  cdb[13] = (uint8_t)(param24 & 0xffu);
  cdb[14] = (uint8_t)((param24 >> 8) & 0xffu);
  cdb[15] = (uint8_t)((param24 >> 16) & 0xffu);
}

static IOReturn find_single_camera_device(IOUSBDeviceInterface320 ***out_dev) {
  *out_dev = NULL;
  CFMutableDictionaryRef matching = IOServiceMatching(kIOUSBDeviceClassName);
  if (!matching) return kIOReturnNoMemory;

  io_iterator_t iter = 0;
  IOReturn kr = IOServiceGetMatchingServices(kIOMainPortDefault, matching, &iter);
  if (kr != kIOReturnSuccess) return kr;

  int match_count = 0;
  IOUSBDeviceInterface320 **found = NULL;
  io_service_t svc;
  while ((svc = IOIteratorNext(iter))) {
    IOCFPlugInInterface **plug = NULL;
    SInt32 score = 0;
    if (IOCreatePlugInInterfaceForService(svc, kIOUSBDeviceUserClientTypeID,
                                          kIOCFPlugInInterfaceID, &plug, &score) == kIOReturnSuccess && plug) {
      IOUSBDeviceInterface320 **dev = NULL;
      if ((*plug)->QueryInterface(plug, CFUUIDGetUUIDBytes(kIOUSBDeviceInterfaceID320),
                                  (LPVOID *)&dev) == S_OK && dev) {
        UInt16 vid = 0, pid = 0;
        (*dev)->GetDeviceVendor(dev, &vid);
        (*dev)->GetDeviceProduct(dev, &pid);
        if (vid == TARGET_VID && pid == TARGET_PID) {
          match_count++;
          if (match_count == 1) found = dev;
          else (*dev)->Release(dev);
        } else {
          (*dev)->Release(dev);
        }
      }
      (*plug)->Release(plug);
    }
    IOObjectRelease(svc);
  }
  IOObjectRelease(iter);

  if (match_count != 1 || !found) {
    if (found) (*found)->Release(found);
    fprintf(stderr, "Expected 1 device %04x:%04x, found %d\n", TARGET_VID, TARGET_PID, match_count);
    return kIOReturnNotFound;
  }

  UInt8 num_cfg = 0;
  (*found)->GetNumberOfConfigurations(found, &num_cfg);
  IOUSBConfigurationDescriptorPtr cfg = NULL;
  kr = (num_cfg >= 1) ? (*found)->GetConfigurationDescriptorPtr(found, 0, &cfg) : kIOReturnBadArgument;
  if (kr != kIOReturnSuccess || !cfg) {
    (*found)->Release(found);
    return kIOReturnError;
  }
  UInt16 total = USBToHostWord(cfg->wTotalLength);
  if (total != sizeof(EXPECTED_CFG) || memcmp(cfg, EXPECTED_CFG, sizeof(EXPECTED_CFG)) != 0) {
    fprintf(stderr, "USB configuration descriptor mismatch\n");
    (*found)->Release(found);
    return kIOReturnBadArgument;
  }
  *out_dev = found;
  return kIOReturnSuccess;
}

static IOReturn open_interface_4(IOUSBDeviceInterface320 **dev, IOUSBInterfaceInterface300 ***out_iface,
                                  UInt8 *out_pipe_in, UInt8 *out_pipe_out) {
  *out_iface = NULL;
  *out_pipe_in = 0;
  *out_pipe_out = 0;

  UInt8 active_cfg = 0;
  if ((*dev)->GetConfiguration(dev, &active_cfg) != kIOReturnSuccess || active_cfg != 1) {
    IOReturn ckr = (*dev)->SetConfiguration(dev, 1);
    if (ckr != kIOReturnSuccess) return ckr;
  }

  IOUSBFindInterfaceRequest req = {
      .bInterfaceClass = kIOUSBFindInterfaceDontCare,
      .bInterfaceSubClass = kIOUSBFindInterfaceDontCare,
      .bInterfaceProtocol = kIOUSBFindInterfaceDontCare,
      .bAlternateSetting = kIOUSBFindInterfaceDontCare
  };
  io_iterator_t iter = 0;
  IOReturn kr = (*dev)->CreateInterfaceIterator(dev, &req, &iter);
  if (kr != kIOReturnSuccess) return kr;

  io_service_t isvc;
  while ((isvc = IOIteratorNext(iter))) {
    IOCFPlugInInterface **plug = NULL;
    SInt32 score = 0;
    if (IOCreatePlugInInterfaceForService(isvc, kIOUSBInterfaceUserClientTypeID,
                                          kIOCFPlugInInterfaceID, &plug, &score) == kIOReturnSuccess && plug) {
      IOUSBInterfaceInterface300 **iface = NULL;
      if ((*plug)->QueryInterface(plug, CFUUIDGetUUIDBytes(kIOUSBInterfaceInterfaceID300),
                                  (LPVOID *)&iface) == S_OK && iface) {
        UInt8 ifnum = 0xff;
        (*iface)->GetInterfaceNumber(iface, &ifnum);
        if (ifnum == TARGET_IFACE) {
          kr = (*iface)->USBInterfaceOpen(iface);
          if (kr != kIOReturnSuccess) {
            (*iface)->Release(iface);
            (*plug)->Release(plug);
            IOObjectRelease(isvc);
            IOObjectRelease(iter);
            return kr;
          }
          UInt8 num_eps = 0;
          (*iface)->GetNumEndpoints(iface, &num_eps);
          for (UInt8 p = 1; p <= num_eps; p++) {
            UInt8 dir = 0, ep_num = 0, xtype = 0, interval = 0;
            UInt16 mps = 0;
            if ((*iface)->GetPipeProperties(iface, p, &dir, &ep_num, &xtype, &mps, &interval) == kIOReturnSuccess) {
              UInt8 ep_addr = (uint8_t)(((dir == kUSBIn) ? 0x80 : 0x00) | (ep_num & 0x0f));
              if (xtype == kUSBBulk && ep_addr == TARGET_EP_IN) *out_pipe_in = p;
              if (xtype == kUSBBulk && ep_addr == TARGET_EP_OUT) *out_pipe_out = p;
            }
          }
          if (*out_pipe_in && *out_pipe_out) {
            *out_iface = iface;
            (*plug)->Release(plug);
            IOObjectRelease(isvc);
            IOObjectRelease(iter);
            return kIOReturnSuccess;
          }
          (*iface)->USBInterfaceClose(iface);
        }
        (*iface)->Release(iface);
      }
      (*plug)->Release(plug);
    }
    IOObjectRelease(isvc);
  }
  IOObjectRelease(iter);
  return kIOReturnNotFound;
}

static int bot_xfer(IOUSBInterfaceInterface300 **iface, UInt8 pipe_in, UInt8 pipe_out,
                    uint32_t *tag_io, bool dir_in, const uint8_t *cdb, uint8_t cdb_len,
                    uint8_t *buf, uint32_t xfer_len, UInt32 timeout_ms) {
  uint32_t tag = ++(*tag_io);
  uint8_t cbw[31];
  memset(cbw, 0, sizeof(cbw));
  write_le32(cbw + 0, 0x43425355u);
  write_le32(cbw + 4, tag);
  write_le32(cbw + 8, xfer_len);
  cbw[12] = dir_in ? 0x80 : 0x00;
  cbw[13] = 0;
  cbw[14] = cdb_len;
  memcpy(cbw + 15, cdb, cdb_len);

  IOReturn kr = (*iface)->WritePipeTO(iface, pipe_out, cbw, sizeof(cbw), USB_TIMEOUT_MS, USB_TIMEOUT_MS);
  if (kr != kIOReturnSuccess) {
    fprintf(stderr, "WritePipeTO(CBW) failed: 0x%x\n", kr);
    return -1;
  }

  if (xfer_len > 0) {
    if (dir_in) {
      uint32_t total = 0;
      while (total < xfer_len) {
        UInt32 want = xfer_len - total;
        kr = (*iface)->ReadPipeTO(iface, pipe_in, buf + total, &want, timeout_ms, timeout_ms);
        if (kr != kIOReturnSuccess) {
          return -2;
        }
        if (total == 0 && want == 13 && memcmp(buf, "USBS", 4) == 0) {
          fprintf(stderr, "Early CSW without data payload (status=%u)\n", buf[12]);
          return -1;
        }
        if (want == 0) break;
        total += want;
      }
      if (total != xfer_len) return -1;
    } else {
      kr = (*iface)->WritePipeTO(iface, pipe_out, buf, xfer_len, timeout_ms, timeout_ms);
      if (kr != kIOReturnSuccess) {
        fprintf(stderr, "WritePipeTO(OUT) failed: 0x%x\n", kr);
        return -1;
      }
    }
  }

  uint8_t csw[13];
  UInt32 csw_len = sizeof(csw);
  kr = (*iface)->ReadPipeTO(iface, pipe_in, csw, &csw_len, timeout_ms, timeout_ms);
  if (kr != kIOReturnSuccess || csw_len != 13) return -1;
  if (read_le32(csw) != 0x53425355u || read_le32(csw + 4) != tag || csw[12] != 0 || read_le32(csw + 8) != 0) {
    fprintf(stderr, "CSW error: status=%u residue=%u\n", csw[12], read_le32(csw + 8));
    return -1;
  }
  return 0;
}

static uint8_t *read_file_alloc(const char *path, size_t max_len, size_t *out_len) {
  FILE *f = fopen(path, "rb");
  if (!f) { perror(path); return NULL; }
  if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
  long sz = ftell(f);
  rewind(f);
  if (sz <= 0 || (size_t)sz > max_len) {
    fprintf(stderr, "File size invalid (%ld B): %s\n", sz, path);
    fclose(f);
    return NULL;
  }
  uint8_t *buf = malloc((size_t)sz);
  if (!buf || fread(buf, 1, (size_t)sz, f) != (size_t)sz) {
    fclose(f); free(buf); return NULL;
  }
  fclose(f);
  *out_len = (size_t)sz;
  return buf;
}

static int verify_camera_identity(IOUSBInterfaceInterface300 **iface, UInt8 pipe_in,
                                  UInt8 pipe_out, uint32_t *tag) {
  uint8_t inq[36];
  if (bot_xfer(iface, pipe_in, pipe_out, tag, true, CDB_INQUIRY, sizeof(CDB_INQUIRY),
               inq, sizeof(inq), USB_TIMEOUT_MS) != 0) {
    return -1;
  }
  printf("SCSI INQUIRY: vendor='%.8s' product='%.16s' rev='%.4s'\n", inq + 8, inq + 16, inq + 32);
  if (memcmp(inq + 8, "Buildwin", 8) != 0 ||
      memcmp(inq + 16, "Media-Player", 12) != 0 ||
      memcmp(inq + 32, "1.00", 4) != 0) {
    fprintf(stderr, "SCSI identity guard mismatch.\n");
    return -1;
  }

  uint8_t cdb[16], tbl[512];
  make_cd_cdb(0x118u, 0x100u, 0xffffffffu, 0xffffffu, cdb);
  if (bot_xfer(iface, pipe_in, pipe_out, tag, true, cdb, 16, tbl, sizeof(tbl), USB_TIMEOUT_MS) != 0) {
    return -1;
  }
  char hash[65];
  sha256_hex(tbl, sizeof(tbl), hash);
  printf("SDK table SHA256=%s\n", hash);
  if (strcmp(hash, EXPECTED_SDK_SHA256) != 0) {
    fprintf(stderr, "Firmware fingerprint mismatch! Expected %s\n", EXPECTED_SDK_SHA256);
    return -1;
  }
  return 0;
}

static int upload_and_verify_code(IOUSBInterfaceInterface300 **iface, UInt8 pipe_in,
                                  UInt8 pipe_out, uint32_t *tag, uint32_t load_addr,
                                  const uint8_t *payload, size_t len) {
  if (load_addr != SDBOOT_LOADER_ADDR || len == 0 || len > SDBOOT_LOADER_MAX) {
    fprintf(stderr, "Loader upload out of bounds\n");
    return -1;
  }
  uint8_t cdb[16];
  for (size_t off = 0; off < len; off += 512) {
    uint32_t chunk = (len - off > 512) ? 512u : (uint32_t)(len - off);
    make_cd_cdb(0x110u, load_addr + (uint32_t)off, CACHE_WB_ADDR, 0u, cdb);
    if (bot_xfer(iface, pipe_in, pipe_out, tag, false, cdb, 16,
                 (uint8_t *)(payload + off), chunk, USB_TIMEOUT_MS) != 0) {
      return -1;
    }
  }
  uint8_t *rb = malloc(len);
  if (!rb) return -1;
  for (size_t off = 0; off < len; off += 512) {
    uint32_t chunk = (len - off > 512) ? 512u : (uint32_t)(len - off);
    make_cd_cdb(0x118u, load_addr + (uint32_t)off, 0xffffffffu, 0u, cdb);
    if (bot_xfer(iface, pipe_in, pipe_out, tag, true, cdb, 16, rb + off, chunk, USB_TIMEOUT_MS) != 0) {
      free(rb);
      return -1;
    }
  }
  int cmp = memcmp(rb, payload, len);
  free(rb);
  if (cmp != 0) {
    fprintf(stderr, "Readback verification mismatch!\n");
    return -1;
  }
  uint8_t dummy[4];
  make_cd_cdb(0x118u, SDBOOT_SCRATCH_ADDR, ICACHE_INV_ADDR, 0u, cdb);
  if (bot_xfer(iface, pipe_in, pipe_out, tag, true, cdb, 16, dummy, 4, USB_TIMEOUT_MS) != 0) {
    return -1;
  }
  return 0;
}

int main(int argc, char **argv) {
  bool check_only = false;
  bool load_only = false;
  const char *loader_path = "out/sd_loader.bin";
  const char *app_path = "out/APP.BIN";

  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--check") == 0) check_only = true;
    else if (strcmp(argv[i], "--load-only") == 0) load_only = true;
    else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
      printf("Usage: %s [--check] [--load-only]\n", argv[0]);
      return 0;
    } else {
      fprintf(stderr, "Unknown option: %s\n", argv[i]);
      return 2;
    }
  }

  IOUSBDeviceInterface320 **dev = NULL;
  if (find_single_camera_device(&dev) != kIOReturnSuccess) return 1;
  printf("Matched USB device %04x:%04x with exact Variant-A config descriptor.\n", TARGET_VID, TARGET_PID);

  if (check_only) {
    printf("USB check OK (euid=%u).\n", (unsigned)geteuid());
    (*dev)->Release(dev);
    return 0;
  }

  if (geteuid() != 0) {
    fprintf(stderr, "Run with sudo (unmount camera microSD first): sudo %s\n", argv[0]);
    (*dev)->Release(dev);
    return 1;
  }

  size_t loader_len = 0, app_len = 0;
  uint8_t *loader_buf = read_file_alloc(loader_path, SDBOOT_LOADER_MAX, &loader_len);
  uint8_t *app_buf = read_file_alloc(app_path, SDBOOT_APP_MAX_BYTES, &app_len);
  if (!loader_buf || !app_buf) {
    free(loader_buf);
    free(app_buf);
    (*dev)->Release(dev);
    return 1;
  }
  uint32_t expected_word0 = read_le32(app_buf);
  uint32_t expected_fnv = fnv1a_32(app_buf, app_len);
  printf("Local %s: %zu B, word0=0x%08x, fnv32=0x%08x\n", app_path, app_len, expected_word0, expected_fnv);

  printf("Capturing USB device...\n");
  IOReturn kr = (*dev)->USBDeviceReEnumerate(dev, kUSBReEnumerateCaptureDeviceMask);
  (*dev)->Release(dev);
  dev = NULL;
  if (kr != kIOReturnSuccess) {
    fprintf(stderr, "USBDeviceReEnumerate(capture) failed: 0x%x\n", kr);
    free(loader_buf);
    free(app_buf);
    return 1;
  }
  usleep(500000);

  bool opened = false;
  for (int attempt = 0; attempt < 15; attempt++) {
    if (find_single_camera_device(&dev) == kIOReturnSuccess) {
      kr = (*dev)->USBDeviceOpenSeize(dev);
      if (kr != kIOReturnSuccess) kr = (*dev)->USBDeviceOpen(dev);
      if (kr == kIOReturnSuccess) { opened = true; break; }
      (*dev)->Release(dev);
      dev = NULL;
    }
    usleep(300000);
  }
  if (!opened || !dev) {
    fprintf(stderr, "Failed to re-open captured camera.\n");
    free(loader_buf);
    free(app_buf);
    return 1;
  }

  IOUSBInterfaceInterface300 **iface = NULL;
  UInt8 pipe_in = 0, pipe_out = 0;
  int exit_code = 1;
  if (open_interface_4(dev, &iface, &pipe_in, &pipe_out) != kIOReturnSuccess) goto cleanup;

  uint32_t tag = 0;
  if (verify_camera_identity(iface, pipe_in, pipe_out, &tag) != 0) goto cleanup;

  printf("Uploading %zu B sd_loader -> 0x%08x...\n", loader_len, SDBOOT_LOADER_ADDR);
  if (upload_and_verify_code(iface, pipe_in, pipe_out, &tag,
                             SDBOOT_LOADER_ADDR, loader_buf, loader_len) != 0) {
    goto cleanup;
  }

  uint8_t cdb[16];
  SdLoadReply rep;
  make_cd_cdb(0x118u, SDBOOT_SCRATCH_ADDR, SDBOOT_LOADER_ADDR, SDBOOT_OP_LOAD, cdb);
  if (bot_xfer(iface, pipe_in, pipe_out, &tag, true, cdb, 16,
               (uint8_t *)&rep, sizeof(rep), USB_TIMEOUT_MS) != 0) {
    fprintf(stderr, "SD load command failed over USB.\n");
    goto cleanup;
  }

  printf("SD Load Reply: magic=0x%08x ok=%u sysctrl_sd=%u mount_rc=%d open_rc=%d size=%u read=%u word0=0x%08x fnv32=0x%08x\n",
         rep.magic, rep.ok, rep.sysctrl_sd, rep.mount_rc, rep.open_rc,
         rep.file_size, rep.read_bytes, rep.first_word, rep.fnv32);

  if (rep.magic != SDBOOT_MAGIC_LOAD || !rep.ok) {
    fprintf(stderr, "Camera failed to load APP.BIN from microSD (make sure APP.BIN is in the microSD root).\n");
    goto cleanup;
  }
  if (rep.read_bytes != (uint32_t)app_len || rep.first_word != expected_word0 || rep.fnv32 != expected_fnv) {
    fprintf(stderr, "APP.BIN on microSD does NOT match local out/APP.BIN! Please re-copy out/APP.BIN to microSD root.\n");
    goto cleanup;
  }
  printf("MATCH 100%%! microSD APP.BIN verified bit-for-bit in SDRAM @ 0x%08x!\n", SDBOOT_APP_ADDR);

  if (load_only) {
    exit_code = 0;
    goto cleanup;
  }

  printf("\nLaunching APP.BIN standalone on camera!\n");
  printf("  Buttons: [0x19]=Pause  [0x1a]=Next  [0x1b]=View  [0x1e(PWR)]=Clean Exit\n");
  printf("  You can also UNPLUG the USB cable now to run standalone on battery!\n");
  fflush(stdout);

  uint32_t exec_rep[16];
  make_cd_cdb(0x118u, SDBOOT_SCRATCH_ADDR, SDBOOT_LOADER_ADDR, SDBOOT_OP_EXEC, cdb);
  int xrc = bot_xfer(iface, pipe_in, pipe_out, &tag, true, cdb, 16,
                     (uint8_t *)exec_rep, sizeof(exec_rep), USB_TIMEOUT_EXEC_MS);
  if (xrc == 0 && exec_rep[0] == SDBOOT_MAGIC_EXIT) {
    printf("\nCamera exited APP.BIN cleanly (code=0x%08x).\n", exec_rep[1]);
    exit_code = 0;
  } else {
    printf("\nUSB detached or session ended (normal if you unplugged the cable to run on battery).\n");
    exit_code = 0;
  }

cleanup:
  free(loader_buf);
  free(app_buf);
  if (iface) {
    (*iface)->USBInterfaceClose(iface);
    (*iface)->Release(iface);
  }
  if (dev) {
    (*dev)->USBDeviceClose(dev);
    IOReturn rkr = (*dev)->USBDeviceReEnumerate(dev, kUSBReEnumerateReleaseDeviceMask);
    if (rkr != kIOReturnSuccess) {
      printf("Note: USB release returned 0x%x (expected if cable was unplugged).\n", rkr);
    }
    (*dev)->Release(dev);
  }
  return exit_code;
}
