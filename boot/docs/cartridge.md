# Cartridge: parts, vector table, WHDLoad, 68000 compatibility

The parts of the cartridge at $F00000, the vector table and interrupts of programs, the WHDLoad options,
the 68000 rules and CPU Options. Index: ../README.md.

## Cartridge

| Part | What runs | Source |
|---|---|---|
| trackdisk.device | Floppy drives DF0:-DF3: on ADF images in RAM, the drive lines and Paula's disk DMA for trackloaders (see floppy.md "Floppy drives") | cart/floppy/ |
| macscsi.device | Second RomTag in the cartridge: 53C96 driver (block data by blind transfer, the rest polled), device task, mounts "DOS" disks as DHn for booting; CD-ROM units (unit 7 = first CD-ROM drive) for a CD filesystem | cart/scsi.c |
| cartridge | $F00000: virtual ECS/CIA (VIA1 T1 tick, T2 real-time clock), 040 MMU tables of the memory layout (memmap.h), all fast RAM of the layout on exec's list, custom-page write trap through the 040 MMU, blitter, copper interpreter and renderer, diagnostics (exceptions, Alert(), Mac interrupts, 5 s heartbeat) | cart/ (vecs.c, chip.c, cart.S) |

Kickstart's register writes rewritten at load time (cart/vecs.c vecs_early, before exec goes on; found again
rewritten at a ColdReboot, the checksum refitted): its ICR reads to read-clear stubs, DISABLE and ENABLE to the stubs
intena_off and intena_on (cart.S), and its writes to plain custom registers, the ones custom_write only stores
(cart/chip.c cus_plain), to the cells' writable alias $DFE000, where they need no trap: 221 sites, of graphics.library (blitter,
line drawing, display and beam setup, the vertical blank server), potgo.resource (POTGO), syscheck (BEAMCON0) and the
ROM's trackdisk.device (DSKPT; the cartridge's own replaces it), one word each (the address $00DFFxxx becomes $00DFExxx, or the displacement from $DFF000 in an address register
becomes the displacement - $1000). The sites are made by tests/kssites.py from cart/ks.rom (out/kssites.h); the hook
rewrites them at the first start of a Mac boot, only in the image whose checksum longword ($FFFFE8) they were found
with, and keeps a site whose register is not plain. The serial line "plain-register writes to the alias" gives the
sites rewritten (00 at a ColdReboot, -- for another image).

