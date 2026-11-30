ENTRY(_start)
/* stage 2 is built position independent with 16-bit PC offsets (-mpcrel): code reaches its data only
 * within 32 KB. s2prof.o (the Mac profile) goes last with its own data, so stage2.o and bootcfg.o keep
 * their data near their code. Also used for one-object programs (bench/, amiga/). */
SECTIONS {
  . = BASE;
  .all : { *(.text.entry) EXCLUDE_FILE(*s2prof.o) *(.text*) EXCLUDE_FILE(*s2prof.o) *(.rodata*)
           EXCLUDE_FILE(*s2prof.o) *(.data*) . = ALIGN(4); _file_end = .;
           EXCLUDE_FILE(*s2prof.o) *(.bss) EXCLUDE_FILE(*s2prof.o) *(COMMON) EXCLUDE_FILE(*s2prof.o) *(.bss.*)
           . = ALIGN(4); *s2prof.o(.text* .rodata* .data* .bss .bss.* COMMON) . = ALIGN(16); _alloc_end = .; }
  /DISCARD/ : { *(.note*) *(.comment) *(.eh_frame*) }
}
