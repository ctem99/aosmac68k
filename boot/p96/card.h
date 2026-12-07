/* Mac.card: the parts of the P96 driver interface this card uses, laid out as in P96CardDevelop
 * PrivateInclude/boardinfo.h and settings.h (2-byte m68k alignment, BOOL = 16 bit, enums = 32 bit).
 * rtg.library 40.3945 (Picasso96 2.0) uses the same offsets (its board set-up writes the default
 * vectors up to SetSprite, RGBFormat, MouseX.. at these places; LibResolution 0x50, ModeInfo 0x30 bytes).
 * The exec/graphics structures are only sized here (exec/nodes.h, lists.h, interrupts.h,
 * semaphores.h, ports.h); BoardInfo callbacks are plain pointers, set from card.S entry points. */
typedef unsigned char u8; typedef unsigned short u16; typedef unsigned int u32; typedef short s16;

struct Node { void *succ, *pred; u8 type; signed char pri; char *name; };          /* 14 */
struct MinList { void *head, *tail, *tailpred; };                                  /* 12 */
struct Interrupt { struct Node n; void *data, *code; };                            /* 22 */
struct SignalSemaphore { u8 b[46]; };
struct MsgPort { u8 b[34]; };

enum { PLANAR, CHUNKY, HICOLOR, TRUECOLOR, TRUEALPHA, MAXMODES };
/* libraries/Picasso96.h RGBFTYPE: RGBFB_CLUT 1, RGBFB_A8R8G8B8 6, RGBFB_R5G5B5 11 */
#define RGBFB_CLUT 1
#define RGBFB_A8R8G8B8 6
#define RGBFB_R5G5B5 11
#define RGBFF_CLUT 2                 /* 1 << RGBFB_CLUT */

struct ModeInfo {
	struct Node Node;
	s16 OpenCount; s16 Active;
	u16 Width, Height;
	u8 Depth, Flags;
	u16 HorTotal, HorBlankSize, HorSyncStart, HorSyncSize;
	u8 HorSyncSkew, HorEnableSkew;
	u16 VerTotal, VerBlankSize, VerSyncStart, VerSyncSize;
	u8 Numerator, Denominator;
	u32 PixelClock;
};

struct LibResolution {
	struct Node Node;
	char P96ID[6];
	char Name[22];
	u32 DisplayID;
	u16 Width, Height, Flags;
	struct ModeInfo *Modes[MAXMODES];
	struct BoardInfo *BoardInfo;
	struct LibResolution *HashChain;
};
#define P96F_PUBLIC 2