Kickstart's writes to the custom page that this leaves on the trap become Line-A sites (below; analysis/gap-plan.md
G5b, cart/vecs.c ks_aline): 134 MOVE.W/MOVE.L of the forms the handler takes (a source register, an immediate or
d16(As); the destination $00DFFxxx or d16(An)), 83 with an absolute address to a register with side effects (INTREQ,
INTENA other than DISABLE and ENABLE, DMACON, BLTSIZE, BLTSIZH, ADKCON, SERDAT, SERPER, DSKLEN, COLOR00; exec's
interrupt server dispatch "move.w $E(a1),$DFF09C" among them) and 51 through an address register: the registers with
side effects in the regions above, and every custom register where the address register is loaded from a structure
or kept from a call that can leave it unset (graphics.library's display and sprite setup, a blitter loop), as G1's
site log found them writing the custom page. Made by tests/kssites.py with the alias sites (out/kssites.h ks_al). They
are made at every start in vecs_init, once the handler, its slot $28 on VBR 0 and the trap are in place (until then
exec runs on its own Line-A handler), and the A-line words a start before left are put back in the early hook first;
both only in the image whose original words hash to the table's value, the checksum longword following each change.
The serial lines "Line-A words put back" (the early hook: 00 at the first start, the sites at a ColdReboot) and
"Kickstart writes made Line-A sites" give the counts. They have no entry in the site set: an A-line word in the
Kickstart image is taken as one of them (Kickstart holds no A-line instruction of its own), so the set stays for
programs. Not taken: CLR to a register with side effects, a source "(An)" (graphics.library's "move.l (a5),$40(a4)").

## Vector table and interrupts of programs

The CPU runs on the cartridge's own vector table (VBR = vbr_tab, cart/vbr.c); programs see "the Amiga
table", at address 0 as on a 68000.

- Slots of the cartridge: access fault (2) and trace (9) for the custom-chip and CIA write trap, Line-A (10)
  for the Line-A sites (below), the error vectors 3-8, 10 (an A-line word that is no site), 11, 14 and 24 (an
  exception is reported on the console while the Amiga table still holds exec's handler for it, then goes on to
  the Amiga table's handler), and the Mac interrupt
  levels: 4 (SCC: serial.device's receive interrupt), 5 (sound chip), 6 (VIA1 tick) and, on the real
  Mac, 1-3. Every other slot jumps to the same
  slot of the Amiga table, with the exception frame unchanged.
- The access fault slot's contract (cart/chip.c acc_fault_c, analysis/gap-plan.md P1a, P1b): what it does not take
  goes on to the Amiga table's handler, and so does a fault that comes back 16 times in a row with the same PC,
  address and SSW while the instruction it restarted is still traced (the instruction never completes; a fault
  repeated 256 times with no trace pending has that instruction traced once to tell a loop from a hang); such a
  fault is in the crash report with a "Fault loop" line (diag.h D_FAULT_LOOPS counts them). Every invalid
  descriptor of the tables (the custom and CIA pages on VBR 0, empty table entries) carries the physical address
  $7FFFF000, which nothing maps (memmap.h MM_NEVER: MC68040 erratum 12).
- A descriptor that the trap paths change (the custom, CIA, page-0 and vector-table pages) is flushed from the ATCs
  by its own page, PFLUSH (An) once with DFC 1 (user entries) and once with DFC 5 (supervisor entries; M68000 PRM
  6-35), the interrupted code's DFC put back; a descriptor rewritten with its old value is not flushed (cart/chip.c
  atc_flush, pte_put; analysis/gap-plan.md G2). PFLUSHA stays with 24-bit user tables (every page below 16 MB has a
  user alias), for a page with nothing behind it (its descriptor may be in the page table all empty spans share),
  for more than 8 RTG pages at once (rtg_shadow), and while bit 0 of the diagnostic cell "flush all" (diag.h
  D_FLUSH_ALL) is set: HWProbe SPEED sets it to measure both ways in one start. With 24-bit user tables
  mmu_enable sets bit 1 of that cell.
- Modified pages (analysis/gap-plan.md G3a): chip_mod_pages(lo, hi, bm) reads the M bits of the page descriptors
  of [lo, hi), marks the pages whose M was set in a bitmap, clears M and flushes those pages (more than 8 at once:
  PFLUSHA), so that the next write sets M again; bench/traptest and HWProbe SPEED reach it through the diagnostic
  table (D_FN_MOD_PAGES).
- The renderer on the M bits (analysis/gap-plan.md G3b; cart/vecs.c "Render policy"): a line is drawn in a frame
  that is not a full redraw when a blit wrote its rows (dr_lo/dr_hi), its sprites changed, or one of its plane rows
  lies in a chip RAM page written since the last frame and that row's 32-bit signature changed. Each page is looked
  at once a frame (chip_mod_pages; below 2 MB of chip RAM also its mirrors, which have descriptors of their own);
  a plane's rows are looked up only where they reach another page. The pages a line layout shows are listed, so
  that a frame with the same layout reads only their descriptors and does no work per
  line when none was written. The signatures (312 lines x 8 planes), the page bitmaps and the line records of the frame reuse
  for scrolling (below) and the lines' CLXDAT keys (below) are in exec memory (MEMF_PUBLIC, 40660 bytes, taken at the start with the copper's buffer; the cartridge has no room for them),
  and so is the renderer's line of 24-bit pixels (8 KB, behind the copper's moves in their fast RAM block, ev_alloc;
  without that block at the end of the cartridge's own move array). A new
  layout makes every signature unknown: a written page then draws its lines once. A full redraw takes no
  signatures and looks at no line's pages; it clears the M bits of the old layout's listed pages. The rolling band
  (every 64th line each frame) is used instead when the start's M bit check failed, without that memory, or while
  the diagnostic cell D_RND_BAND is not 0 (HWProbe SPEED measures both); D_RND_MPAGES and D_RND_MLINES count the
  written pages found and the lines drawn for a changed signature. A CPU write into a bitplane shows at the next
  frame instead of within 64. At every start,
  after the MMU is on, mbit_check clears M on the page at $BFF000, reads it, writes the value back and reads the
  descriptor after each: "[mmu] M bit after a read: clear, after a write: set (right)" on the console and in the
  RAM log, the result in the diagnostic cell D_MBIT_SELF (1 right, 2 no M after a read then a write, 3 M set by
  the read). qemu 11.1.2 gave 2 (issue 3486) until tests/qemu-m68k-tlb-modified.patch.
- Frame reuse for scrolling (cart/vecs.c "Scrolling", scr_move): a frame whose display differs from the last drawn
  one only in the plane pointers and BPLCON1 (ScrollVPort, a game's scroll) keeps its drawn rows. The frame's lines
  are worked out twice: the first pass records each shown line (plane 0's bit address, a key of its mapping, its
  advance), scr_move gives each field row the rows of the line before with the same key a whole number of rows
  away and moves them in the frame buffer (by MOVE16 lines when source and destination lie a multiple of 16 bytes
  apart, else MOVEM.L; top down then bottom up, so that no source is overwritten first), or shifts them sideways when the address differs by less than the line's width (one fetch for all planes,
  no HAM, no ECS super-hires, 8 bits a pixel or more), and the second pass draws only the exposed strip, the lines
  with no source, and the lines a write, blit or sprite changed (M bits; the moved lines keep their row
  signatures and sprite signatures). A new row mapping, a line layout change or the rolling band make it a full
  redraw; the Mac.card display base (SetPanning) is not used, since a line spans no whole number of rows (256
  lines on 480). D_RND_SCROLL and D_RND_SCRROWS count the reused renders and the moved rows; bit 1 of D_RND_BAND
  turns the reuse off (HWProbe SPEED measures both).
- CLXDAT bit 0 (bitplane collision) from every shown line, also the lines a frame does not draw: with no plane
  enabled in CLXCON the first shown line sets it; else a line not drawn adds what its pixels gave when last looked
  at (a key of its plane pointers, layout and CLXCON per line, in exec memory), and a line with no such look is
  looked at without being drawn, until one matches. Before, a frame that drew no line (the M bits, G3b) left it clear.
- Display window edges (cart/vecs.c vecs_render): a horizontal stop at or below the start, or past 455, is not met
  after the start on the line (the counter runs from 2 to 455 lores pixels; the window flip-flop set where it equals
  the start, cleared where it equals the stop: Minimig Denise.v, WinUAE drawing.cpp calchdiw), so the window runs
  to the line's end, and on the lines after its first also from 2 up to the stop (past 455: the whole line), shown
  where that part lies in fetched pixels (the closed part between as colour 0). A screen wider than its display
  gets such a stop: Intuition's DIWSTOP past $1FF, its H8 cleared by DIWHIGH (HWProbe SPEED's scrolling screens:
  DIWSTRT $2C81, DIWSTOP $390A, DIWHIGH $0100). The " diw " of the "[vecs] frame" line also shows DIWHIGH, the
  "[vecs] aga line" DIWSTRT/DIWSTOP of the first shown line.
- MOVE16 lines (analysis/gap-plan.md G8; boot/move16.h m16_copy, m16_lines, m16_fill): the renderer's rows of a line shown on
  more than one row (row_put: the line's pixels are made at the offset in their buffer that the first row's
  destination has in its 16-byte line), its row moves for scrolling, its row fills (fill_rows) and rtg_shadow's
  page copies go by MOVE16 when source and destination lie a multiple of 16 bytes apart and the run is 48 bytes or
  more; the bytes before the first whole line and after the last go as bytes and longs, with a NOP before the first
  MOVE16 (as Apple's BlockMove68040). MOVE16 allocates no cache line and invalidates a hit on write (M68040 UM
  4.3.3), so no push goes with it; its limits (NXP MC68040DE_D items 4, 5, 12; UM 3.2.1) are in move16.h. On the
  DAFB II a line write is a burst (11 clocks for 16 bytes against 20); the gain is measured on the Quadra. The
  diagnostic cell D_MOVE16 (RTGINFO[16], $00F7F140, set to 0 at each start) not 0 turns it off for the renderer,
  rtg_shadow and Mac.card at their next call (HWProbe SPEED measures both).
- At every exec cold start after a reset the extension quiets the VIAs and turns the SCC's interrupts off (WR9
  master enable, WR1 of both channels) before exec lowers the IPL: exec's own level 4 handler cannot clear an SCC
  interrupt that Paula's serial port or serial.device left on.
