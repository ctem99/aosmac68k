/* build helper: BoardInfo/ModeInfo offsets for card.S (compiled with -S, #define lines extracted) */
#include "card.h"
#define O(n, s, f) __asm__("\n#define " #n " %c0" : : "i" (__builtin_offsetof(struct s, f)))
void offs(void)
{
	O(BI_ModeInfo, BoardInfo, ModeInfo); O(BI_Border, BoardInfo, Border);
	O(BI_XOffset, BoardInfo, XOffset); O(BI_YOffset, BoardInfo, YOffset);
	O(MI_Numerator, ModeInfo, Numerator); O(MI_Denominator, ModeInfo, Denominator);
	O(MI_PixelClock, ModeInfo, PixelClock);
	O(CHK_Flags, BoardInfo, Flags); O(CHK_SetSwitch, BoardInfo, SetSwitch); O(CHK_CLUT, BoardInfo, CLUT);
	O(CHK_CardData, BoardInfo, CardData); O(CHK_LibResSize, LibResolution, HashChain);
	O(BI_FillRectDefault, BoardInfo, blit[BLIT_FillRect + 1]); O(BI_BlitRectDefault, BoardInfo, blit[BLIT_BlitRect + 1]);
	O(BI_BlitPlanar2ChunkyDefault, BoardInfo, blit[BLIT_BlitPlanar2Chunky + 1]);
	O(BI_InvertRectDefault, BoardInfo, blit[BLIT_InvertRect + 1]); O(BI_BlitTemplateDefault, BoardInfo, blit[BLIT_BlitTemplate + 1]);
	O(BI_BlitPatternDefault, BoardInfo, blit[BLIT_BlitPattern + 1]); O(BI_BlitPlanar2DirectDefault, BoardInfo, blit[BLIT_BlitPlanar2Direct + 1]);
}
