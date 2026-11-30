/* hardware test (hwtest/, mkimg.py): linked at 0 and relocated by stage 2; the entry first */
ENTRY(ht_entry)
SECTIONS {
  . = 0;
  .text : { *(.text.entry) *(.text*) *(.rodata*) *(.data*) . = ALIGN(16); }
  .bss (NOLOAD) : { *(.bss*) *(COMMON) . = ALIGN(16); }
  /DISCARD/ : { *(.note*) *(.comment) *(.eh_frame*) }
}
