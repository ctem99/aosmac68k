# aos31mac68k — design decisions

## D1. AmigaOS 3.1 with no Amiga chipset (operator direction, 2026-11-29; clarified the same day)

A 68k Mac has no OCS/ECS/AGA chipset. AmigaOS 3.1 must therefore run without it, and its graphics must
come from the Mac's own video hardware, porting what Mac OS 68k can do to AmigaOS.

**DraCo is an analogy, not the design.** The operator named the MacroSystem DraCo as an example of
AmigaOS running on non-Amiga 68k hardware, not as a template to copy. The design is open. Where
the analysis below matches a good design on its own merits, it can be adopted. DraCo's specific
choices are not binding: for example, turning graphics.library drawing off and relying on an
add-on RTG system.

The operator is gathering more sources as the work goes.

### Reference: what the DraCo ROM does (file-grounded, analysed 2026-11-29)

Inputs:
- `resources/dumps/casablanca/dec_40081400_draco.bin`, base 0x40081400;
- the Kickstart dump `dec_40001000_amiga.bin`: 40.68, base 0xF80000, A3000 variant;
- the 3.1 sources' `.sfd` files for function names.

Tools: `common/tools/amiga/romtag_scan.py`, `sfd_lvo.py`, `disasm/dis.py --arch m68k`.

**Residents.** 21 residents, alongside the Kickstart's 42. Kickstart `graphics.library` 40.24 stays.
- System: `draco.resource`, `dracommu.library`, `dracospecial`.
- Devices and input: `dracoscsi.device`, `dracodisk.device`, `dracofdc.resource`,
  `dracokeyboard.resource`, `dracomouse.resource`.
- Clock: `dracobattclock.resource`, `battclock.resource` v40.
- Chip replacements: `cia.resource` 39.10, `timer.device` 39.10.
- Graphics: `dracographics.library`, `ovlgfx.library`, `dmotion.library`.
- Boot: `dracobootmenu`, `dracobootpic.resource`, `dracofinal`.

**Graphics.** `dracographics.library` 1.5 patches `graphics.library` from a table at 0x40099ae0.
- Each entry is `{UWORD selector, WORD LVO, LONG stub}`. The selector's low byte names the library
  (`'E'` exec, `'G'` graphics, `'I'` intuition, `'L'` layers; routine at 0x40099a8c). Its high
  byte is `'x'` (always) or `'2'`/`'3'` (conditional on a flag at `$462` in its base).
- `SetFunction` points the vector at stub+8. Stub+0 gets `'DCGP'` and stub+4 the old vector,
  which a restore routine (0x40099a32) uses to undo the patch.
- 21 graphics functions are made **no-ops**: their stub code (0x40099ce6 / 0x40099cf0) is a bare
  `rts`. These are the blitter, copper, sprite and planar-drawing calls: BltBitMap, BltTemplate,
  BltPattern, BltClear, WaitBlit, RectFill, Draw, Text, SetRast, Flood, AreaEnd, ReadPixel,
  WritePixel, ReadPixelLine8, BitMapScale, DrawEllipse, DrawGList, RemIBob, MoveSprite, LoadView,
  FreeCprList.
- **MakeVPort** (stub 0x40099e2e) and **VBeamPos** (stub 0x4009a232) get real replacement code.
- Intuition DisplayAlert and GetDefaultPubScreen are always patched; exec Alert and intuition
  DoGadgetMethodA are patched conditionally.
- Related strings: "blitter access", "Draco Alert", "altais", `retina.library`, and the
  dracobootmenu option "CyberGraphX Graphics _Emulation:".

**Reading (INTERPRETATION).** On a DraCo, the visible display comes from an RTG system:
CyberGraphX on the Altais board, through `retina.library`. `dracographics` only neuters the
chip-graphics paths, so nothing touches absent hardware.

This is one way to do it. Other designs are open, for example graphics.library drawing into Mac
framebuffer memory itself. The choice is to be made on its merits, not by following DraCo.

