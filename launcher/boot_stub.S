  .section .text.entry, "ax", @progbits
  .global _start
_start:
  l.addi  r1, r1, -16
  l.sw    0(r1), r9
  l.sw    4(r1), r16
  l.sw    8(r1), r18

  /* r16 = payload_len = *(uint32_t *)0x021400fc */
  l.movhi r3, 0x0214
  l.ori   r3, r3, 0x00fc
  l.lwz   r16, 0(r3)

  /* r4 = src (0x02140100), r5 = dst (0x021d8000), r18 = rem (r16) */
  l.addi  r4, r3, 4
  l.movhi r5, 0x021d
  l.ori   r5, r5, 0x8000
  l.ori   r18, r16, 0

.Lcopy_loop:
  l.sfeqi r18, 0
  l.bf    .Lcopy_done
  l.lwz   r6, 0(r4)
  l.sw    0(r5), r6
  l.addi  r4, r4, 4
  l.addi  r5, r5, 4
  l.addi  r18, r18, -4
  l.j     .Lcopy_loop

.Lcopy_done:
  /* HW_DCACHE_WB(0x021d8000, payload_len) -> 0x0201ca54 */
  l.movhi r3, 0x021d
  l.ori   r3, r3, 0x8000
  l.ori   r4, r16, 0
  l.movhi r6, 0x0201
  l.ori   r6, r6, 0xca54
  l.jalr  r6

  /* HW_ICACHE_INV_ALL() -> 0x0201ca10 */
  l.movhi r6, 0x0201
  l.ori   r6, r6, 0xca10
  l.jalr  r6

  /* True tail-jump to 0x021d8000 with original r1 and r9 intact */
  l.movhi r11, 0x021d
  l.ori   r11, r11, 0x8000
  l.lwz   r18, 8(r1)
  l.lwz   r16, 4(r1)
  l.lwz   r9, 0(r1)
  l.addi  r1, r1, 16
  l.jr    r11