- Amiga interrupt level n: while the Amiga table holds exec's handler at $60 + 4n, the interrupt goes
  through exec's IntVects; when a program put its own handler there, that handler is entered as the
  CPU enters an autovector (format 0 frame, vector offset $60 + 4n, the SR of the interrupted code
  stacked, the level's IPL; EXTER at IPL 5 so the VIA1 tick can nest, except a program's own level 6
  handler on VBR 0, entered at IPL 6 as on an Amiga: see the stack note below).
- Writes into vbr_tab (a program that reads VBR with MOVEC and writes, say, $6C(VBR)): the page is
  write protected; each long written goes into the same slot of the Amiga table and vbr_tab keeps its
  value. Writing back a value read from vbr_tab restores the handler the Amiga table had at start.
- A program that moves VBR to a table of its own (MOVEC to VBR, e.g. 68040.library): the next VIA1
  tick adopts that table as the Amiga table and sets VBR back to vbr_tab; slots of the new table that
  hold the cartridge's values get the previous Amiga table's handlers. This needs the new table to send
  level 6 to the cartridge (a copy of the table found does); a new table with its own handler at $78
  cannot be caught (MOVEC is not trapped).
- VBR 0 (a program running on the table at address 0 itself, as WHDLoad's installed program does with
  NoVBRMove): page 0 is write protected and the cartridge's slots there (access fault, trace, the Mac
  interrupt levels) keep its handlers, so the CPU reaches the cartridge on that table too. A long a
  program writes into such a slot becomes the Amiga table's value of the slot for the state it was
  written in (VBR on vbr_tab, or VBR 0); writing the cartridge's own value back changes nothing (WHDLoad
  swaps low chip memory between the operating system and the installed program and writes back what
  it read). Other cells of page 0 take writes as they come. A tick that finds VBR 0 leaves it there.
