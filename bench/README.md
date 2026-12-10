# Benches

- `winuae/casablanca-ref.uae`: MacroSystem Casablanca reference. Stock A3000 KS 3.1 plus the Casablanca
  extension ROM on WinUAE's emulated Casablanca: AGA, 68040+MMU, Z3 RAM at 0x40000000. The firmware
  decodes and runs from RAM at 0x400xxxxx; the screen stays black and no Exec task list is shown yet.
- WinUAE A4000 developer preset: `/Volumes/osport/common/tools/winuae/`.
- Real-ROM q800: `-bios "resources/dumps/oldworldmac/ROMDump/1MB ROMs/1993-02 - F1ACAD13 - Quadra, Centris 610,650,800.ROM"`.