**Other exec patches** (direct `SetFunction` on ExecBase):
- `dracospecial`: CacheControl, Alert, ColdReboot, CachePreDMA, CachePostDMA (cache/DMA control and
  reboot without Amiga hardware);
- `draco.resource`: InitResident. This is a boot trace: when bit 6 of `$4000002f` is set, it prints
  each resident's name through a `"%s"` call.
- `dmotion.library`: AddIntServer;
- `dracofinal`: OpenDevice, OpenLibrary;
- `ovlgfx.library`: patches `draco.resource` slot -102;
- `dracokeyboard` / `dracomouse`: slot -42 of a resource they look up by name.

### Mac-side sources for the video work (in `resources/os/src/macos/`, see `_SOURCES.md`)

- **SuperMario (1994-02-09 dump):**
  - Slot Manager: `OS/SlotMgr`;
  - QuickDraw: `QuickDraw/`;
  - the declaration-ROM video drivers: `DeclData/DeclVideo/{DAFB,RBV,V8,Sonora,Civic,CSC,…}`;
  - `Drivers/Video` (JMFB, TFB).

  `DeclVideo/DAFB/DAFBDriver.a` names "Wombat/WLCD" machines in its header (around lines 40–48).
  That Wombat is the Quadra 800 family is §11.c, to be checked in the source's Gestalt or
  HardwarePrivateEqu tables. This driver is the first reference for a Mac-video RTG board driver.
- **mac_rom:** 68000 ROMs (128K to SE). Useful for ROM boot and low-memory conventions; it predates
  Color QuickDraw and the Slot Manager.
- **System7_x86:** an unverified reimplementation; read-only cross-check at most.
- **Added 2026-11-29:** each folder has a `_SOURCE.md`.
  - Picasso96 board-driver interface: `resources/sdk/amigaos/P96CardDevelop/` (`boardinfo.h` plus
    the iComp wiki spec).
  - CyberGraphX application API: `resources/sdk/amigaos/CGraphX-DevKit/`.
  - Apple *Designing Cards and Drivers*, 3rd edition: `resources/docs/`.
  - Linux and NetBSD 68k Mac framebuffer and NuBus code: `resources/os/src/{linux,netbsd}/`.
  - qemu's q800 and DAFB models: `resources/tools/qemu/`.
  - AROS's m68k Amiga port and its RTG pieces: `resources/os/src/aros/`.
  - The Quadra 800 ROM: `resources/dumps/oldworldmac/`.
  - Apple Developer Notes in `resources/docs/`: Centris 610/650 and Quadra 800 (96 pages),
    Quadra 610/650 with a Quadra 800 update, and Quadra 900.

## D2. Interrupts and direct chipset accesses without Paula (PROPOSAL, for the operator to decide)

**Facts** (file-grounded; `analysis/hw_boundary_3.1.md`):
- exec's interrupt model is Paula's INTENA/INTREQ: 14 source bits plus the master bit, dispatched by
  the level-1..6 autovector handlers in `interrupts.asm`.
- Disable()/Enable() and the `DISABLE`/`ENABLE` macros write `$DFF09A` directly. That is how
  user-mode code masks interrupts on an Amiga, and it is compiled into ROM modules and into
  applications.
- On a Quadra, `$DC0000–$DFFFFF` and `$BFD000–$BFEFFF` are ordinary RAM.

**Proposal.**
1. **Mac exec variant (`MACHINE_MAC`).**
   - Its level-1..6 handlers read the Mac sources (VIA1/VIA2 IFR/IER, SCC, SCSI, …) and translate
     them into the same `IntVects` dispatch, against a **software INTENA/INTREQ**.
   - Mac sources are mapped onto INTREQ bits. DraCo did the same: its SCSI arrives as AUD0, its
     motion card as COPER and its mouse as AUD2 (WinUAE `draco.cpp` header).
   - exec's own Disable/Enable/Cause update the software state.
