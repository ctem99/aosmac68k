ENTRY(cart_start)
SECTIONS {
  . = 0x00F00000;
  .cart : { cart.o(.cart) *(.text*) *(.rodata*) . = ALIGN(4); cart_data = .; *(.data*) cart.o(.cartbss) . = ALIGN(4);
            cart_data_end = .; *(.bss*) *(COMMON) . = ALIGN(4); cart_bss_end = .; }
  cart_end = .;
  /* the initial .data kept for ColdReboot (vecs.c cart_state); below the reboot stack and the MMU tables */
  cart_copy = ALIGN(cart_end, 16);
  ASSERT(cart_copy + (cart_data_end - cart_data) <= 0x00F4E000, "cartridge too big for its data copy")
  /* RAM log ring (vecs.c blog_put, BLOG_SIZE in vecs.h): not part of the loaded image */
  blog_buf = ALIGN(cart_copy + (cart_data_end - cart_data), 16);
  ASSERT(blog_buf + 32768 <= 0x00F4E000, "no room for the RAM log")
  /* crash report record (crash.c struct crec: 64-byte head, 8 KB text, 8 KB dump): outside the image,
   * so a ColdReboot or a dead-end alert's reset keeps a record that is still to be written */
  crash_buf = ALIGN(blog_buf + 32768, 16);
  ASSERT(crash_buf + 16448 <= 0x00F4DC00, "no room for the crash report record")
  /* $F4DC00-$F4DFFF: the Mac ROM's exception vectors (../memmap.h MM_ROMVEC, stage2.S takeover) */
  /* RAM behind $BFF000, the page of the CIA area that neither CIA decodes (cart/chip.c mmu_enable) */
  cia_none_page = ALIGN(crash_buf + 16448, 4096);
  /* the CPU's vector table (vbr.c), a page of its own (write protected, chip.c mmu_enable): beside the
   * page above, so one alignment serves both; vbr.c fills it at each cold start: the slots, the Line-A
   * site set and exec's handlers (vecs.h AL_SET, VBR_EXEC) */
  vbr_tab = cia_none_page + 4096;
  ASSERT(vbr_tab + 4096 <= 0x00F4D000, "no room for the page at $BFF000 and vbr_tab")
  /* room left: how far the end of the crash record (image, data copy, RAM log and record, in 16-byte
   * steps) can still move before the two pages above reach $F4DC00; the build prints it (Makefile).
   * The pages then end at $F4D000 at the latest, a page below the Mac ROM's vectors */
  cart_room = ((0x00F4DC00 - 8192) & ~0xFFF) - (crash_buf + 16448);
  /* $F4D000-$F4DBFF, the rest of that page: zeroed buffers that need not be in the image (vecs.h HIBSS), cleared at
   * every start (vecs.c cart_state; stage 2 zeroes the block at the takeover) */
  .hibss 0x00F4D000 (NOLOAD) : { hibss = .; *(.hibss) . = ALIGN(4); hibss_end = .; }
  ASSERT(hibss_end <= 0x00F4DC00, "no room for .hibss below the Mac ROM's vectors")
  /DISCARD/ : { *(.note*) *(.comment) *(.eh_frame*) }
}
