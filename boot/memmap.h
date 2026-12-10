/* aosmac68k memory layout: where AmigaOS's memory lies in the Mac's physical RAM and how the 68040
 * MMU presents it at the Amiga addresses. Shared by stage 2 (stage2.c: the layout and the boot tables
 * of the cold start) and the cartridge (cart/vecs.c, cart/chip.c: the same at a ColdReboot, and the
 * full tables). Header only; u32 comes from the includer.
 *
 * Logical map (Amiga addresses):
 *   $000000-chip     chip RAM; below 2 MB the rest of $000000-$1FFFFF mirrors it, as Agnus wraps
 *                    chip addresses on a machine with less chip RAM (Amiga HRM, memory map)
 *   2 MB-$9FFFFF     fast RAM (from the larger of chip and 2 MB), as far as RAM is left; with the
 *                    low placement the block's 1 MB at its own physical address (MMX_VIEW) 1 MB
 *                    above that start
 *   $BFD000, $BFE000 CIA-B and CIA-A cells (pages of the block)
 *   $C00000-$DBFFFF  exec's $C00000 memory, in whole 256 KB blocks (coldstart.asm sizeExtMem,
 *                    romconstants.i EXT_MEM_LOWER/UPPER/BLOCK) as far as RAM is left
 *   $DFF000          custom chip cells; writable aliases $DFE000 (custom), $DFD000 (CIA-A),
 *                    $DFC000 (CIA-B), $DFA000 (page 0); $DFB000 (cartridge's vector table) is the
 *                    cartridge's own (chip.c)
 *   $F00000-$FFFFFF  the block (below)
 *   16 MB up         fast RAM, the rest
 *   Every other page below 16 MB has nothing behind it: it maps the zero page, which reads as 0;
 *   the full tables make it read only, and the cartridge drops writes to it (chip.c).
 *   $40000000 up     Mac I/O and video, transparent (DTT0/ITT0, DTT1/ITT1), noncachable serialized.
 *
 * The block (1 MB, one piece of physical RAM):
 *   $F00000-$F4DBFF  cartridge (link.ld: image, data copy, RAM log, crash record, the pages of $BFF000 and
 *                    vbr_tab; from $F4D000 .hibss, zeroed buffers outside the image)
 *   $F4DC00-$F4DFFF  the Mac ROM's exception vectors as stage 2 found them ($0-$3FF; stage2.S
 *                    takeover): a Mac restart from AmigaOS puts them back first (cart/bootmenu/
 *                    bootmenu.c, Full Check...)
 *   $F4E000          custom chip cells   $F4F000 CIA-A cells   $F50000 CIA-B cells
 *   $F51000          zero page           $F52000 scratch page (chip.c: a dropped write, traced)
 *   $F53000-$F56FFF  boot tables: the cold start up to the cartridge's resident init, and every
 *                    ColdReboot (cart.S goaway)
 *   $F57000-$F7EFFF  full tables (cartridge's resident init on)
 *   $F7F000-$F7FFFF  handoff page: HWINFO, RTGINFO, floppy and picker records, the bootinfo copy
 *                    of the -kernel bench at $F7F800, the layout record at $F7FC00, the MMU switch of
 *                    the cold start at $F7FF00 (stage2.S takeover)
 *   $F80000-$FFFFFF  Kickstart
 *
 * Physical placement (struct mm_par): "low" puts chip RAM at physical 0 and the block directly above
 * it, 1 MB above the end of chip RAM and its mirror (that 1 MB is fast RAM), fast RAM in the rest of RAM; "top" puts chip RAM, the block and the fast RAM asked for at
 * the top of the highest RAM range and leaves the RAM below it alone; "fixed" keeps the block where
 * it is (a ColdReboot of the same Mac startup, or the -kernel bench, where qemu loads it at $F00000)
 * and lays out the rest of the same region again. Chip RAM is the lowest RAM of the region outside
 * the block, fast RAM the rest, in ascending physical order.
 *
 * 68040 tables (M68040 UM section 3.2): 4 KB pages; root table 128 x 32 MB, pointer tables
 * 128 x 256 KB (512 bytes, 512-aligned), page tables 64 x 4 KB (256 bytes, 256-aligned). Every
 * 256 KB span below 16 MB with nothing behind it shares one page table. */