- VBR 0 under WHDLoad is virtual (vbr.c vbr_movec): the first time the cartridge finds VBR 0 set by
  WHDLoad (its process clearing the program's memory above the vectors, a write into page 0 on VBR 0,
  or the tick), the MOVEC to and from VBR of WHDLoad's code within 96 KB of that point get control
  register $FFF, which the 68040 rejects as an illegal instruction; cart.S movec_hook carries them out.
  The CPU stays on vbr_tab, MOVEC VBR,Rn gives 0, and page 0 is the program's own vector table and
  memory, writable (exception frames on a supervisor stack in page 0 and code at $18-$80 work). A MOVEC
  of another value to VBR returns to the Amiga table the system had. WHDLoad's files are not changed.
  The scan patches pages of a program's RAM only (chip, fast and extension RAM, vecs.c vecs_prog_ram):
  the block's read-only view (memmap.h MMX_VIEW) holds the cartridge's own MOVEC to VBR, and WHDLoad
  loaded at the top of the fast RAM lies within 96 KB of it (Alien Breed 3D: a write fault there).
- Hooks for programs that manage vectors themselves (cart/vecs.h): vbr_amiga (the Amiga table),
  vbr_adopt(table), vbr_ours(slot, value), vbr_get/vbr_put(slot), vbr_tab.
- The interrupt and exception handlers run their C code on a 16 KB stack of their own (cart.S ISTACK);
  the access fault, trace, VIA1 and SCC handlers put only the exception frame on the interrupted
  stack (ISTACKM), the others the frame and 16 bytes of registers. A trapped custom-chip or CIA
  access puts its format 7 frame (60 bytes) there, where a 68000 stacks nothing: Turrican 3's sound
  mixer points sp at a volume table with its saved sp 148 bytes below, and its level 6 handler uses
  80 of them. A VIA1 tick or SCC interrupt taken before the first instruction of the access fault or
  trace handler (which raises the IPL to 7) dispatches nothing into the Amiga level (cart.S
  FIRSTINSN): the next tick does, so no Amiga handler runs on the interrupted stack under the fault
  frame. Such a tick still stacks its own 8-byte frame under the fault frame (M68040 UM 8.3, 8.4.6:
  no CPU mode keeps it off the active stack). Turrican 3's level 6 handler, entered at IPL 5, took
  that tick over its own fault frame and overran the mixer's 148 bytes (qemu "DOUBLE MMU FAULT" in 2
  of 8 runs). So a program's own level 6 handler on VBR 0 runs at IPL 6 (vecs.c disp_set), where the
  tick cannot nest: 20 of 20 runs reach the first level. On VBR 0 a custom-page read moves the beam
  (beam_live), so a raster wait in such a handler ends; a CIA-page or custom-page read at IPL 6 or 7
  also counts the CIA timers and TODs up to now and sets ICR and INTREQ as the tick would (vecs.c
  cia_live, on a T2 time base of their own), so a handler, or WHDLoad's kernel at IPL 7, that polls
  a timer, ICR or INTREQR for an underflow sees it. On vbr_tab the level stays at 5: there the
  custom page's cells change only in the tick.
