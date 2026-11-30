/* aos31mac68k: resident stub of the Early Startup Control (RomTag "bootmenu", bm_tag.S). At cold
 * start it reads the mouse button (CIA-A PRA /FIR0, bit 6, Amiga Hardware Reference Manual appendix F;
 * the extension answers it from the Mac button) and looks for the RomTag the menu leaves for the start
 * after its ColdReboot (bootmenu.c InstallKickTag). With neither, nothing more happens: no menu code is
 * loaded. Otherwise it reads the menu module from the payload partition through macscsi.device (no DOS:
 * mkimage.py records the module's blocks in the module table, bm_calls.h), relocates it into allocated
 * memory (one HUNK_CODE with HUNK_RELOC32; dos/doshunks.h) and calls its entry with the call table
 * below. A disk without the module boots on, with a log line. */
#include <exec/types.h>
#include <exec/memory.h>
#include <exec/io.h>
#include <exec/resident.h>
#include <exec/execbase.h>
#include "bm_lvo.h"
#include "bm_calls.h"
#include "../floppy/fdf.h"
#include "../../caps.h"
#include "../../autocfg.h"

#define HWINFO   ((volatile ULONG *)0x00F7F000)
#define HW_MAGIC 0x414F5348
#define HWX      ((volatile ULONG *)(0x00F7F000 + HWX_OFF))
#define SysBase  (*(struct ExecBase **)4)

#ifdef RELEASE
#define puts_(s) ((void)(s))
#define dec_(v) ((void)(v))
#else
extern void puts_(const char *s);
extern void dec_(ULONG v);
#endif
extern int chip_set;
extern unsigned int cpu_attn_real;           /* m68k.c */
extern volatile UBYTE joy_on;
extern int adb_from_amiga(UBYTE raw);
extern struct mem_info mem_info;
extern int diag_run(UBYTE *res);
extern int  fd_menu_info(int u, char *name, int len);
extern void fd_menu_eject(int u);
extern void fd_menu_protect(int u, int wp);
extern int  fd_load_scsi(int u, int id, int wp);
extern unsigned int fd_scsi_images(void);

static const char title[] = "Amiga Early Startup Control";    /* bootmenu.c MSG_MAIN_TITLE */

static int disk_io(int write, unsigned int lba, unsigned int n, void *buf)
{
struct MsgPort  *mp;
struct IOStdReq *io;
int              err = -1;

	if (HWINFO[0] != HW_MAGIC || HWINFO[1] < 3)
		return -1;
	if ((mp = CreateMsgPort())) {
		if ((io = (struct IOStdReq *)CreateIORequest(mp, sizeof(struct IOStdReq)))) {
			if (!OpenDevice("macscsi.device", HWINFO[16], (struct IORequest *)io, 0)) {
				io->io_Command = write ? CMD_WRITE : CMD_READ;
				io->io_Data    = buf;
				io->io_Length  = n * 512;
				io->io_Offset  = lba * 512;
				err = DoIO((struct IORequest *)io);
				CloseDevice((struct IORequest *)io);
			}
			DeleteIORequest((struct IORequest *)io);
		}
		DeleteMsgPort(mp);
	}
	return err;
}

static const struct bm_calls calls = {
	BMC_MAGIC, BMC_VERSION, sizeof(struct bm_calls),
	(volatile unsigned int *)0x00F7F000, title, disk_io,
#ifdef RELEASE
	0, 0,
#else
	puts_, (void (*)(unsigned int))dec_,
#endif
	&chip_set, &joy_on, (int (*)(unsigned char))adb_from_amiga, &mem_info, (int (*)(unsigned char *))diag_run,
	fd_menu_info, fd_menu_eject, fd_menu_protect, fd_load_scsi, fd_scsi_images,
	fdf_search, fdf_stopped, fdf_volume, fdf_load,
	(volatile unsigned int *)CAPS_ADDR,
#ifdef CHIPSET_AGA
	2,
#else
	0,
#endif
	&cpu_attn_real,
};

static ULONG sum(const ULONG *l, ULONG n)
{
ULONG s = 0;

	while (n--)
		s += *l++;
	return s;
}