#ifndef MEMMAP_H
#define MEMMAP_H

#define MM_FN static __attribute__((unused))

#define MM_BLOCK        0x00F00000u
#define MM_BLOCK_SIZE   0x00100000u
#define MM_ROMVEC       0x00F4DC00u
#define MM_CUSTOM_CELLS 0x00F4E000u
#define MM_CIAA_CELLS   0x00F4F000u
#define MM_CIAB_CELLS   0x00F50000u
#define MM_ZERO_PAGE    0x00F51000u
#define MM_SCRATCH_PAGE 0x00F52000u
#define MM_BOOT_TAB     0x00F53000u
#define MM_FULL_TAB     0x00F57000u
#define MM_TAB_END      0x00F7F000u
#define MM_HANDOFF      0x00F7F000u
#define MM_BOOTINFO     0x00F7FA00u
#define MM_REC_ADDR     0x00F7FC00u
#define MM_STUB         0x00F7FF00u
#define MM_KS           0x00F80000u
#define MM_CHIP_MAX     0x00800000u
#define MM_LOW16        0x01000000u
#define MM_IO           0x40000000u
#define MM_EXT_LO       0x00C00000u
#define MM_EXT_HI       0x00DC0000u
#define MM_EXT_BLOCK    0x00040000u
/* TT registers (M68040 UM 3.3.1): $40000000-$7FFFFFFF and $80000000-$FFFFFFFF, enabled, both
 * modes (S field 1x), noncachable serialized (CM 10) */
#define MM_TT0          0x403FC040u
#define MM_TT1          0x807FC040u
#define MM_TT0_SUPER    0x403FA040u    /* the same, supervisor only (S field 01): 24-bit addressing */
#define MM_TT1_SUPER    0x807FA040u
/* the RAM layout's word of HWX (autocfg.h, handoff page $F7F900; settings block [53], checked by
 * [54] = ~[53]): bits 0-2 Picasso96 memory (mm_p96_bytes), bit 8 24-bit addressing in user mode */
#define MM_HWX_MAGIC    ((volatile u32 *)0x00F7F900)
#define MM_HWX7         ((volatile u32 *)0x00F7F91C)
#define MM_X7_P96       0x00000007u
#define MM_A24          0x00000100u

/* page descriptor attributes (M68040 UM 3.2.3): PDT 01 resident, CM bits 6-5, W bit 2 */
#define MM_CB   0x21u            /* copyback: RAM only the CPU reads and writes */
#define MM_WT   0x01u            /* write-through: cells that must be in RAM at every moment */
#define MM_NCS  0x41u            /* noncachable serialized: the tables (the table walk reads memory) */
#define MM_WP   0x04u
/* The address field of every invalid descriptor (PDT/UDT 00): a physical page that nothing maps. MC68040 erratum 12
 * (NXP MC68040DE_D item 12: "MOVE16 write accesses to a memory page marked invalid may improperly invalidate a dirty
 * cache line"; workaround: "set the physical address field in all invalid MMU descriptors to a physical page which
 * is NEVER mapped in the system"). The page descriptors map RAM (below 1 GB: qemu q800.c takes at most 1024 MiB)
 * and, in the 24-bit user tables, I/O and video pages noncachable; $40000000-$7FFFFFFF is reached only through TT0,
 * noncachable serialized, so no cache line holds a page there; qemu's q800 puts the ROM at $40800000, the I/O at
 * $50000000 and the first NuBus slot space at $90000000 (hw/m68k/q800.c, include/hw/nubus), nothing at $7FFFF000.
 * Bits 1-0 clear: invalid at every table level; no U bits (MMULib ReadMe: none in invalid descriptors). */
