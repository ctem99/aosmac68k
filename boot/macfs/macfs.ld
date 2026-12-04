/* Filesystem handler: one section at 0 (p96/elf2hunk.py: one HUNK_CODE + RELOC32), the entry first */
SECTIONS {
  . = 0;
  .text : { *(.text.entry) *(.text*) *(.rodata*) *(.data*) *(.bss*) *(COMMON) . = ALIGN(4); }
  /DISCARD/ : { *(.note*) *(.comment) *(.eh_frame*) }
}