/* the module, relocated into allocated memory: its entry, or 0 and *why */
static ULONG *load(ULONG *size, const char **why)
{
ULONG *t, *f = 0, *m = 0, lba, blocks, bytes, n, *p, *end, i;

	*why = "no memory";
	if (!HWINFO[23] || !(t = AllocMem(512, MEMF_PUBLIC)))
		return 0;
	*why = "no module table on the boot disk";
	lba = HWINFO[23] - BMOD_TABLE;
	if (!disk_io(0, lba, 1, t) && t[0] == BMOD_MAGIC && t[1] == 1 && t[127] == ~sum(t, 127)) {
		lba = t[2]; blocks = t[3]; bytes = t[4];
		*why = "no memory";
		if (blocks && bytes <= blocks * 512 && (f = AllocMem(blocks * 512, MEMF_PUBLIC))) {
			*why = "read error";
			if (!disk_io(0, lba, blocks, f)) {
				*why = "checksum";
				if (~sum(f, blocks * 128) == t[5]) {
					/* HUNK_HEADER, no names, one hunk; HUNK_CODE; HUNK_RELOC32 groups; HUNK_END */
					*why = "not a load file of one hunk";
					end = f + bytes / 4;
					n = f[7];
					if (f[0] == 0x3F3 && !f[1] && f[2] == 1 && !f[3] && !f[4] && f[6] == 0x3E9 &&
					    n <= (f[5] & 0x3FFFFFFF) && f + 8 + n < end) {
						*size = (f[5] & 0x3FFFFFFF) * 4;
						*why = "no memory";
						if ((m = AllocMem(*size, MEMF_PUBLIC | MEMF_CLEAR))) {
							CopyMem(f + 8, m, n * 4);
							p = f + 8 + n;
							if (*p == 0x3EC)
								for (p++; p < end && *p; p += 2 + p[0])
									for (i = 0; i < p[0] && p + 2 + i < end; i++)
										if (p[2 + i] <= n * 4 - 4)
											*(ULONG *)((UBYTE *)m + p[2 + i]) += (ULONG)m;
							if (p >= end || (*p && *p != 0x3F2)) {
								*why = "not a load file of one hunk";
								FreeMem(m, *size);
								m = 0;
							} else {
								puts_("[bootmenu] menu module: "); dec_(bytes); puts_(" bytes from block ");
								dec_(lba); puts_("\n");
								CacheClearU();
							}
						}
					}
				}
			}
			FreeMem(f, blocks * 512);
		}
	}
	FreeMem(t, 512);
	return m;
}

/* a number key 1-8 down now (keyboard.device KBD_READMATRIX, devices/keyboard.h: raw key k is bit
 * k & 7 of byte k >> 3; raw keys $01-$08 = 1-8): its number, else 0 */
static int matrix_key(void)
{
struct MsgPort  *mp;
struct IOStdReq *io;
UBYTE            mx[16];
int              k = 0, i;

	for (i = 0; i < 16; i++)
		mx[i] = 0;
	if ((mp = CreateMsgPort())) {
		if ((io = (struct IOStdReq *)CreateIORequest(mp, sizeof(struct IOStdReq)))) {
			if (!OpenDevice("keyboard.device", 0, (struct IORequest *)io, 0)) {
				io->io_Command = 10;              /* KBD_READMATRIX */
				io->io_Data    = mx;
				io->io_Length  = 16;
				if (!DoIO((struct IORequest *)io))
					for (i = 1; i <= 8 && !k; i++)
						if (mx[i >> 3] & (1 << (i & 7)))
							k = i;
				CloseDevice((struct IORequest *)io);
			}
			DeleteIORequest((struct IORequest *)io);
		}
		DeleteMsgPort(mp);
	}
	return k;
}

ULONG bm_stub_init(void)
{
ULONG       *m, size = 0;
const char  *why;
int          held = !(*(volatile UBYTE *)0xBFE001 & (1 << 6)), key = 0;

	/* a number key: held at the Mac startup (stage 2 hands it over in HWX[5]) or down at this cold
	 * start; not the profile already in use (the start after the one that chose it) */
	if (HWX[0] == HWX_MAGIC) {
		if (!(key = (int)HWX[5]) && (key = matrix_key()) && HWX[4] == (ULONG)key)
			key = 0;
		HWX[5] = (ULONG)key;
	}
	if (!held && !key && !FindResident((STRPTR)title))
		return 0;
	if (!(m = load(&size, &why))) {
		puts_("[bootmenu] Not loaded: menu module ("); puts_(why); puts_(")\n");
		return 0;
	}
	((ULONG (*)(const struct bm_calls *))m)(&calls);
	FreeMem(m, size);
	return 0;
}