#define MM_NEVER 0x7FFFF000u

/* Chip RAM size setting (HWINFO[17] bits 29-31, settings block [14] bits 13-15; Memory Options):
 * 0 the default (2 MB), 1 512 KB, 2 1 MB, 3 2 MB, 4 4 MB, 5 8 MB */
#define MM_CHIP_SHIFT 29
#define MM_CHIP_CODES 6
MM_FN u32 mm_chip_bytes(u32 code)
{
	return code == 1 ? 0x00080000u : code == 2 ? 0x00100000u : code == 4 ? 0x00400000u : code == 5 ? 0x00800000u : 0x00200000u;
}
MM_FN u32 mm_chip_code(u32 bytes)
{
	return bytes == 0x00080000u ? 1 : bytes == 0x00100000u ? 2 : bytes == 0x00400000u ? 4 : bytes == 0x00800000u ? 5 : 0;
}
/* the chip RAM sizes a Mac with ram bytes can take: chip RAM, the 1 MB block and 1 MB of fast RAM */
MM_FN int mm_chip_fits(u32 code, u32 ram) { return !ram || mm_chip_bytes(code) + 2 * MM_BLOCK_SIZE <= ram; }

/* Picasso96 board memory in system RAM (HWX[7] bits 0-2, settings block [53] bits 0-2; Memory Options): 0 none (the video RAM only), 1 none, 2 1 MB, 3 2 MB, 4 4 MB, 5 8 MB added to the
 * video RAM. The board memory is then all in system RAM, at MM_P96_WIN, and the video RAM shows the
 * bitmap in front (cart/chip.c rtg_shadow, p96/card.c). */
#define MM_P96_WIN   0x3E000000u
MM_FN u32 mm_p96_bytes(u32 code) { return code >= 2 && code <= 5 ? 0x00040000u << code : 0; }

/* MMX_VIEW: the block at its own physical address as well (low placement, below $A00000): programs
 * that walk the MMU tables from the physical addresses in SRP and the table descriptors, reading them
 * at those addresses as 68040.library's identity-mapped tables allow, find the tables there (WHDLoad
 * NoMMU checks the tables so: "contains invalid descriptors" without it). Read only in the full
 * tables. */
enum { MMX_CHIP = 1, MMX_MIRROR, MMX_BLOCK, MMX_FAST, MMX_EXT, MMX_FB, MMX_P96, MMX_VIEW, MMX_ROMX };
/* MMX_ROMX: a ROM's extension image (the AROS ROM's aros-ext.bin, at $E00000 by its README.txt), 512 KB of RAM taken
 * after chip RAM when the payload holds one (stage 2 copies it there) */
#define MM_ROMX      0x00E00000u
#define MM_ROMX_SIZE 0x00080000u
struct mm_ext { u32 log, phys, len, kind; };
#define MM_MAXX 32
#define MM_MAGIC 0x414F534Du      /* 'AOSM' */
#define MMF_TOP   1u              /* placement at the top of RAM */
#define MMF_FIXED 2u              /* the block where qemu -kernel loaded it */
#define MMF_ROMX  4u              /* an extension ROM image at MM_ROMX (MMX_ROMX) */
/* The layout record (MM_REC_ADDR): written by stage 2 at the cold start, by the cartridge on the
 * -kernel bench and when a ColdReboot lays out again (another chip RAM size). */
struct mm_rec {
	u32 magic, version, flags;
	u32 block;                    /* physical address of the block */
	u32 chip;                     /* chip RAM bytes */
	u32 ext;                      /* bytes of exec's $C00000 memory behind $C00000 (0: none) */
	u32 boot_root;                /* physical address of the boot tables' root table */
	u32 alias;                    /* the page mapped at its own physical address in the boot tables */
	u32 rlo, rhi;                 /* the region of physical RAM the layout uses */
	u32 fb_lo, fb_hi;             /* a frame buffer in RAM, mapped at its own address (0: none) */
	u32 n;                        /* extents */
	u32 nck;                      /* physical RAM ranges below */
	u32 p96;                      /* bytes of Picasso96 board memory at MM_P96_WIN (0: none) */
	u32 res[1];
	u32 ck[16];                   /* the Mac's physical RAM ranges: start, size (ascending) */
	struct mm_ext x[MM_MAXX];     /* by kind, then ascending logical address */
};

