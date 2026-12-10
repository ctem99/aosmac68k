# Benches

- `winuae/casablanca-ref.uae`: MacroSystem Casablanca reference. Stock A3000 KS 3.1 plus the Casablanca
  extension ROM on WinUAE's emulated Casablanca: AGA, 68040+MMU, Z3 RAM at 0x40000000. The firmware
  decodes and runs from RAM at 0x400xxxxx. The screen stays black, and no Exec task list is shown.
- WinUAE A4000 developer preset: kept outside this repository.
- Real-ROM q800: `-bios "<1 MB ROM F1ACAD13 of the Quadra 800 and Centris/Quadra 610/650>"`.