2. **Shadow chipset page under the 68040 MMU.**
   - Map `$DFF000` (and the CIA pages) to a write-protected RAM page holding the current
     INTENAR/INTREQR/DMACONR values. Reads return those values.
   - Writes raise an access fault. The Format $7 frame carries the fault address, the SSW and up to
     three pending write-backs (address and data) that the handler must complete
     (`resources/docs/M68040_Users_Manual_1993.pdf` §8.4.6, p. 8-24, and p. 8-7). The handler
     emulates INTENA/INTREQ/DMACON/SERDAT and retires the write-back without performing it.
   - This keeps inlined DISABLE/ENABLE in ROM modules and applications working without patching
     them.
3. **A0 = $DFF000 for interrupt servers** stays true by convention, since it now points at the
   shadow page.

**To verify.** qemu q800's MMU and its Format $7 frames (the bench), WinUAE's 68040 MMU fault frames
(fixed upstream 2026-11-29), and the cost of a trap per DISABLE on a 25/33 MHz 68040.

## D3. Mac machine layer as a "cartridge" plus residents in RAM at $F00000 (PROPOSAL; file-grounded)

**Facts** (3.1 source, `v40_src/kickstart/exec/`):
- `romconstants.i` 47–48: `CART_LOWER = $F00000`, `CART_UPPER = $F80000`. `coldstart.asm` 1043–1059:
  exec's RomTag `scanBounds` = its own ROM, the optional EXTROM, and `CART_LOWER..CART_UPPER`.
- `coldstart.asm` 428–441 is the diagnostic-cartridge intercept: if the word at `$F00000` is
  `DIAG_CART` (= `OLD_ROMS` = `$1111`, `romconstants.i` 268–269), exec jumps to `$F00000 + INITOFFSET`
  (= 2, `constants.i` 29) early in coldstart, with the return address in A5.
- `initializers.asm` 338–530: KickMemPtr/KickTagPtr/KickCheckSum is an alternative injection path,
  through a valid previous ExecBase.
- `exceptions.asm` 520–541: on a 68040, exec "effectively turns off the MMU" through the
  transparent-translation registers:
  - `DTT0 = $0000C040`: 0–16 MB, serialised, uncached;
  - `DTT1 = ITT0 = ITT1 = $00FFC000`: everything, cached write-through.
- On a Quadra, `$F00000–$F7FFFF` and `$F80000–$FFFFFF` are plain RAM. The bench runs the stock ROM
  image at `$F80000` (BA-004).

**Proposal.**
- The loader places the stock Kickstart at `$F80000` and a **Mac cartridge** at `$F00000`, both in RAM.
  The cartridge is `$1111` plus a `JMP` to early init, followed by RomTag-bearing Mac residents.
  The Kickstart is unmodified.
- **Early hook:** VIA and SCC quiesce, a debug console on SCC A, and a note of the Mac hardware from the
  loader's bootinfo; then return through A5.
- **COLDSTART residents,** initialised by exec before graphics. Priorities are to be chosen against
  the ROM list from `romtag_scan.py`.
  - Reprogram the TT registers:
    - I/O `$50000000`–: serialised, uncached;
    - the framebuffer (NuBus slot space): uncached;
    - RAM: cached.
  - Build page tables holding the **shadow chipset page** (D2): writes to `$DFF000`/CIA fault and are
    emulated, reads come from the shadow.
  - Install the Mac interrupt dispatch, mapping VIA/SCC/SCSI sources onto INTREQ bits, and a beam
    and VBL source (VIA timer or the macfb VBL) that advances the shadow VPOSR/VHPOSR.
- **Replacement residents,** shipped later in the same cartridge. A higher version or equal-version
  priority wins in `addRomTag` (D1 notes): timer.device, cia.resource, keyboard/gameport through ADB,
  serial, scsi, battclock, and a graphics patch layer (D1).