struct mm_par {
	u32 chip;                     /* chip RAM bytes (512 KB to 8 MB) */
	int place;                    /* MMP_LOW, MMP_TOP, MMP_FIXED */
	u32 arg;                      /* MMP_TOP: fast RAM bytes wanted; MMP_FIXED: the block's address */
	u32 rlo, rhi;                 /* MMP_FIXED: the region */
	u32 fb_lo, fb_hi;             /* frame buffer in RAM (0, 0: none) */
	u32 p96;                      /* Picasso96 board memory in system RAM (bytes; 0: none) */
	u32 romx;                     /* 1: 512 KB at MM_ROMX for an extension ROM image */
};
enum { MMP_LOW, MMP_TOP, MMP_FIXED };
enum { MME_OK, MME_NORAM, MME_ALIAS, MME_FULL };

/* [lo, hi) of physical RAM, cut to the pool p[] (start, end pairs, ascending; n in/out) */
MM_FN int mm_cut(u32 *p, int n, u32 lo, u32 hi)
{
	int i, k;
	if (hi <= lo) return n;
	for (i = 0; i < n; i++) {
		u32 s = p[2 * i], e = p[2 * i + 1];
		if (hi <= s || lo >= e) continue;
		if (lo > s && hi < e) {                  /* split */
			if (n == 16) { p[2 * i + 1] = lo; continue; }
			for (k = n; k > i + 1; k--) { p[2 * k] = p[2 * k - 2]; p[2 * k + 1] = p[2 * k - 1]; }
			p[2 * i + 1] = lo; p[2 * i + 2] = hi; p[2 * i + 3] = e; n++;
			i++;
			continue;
		}
		if (lo <= s) p[2 * i] = hi < e ? hi : e;
		if (hi >= e) p[2 * i + 1] = lo > s ? lo : s;
	}
	for (i = k = 0; i < n; i++)
		if (p[2 * i + 1] > p[2 * i]) { p[2 * k] = p[2 * i]; p[2 * k + 1] = p[2 * i + 1]; k++; }
	return k;
}

MM_FN void mm_add(struct mm_rec *r, u32 log, u32 phys, u32 len, u32 kind)
{
	struct mm_ext *x;
	if (!len) return;
	if (r->n) {
		x = &r->x[r->n - 1];
		if (x->kind == kind && x->log + x->len == log && x->phys + x->len == phys) { x->len += len; return; }
	}
	if (r->n >= MM_MAXX) return;
	x = &r->x[r->n++];
	x->log = log; x->phys = phys; x->len = len; x->kind = kind;
}

/* take len bytes from the pool p[] (start, end pairs, ascending) for logical [log, log + len) */
MM_FN u32 mm_take(struct mm_rec *r, u32 *p, int *n, u32 log, u32 len, u32 kind)
{
	u32 done = 0;
	int i;
	while (done < len && *n) {
		u32 k = p[1] - p[0];
		if (k > len - done) k = len - done;
		mm_add(r, log + done, p[0], k, kind);
		done += k;
		p[0] += k;
		if (p[0] == p[1]) {
			for (i = 0; i + 1 < *n; i++) { p[2 * i] = p[2 * i + 2]; p[2 * i + 1] = p[2 * i + 3]; }
			(*n)--;
		}
	}
	return done;
}

MM_FN u32 mm_pool_sum(const u32 *p, int n) { u32 s = 0; int i; for (i = 0; i < n; i++) s += p[2 * i + 1] - p[2 * i]; return s; }

