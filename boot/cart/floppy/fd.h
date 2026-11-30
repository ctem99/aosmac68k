/* Floppy drives DF0:-DF3: without floppy hardware (cart/floppy/). The disks are ADF images in RAM;
 * three users share the drive model of drive.c:
 *  - trackdisk.c: trackdisk.device (replaces Kickstart's module), sector I/O straight on the image;
 *  - drive.c: the drive lines on the CIAs (CIA-B PRB outputs, CIA-A PRA inputs) and Paula's disk
 *    DMA with real AmigaDOS MFM tracks generated from the image (mfm.c), for programs that drive
 *    the hardware themselves (trackloaders, disk.resource users);
 *  - the handoff record FDINFO, which keeps the inserted disks across a ColdReboot.
 * Geometry: 80 cylinders, 2 heads, 11 sectors of 512 bytes (3.5" DD, DRT_AMIGA, devices/trackdisk.h). */
#include "../devices/devs.h"          /* vecs.h, exec structures, the device framework */

#define FD_UNITS      4
#define FD_CYLS       80
#define FD_MAXCYL     83               /* the head stops here (drives step a few cylinders past 79) */
#define FD_TRACKS     (2 * FD_CYLS)
#define FD_SECS       11
#define FD_ADF_SIZE   (FD_TRACKS * FD_SECS * 512)    /* 901120 */
#define FD_TRACK_SIZE (FD_SECS * 512)
/* one revolution: 200 ms (300 rpm) at 2 us per MFM cell = 100000 cells = 6250 words
 * (trackdisk internal.i TD_NOMTRACK); one MFM sector is 544 words (1088 bytes) */
#define FD_TRACK_WORDS 6250
#define FD_SEC_WORDS   544
#define FD_GAP_WORDS   (FD_TRACK_WORDS - FD_SECS * FD_SEC_WORDS)   /* 266 */
#define FD_NAME_LEN    112

/* source of a disk (FDINFO flags bits 8-11): a file through DOS (C:Floppy), a SCSI disk of 1760
 * blocks, a file in the Floppies drawer of the boot partition (adffile.c: FFS, or the Mac's HFS) */
enum { FD_SRC_NONE, FD_SRC_FILE, FD_SRC_SCSI, FD_SRC_FFS, FD_SRC_HFS };

struct fdrive {
	u8  present;                 /* drive connected: disk.resource reads its ID, strap mounts DFn: */
	u8  inserted;
	u8  wprot;
	u8  motor;                   /* spindle on (latched at the falling edge of /SELn) */
	u8  cyl, side;               /* head position */
	u8  chng;                    /* /CHNG latch: 1 = active (disk removed, not stepped since insertion) */
	u8  modified;                /* image written since insertion */
	u8  kept;                    /* image buffer kept across a ColdReboot: not exec memory */
	u8  src, srcid;
	u8  mfm_dirty;               /* mfm[] written by DMA and not yet decoded (dev_lock was held) */
	s16 mfm_track;               /* track held in mfm[], -1 = none */
	u16 pad;
	u8  *adf;                    /* FD_ADF_SIZE bytes, 0 = no buffer */
	u16 *mfm;                    /* FD_TRACK_WORDS words: the track under the head */
	u32 counter;                 /* change counter (TD_CHANGENUM) */
	char name[FD_NAME_LEN];
};
extern struct fdrive fd[FD_UNITS];
extern u8 fd_spare_kept;          /* fd_spare is a kept buffer */
extern u8 *fd_spare;              /* a kept buffer no drive uses */

/* mfm.c: AmigaDOS track format (trackdisk mfm.asm; HRM "Disk Subsystem") */
void mfm_encode_track(u16 *out, const u8 *data, int track);     /* FD_TRACK_WORDS words, index at word 0 */
void mfm_unformatted(u16 *out, int track);                       /* track beyond the image */
int  mfm_decode_track(const u16 *mfm, u8 *data, int track, u16 *found);   /* sectors decoded */
int  mfm_find_sync(const u16 *mfm, u32 pos, u16 sync);           /* word index after the next sync, -1 */

/* drive.c */
void fd_model_init(int drives);                 /* resident init (trackdisk.c): drive table, MFM buffers */
void fd_insert(int u, u8 *adf, int wprot, int src, int srcid, const char *name, int kept);
u8  *fd_eject(int u, int *kept);                 /* returns the image buffer (caller frees it unless kept) */
void fd_set_track(int u, int track);             /* trackdisk.c: the head follows its accesses */
void fd_invalidate(int u, int track);            /* image sectors of track changed: drop the cached MFM */
void fd_raw_read(int u, int track, u16 *dst, u32 words, int flags);
void fd_raw_write(int u, int track, const u16 *src, u32 words, int flags);
u32  fd_rot_pos(void);
int  fd_keepable(u32 adf);                       /* the buffer can stay across a ColdReboot */                           /* rotation position in words */
void fd_handoff_write(int u);                    /* FDINFO record of unit u from fd[u] */
int  fd_handoff_valid(void);
u32  fd_handoff_flags(int u);
u8  *fd_handoff_buf(int u);
const char *fd_handoff_name(int u);
int  fd_drives_setting(void);                    /* HWINFO[17] bits 20-22: drives 1-4 (0 = 2) */
/* hooks from vecs.c / chip.c (weak there) */
u8   fd_tick(u32 via_clocks);                    /* VIA tick, IPL 6: CIA-B ICR flags to raise (FLG) */
void fd_dsklen(u16 v);                           /* DSKLEN write (custom_write, IPL 7) */
void fd_prb(u8 out);                             /* CIA-B PRB output lines after a PRB/DDRB write */
u8   fd_pra(void);                               /* CIA-A PRA bits 2-5 of the selected drives */
void fd_reserve(int (*mapped)(u32 lo, u32 hi), void (*res)(u32 lo, u32 hi));   /* add_fast_ram */

/* trackdisk.c: macscsi.device from a task (bootmenu, resident init) */
struct scsireq { u8 port[34]; u16 pad; u8 io[48]; u8 geo[32]; int id; };
int  scsi_open(struct scsireq *r, int id);
void scsi_close(struct scsireq *r);
int  scsi_doio(struct scsireq *r, u16 cmd, u32 data, u32 len, u32 off);
int  fd_insert_from(int u, int (*fill)(u8 *buf, void *arg), void (*name)(const u8 *buf, void *arg, char *out),
                    void *arg, int wp, int src, int srcid);
/* adffile.c: ADF files in the Floppies drawer of the boot partitions, read before DOS runs */
int  fdf_scan(void);                             /* number of ADF files found (at most FDF_MAX) */
int  fdf_scan_dir(const char *drawer, u32 size); /* the same for any drawer and size (0: any) */
int  fdf_blocks(int i, int (*f)(u32 i, u32 blk, void *arg), void *arg, int *unit, u32 *start);   /* file i's blocks in order */
const char *fdf_label(int i);
int  fdf_load(int u, int i, int wp);             /* into unit u; 0 = done */
int  fdf_writeback(int u);                       /* a modified disk of unit u back into its file */
#define FDF_MAX 16

/* trackdisk.c */
void fd_notify(int u);                           /* change interrupts of unit u (task context) */
extern volatile u32 fd_dma_c, fd_wdma_c, fd_steps_c;
