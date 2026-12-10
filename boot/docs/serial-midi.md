# Serial ports and MIDI

MIDI Clock, serial.device and its MIDI mode, Paula's serial registers, the CAMD driver, SLIP, Kermit and
printing. Index: ../README.md.

## MIDI and the serial ports

Mac MIDI interfaces clock the SCC from outside: they drive a clock on HSKi (pin 2), which the Mac
wires to the channel's CTS and TRxC inputs (Guide to the Macintosh Family Hardware, "Serial I/O
Ports"). Most drive 1 MHz (x32 = 31250 baud), some 0.5 MHz (x16) or 2 MHz (x64).

- Serial Options ▸ MIDI Clock: Automatic, None, 0.5 MHz, 1 MHz, 2 MHz (gadget 160; HWINFO[48] bits
  16-17 modem port, 18-19 printer port; a manual choice sets both). Automatic takes, per port, the
  clock stage 2 measured at the Mac startup (sccclk.h): CTS sampled 4000 times with uneven spacing
  (fewer than 100 changes: no clock, nothing sent), then 64 characters of all ones sent in monosync
  mode with the x1 clock from TRxC and 64 with the baud rate generator at 921.6 kHz; the ratio of the
  RR0 polls while the Tx buffer is full is the ratio of the clocks. TxD stays at mark throughout. A
  clock within 10 % of 0.5, 1 or 2 MHz counts; anything else is None. Log line:
  `[s2] TRxC clock: modem port <kHz> kHz (<n> CTS changes), printer port ...`.
- serial.device MIDI mode: io_Baud 31250 (within 2.5 %) on a port with a MIDI Clock takes receive and
  transmit clock from TRxC (WR11 $28, baud rate generator off) in the clock mode that divides it to
  31250 (WR4 x16, x32 or x64). Without a clock 31250 is refused (SerErr_BaudMismatch): the baud rate
  generator cannot make 31250 within 2.5 % from 3.6864 MHz.
- Serial Options ▸ Paula Serial: Automatic, Modem Port, Printer Port (gadget 161; HWINFO[48] bit 20):
  the SCC channel behind Paula's serial registers ("Paula's serial port" below).
- The debug console (printer port) sends text a MIDI interface would pass to the MIDI devices: with
  a MIDI interface measured on the printer port, Debug Console Automatic resolves to Disabled.

### Paula's serial port

Programs that drive the Amiga serial port themselves (MIDI sequencers, terminal programs, exec's
RawPutChar) find Paula's serial registers on the SCC channel that Serial Options ▸ Paula Serial names
(cart/devices/serial.c, "Paula's serial port"; chip.c custom_write):

- The first SERPER or SERDAT write takes the channel while serial.device has that unit closed; while
  serial.device has it open the writes are dropped (counted in the diagnostic table), and
  serial.device's first open takes the channel back.
- SERPER: 3546895 / (period + 1) baud (PAL colour clock), made by the baud rate generator (nearest
  rate, at most 57600); 31250 within 3 % (periods 109-115, PAL and NTSC values) on a port with a MIDI
  Clock comes from the TRxC clock, as in serial.device's MIDI mode. 8 data bits and 1 stop bit:
  SERDAT's low 8 bits go out (a 7-bit frame then has bit 7 set, a second stop bit); LONG sends 8 bits.
- SERDAT clears SERDATR TBE and TSRE; the SCC's Tx interrupt sets TBE in SERDATR and INTREQ (level 1)
  when the Tx buffer is empty again, as Paula does when the character moves to its shift register.
  TSRE follows RR1 "all sent".
- Received characters wait in a queue of 64 (Paula holds one): SERDATR shows the first with RBF and
  INTREQ RBF (level 5); clearing INTREQ RBF loads the next one. OVRUN comes with the character after
  a loss (SCC overrun or a full queue). RXD reads low while the SCC sees a break.
- ADKCON UARTBRK sends a break (WR5 bit 4).
- TBE and RBF are dispatched by the SCC interrupt itself when the interrupted code is below their
  level, else by the next VIA tick.
- The debug console shares the printer port: Paula Serial on Printer Port with Debug Console Enabled
  mixes the two.

### CAMD driver

`make macmidi` builds out/macmidi, a CAMD driver (amiga/macmidi.c) for MIDI interfaces on the Mac
serial ports, on top of serial.device's MIDI mode. `python3 -I amiga/midi_install.py <hdf>` puts it on
a Workbench volume image as DEVS:Midi/macmidi together with LIBS:camd.library 40.5 (Aminet
mus/midi/camd40; CAMD_LHA = the archive). camd.library loads it when it is first opened; programs
link to the clusters macmidi.out.<n> and macmidi.in.<n>:

