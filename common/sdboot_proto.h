#ifndef SDBOOT_PROTO_H
#define SDBOOT_PROTO_H

#include <stdint.h>

#define SDBOOT_LOADER_ADDR    0x021d8000u
#define SDBOOT_LOADER_MAX     0x00008000u /* 32 KiB */
#define SDBOOT_APP_ADDR       0x02140000u
#define SDBOOT_APP_MAX_BYTES  0x00040000u /* 256 KiB binary limit inside 384 KiB window */
#define SDBOOT_DAC_RING_ADDR  0x021c0000u /* 8x4KB slots + 4KB silence = 36 KiB */
#define SDBOOT_PMML_BUF_ADDR  0x020e0000u /* 384 KiB optional SONG.PMML buffer */
#define SDBOOT_PMML_BUF_CAP   (384u * 1024u)
#define SDBOOT_SCRATCH_ADDR   0x021fa000u

#define SDBOOT_OP_LOAD        0u
#define SDBOOT_OP_EXEC        1u

#define SDBOOT_MAGIC_LOAD     0x53444C44u /* 'SDLD' */
#define SDBOOT_MAGIC_EXIT     0x45584954u /* 'EXIT' */

typedef struct {
  uint32_t magic;
  uint32_t ok;
  int32_t  mount_rc;
  int32_t  open_rc;
  uint32_t file_size;
  uint32_t read_bytes;
  uint32_t first_word;
  uint32_t fnv32;
  uint32_t sysctrl_sd;
  uint32_t reserved[7];
} SdLoadReply;

typedef char sdboot_chk_reply[(sizeof(SdLoadReply) == 64) ? 1 : -1];

#endif /* SDBOOT_PROTO_H */
