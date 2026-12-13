ENTRY(sd_hook_entry)

MEMORY
{
  CAVE (rwx) : ORIGIN = 0x020278f0, LENGTH = 1076
}

SECTIONS
{
  .text : ALIGN(4)
  {
    KEEP(*(.text.entry))
    *(.text .text.*)
  } > CAVE

  .rodata : ALIGN(4)
  {
    *(.rodata .rodata.*)
    . = ALIGN(4);
  } > CAVE

  __hook_end = .;

  .data : ALIGN(4)
  {
    *(.data .data.*)
  } > CAVE

  .bss (NOLOAD) : ALIGN(4)
  {
    *(.bss .bss.*)
    *(COMMON)
  } > CAVE

  ASSERT(SIZEOF(.data) == 0, "sd_hook must have zero .data")
  ASSERT(SIZEOF(.bss) == 0, "sd_hook must have zero .bss")
  ASSERT(__hook_end - 0x020278f0 <= 1076, "sd_hook exceeds 1076-byte dead-code cave")
}
