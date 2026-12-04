ENTRY(_start)
/* stage 2 is built position independent with 16-bit PC offsets (-mpcrel): code reaches its data and
 * the 68000 code (gate.o, s2prof.o, divmul.o) reaches the functions it calls only within 32 KB. The 68000
 * objects go first, each with its own data, right after the entry (stage2.S bsr.w gate); stage2.o and
 * bootcfg.o follow with their data near their code, and the big buffers last (.bss.big). Also used for
 * one-object programs (bench/, amiga/). */
SECTIONS {
  . = BASE;
  .all : { *(.text.entry)
           *gate.o(.text* .rodata* .data* .bss .bss.* COMMON) . = ALIGN(4);
           *s2prof.o(.text* .rodata* .data* .bss .bss.* COMMON) . = ALIGN(4);
           *divmul.o(.text* .rodata* .data* .bss .bss.* COMMON) . = ALIGN(4);
           *(.text*) *(.rodata*) *(.data*) . = ALIGN(4); _file_end = .;
           *(.bss) *(COMMON) *(.bss.*)
           . = ALIGN(16); _alloc_end = .; }
  /DISCARD/ : { *(.note*) *(.comment) *(.eh_frame*) }
}
