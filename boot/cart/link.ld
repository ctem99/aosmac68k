ENTRY(cart_start)
SECTIONS {
  . = 0x00F00000;
  .cart : { cart.o(.cart) *(.text*) *(.rodata*) . = ALIGN(4); cart_data = .; *(.data*) cart.o(.cartbss) . = ALIGN(4);
            cart_data_end = .; *(.bss*) *(COMMON) . = ALIGN(4); cart_bss_end = .; }
  cart_end = .;
  /* the initial .data kept for ColdReboot (vecs.c cart_state); below the reboot stack and the MMU tables */
  cart_copy = ALIGN(cart_end, 16);
  ASSERT(cart_copy + (cart_data_end - cart_data) <= 0x00F3E000, "cartridge too big for its data copy")
  /* RAM log ring (vecs.c blog_put, BLOG_SIZE in vecs.h): not part of the loaded image */
  blog_buf = ALIGN(cart_copy + (cart_data_end - cart_data), 16);
  ASSERT(blog_buf + 32768 <= 0x00F3E000, "no room for the RAM log")
  /DISCARD/ : { *(.note*) *(.comment) *(.eh_frame*) }
}
