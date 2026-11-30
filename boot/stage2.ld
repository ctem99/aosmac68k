ENTRY(_start)
SECTIONS {
  . = BASE;
  .all : { *(.text.entry) *(.text*) *(.rodata*) *(.data*) . = ALIGN(4); _file_end = .; *(.bss) *(COMMON) *(.bss.*) . = ALIGN(16); _alloc_end = .; }
  /DISCARD/ : { *(.note*) *(.comment) *(.eh_frame*) }
}
