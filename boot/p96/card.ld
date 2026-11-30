/* Mac.card: everything in one section at 0 (elf2hunk.py turns it into one HUNK_CODE + RELOC32) */
SECTIONS {
  . = 0;
  .text : { *(.head) *(.text*) *(.rodata*) *(.data*) *(.bss*) *(COMMON) . = ALIGN(4); endcode = .; }
  /DISCARD/ : { *(.note*) *(.comment) *(.eh_frame*) }
}
