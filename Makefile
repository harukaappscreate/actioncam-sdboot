CC_HOST ?= clang
CFLAGS_HOST = -O2 -Wall -Wextra -Werror -std=c99
CFLAGS_HOST_SAN = -O2 -Wall -Wextra -Werror -fsanitize=address,undefined -std=c99
LDFLAGS_USB = -framework IOKit -framework CoreFoundation

OR1K_DIR ?= $(CURDIR)/toolchain/or1kle
OR1K_PREFIX ?= $(OR1K_DIR)/bin/or1kle-elf-
CC_OR1K = $(OR1K_PREFIX)gcc
OBJCOPY_OR1K = $(OR1K_PREFIX)objcopy
SIZE_OR1K = $(OR1K_PREFIX)size
CFLAGS_OR1K = -B$(OR1K_DIR)/or1k-elf/bin/ -O2 -fno-pic -fno-builtin -fno-tree-loop-distribute-patterns -mhard-div -mhard-mul -ffreestanding -nostdlib -Wall -Wextra -Werror -std=c99

SPI_BACKUP ?= backup/spi_flash_backup.bin
TEST_WAD ?= freedm.wad

MML_CORE_DIR = apps/mml/core
MML_CORE_SRCS = $(MML_CORE_DIR)/pyxel_mml.c $(MML_CORE_DIR)/ui_162x132.c

.PHONY: all destbin test clean

all: \
	out/APP.BIN \
	out/APPS/FD3D.BIN \
	out/APPS/MML.BIN \
	out/APPS/SYSINFO.BIN \
	out/sd_loader.bin \
	out/sd_hook.bin \
	out/sdboot_host \
	out/dump_spi_ax32xx \
	out/fd3d_host_preview

out/sd_loader.elf: step1_ram_loader/sd_loader.c common/hw_d600d.h common/sdboot_proto.h step1_ram_loader/link_loader.ld
	@mkdir -p out
	$(CC_OR1K) $(CFLAGS_OR1K) -Icommon -T step1_ram_loader/link_loader.ld step1_ram_loader/sd_loader.c -o $@

out/sd_loader.bin: out/sd_loader.elf
	$(OBJCOPY_OR1K) -O binary $< $@
	$(SIZE_OR1K) $<

out/sd_hook.elf: step2_coldboot_patch/sd_hook.c common/hw_d600d.h step2_coldboot_patch/link_hook.ld
	@mkdir -p out
	$(CC_OR1K) $(CFLAGS_OR1K) -Icommon -T step2_coldboot_patch/link_hook.ld step2_coldboot_patch/sd_hook.c -o $@

out/sd_hook.bin: out/sd_hook.elf
	$(OBJCOPY_OR1K) -O binary $< $@
	$(SIZE_OR1K) $<

out/boot_stub.elf: launcher/boot_stub.S launcher/link_stub.ld
	@mkdir -p out
	$(CC_OR1K) $(CFLAGS_OR1K) -T launcher/link_stub.ld launcher/boot_stub.S -o $@

out/boot_stub.bin: out/boot_stub.elf
	$(OBJCOPY_OR1K) -O binary $< $@
	$(SIZE_OR1K) $<

out/launcher_main.elf: launcher/launcher.c common/gfx_162x132.c common/gfx_162x132.h common/hw_d600d.h launcher/link_launcher.ld
	@mkdir -p out
	$(CC_OR1K) $(CFLAGS_OR1K) -Icommon -T launcher/link_launcher.ld launcher/launcher.c common/gfx_162x132.c -lgcc -o $@

out/launcher_main.bin: out/launcher_main.elf
	$(OBJCOPY_OR1K) -O binary $< $@
	$(SIZE_OR1K) $<

out/APP.BIN: out/boot_stub.bin out/launcher_main.bin launcher/pack_launcher.py
	python3 launcher/pack_launcher.py --stub out/boot_stub.bin --main out/launcher_main.bin --out $@