- Turrican 3's WHDLoad requester "Line 1111 Emulator at $4" is the game's own race: its main loop
  tests the per-frame routine pointer at $7BE2 ($AEA tst.l), loads it again two instructions later
  ($AF4 movea.l, $AF8 jsr (a0)), and its level 6 handler can change the intro state in between
  ($FD6 calls $BC2; state $C14 has no per-frame routine, $7BE2 0). The jump to 0 runs the ORI there
  and stops at the $F000 word at 4. Seen only with a gdb client stopping qemu at every interrupt
  taken before acc_fault's first instruction (3 of 97 runs, with and without the IPL 6 change), in
  none of 85 runs without it.
- Limits: a handler entered through a frame a program builds by hand for a 68000 (6 bytes, then RTE)
  fails on this CPU as on any 68010 or later; chaining to a value read from vbr_tab, from a handler
  installed through vbr_tab, loops.

### Line-A sites

A custom-register write can be made a Line-A site (analysis/gap-plan.md G5a; cart/cart.S aline_hook, cart/vbr.c
aline_site): the opcode word of "move.w/move.l Dn/An/#imm/d16(As),d16(Am)" or "move.w/move.l Dn/An/#imm/d16(As),abs.l"
becomes an A-line word $A000-$A7FF (bits 2-0 Am, 6-3 the source register, D0-D7 0-7 and A0-A7 8-15, 7 an immediate
source, 8 long, 9 abs.l, 10 a d16(As) source with As in bits 5-3 (G5b); bit 11 0, the other values free for other
forms), its extension words stay (a d16(As) source's before the destination's), so the instruction keeps its
length and one word of the program changes. The CPU then takes an A-line exception (a format 0 frame, 8 bytes on
the program's stack) instead of the write trap's access fault (format 7, 60 bytes) and trace.

- The handler (vector 10, IPL 7 from its first instruction, its registers on istack: ISTACKM slot al_sp) looks the
  stacked PC up in the site set and checks that the word there is the entry's (a PC in the Kickstart image needs no
  entry: an A-line word $A000-$A7FF there is one of Kickstart's sites, above); it takes the operands from the
  program's registers (a7: USP, or the sp before the frame), a d16(As) source from memory (read in supervisor mode;
  from user mode with 24-bit addressing at the low 24 bits), the immediate and the address from the extension
  words, steps the PC past them and sets N and Z of the stacked SR as the MOVE does (V and C clear, X kept). A
  plain register (chip.c cus_plain) is written through the cells' alias $DFE000, a register with side effects
  through custom_write (a long as two words), any other address (an address register that does not hold $DFF000)
  as the trap completes a write-back (chip.c aline_wb: CIA pages, page 0, the vector table, empty pages by their
  rules, RAM plainly; from user mode with 24-bit addressing the low 24 bits). An A-line word that is no site goes on
  to exc_hook as it came, at its IPL: reported while exec's handler is in the Amiga table, then that table's
  handler.
- The site set: 256 entries {PC, A-line word << 16 | the original opcode word} in vbr_tab's page behind the 256
  slots (cart/vecs.h AL_SET; write protected like the slots), at (PC >> 1 ^ PC >> 9) & 255 or the next free entry
  after it; emptied at every cold start (vbr_init). exec's handlers at start (vbr_exec_tab) are in the last 1 KB of
  that page.
