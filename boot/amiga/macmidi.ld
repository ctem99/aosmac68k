/* CAMD driver (amiga/macmidi.c): one section at 0 for p96/elf2hunk.py (one HUNK_CODE with RELOC32);
 * MOVEQ #0,D0 / RTS first, then struct MidiDeviceData (CAMD drivers.doc), bss zero-filled inside */
SECTIONS {
  . = 0;
  .text : { *(.text.head) *(.text.mdd) *(.text*) *(.rodata*) *(.data*) *(.bss*) *(COMMON) . = ALIGN(4); }
  /DISCARD/ : { *(.note*) *(.comment) *(.eh_frame*) }
  ASSERT(xmit_thunks_end - xmit_thunks == 20 * 20, "ActivateXmit entries are not 20 bytes (macmidi.c THUNK_SIZE)")
}