/* Lay out AmigaOS's memory in the physical RAM ranges ck[0..nck) (start, size; ascending, page
 * aligned). Returns MME_OK, MME_NORAM (the region cannot hold chip RAM and the block) or MME_ALIAS
 * (top placement: the cold start's switch page would lie in the Amiga hardware area). */
MM_FN int mm_layout(struct mm_rec *r, const u32 *ck, int nck, const struct mm_par *par)
{
	u32 p[32], area[4][2], chip = par->chip, b, lo, hi, a, j, k, na = 0, cs, view;
	int n = 0, i;
	r->magic = MM_MAGIC; r->version = 1; r->n = 0; r->ext = 0; r->alias = 0;
	r->chip = chip; r->fb_lo = par->fb_lo; r->fb_hi = par->fb_hi;
	r->nck = (u32)(nck > 8 ? 8 : nck);
	for (i = 0; i < (int)r->nck; i++) { r->ck[2 * i] = ck[2 * i]; r->ck[2 * i + 1] = ck[2 * i + 1]; }
	for (i = 0; i < nck && n < 16; i++) {
		u32 s = ck[2 * i], e = ck[2 * i] + ck[2 * i + 1];
		if (s >= MM_IO) break;
		if (e > MM_IO || e < s) e = MM_IO;
		p[2 * n] = s; p[2 * n + 1] = e; n++;
	}
	if (!n) return MME_NORAM;
	if (par->place == MMP_TOP) {
		u32 top = p[2 * n - 1], room = top - p[2 * n - 2], fast = par->arg;
		if (room < chip + MM_BLOCK_SIZE) return MME_NORAM;
		if (fast > room - chip - MM_BLOCK_SIZE) fast = room - chip - MM_BLOCK_SIZE;
		lo = (top - chip - MM_BLOCK_SIZE - fast) & ~0xFFFu; hi = top;
		b = lo + chip;
		r->flags = MMF_TOP;
		r->alias = b + (MM_STUB & ~0xFFFu) - MM_BLOCK;
		if (r->alias < MM_LOW16 && r->alias >= 0x00A00000u) return MME_ALIAS;
	} else if (par->place == MMP_FIXED) {
		lo = par->rlo; hi = par->rhi; b = par->arg;
		r->flags = (lo || hi != 0xFFFFFFFFu ? MMF_TOP : 0) | (b == MM_BLOCK ? MMF_FIXED : 0);
	} else {
		/* 1 MB above the end of chip RAM and its mirror: exec's chip RAM sizing writes at that end
		 * (coldstart.asm 862-879), which must not be the block's view below */
		b = (chip > 0x00200000u ? chip : 0x00200000u) + MM_BLOCK_SIZE;
		if (p[0] != 0 || p[1] < b + MM_BLOCK_SIZE) return MME_NORAM;
		lo = 0; hi = 0xFFFFFFFFu;
		r->flags = 0;
		r->alias = b + (MM_STUB & ~0xFFFu) - MM_BLOCK;
	}
	r->block = b; r->rlo = lo; r->rhi = hi;
	n = mm_cut(p, n, 0, lo);
	n = mm_cut(p, n, hi, 0xFFFFFFFFu);
	n = mm_cut(p, n, b, b + MM_BLOCK_SIZE);
	n = mm_cut(p, n, par->fb_lo, par->fb_hi);
	/* chip RAM: the lowest RAM of the region; below 2 MB mirrored up to 2 MB */
	if (mm_take(r, p, &n, 0, chip, MMX_CHIP) < chip) return MME_NORAM;
	k = r->n;
	for (a = chip; a < 0x00200000u; a += chip)
		for (j = 0; j < k; j++) mm_add(r, a + r->x[j].log, r->x[j].phys, r->x[j].len, MMX_MIRROR);
	mm_add(r, MM_BLOCK, b, MM_BLOCK_SIZE, MMX_BLOCK);
	cs = chip > 0x00200000u ? chip : 0x00200000u;      /* the end of chip RAM and its mirror */
	view = !(r->flags & (MMF_TOP | MMF_FIXED)) && b > cs && b + MM_BLOCK_SIZE <= 0x00A00000u &&
	       !(par->fb_hi > b && par->fb_lo < b + MM_BLOCK_SIZE);
	if (view) mm_add(r, b, b, MM_BLOCK_SIZE, MMX_VIEW);
	if (par->romx) {
		if (mm_take(r, p, &n, MM_ROMX, MM_ROMX_SIZE, MMX_ROMX) < MM_ROMX_SIZE) return MME_NORAM;
		r->flags |= MMF_ROMX;
	}
	/* Picasso96 board memory: next above chip RAM and the block, while 1 MB of fast RAM is left */
	r->p96 = 0;
	if (par->p96 && mm_pool_sum(p, n) >= par->p96 + MM_BLOCK_SIZE) r->p96 = mm_take(r, p, &n, MM_P96_WIN, par->p96, MMX_P96);
	if (par->fb_hi > par->fb_lo) mm_add(r, par->fb_lo, par->fb_lo, par->fb_hi - par->fb_lo, MMX_FB);
	/* fast RAM: from 2 MB (or the end of chip RAM) to $A00000, exec's $C00000 memory in whole
	 * 256 KB blocks, then 16 MB up; a frame buffer in RAM keeps its own address out of them */
	if (!view) { area[na][0] = cs; area[na++][1] = 0x00A00000u; }
	else {
		if (b > cs) { area[na][0] = cs; area[na++][1] = b; }
		area[na][0] = b + MM_BLOCK_SIZE; area[na++][1] = 0x00A00000u;
	}
	if (!(par->fb_hi > MM_EXT_LO && par->fb_lo < MM_EXT_HI)) { area[na][0] = MM_EXT_LO; area[na++][1] = MM_EXT_HI; }
	area[na][0] = MM_LOW16; area[na++][1] = MM_IO;
	for (j = 0; j < na && n; j++) {
		u32 s = area[j][0], e = area[j][1], kind = s == MM_EXT_LO ? MMX_EXT : MMX_FAST;
		if (kind == MMX_EXT) {
			u32 left = mm_pool_sum(p, n) & ~(MM_EXT_BLOCK - 1);
			if (e - s > left) e = s + left;
			r->ext = e - s;
		}
		if (par->fb_hi > s && par->fb_lo < e) {          /* the frame buffer's own address: skipped */
			u32 fl = par->fb_lo & ~0xFFFu, fh = (par->fb_hi + 0xFFFu) & ~0xFFFu;
			if (fl > s) s += mm_take(r, p, &n, s, fl - s, kind);
			s = fh;
		}
		if (s < e) mm_take(r, p, &n, s, e - s, kind);
	}
	return MME_OK;
}

