/* qemu -kernel bench build of the same cartridge: cart at $F00000, KS 40.063 at $F80000, entry ColdStart */
ENTRY(_ks_reset)
_ks_reset = 0x00F800D2;
SECTIONS {
  . = 0x00F00000;
  .cart : { cart.o(.cart) *(.text*) *(.rodata*) . = ALIGN(4); cart_data = .; EXCLUDE_FILE(ks.o) *(.data*) cart.o(.cartbss)
            . = ALIGN(4); cart_data_end = .; *(.bss*) *(COMMON) . = ALIGN(4); cart_bss_end = .; }
  cart_end = .;
  cart_copy = ALIGN(cart_end, 16);   /* link.ld */
  blog_buf = ALIGN(cart_copy + (cart_data_end - cart_data), 16);
  crash_buf = ALIGN(blog_buf + 32768, 16);   /* link.ld */
  cia_none_page = ALIGN(crash_buf + 16448, 4096);   /* link.ld */
  vbr_tab = cia_none_page + 4096;   /* link.ld */
  ASSERT(vbr_tab + 4096 <= 0x00F4D000, "no room for the page at $BFF000 and vbr_tab")
  .hibss 0x00F4D000 (NOLOAD) : { hibss = .; *(.hibss) . = ALIGN(4); hibss_end = .; }   /* link.ld */
  ASSERT(hibss_end <= 0x00F4DC00, "no room for .hibss below the Mac ROM's vectors")
  . = 0x00F80000;
  .rom : { ks.o(.data) }
  /DISCARD/ : { *(.note*) *(.comment) *(.eh_frame*) }
}
