# Benches

- `q800-hello/`: first Mac-side test for qemu `-M q800 -kernel`. It parses bootinfo, prints on SCC
  channel A (`-serial stdio`) and paints the framebuffer. `make` builds it with m68k-elf-gcc.
  Run it through `common/tools/qemu/drive.py` with `-g 800x600x8` and **`-display cocoa`**: the
  operator watches the window.
- `winuae/casablanca-ref.uae`: MacroSystem Casablanca reference.
  - It runs stock A3000 KS 3.1 plus the Casablanca extension ROM on WinUAE's emulated Casablanca:
    AGA, 68040+MMU, Z3 RAM at 0x40000000.
  - Status 2026-11-29: the firmware decodes and runs from RAM at 0x400xxxxx; the screen stays black
    and no Exec task list yet. **In progress.**
- Real-ROM q800: `-bios "resources/dumps/oldworldmac/1MB ROMs/1993-02 - F1ACAD13 - Quadra, Centris 610,650,800.ROM"`.
- WinUAE A4000 developer preset: `/Volumes/osport/common/tools/winuae/`.

Every run is logged in `../logs/Boot_Attempts_log.md`.