/* physical address of logical a, 0xFFFFFFFF when nothing is behind it */
MM_FN u32 mm_phys(const struct mm_rec *r, u32 a)
{
	u32 i;
	for (i = 0; i < r->n; i++)
		if (a - r->x[i].log < r->x[i].len) return r->x[i].phys + (a - r->x[i].log);
	return 0xFFFFFFFFu;
}

/* ---- tables ---- */
struct mm_tab {
	u32 w;                        /* where the CPU writes the table area */
	u32 p;                        /* its physical address */
	u32 size, next;               /* area bytes, bytes allocated (the root table first) */
	u32 voidpt;                   /* physical address of the shared page table of empty spans (0: none) */
};
#define MM_TW(t, phys) ((volatile u32 *)((t)->w + ((phys) - (t)->p)))

MM_FN u32 mm_alloc(struct mm_tab *t, u32 size)
{
	u32 o = (t->next + size - 1) & ~(size - 1), i;
	volatile u32 *q;
	if (o + size > t->size) return 0;
	t->next = o + size;
	q = (volatile u32 *)(t->w + o);
	for (i = 0; i < size / 4; i++) q[i] = MM_NEVER;          /* invalid descriptors (MM_NEVER) */
	return t->p + o;
}

MM_FN void mm_tab_init(struct mm_tab *t, u32 w, u32 p, u32 size)
{
	t->w = w; t->p = p; t->size = size; t->next = 0; t->voidpt = 0;
	mm_alloc(t, 512);
}