out/fd3d_cam.elf: apps/fd3d/fd3d_cam.c apps/fd3d/wad3d_core.c apps/fd3d/wad3d_core.h common/gfx_162x132.c common/gfx_162x132.h common/hw_d600d.h apps/fd3d/link_fd3d.ld $(MML_CORE_DIR)/pyxel_mml.c $(MML_CORE_DIR)/pyxel_mml.h $(MML_CORE_DIR)/songs_builtin.h
	@mkdir -p out/APPS
	$(CC_OR1K) $(CFLAGS_OR1K) -Icommon -Iapps/fd3d -I$(MML_CORE_DIR) -T apps/fd3d/link_fd3d.ld apps/fd3d/fd3d_cam.c apps/fd3d/wad3d_core.c $(MML_CORE_DIR)/pyxel_mml.c common/gfx_162x132.c -lgcc -o $@

out/APPS/FD3D.BIN: out/fd3d_cam.elf
	@mkdir -p out/APPS
	$(OBJCOPY_OR1K) -O binary $< $@
	$(SIZE_OR1K) $<

out/sysinfo_app.elf: apps/sysinfo/sysinfo_app.c common/gfx_162x132.c common/gfx_162x132.h common/hw_d600d.h apps/sysinfo/link_sysinfo.ld
	@mkdir -p out/APPS
	$(CC_OR1K) $(CFLAGS_OR1K) -Icommon -T apps/sysinfo/link_sysinfo.ld apps/sysinfo/sysinfo_app.c common/gfx_162x132.c -lgcc -o $@

out/APPS/SYSINFO.BIN: out/sysinfo_app.elf
	@mkdir -p out/APPS
	$(OBJCOPY_OR1K) -O binary $< $@
	$(SIZE_OR1K) $<

out/mml_app.elf: apps/mml/app_standalone.c common/hw_d600d.h common/sdboot_proto.h apps/mml/link_app.ld $(MML_CORE_SRCS) $(MML_CORE_DIR)/ui_162x132.h $(MML_CORE_DIR)/pyxel_mml.h $(MML_CORE_DIR)/songs_builtin.h
	@mkdir -p out/APPS
	$(CC_OR1K) $(CFLAGS_OR1K) -Icommon -I$(MML_CORE_DIR) -T apps/mml/link_app.ld apps/mml/app_standalone.c $(MML_CORE_SRCS) -lgcc -o $@

out/APPS/MML.BIN: out/mml_app.elf
	@mkdir -p out/APPS
	$(OBJCOPY_OR1K) -O binary $< $@
	$(SIZE_OR1K) $<

out/sdboot_host: step1_ram_loader/sdboot_host.c common/sdboot_proto.h
	@mkdir -p out
	$(CC_HOST) $(CFLAGS_HOST) -Icommon step1_ram_loader/sdboot_host.c $(LDFLAGS_USB) -o $@

out/dump_spi_ax32xx: host/dump_spi_ax32xx.c
	@mkdir -p out
	$(CC_HOST) $(CFLAGS_HOST) host/dump_spi_ax32xx.c $(LDFLAGS_USB) -o $@

out/fd3d_host_preview: apps/fd3d/host_preview.c apps/fd3d/wad3d_core.c apps/fd3d/wad3d_core.h
	@mkdir -p out
	$(CC_HOST) $(CFLAGS_HOST_SAN) -Iapps/fd3d apps/fd3d/host_preview.c apps/fd3d/wad3d_core.c -o $@

destbin: out/sd_hook.bin step2_coldboot_patch/make_destbin.py step2_coldboot_patch/verify_destbin.py
	python3 step2_coldboot_patch/make_destbin.py --backup "$(SPI_BACKUP)" --hook out/sd_hook.bin --out out/DestBin.bin
	python3 step2_coldboot_patch/verify_destbin.py --backup "$(SPI_BACKUP)" --hook out/sd_hook.bin --destbin out/DestBin.bin

test: out/fd3d_host_preview
	./out/fd3d_host_preview "$(TEST_WAD)"

clean:
	rm -rf out
