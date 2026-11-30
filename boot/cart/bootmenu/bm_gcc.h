/* GCC build glue for the Early Startup Control fork (bootmenu.c, AmigaOS 3.1 v40 source):
 * library calls as register-call macros (bm_lvo.h, generated from the 3.1 SFD files), the tag-list
 * varargs forms, and the few C library functions the SAS/C build took from sc.lib/amiga.lib
 * (string functions; sprintf through exec's RawDoFmt, which also does "%b" BSTRs). */
#ifndef BM_GCC_H
#define BM_GCC_H
#include <exec/io.h>
#include <devices/trackdisk.h>
#include "bm_lvo.h"

/* tag-list functions called with the tags as arguments: on m68k every argument is on the stack in
 * order, so the address of the first tag is the tag array (as bootmenu.c's own BMCreateGadget does).
 * noipa: GCC must neither inline nor clone them (a constprop clone moves the first tag to a local) */
static __attribute__((noipa, unused)) struct Screen *bm_OpenScreenTags(struct Library *IntuitionBase, struct NewScreen *ns, ULONG t, ...)
{ return OpenScreenTagList(ns, (struct TagItem *)&t); }
static __attribute__((noipa, unused)) struct Window *bm_OpenWindowTags(struct Library *IntuitionBase, struct NewWindow *nw, ULONG t, ...)
{ return OpenWindowTagList(nw, (struct TagItem *)&t); }
static __attribute__((noipa, unused)) VOID bm_GT_SetGadgetAttrs(struct Library *GadToolsBase, struct Gadget *g, struct Window *w, struct Requester *r, ULONG t, ...)
{ GT_SetGadgetAttrsA(g, w, r, (struct TagItem *)&t); }
static __attribute__((noipa, unused)) LONG bm_GT_GetGadgetAttrs(struct Library *GadToolsBase, struct Gadget *g, struct Window *w, struct Requester *r, ULONG t, ...)
{ return GT_GetGadgetAttrsA(g, w, r, (struct TagItem *)&t); }
static __attribute__((noipa, unused)) VOID bm_DrawBevelBox(struct Library *GadToolsBase, struct RastPort *rp, LONG l, LONG tp, LONG w, LONG h, ULONG t, ...)
{ DrawBevelBoxA(rp, l, tp, w, h, (struct TagItem *)&t); }
#define OpenScreenTags(ns, ...)          bm_OpenScreenTags(IntuitionBase, ns, __VA_ARGS__)
#define OpenWindowTags(nw, ...)          bm_OpenWindowTags(IntuitionBase, nw, __VA_ARGS__)
#define GT_SetGadgetAttrs(g, w, r, ...)  bm_GT_SetGadgetAttrs(GadToolsBase, g, w, r, __VA_ARGS__)
#define GT_GetGadgetAttrs(g, w, r, ...)  bm_GT_GetGadgetAttrs(GadToolsBase, g, w, r, __VA_ARGS__)
#define DrawBevelBox(rp, l, t, w, h, ...) bm_DrawBevelBox(GadToolsBase, rp, l, t, w, h, __VA_ARGS__)

static __attribute__((unused)) ULONG bm_strlen(const char *s) { const char *p = s; while (*p) p++; return (ULONG)(p - s); }
static __attribute__((unused)) char *bm_strcpy(char *d, const char *s) { char *r = d; while ((*d++ = *s++)) ; return r; }
static __attribute__((unused)) void *bm_memset(void *d, int c, ULONG n) { UBYTE *p = d; while (n--) *p++ = (UBYTE)c; return d; }
#define strlen bm_strlen
#define strcpy bm_strcpy
#define memset bm_memset

extern void bm_putch(void);           /* bm_tag.S: move.b d0,(a3)+ */
static __attribute__((noipa, unused)) int bm_sprintf(char *buf, const char *fmt, ...)
{
	struct ExecBase *SysBase = *(struct ExecBase **)4;
	__builtin_va_list ap;
	__builtin_va_start(ap, fmt);
	RawDoFmt(fmt, ap, bm_putch, buf);
	__builtin_va_end(ap);
	return (int)bm_strlen(buf);
}
#define sprintf bm_sprintf

/* unlinkromtag.asm in C: remove a RomTag from exec's KickTagPtr arrays and from ResModules */
static __attribute__((unused)) VOID UnlinkRomTag(struct Resident *rt)
{
	struct ExecBase *eb = *(struct ExecBase **)4;
	ULONG *a = (ULONG *)eb->KickTagPtr, *prevnext = (ULONG *)&eb->KickTagPtr, *r;
	while (a) {                          /* arrays of tag pointers; bit 31 = link to the next array */
		ULONG *p = a;
		for (;;) {
			ULONG v = *p;
			if (!v) { a = 0; break; }
			if (v & 0x80000000) { prevnext = p; a = (ULONG *)(v & 0x7FFFFFFF); break; }
			if (v == (ULONG)rt) {
				if (p == a && (!p[1] || (p[1] & 0x80000000)))       /* the array held only us: unlink it */
					*prevnext = prevnext == (ULONG *)&eb->KickTagPtr ? p[1] & 0x7FFFFFFF : p[1];
				else { ULONG *q = p; do { q[0] = q[1]; q++; } while (q[-1] && !(q[-1] & 0x80000000)); }
				a = 0;
				break;
			}
			p++;
		}
	}
	for (r = (ULONG *)eb->ResModules; r && *r; ) {
		if (*r & 0x80000000) { r = (ULONG *)(*r & 0x7FFFFFFF); continue; }
		if (*r == (ULONG)rt) { ULONG *q = r; do { q[0] = q[1]; q++; } while (q[-1] && !(q[-1] & 0x80000000)); break; }
		r++;
	}
}
#endif
