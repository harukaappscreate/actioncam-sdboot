ENTRY(_start)

MEMORY
{
  STUB (rx) : ORIGIN = 0x02140000, LENGTH = 252
}

SECTIONS
{
  .text : ALIGN(4)
  {
    KEEP(*(.text.entry))
    *(.text .text.*)
  } > STUB

  __stub_end = .;

  .data : { *(.data .data.*) } > STUB
  .bss (NOLOAD) : { *(.bss .bss.*) *(COMMON) } > STUB

  ASSERT(SIZEOF(.data) == 0, "boot_stub must have zero .data")
  ASSERT(SIZEOF(.bss) == 0, "boot_stub must have zero .bss")
  ASSERT(__stub_end - 0x02140000 <= 252, "boot_stub exceeds 252 bytes")
}
