#!/usr/bin/env python3
"""Independently verify DestBin.bin against stock spi_flash_backup.bin and disassemble the hook."""

import argparse
import hashlib
import struct

EXPECTED_SPI_SIZE = 1048576
EXPECTED_SPI_SHA256 = "8858820c68c323be3c2d89156815d1fc9c30002e90745f2e44b6011b9129888c"

SPI_TO_RAM_BIAS = 0x02000000 - 0x00002400
PATCH_CALL_SPI_OFF = 0x002950
CAVE_SPI_OFF = 0x029CF0
CAVE_RAM_ADDR = CAVE_SPI_OFF + SPI_TO_RAM_BIAS  # 0x020278f0
CAVE_MAX_BYTES = 1076


def s16(x: int) -> int:
    return x - 0x10000 if (x & 0x8000) else x


def s26(x: int) -> int:
    return x - 0x04000000 if (x & 0x02000000) else x


def disasm_insn(pc: int, w: int) -> str:
    op = (w >> 26) & 0x3F
    rD = (w >> 21) & 0x1F
    rA = (w >> 16) & 0x1F
    rB = (w >> 11) & 0x1F
    imm16 = w & 0xFFFF
    simm16 = s16(imm16)
    n26 = s26(w & 0x03FFFFFF)
    if op == 0x00:
        return f"l.j 0x{(pc + n26 * 4) & 0xFFFFFFFF:08x}"
    if op == 0x01:
        return f"l.jal 0x{(pc + n26 * 4) & 0xFFFFFFFF:08x}"
    if op == 0x03:
        return f"l.bnf 0x{(pc + n26 * 4) & 0xFFFFFFFF:08x}"
    if op == 0x04:
        return f"l.bf 0x{(pc + n26 * 4) & 0xFFFFFFFF:08x}"
    if op == 0x05:
        return f"l.nop 0x{imm16:x}"
    if op == 0x06:
        if (w >> 16) & 1:
            return f"l.macrc r{rD}"
        return f"l.movhi r{rD}, 0x{imm16:04x}"
    if op == 0x09:
        return "l.rfe"
    if op == 0x11:
        return f"l.jr r{rB}"
    if op == 0x12:
        return f"l.jalr r{rB}"
    if op == 0x15:
        return "l.nop"
    if op in (0x21, 0x22, 0x23, 0x24, 0x25, 0x26):
        nm = {0x21: "l.lwz", 0x22: "l.lws", 0x23: "l.lbz", 0x24: "l.lbs", 0x25: "l.lhz", 0x26: "l.lhs"}[op]
        return f"{nm} r{rD}, {simm16}(r{rA})"
    if op == 0x27:
        return f"l.addi r{rD}, r{rA}, {simm16}"
    if op == 0x29:
        return f"l.andi r{rD}, r{rA}, 0x{imm16:04x}"
    if op == 0x2A:
        return f"l.ori r{rD}, r{rA}, 0x{imm16:04x}"
    if op == 0x2B:
        return f"l.xori r{rD}, r{rA}, 0x{imm16:04x}"
    if op == 0x2C:
        return f"l.muli r{rD}, r{rA}, {simm16}"
    if op == 0x2D:
        return f"l.mfspr r{rD}, r{rA}, 0x{imm16:04x}"
    if op == 0x2E:
        nm = ["l.slli", "l.srli", "l.srai", "l.rori"][(w >> 6) & 3]
        return f"{nm} r{rD}, r{rA}, {w & 0x3F}"
    if op == 0x2F:
        cnames = {0: "eq", 1: "ne", 2: "gtu", 3: "geu", 4: "ltu", 5: "leu", 0xA: "gts", 0xB: "ges", 0xC: "lts", 0xD: "les"}
        return f"l.sf{cnames.get(rD, hex(rD))}i r{rA}, {simm16}"
    if op == 0x30:
        sp = (rD << 11) | (w & 0x7FF)
        return f"l.mtspr r{rA}, r{rB}, 0x{sp:04x}"
    if op in (0x35, 0x36, 0x37):
        off = s16((rD << 11) | (w & 0x7FF))
        nm = {0x35: "l.sw", 0x36: "l.sb", 0x37: "l.sh"}[op]
        return f"{nm} {off}(r{rA}), r{rB}"
    if op == 0x38:
        op2 = (w & 0xF) | (((w >> 6) & 0xF) << 4)
        alu = {
            0x00: "l.add", 0x02: "l.sub", 0x03: "l.and", 0x04: "l.or", 0x05: "l.xor",
            0x08: "l.sll", 0x48: "l.srl", 0x88: "l.sra", 0x0C: "l.exths", 0x4C: "l.extbs",
            0x0D: "l.exthz", 0x4D: "l.extbz", 0x0E: "l.cmov", 0x0F: "l.ff1", 0xC6: "l.mul",
            0xC9: "l.div", 0xCA: "l.divu", 0xCB: "l.mulu",
        }
        return f"{alu.get(op2, f'alu_{op2:#x}')} r{rD}, r{rA}, r{rB}"
    if op == 0x39:
        cnames = {0: "eq", 1: "ne", 2: "gtu", 3: "geu", 4: "ltu", 0x5: "leu", 0xA: "gts", 0xB: "ges", 0xC: "lts", 0xD: "les"}
        return f"l.sf{cnames.get(rD, hex(rD))} r{rA}, r{rB}"
    return f".word 0x{w:08x}"