| Port | Interface |
|---|---|
| 0 | modem port, bytes as they are |
| 1 | printer port, bytes as they are (serial.device unit 1: Debug Console Disabled) |
| 2-9 | MIDI Timepiece on the modem port, its MIDI ports 1-8 |
| 10 | MIDI Timepiece on the modem port: output to all its ports; input from its other sources |
| 11-18, 19 | the same on the printer port |

- A serial port runs either one plain interface or a MIDI Timepiece; opening the other kind while one
  is open fails. Opening a port without a MIDI Clock for its serial port fails (31250 refused).
- MIDI Timepiece addressing as in Linux sound/drivers/mtpav.c: $F5 n selects port n for the bytes that
  follow, in both directions; a data byte after a port change gets the port's last status byte
  again; real-time bytes go to the current input port. The first open sends $F5 p $FE for p = 0-7
  (the interface's smart routing mode).
- One exec task per serial port in use (priority 20) keeps a read on serial.device and writes what
  ActivateXmit announces; camd.library's transmit and receive functions are called inside
  Disable()/Enable(), as from an interrupt.

### Other serial uses

Modem port = serial.device unit 0; printer port = unit 1 with Debug Console Disabled (Serial Options).
Bit rates 110-57600; 7-wire handshake: HSKo (DTR) out, HSKi (CTS) in, GPi (DCD) as carrier detect.

- AmiTCP/IP over SLIP (a dialled modem, or a null-modem cable to another computer):
  `python3 -I net/slip_install.py <hdf> --local <IP> --peer <IP> [--baud N] [--unit N] [--7wire] [--dns IP]`
  installs AmiTCP/IP 3.0b2 (Aminet comm/net/AmiTCP-bin-30b2.lha) with the archive's rhslip.device
  (`--cslip`: rhcslip.device, header compression), ENVARC:Sana2/rhslip0.config and AmiTCP:bin/startslip,
  started from S:User-Startup. rhslip.device does not dial: the modem gets its dial command first
  (`Echo >SER: "ATDT<number>"` at the line's rate, or a terminal program), then startslip takes the
  line. 7WIRE for a hardware-handshake modem cable above 9600 baud; CD makes the driver follow the
  carrier on GPi. PPP: a SANA-II PPP driver (Aminet comm/net/PPP1_45, ppp.device) takes serial.device
  and the unit the same way and replaces slip0 in startslip; not verified here (the host side of a
  test would need a PPP peer).
- Null-modem file transfer: C-Kermit 5A for the Amiga (Aminet comm/misc/C-Kermit-5A,
  kermit/bin/ckiker.exe as C:kermit; serial.device unit 0, shared): `kermit -i -b 9600 -s <file>` and
  `kermit -i -b 9600 -r` against Kermit on the other computer (`-i`: binary; without it line ends are
  converted).
- Printing: `python3 -I amiga/printer_prefs.py <hdf> --driver ImagewriterII --unit 1` copies Workbench
  3.1's ImagewriterII driver from Storage/Printers to DEVS:Printers and writes ENVARC:Sys/printer.prefs
  (serial port, the unit in the PUNT chunk, which the Printer preferences editor of 3.1 does not show);
  printer.device then prints through serial.device at its default rate (Serial Options ▸ Baud Rate;
  9600 for an ImageWriter II). An ImageWriter on the printer port needs Debug Console Disabled.

## serial.device

cart/devices/serial.c is serial.device. It receives through the SCC interrupt (Mac level 4): the FIFOs
are drained at once, and by every VIA tick as a fallback. The renderer draws at IPL 3, so that the
interrupt gets through, and a long blit drains the FIFOs every 32 lines. Units: "Other serial uses". The
serial configuration word HWINFO[48] (bootcfg.h; the settings block's [9]): "MIDI and the serial ports".
Test: `make sertest`
builds out/sertest, which is to be copied to the Workbench disk and started; the host then runs
`python3 bench/sertest_host.py tcp:127.0.0.1:PORT` (qemu: `-chardev socket,id=sa,host=127.0.0.1,port=PORT,server=on,wait=off
-serial chardev:sa -serial file:B.log`) or `python3 bench/sertest_host.py /dev/cu.usbserial-X` (a
serial adapter on the Mac's modem port, 9600 8N1).
