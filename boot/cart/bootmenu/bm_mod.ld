/* the Early Startup Control module (bootmenu.c): one section at 0 for p96/elf2hunk.py (one HUNK_CODE
 * with RELOC32), the entry bm_main first, bss zero-filled inside the section */
SECTIONS {
  . = 0;
  .text : { *(.text.entry) *(.text*) *(.rodata*) *(.data*) *(.bss*) *(COMMON) . = ALIGN(4); }
  /DISCARD/ : { *(.note*) *(.comment) *(.eh_frame*) }
}