- aline_site(pc, on), supervisor mode, through the diagnostic table (diag.h D_FN_ALINE): on 1 makes the write at
  pc a site, 0 puts the original word back; refused for another form, for an address outside the RAM a program
  owns (Kickstart's sites are made without it, above), for an opcode word that is the last word of a page (an A-line word there is not
  taken at once when the next page is not resident: analysis/possibilities.md 1.1, M68040 UM 3.5) and with the
  set full. Both caches are pushed after a change. D_ALINE_N counts the writes carried out (Kickstart's too),
  D_ALINE_SITES the sites in the set.
- On a real VBR 0 the CPU takes the A-line exception through page 0: its slot $28 is guarded like the trap's slots
  (cart/vbr.c vbr_guard_low), and a program's handler written there is the one an A-line word that is no site goes
  to.
- Cost in qemu (-icount, HWProbe SPEED, 2026-12-08): a BLTAFWM word write as a site 2.68 us against 16.6 us
  trapped, an INTREQ write (custom_write) 4.72 us against 17.2 us for a trapped INTENA write; the bare A-line
  exception with RTE 95 ns. With G5b's Kickstart range check and d16(As) form a program's site costs four
  instructions more (2.82 and 4.85 us); a Kickstart site skips the set. The real 68040's figures come from
  H1 (gap plan section 4).

### Interrupt stack

The handlers' 16 KB stack (cart/vbr.c istack, cart.S ISTACK and ISTACKM) is checked in every build
(analysis/gap-plan.md P6; analysis/pitfalls.md 4.5):

- Fill and canary: every exec cold start fills it with $4953544B ("ISTK", vecs_early, before a handler runs on
  it); its lowest 64 bytes are the canary. Every 256th VIA1 tick (65 ms) compares the canary's highest and lowest
  longs, and every 4096th (about 1 s) cart/vbr.c istack_check compares all of it. A changed canary is an
  overflow, which has already written over the data below the stack (vbr.c's tables): "[istack] overflow" in the
  RAM log, diag.h D_ISTACK_OVER counts it, the crash capture records an "Interrupt stack overflow" entry (once per
  2 s; no registers: the tick finds it, not an instruction), and the canary is set again for the next one. No MMU
  guard page below: a fault while the CPU stacks an exception frame is a double bus fault, and the 68040 halts
  until reset with nothing recorded (M68040 UM 7.6.3).
- Deepest use (D_ISTACK_DEEP, bytes; the heartbeat's " is"): from the top down to the lowest long that no longer
  holds the pattern, found from the last mark down, 1 KB at a time, at the 1 s check (a scan of all 16 KB every
  second moved the speed set's Paula mixer value by 9 %). In qemu: 1628 bytes after traps and wb_bench, 1688 after
  serial (tests/run.py shows it), a tenth of the stack.
- ISTACKM slots (development builds): each handler that keeps the interrupted sp in a long of its own (l6_sp,
  acc_sp, trace_sp, scc_sp, al_sp) sets a bit from before it saves sp there to after it pushed it onto istack; an entry
  that finds the bit set counts in cart.S ist_reent (D_ISTACKM_REENT), and the 1 s check logs "[istack] ISTACKM
  slot entered while in use" when a count changes. That entry has overwritten the slot before the outer one
  pushed it, which then returns to the wrong stack. The handlers below cannot do it (none lowers the IPL, no
  instruction of the window faults); the count is there for a new handler on the shared stack (the Line-A
  handler, G5). Cost: 3 instructions per entry; in the speed set the trapped writes 1-4 %, the tick 0.6 %.
- tests/run.py counts an "[istack]" line as a failure in every test that looks for alerts and exceptions; the
  crash test writes over the canary (bench/crashtest step 1c, through D_ISTACK) and reads the entry back.

The handlers on istack (cart/vecs.c install_diag and vecs_init, cart/chip.c; vectors as the CPU numbers them):

| Mac level, vector | Handler (cart.S) | IPL at entry | ISTACKM slot | May nest |
|---|---|---|---|---|
| Access fault, 2 | acc_fault (from the start of the write trap; exc_hook before) | the faulting code's; 7 from its first instruction | acc_sp | an interrupt before the first instruction (FIRSTINSN: it dispatches nothing into the Amiga level); after the push only an access fault of acc_fault_c itself ([PIT] X8: a write-back into a trapped page) |
| Trace, 9 | trace_hook | the traced code's; 7 from its first instruction | trace_sp | an interrupt before the first instruction (FIRSTINSN) |
| Level 6, 30 (GLUE A/UX mapping): VIA1 tick, ADB | l6_handler | 6 (the CPU) | l6_sp | level 7 only, through no slot; the Amiga handler it dispatches runs on the interrupted stack at its own level, after the push, and takes the next tick |
| Level 1, 25 (Mac boot, GLUE classic mapping): VIA1 | l6_handler | 1 | l6_sp | levels 2-7, through other slots or none |
| Level 4, 28: SCC (serial.device) | scc_irq | 4; 7 from its first instruction | scc_sp | levels 5-7 before the first instruction |
| Level 5, 29: sound chip | l5_handler | 5; 7 from its first instruction | none (ISTACK, a register) | levels 6-7 before the first instruction |
| Levels 2-3, 26-27 (Mac boot): Mac devices | macirq_hook | 2 or 3 | none (ISTACK) | yes |
| Line-A, 10 | aline_hook (an A-line word that is no site: exc_hook below, at the IPL it came with) | unchanged; 7 from its first instruction | al_sp | an interrupt before the first instruction (whose Amiga handler may run sites itself: their entries end before the outer one starts) |
| Exceptions 3, 5-8, 10 (from aline_hook), 11, 14, 24 (spurious), 31 (level 7) | exc_hook | unchanged | none (ISTACK) | yes |
| Illegal instruction, 4 | movec_hook | unchanged | none (ISTACK) | yes |

The other slots of vbr_tab lead to the Amiga table (cart.S vbr_stubs) without touching istack.

## WHDLoad

`python3 -I amiga/whdload.py <hdf>` sets two WHDLoad options on a volume image: NoMMU in
S:WHDLoad.prefs (read at every WHDLoad start), and NoMMU and NoVBRMove as tool types of every project
icon whose default tool is WHDLoad (WHDLoad 18.2 rejects NoVBRMove in S:WHDLoad.prefs: "error parsing
global configuration file"). A game started from a Shell needs NoVBRMove on the command line.

- NoMMU: WHDLoad leaves the MMU as it finds it ("ignore MMU"). With its own translation tables
  ("use MMU", the 68040 default) the custom-chip and CIA pages are plain memory and the write trap,
  the blitter and every register with a meaning stop working.
- NoVBRMove: the installed program runs with VBR 0 (see "Vector table and interrupts of programs").
  With a vector table of WHDLoad's own, its level 5 and 6 entries pass the interrupt on to the vector
  at $74 / $78 of the program's memory, which WHDLoad fills with $CCCCCCCC: the first Mac interrupt
  jumps there, WHDLoad ends with an access fault (its exit code 24) and then waits at IPL 7 for a
  display line that never comes.

While VBR is 0 the custom page and the two CIA pages are invalid instead of write protected, so reads
trap as well. A read of CIA-A ICR ($BFED01) or CIA-B ICR ($BFDD00) clears the flags it read, as an
8520 does (WHDLoad's Kickstart emulation runs cia.resource from RAM, whose level 2 server reads ICR
until no enabled flag is left; the Kickstart's own reads go through the read-clear stubs). A read of
the custom page gives VPOSR/VHPOSR as the beam stands at that moment (WHDLoad's kernel waits for display lines with
interrupts masked, when no VIA1 tick moves the counter), and the copper's writes to INTREQ up to that
line take effect (WHDLoad restores the display through a copper list ending in MOVE $8004,INTREQ and
waits for that bit). In the tick, copper writes to INTREQ take effect when the beam passes their line
(COPER interrupts). The renderer reads the copper list again every frame and moves the beam on by each
instruction's time (vecs.c cop_lines, after WinUAE custom.cpp: 113 copper cycles a line, less the
bitplane fetches that take copper cycles), so a list without WAITs, such as Alien Breed 3D's copper
chunky display (about 14,000 colour moves a frame), puts each move on the line it is made on; up to
10,880 moves a frame (64 KB of fast RAM, else 2048). A trapped read costs an access fault and a trace exception, as does a write into
page 0 on qemu; on a 68040 the handler completes a write from the write-back buffer.

Not covered: WHDLoad without these options; WHDLoad's MMU features (Snoop, memory protection,
ChipNoCache); programs that poll the beam with interrupts masked without setting VBR 0; programs
other than WHDLoad that set VBR 0 themselves and keep code or their supervisor stack in page 0.

## 68000 compatibility

Programs written for a 68000 (games from floppies) meet a 68040 here. Each rule below applies only
while the Amiga vector table holds exec's handler for that exception; a program's own handler gets
its exceptions as on any 68040 (cart/m68k.c).

- MOVE from SR in user mode (allowed on a 68000, a privilege violation from the 68010 on): carried out,
  the program goes on after the instruction.
- RTE of a frame a program built for a 68000 (SR and PC, 6 bytes): when the word a 68040 reads as the
  format is invalid (format error, vector 14), the RTE is finished as a 68000 does it.
- The same frame with a word that reads as format 0 is taken without an exception and leaves the stack
  2 bytes off. The usual way to build it in an interrupt handler (pea d16(pc) / move.w sr,-(sp) and a
  jump: Laser Squad's keyboard interrupt calls its music routine so) is rewritten when the cartridge
  first enters a program's interrupt handler: a JSR to a stub that pushes a format 0 word first. The
  console says "68000 interrupt frame built by hand at $...".
- Vectors at address 0: a 68000 program writes its handlers there. When a program has moved VBR
  (SetPatch or 68040.library on Workbench 3.1: the cartridge then uses that table as the Amiga
  table), an exception whose slot at address 0 a program wrote since goes to that handler. Last
  Ninja 3 (CD32) sets $20 and enters supervisor mode with MOVE #$2700,SR in user mode; it then
  drives the CD32's Akiko NVRAM (I2C at $B80030), which the Mac does not have: that belongs to the
  CD32 profile work.

### CPU Options

Early Startup Control ▸ CPU Options... (cart/m68k.c, chip.c; HWINFO[17] bits 24-27 and HWX[6],
settings block [14] bits 0-3 and 8-10, Automatic bits AUTO_CPUSEL, AUTO_CACHES, AUTO_COMPAT in
autocfg.h):

- CPU: Automatic (the CPU equipped), 68000, 68010, 68EC020, 68020, 68030, 68040; the CPUs above the
  one equipped are ghosted. A CPU below the 68040 changes exec's AttnFlags to that CPU's flags (no FPU
  flags below the 68030; bit 15, exec's private FPU flag, stays). Exec itself still needs the real
  flags (exception frames, CacheControl, FPU context switch): its reads of AttnFlags in its own code
  (10 places in Kickstart 40.063) are pointed at a copy of the real flags in ExecBase->ex_Reserved2
  at resident init, and set back before every reset (cart.S goaway; exec's ColdStart calls
  CacheControl before the cartridge's early hook) and at the early hook. Other modules
  (utility.library, mathieeesingbas.library) and programs see the chosen CPU. Not emulated: the
  instructions a 68000 lacks still run, and the timing stays the 68040's.
- CPU Caches: Automatic (by CPU: 68000/68010 Disabled, 68EC020/68020 Instruction Only, 68030
  Write-Through, 68040 Copyback), Copyback, Write-Through (RAM pages write-through: code a program
  writes is fetched as written once the instruction cache misses), Data Only (write-through, the
  instruction cache off: self-modifying code as on a 68000, except a loop that lies within the first
  six bytes of a half-line, which the 68040 can run from its cache line register with the instruction
  cache off, M68040 UM 4.2; HWProbe COHERENCY measures it), Instruction Only, Disabled. The full
  tables give every RAM page of the layout the mode (memmap.h mm_build). The caches are
  pushed at the end of every disk DMA, where a loader brings in code; exec's CacheControl cannot switch
  on what the setting leaves off. Kickstart's own Boot Options ▸ Disable CPU Caches still switches
  both caches off.
- 68000 Compatibility: Automatic (Enabled), Disabled, Enabled: the rules above.
- Choosing a CPU puts CPU Caches and 68000 Compatibility back on Automatic, which then shows that
  CPU's values. A 68000, 68010 or 68EC020 also turns on 24-bit addressing (memory.md "Memory Options",
  HWX[7] bit 8); Automatic and the other CPUs turn it off. The settings take effect at the next start.