/* the page descriptor slot of logical a; make: tables taken as needed, a span on the shared
 * empty-span page table gets a page table of its own. 0: no slot (or no room). */
MM_FN volatile u32 *mm_slot(struct mm_tab *t, u32 a, int make)
{
	volatile u32 *root = (volatile u32 *)t->w, *ptr, *pt;
	u32 ri = a >> 25, pi = (a >> 18) & 127, x, i;
	if (!(root[ri] & 2)) {
		if (!make || !(x = mm_alloc(t, 512))) return 0;
		root[ri] = x | 2;
	}
	ptr = MM_TW(t, root[ri] & ~0x1FFu);
	if (!(ptr[pi] & 2) || (make && t->voidpt && (ptr[pi] & ~0xFFu) == t->voidpt)) {
		volatile u32 *old = (ptr[pi] & 2) ? MM_TW(t, ptr[pi] & ~0xFFu) : 0;
		if (!make || !(x = mm_alloc(t, 256))) return 0;
		pt = MM_TW(t, x);
		/* one long at a time through a register: m68k-elf-gcc 16.2 -O2 turns this copy into
		 * "move.l (a0)+,0(a0,d0.l)", which net/chkautoinc.py rejects */
		if (old) for (i = 0; i < 64; i++) { u32 v = old[i]; __asm__ volatile("" : "+d"(v)); pt[i] = v; }
		ptr[pi] = x | 2;
	}
	pt = MM_TW(t, ptr[pi] & ~0xFFu);
	return pt + ((a >> 12) & 63);
}

/* map logical [log, log + len) to physical phys (page aligned); returns the bytes mapped */
MM_FN u32 mm_map(struct mm_tab *t, u32 log, u32 phys, u32 len, u32 attr)
{
	u32 o;
	for (o = 0; o < len; o += 0x1000) {
		volatile u32 *d = mm_slot(t, log + o, 1);
		if (!d) return o;
		*d = (phys + o) | attr;
	}
	return len;
}

/* every page of [lo, hi) with no descriptor yet: the zero page (attr); whole empty spans share one
 * page table */
MM_FN int mm_void(struct mm_tab *t, u32 lo, u32 hi, u32 zero, u32 attr)
{
	volatile u32 *root = (volatile u32 *)t->w;
	u32 a, i;
	for (a = lo; a < hi; a += 0x1000) {
		u32 ri = a >> 25, pi = (a >> 18) & 127;
		volatile u32 *ptr = (root[ri] & 2) ? MM_TW(t, root[ri] & ~0x1FFu) : 0, *d;
		if (!(a & 0x3FFFFu) && a + 0x40000u <= hi && (!ptr || !(ptr[pi] & 2))) {
			if (!t->voidpt) {
				volatile u32 *pt;
				if (!(t->voidpt = mm_alloc(t, 256))) return MME_FULL;
				pt = MM_TW(t, t->voidpt);
				for (i = 0; i < 64; i++) pt[i] = zero | attr;
			}
			if (!ptr) {
				if (!(i = mm_alloc(t, 512))) return MME_FULL;
				root[ri] = i | 2;
				ptr = MM_TW(t, i);
			}
			ptr[pi] = t->voidpt | 2;
			a += 0x3F000u;
			continue;
		}
		if (ptr && (ptr[pi] & 2) && (ptr[pi] & ~0xFFu) == t->voidpt) continue;
		d = mm_slot(t, a, 1);
		if (!d) return MME_FULL;
		if (!(*d & 3)) *d = zero | attr;
	}
	return MME_OK;
}

#define MM_BPHYS(r, log) ((r)->block + ((log) - MM_BLOCK))