struct BoardInfo {
	u8 *RegisterBase, *MemoryBase, *MemoryIOBase;
	u32 MemorySize;
	char *BoardName, VBIName[32];
	void *CardBase, *ChipBase, *ExecBase, *UtilBase;
	struct Interrupt HardInterrupt, SoftInterrupt;
	struct SignalSemaphore BoardLock;
	struct MinList ResolutionsList;
	u32 BoardType, PaletteChipType, GraphicsControllerType;
	u16 MoniSwitch, BitsPerCannon;
	u32 Flags;
	u16 SoftSpriteFlags, ChipFlags;
	u32 CardFlags;
	u16 BoardNum, RGBFormats;
	u16 MaxHorValue[MAXMODES], MaxVerValue[MAXMODES], MaxHorResolution[MAXMODES], MaxVerResolution[MAXMODES];
	u32 MaxMemorySize, MaxChunkSize, MemoryClock;
	u32 PixelClockCount[MAXMODES];
	/* function table, in boardinfo.h order */
	void *AllocCardMem, *FreeCardMem, *SetSwitch, *SetColorArray, *SetDAC, *SetGC, *SetPanning,
	     *CalculateBytesPerRow, *CalculateMemory, *GetCompatibleFormats, *SetDisplay, *ResolvePixelClock,
	     *GetPixelClock, *SetClock, *SetMemoryMode, *SetWriteMask, *SetClearMask, *SetReadPlane,
	     *WaitVerticalSync, *SetInterrupt, *WaitBlitter;
	void *blit[22];              /* ScrollPlanar .. BlitPlanar2DirectDefault, indices BLIT_* below */
	void *EnableSoftSprite, *EnableSoftSpriteDefault, *AllocCardMemAbs, *SetSplitPosition, *ReInitMemory,
	     *GetCompatibleDACFormats, *CoerceMode, *Reserved3Default, *WriteYUVRect, *WriteYUVRectDefault,
	     *GetVSyncState, *GetVBeamPos, *SetDPMSLevel, *ResetChip, *GetFeatureAttrs, *AllocBitMap,
	     *FreeBitMap, *GetBitMapAttr, *SetSprite, *SetSpritePosition, *SetSpriteImage, *SetSpriteColor,
	     *CreateFeature, *SetFeatureAttrs, *DeleteFeature;
	struct MinList SpecialFeatures;
	struct ModeInfo *ModeInfo;
	u32 RGBFormat;
	s16 XOffset, YOffset;
	u8 Depth, ClearMask;
	s16 Border;
	u32 Mask;
	u8 CLUT[256][3];
	void *ViewPort, *VisibleBitMap, *BitMapExtra;
	struct MinList BitMapList, MemList;
	s16 MouseX, MouseY;
	u8 MouseWidth, MouseHeight, MouseXOffset, MouseYOffset;
	u16 *MouseImage;
	u8 MousePens[4];
	s16 MouseRect[4];
	u8 *MouseChunky;
	u16 *MouseRendered;
	u8 *MouseSaveBuffer;
	u32 ChipData[16], CardData[16];
	void *MemorySpaceBase;
	u32 MemorySpaceSize;
	/* rtg.library private from here on */
};

/* BoardInfo.blit[]: each function is followed by its *Default entry (boardinfo.h) */
enum { BLIT_ScrollPlanar, BLIT_UpdatePlanar = 2, BLIT_BlitPlanar2Chunky = 4, BLIT_FillRect = 6, BLIT_InvertRect = 8,
       BLIT_BlitRect = 10, BLIT_BlitTemplate = 12, BLIT_BlitPattern = 14, BLIT_DrawLine = 16,
       BLIT_BlitRectNoMaskComplete = 18, BLIT_BlitPlanar2Direct = 20 };

/* BIF_ flags (boardinfo.h) */
#define BIF_HARDWARESPRITE    (1u << 0)
#define BIF_NOMEMORYMODEMIX   (1u << 1)
#define BIF_CACHEMODECHANGE   (1u << 3)
#define BIF_VBLANKINTERRUPT   (1u << 4)
#define BIF_HASSPRITEBUFFER   (1u << 5)
#define BIF_VGASCREENSPLIT    (1u << 6)
#define BIF_INTERNALMODESONLY (1u << 11)
#define BIF_BLITTER           (1u << 15)
#define BIF_INDISPLAYCHAIN    (1u << 20)
#define BIF_GRANTDIRECTACCESS (1u << 26)
#define BMEF_SPRITESAVED 0x2000     /* BitMapExtra flag (boardinfo.h): background saved under the soft sprite */
#define BT_Reserved 24               /* no board type is allocated for this card */

/* cartridge info block (cart/vecs.c RTGINFO); [0] stays 0 when the boot settings switch P96 off, so
 * FindCard finds no card and Workbench uses the chip set display */
#define RTGINFO ((volatile u32 *)0x00F7F100)
#define RTG_MAGIC 0x52544749
enum { RI_MAGIC, RI_FB, RI_ROW, RI_W, RI_H, RI_DEPTH, RI_ACTIVE, RI_CLUTMODE, RI_PUTS, RI_HEX, RI_VRAMEND,
       RI_P96MEM, RI_P96SIZE, RI_SHOWN, RI_SHOWNSIZE };   /* [11..14]: board memory in RAM (cart/vecs.c) */