def main() -> int:
    ap = argparse.ArgumentParser(description="Verify DestBin.bin patch boundaries and disassemble sd_hook.")
    ap.add_argument("--backup", required=True, help="Path to verified 1 MiB stock spi_flash_backup.bin")
    ap.add_argument("--hook", required=True, help="Path to compiled sd_hook.bin")
    ap.add_argument("--destbin", required=True, help="Path to generated DestBin.bin")
    args = ap.parse_args()

    with open(args.backup, "rb") as f:
        orig = f.read()
    with open(args.hook, "rb") as f:
        hook = f.read()
    with open(args.destbin, "rb") as f:
        dest = f.read()

    assert len(orig) == EXPECTED_SPI_SIZE
    assert hashlib.sha256(orig).hexdigest() == EXPECTED_SPI_SHA256
    assert len(dest) == EXPECTED_SPI_SIZE, f"DestBin size mismatch: {len(dest)}"
    assert 0 < len(hook) <= CAVE_MAX_BYTES and len(hook) % 4 == 0

    assert orig[0x000000:0x000200] == dest[0x000000:0x000200], "BLDR modified!"
    assert orig[0x000200:0x002400] == dest[0x000200:0x002400], "SRAM boot block modified!"

    bad_offs = []
    for i in range(EXPECTED_SPI_SIZE):
        if orig[i] != dest[i]:
            in_call = PATCH_CALL_SPI_OFF <= i < PATCH_CALL_SPI_OFF + 4
            in_cave = CAVE_SPI_OFF <= i < CAVE_SPI_OFF + len(hook)
            if not (in_call or in_cave):
                bad_offs.append(i)
    assert not bad_offs, f"Unexpected changes outside allowed regions: {[hex(x) for x in bad_offs[:10]]}"
    assert dest[CAVE_SPI_OFF : CAVE_SPI_OFF + len(hook)] == hook, "Hook bytes mismatch in DestBin!"

    print("=== Verified main() patch site (RAM 0x02000540..0x02000560) ===")
    hook_jal_seen = False
    for ram_pc in range(0x02000540, 0x02000560, 4):
        spi_off = ram_pc - SPI_TO_RAM_BIAS
        w = struct.unpack_from("<I", dest, spi_off)[0]
        s = disasm_insn(ram_pc, w)
        print(f"  0x{ram_pc:08x} (SPI 0x{spi_off:06x}): {w:08x}  {s}")
        if ram_pc == 0x02000550:
            assert s == f"l.jal 0x{CAVE_RAM_ADDR:08x}", f"Unexpected insn at 0x02000550: {s}"
            hook_jal_seen = True
    assert hook_jal_seen

    print(f"\n=== Disassembly of sd_hook in DestBin.bin (RAM 0x{CAVE_RAM_ADDR:08x}, {len(hook)} bytes) ===")
    assert b"APP.BIN\x00" in hook, "APP.BIN string missing from hook!"
    app_str_off = hook.index(b"APP.BIN\x00")
    print(f'  "APP.BIN\\0" located at RAM 0x{CAVE_RAM_ADDR + app_str_off:08x} (hook+0x{app_str_off:x})')

    calls = []
    jr_r9_count = 0
    saved_r9 = False
    restored_r9 = False
    saved_r2 = False
    restored_r2 = False
    writes_r2 = False
    regs: dict[int, int] = {}
    snapshots: dict[int, dict[int, int]] = {}

    code_limit = app_str_off & ~3
    for off in range(0, len(hook), 4):
        pc = CAVE_RAM_ADDR + off
        w = struct.unpack_from("<I", dest, CAVE_SPI_OFF + off)[0]
        if off >= code_limit:
            chunk = dest[CAVE_SPI_OFF + off : CAVE_SPI_OFF + off + 4]
            asc = "".join(chr(b) if 32 <= b < 127 else "." for b in chunk)
            print(f"  0x{pc:08x}: {w:08x}  .rodata  |{asc}|")
            continue

        if pc in snapshots:
            regs = {k: v for k, v in snapshots[pc].items()}

        s = disasm_insn(pc, w)
        op = (w >> 26) & 0x3F
        rD = (w >> 21) & 0x1F
        rA = (w >> 16) & 0x1F
        rB = (w >> 11) & 0x1F
        imm = w & 0xFFFF

        names = {
            0x020024F4: "HW_DESTBIN_UPGRADE",
            0x020295B0: "HW_ADC_READ",
            0x0204B58C: "HW_FS_MOUNT",
            0x0202E014: "HW_SD_INIT_A",
            0x0202DAA8: "HW_SD_INIT_B",
            0x0204B5F4: "HW_FS_OPEN",
            0x0204BCF8: "HW_FS_SIZE",
            0x0201CAD0: "HW_DCACHE_INV",
            0x0201D62C: "HW_WDT_CLEAR",
            0x0204B714: "HW_FS_READ",
            0x0204B69C: "HW_FS_CLOSE",
            0x0201CA54: "HW_DCACHE_WB",
            0x0201CA10: "HW_ICACHE_INV_ALL",
            0x02140000: "APP.BIN_ENTRY",
        }

        note = ""
        if op == 0x01:
            n26 = s26(w & 0x03FFFFFF)
            tgt = (pc + n26 * 4) & 0xFFFFFFFF
            calls.append((pc, tgt))
            if tgt in names:
                note = f"  ; {names[tgt]}"
        elif op == 0x12:
            tgt = regs.get(rB)
            calls.append((pc, tgt))
            if tgt is not None:
                note = f"  ; -> 0x{tgt:08x}"
                if tgt in names:
                    note += f" ({names[tgt]})"
        elif op in (0x00, 0x03, 0x04):
            n26 = s26(w & 0x03FFFFFF)
            tgt = (pc + n26 * 4) & 0xFFFFFFFF
            assert CAVE_RAM_ADDR <= tgt < CAVE_RAM_ADDR + code_limit, f"Branch out of hook: 0x{tgt:08x}"
            if tgt > pc and tgt not in snapshots:
                snapshots[tgt] = dict(regs)
        elif op == 0x06 and not ((w >> 16) & 1):
            regs[rD] = imm << 16
        elif op == 0x2A:
            base = 0 if rA == 0 else regs.get(rA)
            if base is not None:
                val = (base | imm) & 0xFFFFFFFF
                regs[rD] = val
                note = f"  ; =0x{val:08x}"
            else:
                regs.pop(rD, None)
        elif op == 0x27:
            base = 0 if rA == 0 else regs.get(rA)
            if base is not None:
                val = (base + s16(imm)) & 0xFFFFFFFF
                regs[rD] = val
                note = f"  ; =0x{val:08x}"
            else:
                regs.pop(rD, None)
        elif op == 0x11 and rB == 9:
            jr_r9_count += 1
        elif op == 0x35:
            if rA == 1 and rB == 9:
                saved_r9 = True
            if rA == 1 and rB == 2:
                saved_r2 = True
        elif op in (0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x29, 0x2B, 0x2C, 0x2D, 0x2E, 0x38):
            regs.pop(rD, None)

        if op == 0x21 and rA == 1 and rD == 2:
            restored_r2 = True
        elif op == 0x21 and rA == 1 and rD == 9:
            restored_r9 = True
        elif op in (0x06, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x29, 0x2A, 0x2B, 0x2C, 0x2D, 0x2E, 0x38):
            if rD == 2:
                writes_r2 = True

        print(f"  0x{pc:08x}: {w:08x}  {s}{note}")

    assert calls and calls[0][1] == 0x020024F4, f"First call must be DestBin updater 0x020024f4, got {calls[:1]}"
    assert any(tgt == 0x02140000 for _, tgt in calls), "Missing APP.BIN launch call to 0x02140000!"
    assert jr_r9_count >= 1, "Missing l.jr r9!"
    assert saved_r9 and restored_r9, "r9 not cleanly saved/restored!"
    if writes_r2:
        assert saved_r2 and restored_r2, "r2 modified without save/restore!"

    print("\nALL VERIFICATIONS PASSED!")
    print("  BLDR (0x0000..0x01ff) untouched : YES")
    print(f"  First call HW_DESTBIN_UPGRADE    : YES (0x{calls[0][0]:08x} -> 0x{calls[0][1]:08x})")
    print("  APP.BIN jump 0x02140000 verified : YES")
    print("  r9 saved/restored                : YES")
    print(f"  r2 preserved                     : YES (writes_r2={writes_r2}, saved/restored={saved_r2 and restored_r2})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
