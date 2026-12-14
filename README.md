# actioncam-sdboot — microSD Cold Boot, Launcher & Homebrew Suite for Buildwin AX3295B Action Camera

Standalone **microSD (`APP.BIN` + `/APPS/*.BIN`) bootloader, self-relocating menu launcher, hardware diagnostics, Pyxel MML chiptune player, and 34 FPS fixed-point WAD 2.5D engine** for a **Buildwin AX3295B** generic action camera (`VID:PID 0x0219:0x3280`, firmware `32895B_CAR_V100` / `D600D_25B_V1`).

[日本語版 README はこちら (README.ja.md)](README.ja.md)

---

## Highlights & Real-Hardware Benchmarks (`D600D_25B_V1`)

All components below were built and verified on real AX3295B hardware (`SDK table SHA-256 8534c6ef3a0c8065602e32e682093171ded07d32ecedef8b08e1ffeebe391b44`, Puya `P25Q80H` 1 MiB SPI NOR Flash, `ILI9225G` `162×132` 256-color LCD):

- **1-Button Cold Boot + Seamless Dual-Boot**: Press Power once without PC/USB to cold-boot into the microSD launcher (`APP.BIN`). Exiting back to `[STOCK CAMERA]` or pressing Power returns directly to stock camera firmware (`0x02000554`).
- **USB Mass Storage Auto-Bypass (`SysCtrl.usb == 2`)**: Plugging the camera into your Mac/PC mounts the microSD card directly so you can drop in new `/APPS/*.BIN` payloads; adding or replacing apps only changes the microSD card and never writes SPI Flash again.
- **Minimal 463-Byte Flash Patch (`step2_coldboot_patch/`)**: Leaves `BLDR` (`SPI[0x0000..0x01ff]`) **0 bytes changed**, runs the stock `DestBin.bin` updater first so your own backup can be written back the same way, and fits inside an unreferenced debug function cave (`ax32xx_mjpB_dump()`).
- **`FD3D.BIN` (2.5D WAD Explorer + `11025 Hz` Audio)**: Original MIT C99 zero-float 2.5D BSP WAD explorer (no Doom source code included) supporting **`freedm.wad` (`MAP01`)**, `freedoom1.wad` (`E1M1`), and compatible IWADs (`162×132` native `PLAYPAL`, perspective-correct texture mapping, distance `COLORMAP` shading, sliding collision — **34 FPS** video-only benchmarked on battery). Now also mixes **Pyxel MML BGM** (builtin or `/SONG.PMML`) + **WAD DMX `DS*` SFX** (`DSOOF`, `DSPISTOL`, `DSITEMUP`) over the onboard speaker DAC (`IRQ 6`).
- **`SYSINFO.BIN` Live Hardware Telemetry**: Verified exact hardware readout on our unit: `SOC: AX3295B 2MB`, `SPI: 856014 P25Q80H`, `GSENS: NONE` (no G-sensor populated on PCB), `CMOS: 640x480 OK` (`SP0A19`), `BAT: 3942mV` (`A11=247`, `A9=603`), plus live 12-channel ADC monitor.
- **`MML.BIN`**: Battery-standalone Pyxel MML chiptune synth + `162×132` visualizer using the onboard speaker DAC (`IRQ 6`), with 2 original MIT demo tracks and optional `/SONG.PMML` support, reused from [`actioncam-pyxel-mml`](https://github.com/harukaappscreate/actioncam-pyxel-mml).

### Real-Hardware Test Matrix

| Check | Result | Notes |
|---|---|---|
| Step 1: Volatile SDRAM `APP.BIN` test + USB unplug battery run | **PASS** | Verified bit-for-bit in SDRAM before touching Flash |
| Step 2: 1-Button cold boot (`APP.BIN` launcher on battery) | **PASS** | Cold-boots straight into `/APP.BIN` |
| Step 2: Dual-boot (`[STOCK CAMERA]` / `Power 0x1e` → Stock Camera) | **PASS** | Clean return to `0x02000554` |
| Step 2: microSD removed + Power ON → Stock Camera | **PASS** | Unmodified stock camera behavior |
| Step 2: USB host auto-bypass (`SysCtrl.usb == 2`) | **PASS** | Mounts microSD over USB immediately |
| Step 2: Holding OK/Shutter (`0x19`) before pressing Power | **Quirk** | Hardware inhibits power-on when `0x19` is held before Power; exit via launcher/Power or remove microSD for stock mode |
| `APPS/SYSINFO.BIN` live hardware probe | **PASS** | Confirmed `SPI 856014`, `GSENS: NONE`, `CMOS 640x480 OK`, `BAT 3942mV` |
| `APPS/FD3D.BIN` with `freedm.wad` (`MAP01`) | **PASS** | **34 FPS** live on battery with 4-button exploration |
| `APPS/MML.BIN` standalone speaker DAC playback | **PASS** | Smooth `IRQ 6` playback + `162×132` visualizer |

---

## Repository Layout

```text
.
├── common/
│   ├── hw_d600d.h               # Verified AX3295B D600D_25B_V1 ROM/SDK/FatFs/peripheral addresses
│   ├── sdboot_proto.h           # SDRAM memory map & Step-1 USB 0xCD loader protocol
│   └── gfx_162x132.{c,h}        # Shared 162x132 rotated OSD renderer, 5x7 font, ADC/key/battery helpers
├── step1_ram_loader/
│   ├── link_loader.ld           # Step 1 SDRAM test loader linker script (0x021d8000)
│   ├── sd_loader.c              # FatFs microSD -> SDRAM loader
│   └── sdboot_host.c            # macOS IOKit USB host tool (RAM-only test, no flash writes)
├── step2_coldboot_patch/
│   ├── link_hook.ld             # Cold-boot hook linker script (0x020278f0, asserts zero .data/.bss)
│   ├── sd_hook.c                # 504 B hook (DestBin first -> USB/SD/key guards -> APP.BIN -> return)
│   ├── make_destbin.py          # Patches verified 1 MiB SPI backup -> DestBin.bin (463 B diff)
│   └── verify_destbin.py        # Verifies diff boundaries & disassembles sd_hook in DestBin.bin
├── launcher/
│   ├── boot_stub.S              # 140 B self-relocating tail-jump stub (0x02140000 -> 0x021d8000)
│   ├── link_stub.ld / link_launcher.ld
│   ├── launcher.c               # /APPS/*.BIN browser supporting raw apps & 'AXAP' relocated apps
│   └── pack_launcher.py         # Packs stub + launcher_main.bin into APP.BIN (6,916 B)
├── apps/
│   ├── fd3d/                    # Original MIT 2.5D BSP WAD explorer (FD3D.BIN + host_preview)
│   ├── sysinfo/                 # Hardware probe & 12-ch ADC monitor (SYSINFO.BIN)
│   └── mml/                     # Standalone Pyxel MML synth + 2 original MIT demo tracks (MML.BIN)
├── host/
│   └── dump_spi_ax32xx.c        # Strictly read-only 2-pass SHA-256 SPI Flash backup tool
├── toolchain/                   # macOS ARM64 or1kle-elf (or1knd) GCC cross-compiler build scripts
├── Makefile
├── LICENSE                      # MIT (haruka_apps)
├── THIRD_PARTY_NOTICES.md
└── README.md / README.ja.md
```

---

## Memory Map & App Contract

`boot_stub.S` relocates the launcher from `0x02140000` to `0x021d8000` via a true tail-jump (`l.jr r11`, preserving `r9` and `sp`). Once the launcher is running:

- **`0x020e0000..0x021bffff` (`896 KiB`)** is free for child apps (`0x021d8000..0x021f6000` holds the resident launcher).
- **Raw flat `.BIN` apps** in `/APPS/*.BIN`: linked and entered at `0x02140000`, up to `512 KiB` (`0x02140000..0x021bffff`), return `uint32_t` to cleanly re-enter the launcher.
- **`'AXAP'` headered apps**: 16-byte prefix (`'AXAP'`, `load_addr`, `entry_addr`, `payload_size`) allows loading anywhere inside `0x020e0000..0x021bffff`.
- **Architecture**: `or1knd` (32-bit little-endian OpenRISC, **no branch delay slots**, `-mhard-div -mhard-mul`, no FPU).
- **OSD Transparency Key**: Hardware OSD layer 0 treats palette index `0xf9` as transparent — remap `0xf9` when loading custom 256-color palettes.

---

## Build & Setup (macOS Apple Silicon)

### 1. Build Toolchain & All Binaries

```sh
./toolchain/download_sources.sh
./toolchain/build_or1kle.sh
make all
```

> Or reuse an existing `or1kle-elf` toolchain: `make OR1K_DIR=/path/to/or1kle all`

Outputs in `out/`:
- `out/APP.BIN` (`6,916 B` launcher)
- `out/APPS/FD3D.BIN` (about 52 KB 2.5D WAD explorer + MML BGM / WAD SFX)
- `out/APPS/SYSINFO.BIN` (hardware diagnostics)
- `out/APPS/MML.BIN` (`31,432 B` MML synth)
- `out/sd_loader.bin`, `out/sd_hook.bin` (`504 B`), `out/sdboot_host`, `out/dump_spi_ax32xx`, `out/fd3d_host_preview`

*(Optional)* Test `fd3d_host_preview` on macOS (ASan/UBSan) with your own local WAD:

```sh
make TEST_WAD=/path/to/freedm.wad test
```

### 2. Back Up Your Camera's SPI NOR Flash First (Required Before Step 1/2)

Connect the camera in USB Mass Storage mode (`0219:3280`) and unmount any mounted microSD volume first (`diskutil unmountDisk /dev/diskN`):

```sh
sudo ./out/dump_spi_ax32xx
# Saves 2-pass SHA-256 verified 1 MiB backup to backup/spi_flash_backup.bin
```

### 3. Generate, Verify & Flash `DestBin.bin` (One-Time Setup)

> **Warning — Read Carefully Before Flashing SPI Flash**:
> Writing SPI NOR Flash is **never 0% risk**. Although `BLDR` (`0x0000..0x01ff`) is untouched and the firmware updater writes `512..EOF` before `0..511` followed by a full readback verify, **losing battery power mid-erase/write (~10 seconds)** can leave the camera unbootable without external SPI programming or Mask ROM (`0x1908:0x3319`) recovery.
>
> Only proceed if your **firmware SDK table SHA-256 (`8534c6ef...`)** and **SPI backup SHA-256 (`8858820c...`)** match `verify_destbin.py` exactly, with a **fully charged battery**.
>
> The patch was made and tested on **one camera only**. The backup SHA-256 covers the whole 1 MiB flash, so a backup from another camera (even the same model and firmware) will most likely not match. **If it does not match, stop here** — do not edit the expected hash to force it.
>
> After flashing, **delete `DestBin.bin` from the microSD card** before the next boot. If it is left there, the stock updater rewrites the flash on every boot.

```sh
make SPI_BACKUP=backup/spi_flash_backup.bin destbin
```

One-time flashing steps:
1. Verify `verify_destbin.py` prints `ALL VERIFICATIONS PASSED!` (`463 / 1048576` bytes changed, `BLDR` untouched).
2. Copy `out/DestBin.bin` and `out/APP.BIN` to the FAT32 microSD root.
3. Insert microSD and power ON. Wait while the `DestBin.bin` progress bar runs `0% → 100%` and the camera **powers OFF automatically**.
4. **IMPORTANT**: Remove the microSD card and **delete `DestBin.bin`** on your Mac/PC before booting again — the stock updater does **not** auto-delete `DestBin.bin`.

### 4. Populate microSD & Run (No Further Flash Writes)

Copy onto your FAT32 microSD card:

```text
/APP.BIN                 <- out/APP.BIN
/APPS/FD3D.BIN           <- out/APPS/FD3D.BIN
/APPS/SYSINFO.BIN        <- out/APPS/SYSINFO.BIN
/APPS/MML.BIN            <- out/APPS/MML.BIN
/freedm.wad              <- user-supplied Freedoom / FreeDM IWAD (for FD3D.BIN)
```

*(Note: Compatible WADs searched by `FD3D.BIN` in order: `FREEDOOM.WAD`, `FREEDO~1.WAD`, `FREEDM.WAD`, `FREEDOM2.WAD`, `FREEDO~2.WAD`, `DOOM1.WAD`, `DOOM.WAD`. Because camera FatFs uses 8.3 names, `freedoom1.wad` placed on FAT32 becomes `FREEDO~1.WAD` automatically, or rename it to `FREEDOOM.WAD`.)*

### Controls

| Screen | `OK` (`0x19`) | `+` (`0x1a`) | `-` (`0x1b`) | `Power` (`0x1e`) |
|---|---|---|---|---|
| **Launcher (`APP.BIN`)** | Launch selected app | Next item | Previous item | Boot stock camera |
| **`FD3D.BIN`** | Move forward (hold) / SFX (tap) | Turn right (hold) | Turn left (hold) | Back to launcher |
| **`SYSINFO.BIN`** | Re-run HW probe | Toggle Page 1/2 | Toggle Page 1/2 | Back to launcher |
| **`MML.BIN`** | Play / Pause | Next track | Toggle view | Back to launcher |

### Factory Restore

Copy your original untouched `backup/spi_flash_backup.bin` to the microSD root as `DestBin.bin`, power ON until it flashes and turns OFF automatically, then delete `DestBin.bin` from the microSD card.

---

## Safety Notice

- **Unofficial project.** Not affiliated with or endorsed by Buildwin or any camera vendor/retailer.
- **Not an official Pyxel project.** Not affiliated with Pyxel (kitao/pyxel) or its author.
- **No warranty, use at your own risk.** Step 2 rewrites the camera's SPI Flash. A power loss or a mismatch can leave the camera unbootable; recovery may need an external SPI programmer.
- Tested on a single camera (`D600D_25B_V1`, SDK table SHA-256 `8534c6ef...`). Step 1 runs only in RAM and is the safe way to try things first.
- Camera firmware, flash backups, `DestBin.bin`, WAD files and music files are not included (excluded by `.gitignore`).

## License

MIT License — `Copyright (c) 2026 haruka_apps` (see [LICENSE](LICENSE) and [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)).
