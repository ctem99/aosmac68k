/* cd32 parts: everything in one section at 0 (p96/elf2hunk.py makes one HUNK_CODE + RELOC32) */
SECTIONS {
  . = 0;
  .text : { *(.head) *(.text*) *(.rodata*) *(.data*) *(.bss*) *(COMMON) . = ALIGN(4); endcode = .; }
  /DISCARD/ : { *(.note*) *(.comment) *(.eh_frame*) }
}