- **Toolchain:** the cartridge is our own code (m68k-elf-gcc / GNU as), so it does not wait for SAS/C.

## D4. Loading and the cost of interrupt switches (operator idea + measurements, 2026-11-30; PROPOSAL)

**Loader, A/UX-style.** A Mac OS (System 7) application on a small HFS startup disk plays the DraCo
extension ROM's role from the Mac software side, as A/UX Startup launched A/UX. (A/UX 3.1 disks are in
`resources/os/hddump/appleaux/AUX31` and `resources/os/install/appleaux` for study.) While the Toolbox
is still available, the loader:
- reads the Kickstart image and the Mac cartridge files;
- asks Gestalt and the Slot Manager for RAM, the framebuffer base, rowbytes, depth and the machine type;
- turns Mac OS interrupts off;
- copies Kickstart to $F80000 and the cartridge (D3) to $F00000;
- passes the hardware facts in a fixed block, sets up the MMU and jumps to $F800D2.

The q800 `-kernel` bench stays the fast path for development.

**Interrupt switches (the speed concern).** Measured in stock Kickstart 3.1 40.063 (`tools` scan of the
image):
- 171 `move.w #imm,$DFF09A.l` sites, of which 75 DISABLE (`33FC 4000 00DF F09A`) and 86 ENABLE
  (`33FC C000 00DF F09A`);
- plus 16 `$DFF09C` (INTREQ) sites.

Trapping each on the MMU (D2) costs an exception round trip per DISABLE/ENABLE, and exec's
Signal/PutMsg paths take them constantly. Ways round it, from least to most hacky:
1. **Load-time rewrite.** The loader rewrites the 161 DISABLE/ENABLE sites in the RAM copy of Kickstart
   so their address points at a **soft-INTEN cell** in plain, non-trapping RAM instead of $DFF09A.
   - Same 8 bytes, no trap.
   - The Mac interrupt dispatcher reads that cell: `$4000` means disabled, `$C000` enabled.
   - The pattern is exact and fixed-length; count and verify it against the source (62 `_intena` macro
     uses expand to these sites).
2. **Lazy masking.**
   - If a Mac interrupt arrives while the soft-INTEN cell says disabled, the dispatcher masks the
     source at the VIA (or raises the stacked IPL) and records it as pending.
   - It then write-protects only the soft-INTEN page, so that the **next** ENABLE write traps once,
     replays the pending interrupt and unprotects the page.
   - Fast path, with no interrupt during the disabled window: zero traps.
3. **Same treatment for applications.** A LoadSeg hook (SetPatch-style) applies the rewrite to
   loaded programs. Programs it misses still work through the D2 trap path, just more slowly.

Other INTENA bits (source enables) and INTREQ writes stay on the D2 trap path. They are rare, or
happen once per interrupt.

## D5. Can the Mac's video emulate OCS/ECS/AGA? (vision, 2026-11-30; file-grounded facts, estimates marked)

**Facts.** Quadra 800 built-in video (`resources/docs/Mac Centris(-)-Quadra 800.pdf`, around lines 960–993 of
its text; Table 1-4):
- a framebuffer in separate VRAM, 512 KB or 1 MB;
- up to 16 bpp (32,768 colours), with a CLUT/DAC;
- the frame-buffer controller in the memory controller provides timing only: no blitter, copper or
  sprites;
- 8 bpp at up to 832×624 with 512 KB; 16 bpp at 640×480, 800×600 or 832×624 with 1 MB.

The PDS is wired to the 68040's pins unbuffered (140-pin connector, slot space $E000 0000); there are
also 3 NuBus slots.