/* Build the tables of layout r: boot tables (full 0: no write protection, nothing above 16 MB,
 * the alias page, empty pages writable) or full tables (every extent; empty pages read only; the
 * cartridge adds its write protection). mapped[]: bytes mapped per extent (full tables; may be 0).
 * ram: the attributes of the extents' pages (MM_CB; the full tables: MM_WT for the write-through
 * CPU Caches settings, cart/chip.c cache_mode). Returns MME_OK or MME_FULL (the area ran out: extents above 16 MB cut short). */
MM_FN int mm_build(struct mm_tab *t, const struct mm_rec *r, int full, u32 *mapped, u32 ram)
{
	u32 i, m;
	int res = MME_OK;
	/* below 16 MB first: it must always fit */
	for (i = 0; i < r->n; i++) {
		const struct mm_ext *x = &r->x[i];
		if (x->log >= MM_LOW16) continue;
		m = mm_map(t, x->log, x->phys, x->len, ram);
		if (mapped) mapped[i] = m;
		if (m < x->len) res = MME_FULL;
	}
	mm_map(t, MM_CUSTOM_CELLS, MM_BPHYS(r, MM_CUSTOM_CELLS), 0x3000, MM_WT);
	mm_map(t, MM_BOOT_TAB, MM_BPHYS(r, MM_BOOT_TAB), MM_TAB_END - MM_BOOT_TAB, MM_NCS);
	mm_map(t, MM_HANDOFF, MM_BPHYS(r, MM_HANDOFF), 0x1000, MM_WT);
	mm_map(t, 0x00DFF000u, MM_BPHYS(r, MM_CUSTOM_CELLS), 0x1000, MM_WT);
	mm_map(t, 0x00DFE000u, MM_BPHYS(r, MM_CUSTOM_CELLS), 0x1000, MM_WT);
	mm_map(t, 0x00BFE000u, MM_BPHYS(r, MM_CIAA_CELLS), 0x1000, MM_WT);
	mm_map(t, 0x00DFD000u, MM_BPHYS(r, MM_CIAA_CELLS), 0x1000, MM_WT);
	mm_map(t, 0x00BFD000u, MM_BPHYS(r, MM_CIAB_CELLS), 0x1000, MM_WT);
	mm_map(t, 0x00DFC000u, MM_BPHYS(r, MM_CIAB_CELLS), 0x1000, MM_WT);
	mm_map(t, 0x00DFA000u, mm_phys(r, 0), 0x1000, MM_CB);
	for (i = 0; i < r->n; i++) {                       /* the block's view: its pages as at $F00000 */
		const struct mm_ext *x = &r->x[i];
		u32 wp = full ? MM_WP : 0;
		if (x->kind != MMX_VIEW) continue;
		mm_map(t, x->log, x->phys, x->len, ram | wp);
		mm_map(t, x->log + (MM_CUSTOM_CELLS - MM_BLOCK), MM_BPHYS(r, MM_CUSTOM_CELLS), 0x3000, MM_WT | wp);
		mm_map(t, x->log + (MM_BOOT_TAB - MM_BLOCK), MM_BPHYS(r, MM_BOOT_TAB), MM_TAB_END - MM_BOOT_TAB, MM_NCS | wp);
		mm_map(t, x->log + (MM_HANDOFF - MM_BLOCK), MM_BPHYS(r, MM_HANDOFF), 0x1000, MM_WT | wp);
	}
	if (!full && r->alias) mm_map(t, r->alias, r->alias, 0x1000, MM_WT);
	if (mm_void(t, 0, MM_LOW16, MM_BPHYS(r, MM_ZERO_PAGE), full ? MM_CB | MM_WP : MM_CB)) return MME_FULL;
	if (!full) return res;
	for (i = 0; i < r->n; i++) {
		const struct mm_ext *x = &r->x[i];
		if (x->log < MM_LOW16) continue;
		m = mm_map(t, x->log, x->phys, x->len, ram);
		if (mapped) mapped[i] = m;
		if (m < x->len) res = MME_FULL;
	}
	return res;
}
#endif