**Three tiers.**
1. **Software "virtual chipset"** on the 68040, built on D2's shadow chipset page.
   - Writes to custom registers are emulated: COLORxx → CLUT, BPLxPT/BPLCON/DIWSTRT… → display state,
     BLTSIZE → a synchronous software blit, COP1LC → the copper list is interpreted per frame.
   - Each frame, bitplanes in "chip RAM" (ordinary RAM) are converted planar-to-chunky into VRAM.
   - Colour fits:
     - AGA 8-bitplane, 256 colours → 8-bit CLUT, 1:1;
     - OCS/ECS 32/64 (EHB) colours → CLUT;
     - HAM6 (12-bit) fits 15-bit direct colour;
     - HAM8 only approximately.
   - Resolution: a PAL low-res 320×256 screen doubled to 640×512 fits the 832×624 mode.
   - Hack for speed: MMU write-protect bitplane pages, so only pages written since the last frame are
     re-converted.
   - Reference implementation in the corpus: WinUAE `custom.cpp`/`blitter.cpp`/`drawing.cpp`.
   - Expected fidelity (ESTIMATE; to measure on the bench):
     - Workbench and system-friendly programs: plausible;
     - copper per-line effects: costly;
     - cycle-exact games and demos at 50 fps on a 25–33 MHz 68040: not realistic.
   - **OCS/ECS first (operator, 2026-11-30).** The tier-1 target is an OCS/ECS-level virtual chipset; AGA
     comes later or never.
     - Up to 6 bitplanes in low-res (5 plus EHB/HAM6) and 4 in high-res.
     - 32-entry palette of 12-bit colours (fits the 8-bit CLUT); HAM6's 12-bit colour fits 15-bit direct
       colour exactly.
     - No AGA fetch modes or wide sprites.
     - Bitplane data per frame (computed): 320×256×5 low-res = 51,200 B; 640×256×4 high-res = 81,920 B;
       ECS Productivity 640×480×2 = 76,800 B. An AGA 640×512×8 screen is 327,680 B, 4–6× more.
     - ECS Productivity 640×480 (31 kHz) maps 1:1 onto the Quadra's 640×480 modes.
     - The stock ROM on the bench (40.063, A500/A600/A2000) is an OCS/ECS Kickstart. It stops on the
       beam counter (BA-004/005), which is the first register a virtual ECS provides. So cartridge
       step 2 is also "virtual ECS v0".
2. **RTG native mode** for speed: graphics.library and intuition draw straight into the Mac framebuffer
   (D1). The two coexist; the virtual chipset is the compatibility path.
3. **Real chipset in hardware:** an FPGA card running an open AGA core
   (`resources/tools/amiga/Minimig-AGA_MiSTer`, GPL), with its own chip RAM and video output.
   - It would sit in the Quadra's PDS, where the 68040 bus arrives unbuffered (the operator already holds
     50-mil PDS connector datasheets).
   - The Quadra's 68040 becomes the Amiga's CPU, and OCS/ECS/AGA fidelity is that of the core.
   - The bigger dream: one FPGA with `macqd700-soc` and the AGA core.

### Open

- **The Kickstart dump is stock.** Checked 2026-11-29: `dec_40001000_amiga.bin` is byte-identical to
  Commodore's A3000 Kickstart 3.1 40.068 (`resources/dumps/amiga/_SOURCES.md`). DraCo does not modify
  Kickstart; every adaptation is in its extension ROM.
- **How DraCo's `cia.resource` / `timer.device` take effect.** They have the same `rt_Version`
  (39) as the Kickstart's and a lower `rt_Pri`. Under exec `addRomTag`
  (`v40_src/kickstart/exec/initializers.asm`) the Kickstart ones would be kept. The
  `InitResident` patch is only a trace, so the mechanism is still unidentified.
- **Where 3.1 writes the chipset directly, outside the patched LVOs.** Examples: exec's own
  coldstart and interrupt code, and `intuition`/`graphics` internals. This needs the source
  (`v40_src/kickstart/hardware/`, the exec machine variants).
- **What the patched OpenDevice / OpenLibrary do** (name redirection is a guess; unchecked).
- **RTG layer:** CyberGraphX vs. Picasso96, and its board-driver API. Not in the corpus.
