/* aosmac68k: fork of the AmigaOS 3.1 Early Startup Control (v40_src/kickstart/bootmenu/bootmenu.c,
 * 40.x), built with GCC (bm_gcc.h, bm_lvo.h) as a module on the boot disk: the extension's resident
 * stub "bootmenu" (bm_stub.c, bm_tag.S: the name, priority -50 and RTF_COLDSTART of the ROM's module,
 * which cart/devices/romdev.c disables) loads it only when the mouse button is held or the menu left
 * its RomTag for this start, and calls bm_main with its call table (bm_calls.h). Unchanged: its
 * pages, functions and the KickTag/ColdReboot mechanism. Changed: the left mouse button alone opens
 * it (the Mac has one button), the main page holds three more buttons, and three pages were added
 * in the same style: Hardware Options (chip set, memory, Picasso96), Memory Options (reached from
 * Hardware Options: installed RAM and the fast RAM limit), Joystick Options (cart/adb.c joystick
 * layer: layer, layout, keys) and Serial Options (HWINFO[48]); see "aosmac68k additions". */


/* Define the symbol NO_DIAGNOSTIC to compile a version of this file that
 * doesn't include the "syscheck" code
 *
 * Define the symbol CDGS to compile a version of this file specifically
 * for the AmigaCD game system.
 *
 * Define the symbol TEST_VERSION to enable cleanup code, which helps when
 * debugging this puppy
 *
 * Memory allocations in bootmenu aren't checked for success. If they would
 * fail, you would not be able to do much with your computer...
 */

#ifdef MACHINE_A600
#define NO_DIAGNOSTIC
#endif

#ifdef MACHINE_CDGS
#define CDGS
#endif


/*****************************************************************************/

#include <exec/types.h>
#include <exec/libraries.h>
#include <exec/memory.h>
#include <exec/resident.h>
#include <exec/execbase.h>
#include <internal/librarytags.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <intuition/gadgetclass.h>
#include <libraries/gadtools.h>
#include <libraries/expansionbase.h>
#include <graphics/text.h>
#include <graphics/rastport.h>
#include <graphics/displayinfo.h>
#include <graphics/videocontrol.h>
#include <graphics/gfxbase.h>
#include <dos/dosextens.h>
#include <dos/filehandler.h>
#include <hardware/custom.h>
#include <hardware/dmabits.h>
#include "bm_gcc.h"
#include "../floppy/fdf.h"
#include "bm_calls.h"
#include "../../caps.h"
#include "../../autocfg.h"
typedef unsigned int u32;
#include "../../memmap.h"

/* the Kickstart extension's entries and data, through the stub's call table (bm_calls.h) */
static const struct bm_calls *bmc;
#define HWINFO                    (bmc->hwinfo)
#define BMC_HAS(f)                ((ULONG)&((struct bm_calls *)0)->f < bmc->size)
#define HWX                       ((volatile ULONG *)((ULONG)HWINFO + HWX_OFF))   /* $F7F900 (autocfg.h) */
#define AUTO_TEXT                 40      /* "Automatic (...)" label */
#define chip_set                  (*bmc->chip_set)
#define joy_on                    (*bmc->joy_on)
#define MEMINFO                   ((struct mem_info *)bmc->mem_info)
#define adb_from_amiga(r)         bmc->adb_from_amiga(r)
#define diag_run(r)               bmc->diag_run(r)
#define fd_menu_info(u, n, l)     bmc->fd_menu_info(u, n, l)
#define fd_menu_eject(u)          bmc->fd_menu_eject(u)
#define fd_menu_protect(u, w)     bmc->fd_menu_protect(u, w)
#define fd_load_scsi(u, i, w)     bmc->fd_load_scsi(u, i, w)
#define fd_scsi_images()          bmc->fd_scsi_images()
#define fdf_search(p, s, t, l, m, f) bmc->fdf_search(p, s, t, l, m, f)
#define fdf_stopped()             bmc->fdf_stopped()
#define fdf_volume(f)             bmc->fdf_volume(f)
#define fdf_load(u, f, w)         bmc->fdf_load(u, f, w)
#ifdef RELEASE
#define puts_(s) ((void)(s))
#define dec_(v) ((void)(v))
#define LOGF(...) ((void)0)
#else
#define puts_(s)                  bmc->puts(s)
#define dec_(v)                   bmc->dec(v)
#define LOGF(...)                 do { char _l[80]; sprintf(_l,__VA_ARGS__); puts_(_l); } while (0)   /* a formatted log line */
#endif


/*****************************************************************************/


/* The forgotten few */
ULONG ReadGayle(void);


/*****************************************************************************/


#define BOOLEAN UBYTE   /* byte boolean */


/*****************************************************************************/


/* for our magic config recovery stuff */
struct KickTag
{
    struct Resident *kt_TagAddr;
    APTR             kt_NextArray;
};


/*****************************************************************************/


/* One of these is allocated for every device found on expansion's MountList */
struct BMNode
{
    struct Node bn_Link;
    char        bn_Name[32];        /* where the name is stored  */
    char        bn_Info[65];        /* info string, for listview */
    BOOLEAN     bn_NeverEnable;     /* disabled on the RDB       */
};

/* make use of two otherwise wasted fields in the Node structure */
#define bn_Enabled     bn_Link.ln_Pri        /* enabled/disabled by user */
#define bn_TempEnabled bn_Link.ln_Type

/* offset from the start of the BMNode structure to the bn_Name field */
#define BNNAMEOFFSET 14


/*****************************************************************************/


/* values for BMConfig.bc_Mode */
#define BMMODE_NTSC 0
#define BMMODE_PAL  1

/* values for BMConfig.bc_Chip */
#define BMCHIP_A    0
#define BMCHIP_ECS  1
#define BMCHIP_BEST 2


/*****************************************************************************/


struct BMConfig
{
    UBYTE           bc_Pad[8];   /* 8 bytes that get trashed by a memory header */

    /* all the stuff needed for the magic "find myself after reboot" code */

    struct Resident bc_RomTag;
    struct KickTag  bc_KickTag;
    struct MemList  bc_KickMem;
    struct MemEntry bc_DevicesMem;

    /* the actual config info */

    struct MinList  bc_Devices;         /* list of BMNodes                    */
    struct BMNode  *bc_BootDevice;      /* device to boot from                */
    ULONG           bc_Mode;            /* requested display mode             */
    ULONG           bc_Chip;            /* requested chip rev                 */
    ULONG           bc_DisableCaches;   /* do we want to turn off the caches? */
    BOOLEAN         bc_StartupSequence; /* do we want the S-S ?               */
    BOOLEAN         bc_SysCheckNode;    /* this tag created by SysCheck       */
};

/* offset from the start of the BMConfig structure to the embedded ROMTag */
#define ROMTAGOFFSET 8


/*****************************************************************************/


#define AC_ORIGINAL 0
#define AC_HR_AGNUS 1
#define AC_ECS      2
#define AC_AA       3

struct GlobalData
{
    struct ExecBase      *gd_SysLib;
    struct ExpansionBase *gd_ExpansionLib;
    struct Library       *gd_GadToolsLib;
    struct Library       *gd_IntuitionLib;
    struct GfxBase       *gd_GfxLib;
    struct Library       *gd_UtilityLib;

    struct Screen        *gd_Screen;
    struct Window        *gd_Window;
    APTR                  gd_VisualInfo;
    struct Gadget        *gd_Gadgets;
    struct Gadget        *gd_LastAdded;
    struct NewGadget     *gd_NewGadget;

    struct Gadget        *gd_DisplayTypeGad;
    struct Gadget        *gd_ChipTypeGad;
    struct Gadget        *gd_StartupGad;
    struct Gadget        *gd_DevicesGad;
    struct Gadget        *gd_DisableCaches;

    STRPTR                gd_ChipTypes[4];
    STRPTR                gd_DisplayTypes[3];

    BOOL                  gd_NTSC;
    UBYTE                 gd_AvailChips;

    struct BMConfig      *gd_Config;
    struct MinList        gd_BootDevices;     /* list of Nodes           */
    struct Node          *gd_BootDev;         /* currently selected node */
};


/*****************************************************************************/


#define ASM
#define REG(x)

#define SysBase       gd->gd_SysLib
#define IntuitionBase gd->gd_IntuitionLib
#define GfxBase       gd->gd_GfxLib
#define GadToolsBase  gd->gd_GadToolsLib
#define ExpansionBase gd->gd_ExpansionLib
#define UtilityBase   gd->gd_UtilityLib
#define screen        gd->gd_Screen
#define window        gd->gd_Window
#define visualInfo    gd->gd_VisualInfo
#define gadgets       gd->gd_Gadgets


#define MONITOR_PART(id)	((id) & MONITOR_ID_MASK)
#define MODE_PART(id)           ((id) & ~(MONITOR_ID_MASK))

#define custom (*(struct Custom *)0x00DFF000)


/*****************************************************************************/


static const struct TextAttr topazAttr =
{
    "topaz.font",
     8,
     FS_NORMAL,
     FPF_ROMFONT
};


/*****************************************************************************/


static BOOL joyPage;        /* aosmac68k: the Joystick Options page is up (raw keys assign keys) */
static UWORD ghostN;        /* aosmac68k: entries ghosted on this page (GhostEntries) */
static struct Gadget *serGad;  /* aosmac68k: main page, Serial Options... */
static BOOL capVideo(VOID), capSerial(VOID);

#define WIDTH  640
#define HEIGHT 200


/*****************************************************************************/


#define MSG_DIAG_TITLE         "Expansion Board Diagnostic"
#define MSG_DIAG_HDR           "Board Number    Manufacturer      Product         Status"
#define MSG_CONTINUE           "Continue"
#define MSG_WORKING            " Working"
#define MSG_DEFECTIVE          "Defective"

#define MSG_GFX_TITLE          "Display Options"
#define MSG_GFX_DISP_TYPE      "Display Type"
#define MSG_GFX_NTSC           "NTSC"
#define MSG_GFX_PAL            "PAL"
#define MSG_GFX_CHIP_TYPE      "Chip Type"
#define MSG_GFX_A              "Original"
#define MSG_GFX_ECS            "Enhanced"
#define MSG_GFX_BEST           "Best Available"
#define MSG_GFX_USE            "Use"
#define MSG_GFX_CANCEL         "Cancel"

#define MSG_BOOT_TITLE         "Boot Options"
#define MSG_BOOT_USE           "Use"
#define MSG_BOOT_CANCEL        "Cancel"
#define MSG_BOOT_DEVICES       "Select Boot Device"
#define MSG_BOOT_ACTIVEDEVICES "Control Active Devices"
#define MSG_BOOT_ENABLED       "Enabled "
#define MSG_BOOT_DISABLED      "Disabled"
#define MSG_BOOT_DISABLECACHES "Disable CPU Caches"

#define MSG_MAIN_TITLE         "Amiga Early Startup Control"
#define MSG_MAIN_TOGGLE_INFO   "(press a key to toggle the display between NTSC and PAL)"
#define MSG_BOOT               "Boot Options..."
#define MSG_GFX                "Display Options..."
#define MSG_DIAG               "Expansion Board Diagnostic..."
#define MSG_DOBOOT             "Boot"
#define MSG_DOBOOTNOSTARTUP    "Boot With No Startup-Sequence"

/* aosmac68k additions, in the wording of the strings above */
#define MSG_HW                 "Hardware Options..."
#define MSG_JOY                "Joystick Options..."
#define MSG_SER                "Serial Options..."
#define MSG_HWD                "Hardware Diagnostic..."      /* machine reports, level 2 (cart/diagrun.c) */
#define MSG_CHK                "Full Check..."               /* Full Check, Mac part at the next Mac startup (docs/diagnostics.md "Full check") */
#define MSG_CHK_TITLE          "Full Check"
#define MSG_CHK_TEXT1          "The Mac restarts and runs the Mac part of the Full Check"
#define MSG_CHK_TEXT2          "before AmigaOS starts; HWProbe VALIDATE PENDING in"
#define MSG_CHK_TEXT3          "S:User-Startup then runs the AmigaOS part."
#define MSG_CHK_TEXT4          "Both parts go to Full check.txt on the boot disk."
#define MSG_CHK_RESTART        "Restart"
#define MSG_CHK_NOTAB          "Not written: report table (not on the boot disk)"
#define MSG_HWD_TITLE          "Hardware Diagnostic"
#define MSG_HWD_HDR            "Part                    Status"
#define MSG_HWD_ABSENT         "Not Present"
#define MSG_HWD_SAVED          "Saved"
#define MSG_HWD_NOTSAVED       "Not Saved"
#define MSG_HWD_REPORT         "Report"
#define MSG_SAVE               "Save"
#define MSG_ENABLED            "Enabled"
#define MSG_DISABLED           "Disabled"
#define MSG_HW_TITLE           "Hardware Options"
#define MSG_HW_CHIPSET         "Chip Set"
#define MSG_HW_ORIGINAL        "OCS"
#define MSG_HW_ECS             "ECS"
#define MSG_HW_AGA             "AGA"
#define MSG_HW_MEMORY          "Memory"
#define MSG_HW_MAXIMUM         "Maximum"
#define MSG_HW_CHIPONLY        "Chip Only"
#define MSG_HW_MEMOPT          "Memory Options..."
#define MSG_HW_FLOPPY          "Floppy Options..."
#define MSG_CPU                "CPU Options..."
#define MSG_CPU_TITLE          "CPU Options"
#define MSG_CPU_CPU            "CPU"
#define MSG_CPU_EQUIPPED       " (Equipped)"
#define MSG_CPU_CACHES         "CPU Caches"
#define MSG_CPU_COPYBACK       "Copyback"
#define MSG_CPU_WRITETHROUGH   "Write-Through"
#define MSG_CPU_DATAONLY       "Data Only"
#define MSG_CPU_INSTONLY       "Instruction Only"
#define MSG_CPU_COMPAT         "68000 Compatibility"
#define MSG_CPU_INFO           "(used at the next start)"
#define MSG_FD_TITLE           "Floppy Options"
#define MSG_FD_DRIVES          "Drives"
#define MSG_FD_NODISK          "No Disk"
#define MSG_FD_NODRIVE         "No Drive"
#define MSG_FD_SCSI            "SCSI ID "
#define MSG_FD_WPROT           "Write Protected"
#define MSG_FD_INFO            "(Drives: used at the next start)"
#define MSG_FD_IMAGE           "Image File..."
#define MSG_PK_ADF             "Floppy Disk Images"
#define MSG_PK_SEARCH          "Search"
#define MSG_PK_WHOLE           "Whole Disk"
#define MSG_PK_FOLDER          "Folder"
#define MSG_PK_SUBDIRS         "Subdirectories"
#define MSG_PK_HEAD            "Name                              Size  Drawer"
#define MSG_PK_SEARCHING       "Searching... %ld found"
#define MSG_PK_FOUND           "%ld found"
#define MSG_PK_NONE            "Nothing found"
#define MSG_PK_STOPPED         "Search stopped after %ld seconds, %ld found: choose a Folder"
#define MSG_PK_FULL            "Search stopped at %ld found: choose a Folder"
#define MSG_MEM_TITLE          "Memory Options"
#define MSG_MEM_INSTALLED      "Installed RAM"
#define MSG_MEM_MAXIMUM        "Maximum (%s)"
#define MSG_MEM_CUSTOM         "Custom"
#define MSG_MEM_SIZE           "Custom Size"
#define MSG_MEM_CHIPRAM        "Chip RAM"
#define MSG_MEM_CHIP512        "512 KB"
#define MSG_MEM_CHIP1          "1 MB"
#define MSG_MEM_CHIP2          "2 MB"
#define MSG_MEM_CHIP4          "4 MB"
#define MSG_MEM_CHIP8          "8 MB"
#define MSG_MEM_P96            "Picasso96 Memory"
#define MSG_MEM_P96NONE        "Video RAM"
#define MSG_MEM_P96PLUS1       "+ 1 MB"
#define MSG_MEM_P96PLUS2       "+ 2 MB"
#define MSG_MEM_P96PLUS4       "+ 4 MB"
#define MSG_MEM_P96PLUS8       "+ 8 MB"
#define MSG_MEM_MB             "%ld MB"
#define MSG_MEM_MBFRAC         "%ld.%s MB"
#define MSG_MEM_KB             "%ld KB"
#define MSG_MEM_RANGEFMT       "$%08lx-$%08lx"
#define MSG_MEM_MAPLINE        "%s %8s %s"
#define MSG_MEM_SUMLINE        "%-19s %8s"
#define MSG_MEM_RANGE          "Range %ld"
#define MSG_MEM_TOTAL          "Total"
#define MSG_MEM_CHIP           "Chip RAM"
#define MSG_MEM_FAST           "Fast RAM"
#define MSG_MEM_NOTUSED        "Not Used"
#define MSG_MEM_RESERVED       "Reserved"
#define MSG_MEM_EXTENSION      "Extension"
#define MSG_MEM_MMU            "MMU Tables"
#define MSG_MEM_HANDOFF        "Handoff Block"
#define MSG_MEM_KICKSTART      "Kickstart"
#define MSG_MEM_FB             "Frame Buffer"
#define MSG_MEM_NOTMAPPED      "Not Mapped"
#define MSG_HW_P96             "Picasso96"
#define MSG_HW_PAULA           "Paula"
#define MSG_HW_MINIMUM         "Minimum"
#define MSG_HW_STANDARD        "Standard"
#define MSG_HW_DISPLAY         "Display Mode"
#define MSG_HW_MACMODE         "Mac Default"
#define MSG_HW_DISPLAY_INFO    "(Display Mode: used at the next Mac startup after Save)"
#define MSG_HW_UPDATES         "Display Updates"
#define MSG_HW_EVERY           "Every Frame"
#define MSG_HW_EVERY2          "Every Second Frame"
#define MSG_JOY_TITLE          "Joystick Options"
#define MSG_JOY_LAYER          "Layer"
#define MSG_JOY_LAYOUT         "Layout"
#define MSG_JOY_1BUTTON        "1 Button"
#define MSG_JOY_2BUTTONS       "2 Buttons"
#define MSG_JOY_CD32           "CD32"
#define MSG_JOY_KEYS           "Keys"
#define MSG_JOY_PRESSKEY       "Press Key"
#define MSG_JOY_KEYPAD         "Keypad Keys"
#define MSG_JOY_CURSOR         "Cursor Keys"
#define MSG_JOY_DEFAULTS       "Defaults"
#define MSG_SER_TITLE          "Serial Options"
#define MSG_SER_CONSOLE        "Debug Console"
#define MSG_SER_BAUD           "Baud Rate"
#define MSG_SER_MIDICLK        "MIDI Clock"
#define MSG_SER_NONE           "None"
#define MSG_SER_05MHZ          "0.5 MHz"
#define MSG_SER_1MHZ           "1 MHz"
#define MSG_SER_2MHZ           "2 MHz"
#define MSG_SER_PAULA          "Paula Serial"
#define MSG_SER_MODEM          "Modem Port"
#define MSG_SER_PRINTER        "Printer Port"
#define MSG_AUTO               "Automatic (%s)"
#define MSG_PROF               "Profiles..."
#define MSG_PROF_TITLE         "Profiles"
#define MSG_PROF_AUTO          "Automatic"
#define MSG_PROF_LIST          "Profile"
#define MSG_PROF_NAME          "Name"
#define MSG_PROF_SAVEAS        "Save As"
#define MSG_PROF_RENAME        "Rename"
#define MSG_PROF_DELETE        "Delete"
#define MSG_PROF_DEFAULT       "Set As Default"
#define MSG_PROF_MARKDEF       " (Default)"
#define MSG_PROF_MARKUSE       " (In Use)"
#define MSG_PROF_INFO          "(Number keys 1-8 held at startup choose a profile)"
#define MSG_PROF_FULL          "Not saved: profile (8 profiles on this disk)"
#define MSG_PROF_NONAME        "Not saved: profile (no name)"
#define MSG_PROF_IOERR         "Not written: profile (disk error)"
#define MSG_OPTIMAL            "Optimal Settings"


/*****************************************************************************/


#define MAIN_BOOT_ID          0
#define MAIN_GFX_ID           1
#define MAIN_DIAG_ID          2
#define MAIN_DOBOOT_ID        3
#define MAIN_DOBOOTNS_ID      4
#define BOOT_USE_ID           5
#define BOOT_CANCEL_ID        6
#define BOOT_STARTUP_ID       7
#define BOOT_DEVICES_ID       8
#define BOOT_ACTIVEDEVICES_ID 9
#define BOOT_DISABLECACHES_ID 10
#define GFX_USE_ID            11
#define GFX_CANCEL_ID         12
#define GFX_CHIPTYPE_ID       13
#define GFX_DISPLAYTYPE_ID    14
#define DIAG_CONTINUE_ID      15
#define MAIN_HW_ID            16      /* aosmac68k additions */
#define MAIN_JOY_ID           17
#define MAIN_SER_ID           18
#define HW_USE_ID             19      /* Use, Save, Cancel: consecutive (OurButtons) */
#define HW_SAVE_ID            20
#define HW_CANCEL_ID          21
#define JOY_USE_ID            22
#define JOY_SAVE_ID           23
#define JOY_CANCEL_ID         24
#define SER_USE_ID            25
#define SER_SAVE_ID           26
#define SER_CANCEL_ID         27
#define HW_CHIPSET_ID         28
#define HW_MEMORY_ID          29
#define HW_P96_ID             30
#define JOY_LAYER_ID          31
#define JOY_LAYOUT_ID         32
#define JOY_KEYS_ID           33
#define JOY_KEYPAD_ID         34
#define JOY_CURSOR_ID         35
#define JOY_DEFAULTS_ID       36
#define SER_CONSOLE_ID        37
#define SER_BAUD_ID           38
#define HW_DISPLAY_ID         39
#define MEM_USE_ID            50      /* Use, Save, Cancel: consecutive (OurButtons) */
#define MEM_SAVE_ID           51
#define MEM_CANCEL_ID         52
#define MEM_CHOICE_ID         53
#define MEM_SIZE_ID           54
#define MEM_LIST_ID           55
#define HW_MEMOPT_ID          56
#define MEM_CHIPRAM_ID        57      /* 57-59, 150-159: the RAM layout's gadgets */
#define MEM_P96_ID            58
#define FD_USE_ID             60      /* Use, Save, Cancel: consecutive (OurButtons) */
#define FD_SAVE_ID            61
#define FD_CANCEL_ID          62
#define FD_DRIVES_ID          63
#define FD_DISK_ID            64      /* 64-67: DF0:-DF3: */
#define FD_HW_ID              68      /* Hardware Options: Floppy Options... */
#define FD_WPROT_ID           69
#define CPU_USE_ID            70      /* Use, Save, Cancel: consecutive (OurButtons) */
#define CPU_SAVE_ID           71
#define CPU_CANCEL_ID         72
#define CPU_CPU_ID            73
#define CPU_CACHES_ID         74
#define CPU_COMPAT_ID         75
#define MAIN_CPU_ID           76
#define PICK_USE_ID           80      /* file picker (FilePick) */
#define PICK_CANCEL_ID        81
#define PICK_LIST_ID          82
#define PICK_SCOPE_ID         83
#define PICK_FOLDER_ID        84
#define PICK_SUBDIRS_ID       85
#define MAIN_HWDIAG_ID        90      /* Hardware Diagnostic... (machine reports) */
#define MAIN_CHECK_ID         91      /* Full Check... */
#define CHECK_RESTART_ID      92
#define CHECK_CANCEL_ID       93
#define MAIN_OPTIMAL_ID       100     /* Optimal Settings (Automatic) */
#define PROF_LIST_ID          101     /* Profiles page */
#define PROF_NAME_ID          102
#define PROF_USE_ID           103
#define PROF_SAVEAS_ID        104
#define PROF_RENAME_ID        105
#define PROF_DELETE_ID        106
#define PROF_DEFAULT_ID       107
#define PROF_CANCEL_ID        108
#define MAIN_PROF_ID          109     /* Profiles... */
#define HW_PAULA_ID           110     /* Hardware Options: Paula */
#define HW_UPDATES_ID         111     /* Hardware Options: Display Updates */
#define SER_MIDICLK_ID        160     /* Serial Options: MIDI Clock, Paula Serial (160-169) */
#define SER_PAULA_ID          161


/*****************************************************************************/


static __attribute__((noipa)) struct Gadget *BMCreateGadget(struct GlobalData *gd, UWORD kind, ULONG tag1, ...)
{
    return(CreateGadgetA(kind,gd->gd_LastAdded,gd->gd_NewGadget,(struct TagItem *)&tag1));
}


/*****************************************************************************/


static struct Gadget *BMCreateGadget2(struct GlobalData *gd, UWORD kind)
{
    return(BMCreateGadget(gd,kind,TAG_DONE));
}


/*****************************************************************************/


static VOID NewList(struct List *list)
{
    list->lh_Head     = (struct Node *)&list->lh_Tail;
    list->lh_Tail     = NULL;
    list->lh_TailPred = (struct Node *)list;
}


/*****************************************************************************/


static struct Node *FindNum(struct List *list, UWORD number)
{
struct Node *node;

    node = list->lh_Head;
    while (node->ln_Succ && number--)
	node = node->ln_Succ;

    return(node);
}


/*****************************************************************************/


static VOID InitGlobalData(struct GlobalData *gd)
{
UWORD            pens = (UWORD)~0;
struct TagItem   taglist[2];
struct BMConfig *config;

    config                                = AllocMem(sizeof(struct BMConfig),MEMF_CLEAR|MEMF_CHIP|MEMF_REVERSE);
    gd->gd_Config                         = config;
    config->bc_KickMem.ml_Node.ln_Type    = NT_KICKMEM;
    config->bc_KickMem.ml_NumEntries      = 1;
    config->bc_KickMem.ml_ME[0].me_Addr   = config;
    config->bc_KickMem.ml_ME[0].me_Length = sizeof(struct BMConfig);
    NewList((struct List *)&config->bc_Devices);
    NewList((struct List *)&gd->gd_BootDevices);

    gd->gd_DisplayTypes[0] = MSG_GFX_NTSC;
    gd->gd_DisplayTypes[1] = MSG_GFX_PAL;
    gd->gd_ChipTypes[0] = MSG_GFX_A;
    gd->gd_ChipTypes[1] = MSG_GFX_ECS;

    gd->gd_NTSC                = (GfxBase->DisplayFlags & NTSC) ? TRUE : FALSE;
    gd->gd_AvailChips          = AC_ORIGINAL;
    config->bc_Mode            = !gd->gd_NTSC;
    config->bc_Chip            = BMCHIP_BEST;
    config->bc_StartupSequence = (ExpansionBase->Flags & EBF_DOSFLAG) ? FALSE : TRUE;
    config->bc_DisableCaches   = FALSE;

    IntuitionBase = TaggedOpenLibrary(OLTAG_INTUITION);
    GfxBase       = TaggedOpenLibrary(OLTAG_GRAPHICS);
    GadToolsBase  = TaggedOpenLibrary(OLTAG_GADTOOLS);

    if (GfxBase->ChipRevBits0 & GFXF_HR_AGNUS)
    {
        gd->gd_AvailChips = AC_HR_AGNUS;
        if (GfxBase->ChipRevBits0 & GFXF_HR_DENISE)
        {
            gd->gd_AvailChips = AC_ECS;
            if (GfxBase->ChipRevBits0 & GFXF_AA_MLISA)
            {
                gd->gd_AvailChips   = AC_AA;
                gd->gd_ChipTypes[2] = MSG_GFX_BEST;
            }
        }
    }

    if (config->bc_Mode > BMMODE_PAL)
        config->bc_Mode = BMMODE_PAL;

    if (config->bc_Chip >= BMCHIP_BEST)
    {
        if (gd->gd_AvailChips == AC_ECS)
            config->bc_Chip = BMCHIP_ECS;
        else
            config->bc_Chip = BMCHIP_BEST;
    }

    taglist[0].ti_Tag  = VTAG_BORDERSPRITE_SET;
    taglist[0].ti_Data = TRUE;
    taglist[1].ti_Tag  = TAG_DONE;

    screen = OpenScreenTags(NULL,SA_Depth,        2,
                                 SA_Font,         &topazAttr,
                                 SA_Type,         CUSTOMSCREEN,
                                 SA_DisplayID,    HIRES_KEY,
                                 SA_Interleaved,  TRUE,
                                 SA_Draggable,    FALSE,
                                 SA_Quiet,        TRUE,
                                 SA_Pens,         &pens,
                                 SA_VideoControl, taglist,
                                 TAG_DONE);

    window = OpenWindowTags(NULL,WA_IDCMP,         (IDCMP_RAWKEY | BUTTONIDCMP | LISTVIEWIDCMP | MXIDCMP | SLIDERIDCMP),
                                 WA_CustomScreen,  screen,
                                 WA_Flags,         (WFLG_NOCAREREFRESH | WFLG_BORDERLESS | WFLG_ACTIVATE | WFLG_RMBTRAP),
                                 TAG_DONE);

    visualInfo = GetVisualInfoA(screen,NULL);
}


/*****************************************************************************/


/* We don't need this code when we're in ROM, since the last thing we do is
 * reboot
 */
#ifdef TEST_VERSION
static VOID CleanupGlobalData(struct GlobalData *gd)
{
    CloseWindow(window);
    FreeVisualInfo(visualInfo);
    CloseScreen(screen);
    FreeGadgets(gadgets);

    CloseLibrary(IntuitionBase);
    CloseLibrary(GfxBase);
    CloseLibrary(GadToolsBase);
}
#endif


/*****************************************************************************/


static VOID SumExecBase(struct GlobalData *gd)
{
ULONG sum;

    /* rechecksum everything */
    sum = SumKickData();
    SysBase->KickCheckSum = (APTR)sum;

    Permit();
    CacheClearU();
}


/*****************************************************************************/


/* install the config information in a rom tag we can find after reboot */
static VOID InstallKickTag(struct GlobalData *gd)
{
struct BMConfig *config = gd->gd_Config;

    config->bc_RomTag.rt_MatchWord     = RTC_MATCHWORD;
    config->bc_RomTag.rt_MatchTag      = &config->bc_RomTag;
    config->bc_RomTag.rt_EndSkip       = &config->bc_KickMem;
    config->bc_RomTag.rt_Pri           = -50;
    config->bc_RomTag.rt_Name          = (STRPTR)bmc->title;   /* the stub's copy: this module is gone at the next start */
/*  config->bc_RomTag.rt_Flags         = 0;
 *  config->bc_RomTag.rt_Version       = 0;
 *  config->bc_RomTag.rt_Type          = NT_UNKNOWN;
 *  config->bc_RomTag.rt_IdString      = NULL;
 *  config->bc_RomTag.rt_Init          = NULL;
 */
    Forbid();

    config->bc_KickMem.ml_Node.ln_Succ = SysBase->KickMemPtr;
    SysBase->KickMemPtr                = &config->bc_KickMem;
    config->bc_KickTag.kt_TagAddr      = &config->bc_RomTag;

    if (config->bc_KickTag.kt_NextArray = SysBase->KickTagPtr)
       config->bc_KickTag.kt_NextArray = (APTR)((ULONG)config->bc_KickTag.kt_NextArray | 0x80000000);

    SysBase->KickTagPtr = (APTR)&config->bc_KickTag;

    SumExecBase(gd);  /* does a Permit() */
}


/*****************************************************************************/


/* remove all traces of the rom tag */
static VOID RemoveKickTag(struct GlobalData *gd)
{
struct MemList  *prevml, *ml;
struct BMConfig *config = gd->gd_Config;

    Forbid();

    UnlinkRomTag(&config->bc_RomTag);

    /* This unlinks our kick mem from the kick mem list */
    prevml = (struct MemList *)&SysBase->KickMemPtr;
    ml     = SysBase->KickMemPtr;
    while (ml != &config->bc_KickMem)
    {
        prevml = ml;
        ml = (struct MemList *)ml->ml_Node.ln_Succ;
    }
    prevml->ml_Node.ln_Succ = ml->ml_Node.ln_Succ;

    SumExecBase(gd);  /* does a Permit() */

    /* who needs this stuff? Noone! So get rid of it */
    FreeMem(config->bc_DevicesMem.me_Addr,config->bc_DevicesMem.me_Length);
    FreeMem(config,sizeof(struct BMConfig));
}


/*****************************************************************************/


static VOID PutText(struct GlobalData *gd, STRPTR text, UWORD x, UWORD y, WORD w, UWORD pen)
{
struct RastPort *rp = &screen->RastPort;

    if (w > 0)
        x += (w-TextLength(rp,text,strlen(text)))/2;

    SetAPen(rp,pen);
    Move(rp,x,y);
    Text(rp,text,strlen(text));
}


/*****************************************************************************/


#ifndef NO_DIAGNOSTIC
/* boxes used to create the boxes around the diagnostic area */
static const struct Rectangle boxes[] =
{
    {61, 18,576,176},

    {63, 19,190,31},
    {191,19,318,31},
    {319,19,446,31},
    {447,19,574,31},
    {63, 32,190,175},
    {191,32,318,175},
    {319,32,446,175},
    {447,32,574,175}
};
#endif


/*****************************************************************************/


static VOID PreparePage(struct GlobalData *gd, struct NewGadget *ng, STRPTR title)
{
    if (gadgets)
    {
        RemoveGList(window,gadgets,-1);
        FreeGadgets(gadgets);
        gd->gd_DisplayTypeGad = NULL;
        gd->gd_LastAdded = NULL;
        SetRast(&screen->RastPort,0);
    }
   
    PutText(gd,title,0,13,WIDTH,2);
   
    joyPage = FALSE;
    ghostN  = 0;

    gadgets = CreateContext(&gd->gd_LastAdded);

    gd->gd_NewGadget  = ng;
    ng->ng_TextAttr   = NULL;
    ng->ng_Flags      = 0;
    ng->ng_VisualInfo = visualInfo;
    ng->ng_Width      = 87;
    ng->ng_Height     = 14;
    ng->ng_TopEdge    = 183;
}


/*****************************************************************************/


/* aosmac68k: ghosting, for every page (docs/bootmenu.md "Ghosting and Automatic"). What this machine or
 * configuration cannot do is ghosted:
 *  - a whole gadget: GhostGadget, gadtools' own rendering (GA_Disabled);
 *  - single entries of an MX or cycle gadget, which gadtools cannot ghost one by one: GhostEntries
 *    registers the gadget, the entries' mask and the NewGadget it was made from. The entries are
 *    drawn over with the pattern Intuition ghosts disabled gadgets with ($8888/$2222 in pen 1, JAM1;
 *    intuition/ghost, AmigaOS 3.1) after every refresh of the page, and a choice of one is refused
 *    in GhostEvent: an MX gadget returns to its entry, a cycle gadget moves on to the next entry it
 *    can take, in the direction it was turned.
 * PreparePage forgets the registrations of the page before. */
#define GHOST_MAX 8
struct Ghost
{
    struct Gadget *gh_Gad;
    STRPTR        *gh_Labels;
    ULONG          gh_Mask;             /* bit n: entry n ghosted */
    WORD           gh_Left, gh_Top, gh_Width, gh_Height;
    UWORD          gh_Kind, gh_Spacing, gh_Active, gh_N;
};
static struct Ghost ghosts[GHOST_MAX];
static UWORD        ghostN;
static UWORD        ghostPat[] = { 0x8888, 0x2222 };

static VOID GhostGadget(struct GlobalData *gd, struct Gadget *g, BOOL ghost, STRPTR label)
{
    if (!g)
        return;
    GT_SetGadgetAttrs(g,window,NULL,GA_Disabled,ghost,TAG_DONE);
#ifndef RELEASE
    if (ghost)
    {
        char b[12];
        puts_("[bootmenu] ghosted: ");
        puts_(label);
        sprintf(b," (id %ld)",(LONG)g->GadgetID);
        puts_(b);
        puts_("\n");
    }
#endif
}

static VOID GhostDraw(struct GlobalData *gd, struct Ghost *gh)
{
struct RastPort *rp = &screen->RastPort;
UWORD            i, step = gh->gh_Spacing + 8;      /* gadtools mx.c: font height + GTMX_Spacing */

    SetAPen(rp,1);
    SetDrMd(rp,JAM1);
    rp->AreaPtrn = ghostPat;
    rp->AreaPtSz = 1;
    for (i = 0; i < gh->gh_N; i++)
    {
        if (!(gh->gh_Mask & (1 << i)))
            continue;
        if (gh->gh_Kind == MX_KIND)             /* knob (17 x 9) and the label right of it */
            RectFill(rp,gh->gh_Left,gh->gh_Top + i * step,
                     gh->gh_Left + 17 + 8 + TextLength(rp,gh->gh_Labels[i],strlen(gh->gh_Labels[i])) - 1,
                     gh->gh_Top + i * step + 8);
        else if (i == gh->gh_Active)            /* cycle: its face while a ghosted entry shows */
            RectFill(rp,gh->gh_Left + 20,gh->gh_Top + 2,gh->gh_Left + gh->gh_Width - 3,gh->gh_Top + gh->gh_Height - 3);
    }
    rp->AreaPtrn = NULL;
    rp->AreaPtSz = 0;
}

static VOID GhostRefresh(struct GlobalData *gd)
{
UWORD i;

    for (i = 0; i < ghostN; i++)
        GhostDraw(gd,&ghosts[i]);
}

/* entries of the MX or cycle gadget g (made from ng, with these labels, GTMX_Spacing spacing, entry
 * active shown) that cannot be chosen: bit n of mask = entry n */
static VOID GhostEntries(struct GlobalData *gd, struct Gadget *g, UWORD kind, struct NewGadget *ng,
                         STRPTR *labels, UWORD spacing, ULONG mask, UWORD active)
{
struct Ghost *gh;

    if (!g || !mask || ghostN >= GHOST_MAX)
        return;
    gh = &ghosts[ghostN++];
    gh->gh_Gad     = g;
    gh->gh_Labels  = labels;
    gh->gh_Mask    = mask;
    gh->gh_Kind    = kind;
    gh->gh_Left    = ng->ng_LeftEdge;
    gh->gh_Top     = ng->ng_TopEdge;
    gh->gh_Width   = ng->ng_Width;
    gh->gh_Height  = ng->ng_Height;
    gh->gh_Spacing = spacing;
    gh->gh_Active  = active;
    for (gh->gh_N = 0; labels[gh->gh_N]; gh->gh_N++)
        ;
#ifndef RELEASE
    {
        char  b[12];
        UWORD i;
        puts_("[bootmenu] ghosted:");
        for (i = 0; i < gh->gh_N; i++)
            if (mask & (1 << i))
            {
                puts_(" ");
                puts_(labels[i]);
            }
        sprintf(b," (id %ld)",(LONG)ng->ng_GadgetID);
        puts_(b);
        puts_("\n");
    }
#endif
}

/* a choice of a registered gadget: TRUE = refused (the gadget is back on an entry it can take);
 * *code is the entry in effect */
static BOOL GhostEvent(struct GlobalData *gd, struct Gadget *g, UWORD *code)
{
struct Ghost *gh;
UWORD         i, n, c = *code;
BOOL          fwd;

    for (i = 0; i < ghostN && ghosts[i].gh_Gad != g; i++)
        ;
    if (i == ghostN)
        return FALSE;
    gh = &ghosts[i];
    n  = gh->gh_N;
    if (c >= n || !(gh->gh_Mask & (1 << c)))
    {
        gh->gh_Active = c;
        GhostDraw(gd,gh);
        return FALSE;
    }
    if (gh->gh_Kind == MX_KIND)
        c = gh->gh_Active;
    else
    {
        fwd = c == (gh->gh_Active + 1) % n;
        for (i = 0; i < n && (gh->gh_Mask & (1 << c)); i++)
            c = fwd ? (c + 1) % n : (c + n - 1) % n;
    }
    gh->gh_Active = c;
    GT_SetGadgetAttrs(g,window,NULL,gh->gh_Kind == MX_KIND ? GTMX_Active : GTCY_Active,c,TAG_DONE);
    GhostDraw(gd,gh);
    *code = c;
    puts_("[bootmenu] refused: ghosted entry\n");
    return gh->gh_Kind == MX_KIND;
}

static VOID CompletePage(struct GlobalData *gd)
{
    AddGList(window,gadgets,-1,-1,NULL);
    RefreshGList(gadgets,window,NULL,-1);
    GT_RefreshWindow(window,NULL);
    GhostRefresh(gd);
}


/*****************************************************************************/


static VOID MainPage(struct GlobalData *gd)
{
struct NewGadget ng;

    PreparePage(gd,&ng,MSG_MAIN_TITLE);
    PutText(gd,MSG_MAIN_TOGGLE_INFO,0,33,WIDTH,1);

    ng.ng_LeftEdge   = 30;
    ng.ng_Width      = 270;
    ng.ng_GadgetText = MSG_DOBOOT;
    ng.ng_GadgetID   = MAIN_DOBOOT_ID;
    gd->gd_LastAdded = BMCreateGadget2(gd,BUTTON_KIND);

    ng.ng_LeftEdge   = 640-300;
    ng.ng_GadgetText = MSG_DOBOOTNOSTARTUP;
    ng.ng_GadgetID   = MAIN_DOBOOTNS_ID;
    gd->gd_LastAdded = BMCreateGadget2(gd,BUTTON_KIND);

    /* two columns (aosmac68k): Kickstart's entries and the diagnostics on the left, the port's
     * settings pages on the right; Optimal Settings below. Both columns use the rows 56, 73, 90, 107 and 124. */
    ng.ng_LeftEdge   = 40;
    ng.ng_TopEdge    = 56;
    ng.ng_Width      = 270;
    ng.ng_GadgetText = MSG_BOOT;
    ng.ng_GadgetID   = MAIN_BOOT_ID;
    gd->gd_LastAdded = BMCreateGadget2(gd,BUTTON_KIND);

    ng.ng_TopEdge    = 73;
    ng.ng_GadgetText = MSG_GFX;
    ng.ng_GadgetID   = MAIN_GFX_ID;
    gd->gd_LastAdded = BMCreateGadget(gd,BUTTON_KIND,
                                      GA_Disabled, gd->gd_AvailChips == AC_ORIGINAL,
                                      TAG_DONE);

#ifndef NO_DIAGNOSTIC
    ng.ng_TopEdge    = 90;
    ng.ng_GadgetText = MSG_DIAG;
    ng.ng_GadgetID   = MAIN_DIAG_ID;
    gd->gd_LastAdded = BMCreateGadget2(gd,BUTTON_KIND);
#endif

    ng.ng_TopEdge    = 107;
    ng.ng_GadgetText = MSG_HWD;
    ng.ng_GadgetID   = MAIN_HWDIAG_ID;
    gd->gd_LastAdded = BMCreateGadget2(gd,BUTTON_KIND);

    ng.ng_TopEdge    = 124;
    ng.ng_GadgetText = MSG_CHK;
    ng.ng_GadgetID   = MAIN_CHECK_ID;
    gd->gd_LastAdded = BMCreateGadget2(gd,BUTTON_KIND);

    ng.ng_LeftEdge   = 330;
    ng.ng_TopEdge    = 56;
    ng.ng_GadgetText = MSG_HW;
    ng.ng_GadgetID   = MAIN_HW_ID;
    gd->gd_LastAdded = BMCreateGadget2(gd,BUTTON_KIND);

    ng.ng_TopEdge    = 73;
    ng.ng_GadgetText = MSG_JOY;
    ng.ng_GadgetID   = MAIN_JOY_ID;
    gd->gd_LastAdded = BMCreateGadget2(gd,BUTTON_KIND);

    ng.ng_TopEdge    = 90;
    ng.ng_GadgetText = MSG_SER;
    ng.ng_GadgetID   = MAIN_SER_ID;
    gd->gd_LastAdded = BMCreateGadget2(gd,BUTTON_KIND);
    serGad = gd->gd_LastAdded;

    ng.ng_TopEdge    = 107;
    ng.ng_GadgetText = MSG_PROF;
    ng.ng_GadgetID   = MAIN_PROF_ID;
    gd->gd_LastAdded = BMCreateGadget2(gd,BUTTON_KIND);

    ng.ng_TopEdge    = 124;
    ng.ng_GadgetText = MSG_CPU;
    ng.ng_GadgetID   = MAIN_CPU_ID;
    gd->gd_LastAdded = BMCreateGadget2(gd,BUTTON_KIND);

    ng.ng_LeftEdge   = 185;
    ng.ng_TopEdge    = 146;
    ng.ng_GadgetText = MSG_OPTIMAL;
    ng.ng_GadgetID   = MAIN_OPTIMAL_ID;
    gd->gd_LastAdded = BMCreateGadget2(gd,BUTTON_KIND);

    DrawBevelBox(&screen->RastPort,30,49,580,119,
                                    GT_VisualInfo,  visualInfo,
                                    GTBB_Recessed,  TRUE,
                                    GTBB_FrameType, BBFT_RIDGE,
                                    TAG_DONE);

    CompletePage(gd);
    GhostGadget(gd,serGad,!capSerial(),MSG_SER);        /* no serial port */
}


/*****************************************************************************/


static VOID BootPage(struct GlobalData *gd)
{
struct NewGadget  ng;
struct BMNode    *node;
STRPTR            state;

    node = (struct BMNode *)gd->gd_Config->bc_Devices.mlh_Head;
    while (node->bn_Link.ln_Succ)
    {
        node->bn_TempEnabled = node->bn_Enabled;

        state = MSG_BOOT_ENABLED;
        if (!node->bn_TempEnabled)
            state = MSG_BOOT_DISABLED;

        CopyMem(state,node->bn_Info,strlen(state));

        node = (struct BMNode *)node->bn_Link.ln_Succ;
    }

    PreparePage(gd,&ng,MSG_BOOT_TITLE);

    ng.ng_LeftEdge   = 68;
    ng.ng_GadgetText = MSG_BOOT_USE;
    ng.ng_GadgetID   = BOOT_USE_ID;
    gd->gd_LastAdded = BMCreateGadget2(gd,BUTTON_KIND);

    ng.ng_LeftEdge   = 471;
    ng.ng_GadgetText = MSG_BOOT_CANCEL;
    ng.ng_GadgetID   = BOOT_CANCEL_ID;
    gd->gd_LastAdded = BMCreateGadget2(gd,BUTTON_KIND);

    ng.ng_LeftEdge   = 10;
    ng.ng_TopEdge    = 39;
    ng.ng_Width      = 122;
    ng.ng_Height     = 108;
    ng.ng_GadgetText = MSG_BOOT_DEVICES;
    ng.ng_GadgetID   = BOOT_DEVICES_ID;
    gd->gd_LastAdded = BMCreateGadget(gd,LISTVIEW_KIND,
                                      GTLV_Labels,       &gd->gd_BootDevices,
                                      LAYOUTA_SPACING,   1,
                                      GTLV_ScrollWidth,  18,
                                      GTLV_ShowSelected, NULL,
                                      GTLV_Selected,     0,
                                      TAG_DONE);

    ng.ng_LeftEdge   = 150;
    ng.ng_Width      = 480;
    ng.ng_GadgetText = MSG_BOOT_ACTIVEDEVICES;
    ng.ng_GadgetID   = BOOT_ACTIVEDEVICES_ID;
    gd->gd_DevicesGad = gd->gd_LastAdded = BMCreateGadget(gd,LISTVIEW_KIND,
                                      GTLV_Labels,       &gd->gd_Config->bc_Devices,
                                      LAYOUTA_SPACING,   1,
                                      GTLV_ScrollWidth,  18,
                                      TAG_DONE);

    ng.ng_LeftEdge   = 232;
    ng.ng_TopEdge    = 151;
    ng.ng_Width      = 16;
    ng.ng_GadgetText = MSG_BOOT_DISABLECACHES;
    ng.ng_GadgetID   = BOOT_DISABLECACHES_ID;
    ng.ng_Flags      = PLACETEXT_RIGHT;
    gd->gd_DisableCaches = gd->gd_LastAdded = BMCreateGadget(gd,CHECKBOX_KIND,
                                      GTCB_Checked, gd->gd_Config->bc_DisableCaches,
                                      TAG_DONE);

    CompletePage(gd);
}


/*****************************************************************************/


static VOID GfxPage(struct GlobalData *gd)
{
struct NewGadget ng;

    PreparePage(gd,&ng,MSG_GFX_TITLE);

    ng.ng_LeftEdge   = 68;
    ng.ng_GadgetText = MSG_GFX_USE;
    ng.ng_GadgetID   = GFX_USE_ID;
    gd->gd_LastAdded = BMCreateGadget2(gd,BUTTON_KIND);

    ng.ng_LeftEdge   = 471;
    ng.ng_GadgetText = MSG_GFX_CANCEL;
    ng.ng_GadgetID   = GFX_CANCEL_ID;
    gd->gd_LastAdded = BMCreateGadget2(gd,BUTTON_KIND);

    ng.ng_LeftEdge   = 194;
    if (gd->gd_AvailChips <= AC_HR_AGNUS)
        ng.ng_LeftEdge = 294;
    ng.ng_TopEdge    = 75;
    ng.ng_GadgetText = MSG_GFX_DISP_TYPE;
    ng.ng_GadgetID   = GFX_DISPLAYTYPE_ID;
    ng.ng_Flags      = PLACETEXT_RIGHT | NG_HIGHLABEL;
    gd->gd_DisplayTypeGad = gd->gd_LastAdded = BMCreateGadget(gd,MX_KIND,
                                      GTMX_Labels,     &gd->gd_DisplayTypes,
                                      GTMX_TitlePlace, PLACETEXT_ABOVE,
                                      GTMX_Spacing,    5,
                                      GTMX_Active,     gd->gd_Config->bc_Mode,
                                      TAG_DONE);

    if (gd->gd_AvailChips >= AC_ECS)
    {
        ng.ng_LeftEdge   = 354;
        ng.ng_GadgetText = MSG_GFX_CHIP_TYPE;
        ng.ng_GadgetID   = GFX_CHIPTYPE_ID;
        gd->gd_ChipTypeGad = gd->gd_LastAdded = BMCreateGadget(gd,MX_KIND,
                                          GTMX_Labels,     &gd->gd_ChipTypes,
                                          GTMX_TitlePlace, PLACETEXT_ABOVE,
                                          GTMX_Spacing,    5,
                                          GTMX_Active,     gd->gd_Config->bc_Chip,
                                          TAG_DONE);

        DrawBevelBox(&screen->RastPort,125,52,390,75,
                                        GT_VisualInfo,  visualInfo,
                                        GTBB_Recessed,  TRUE,
                                        GTBB_FrameType, BBFT_RIDGE,
                                        TAG_DONE);
    }

    CompletePage(gd);
}


/*****************************************************************************/


#ifndef NO_DIAGNOSTIC
static VOID DiagnosticPage(struct GlobalData *gd)
{
struct NewGadget  ng;
struct ConfigDev *cd;
char              buf[80];
UBYTE             cnt;
UBYTE             board;
ULONG             i;
ULONG             tag;

    PreparePage(gd,&ng,MSG_DIAG_TITLE);

    ng.ng_LeftEdge   = 270;
    ng.ng_GadgetText = MSG_CONTINUE;
    ng.ng_GadgetID   = DIAG_CONTINUE_ID;

    BMCreateGadget2(gd,BUTTON_KIND);

    PutText(gd,MSG_DIAG_HDR,82,28,-1,2);

    cd    = NULL;
    cnt   = 0;
    board = 1;
    while (cd = FindConfigDev(cd,-1,-1))
    {
        sprintf(buf,"%7ld%17ld%15ld          %s",board,
                                                 (ULONG)cd->cd_Rom.er_Manufacturer,
                                                 (ULONG)cd->cd_Rom.er_Product,
                                                 (cd->cd_Flags & CDF_BADMEMORY)?MSG_DEFECTIVE:MSG_WORKING);

        PutText(gd,buf,82,cnt*9+41,-1,1);

        if (!(cd->cd_Rom.er_Type & ERTF_CHAINEDCONFIG))
            board++;

        if (cnt > 15)
            break;

        cnt++;
    }

    tag = GTBB_Recessed;
    for (i = 0; i < 9; i++)
    {
        DrawBevelBox(&screen->RastPort,boxes[i].MinX,boxes[i].MinY,
                                       boxes[i].MaxX-boxes[i].MinX+1,
                                       boxes[i].MaxY-boxes[i].MinY+1,
                                       GT_VisualInfo,  visualInfo,
                                       tag,            TRUE,
                                       TAG_DONE);
        tag = TAG_IGNORE;
    }

    CompletePage(gd);
}
#endif


/*****************************************************************************/



/*****************************************************************************/

/* Hardware Diagnostic (machine reports, level 2): cart/diagrun.c runs the Kickstart extension's probes
 * and writes Diagnostics.txt/.bin on the boot disk; the page lists each part's result in the layout
 * of the Expansion Board Diagnostic page above. Continue returns to the main page. */
static VOID HwDiagPage(struct GlobalData *gd)
{
static STRPTR parts[] = { "Memory", "SCSI Bus", "VIA1", "VIA2", "SCC", "Sound Chip", "ADB", "VIA1 Timer", MSG_HWD_REPORT };
struct NewGadget ng;
UBYTE            res[9];
ULONG            i;

    PreparePage(gd,&ng,MSG_HWD_TITLE);
    diag_run(res);

    ng.ng_LeftEdge   = 270;
    ng.ng_GadgetText = MSG_CONTINUE;
    ng.ng_GadgetID   = DIAG_CONTINUE_ID;
    BMCreateGadget2(gd,BUTTON_KIND);

    PutText(gd,MSG_HWD_HDR,146,28,-1,2);
    for (i = 0; i < 9; i++)
    {
        STRPTR st = res[i] == 1 ? MSG_WORKING : res[i] == 2 ? MSG_DEFECTIVE : res[i] == 4 ? MSG_HWD_SAVED
                  : res[i] == 5 ? MSG_HWD_NOTSAVED : MSG_HWD_ABSENT;
        PutText(gd,parts[i],146,i*11+45,-1,1);
        PutText(gd,st,338,i*11+45,-1,res[i] == 2 || res[i] == 5 ? 2 : 1);
    }

    DrawBevelBox(&screen->RastPort,125,18,390,150,
                                    GT_VisualInfo,  visualInfo,
                                    GTBB_Recessed,  TRUE,
                                    TAG_DONE);
    CompletePage(gd);
}

/*****************************************************************************/

/* Full Check (docs/diagnostics.md "Full check"): Restart sets the report table's one-shot flag (report.h
 * RPT_F_CHECK_ONCE, the table in the block before the settings block, its checksum long [127] =
 * ~sum of [0..126]) and restarts the Mac through its ROM (ShutDownMgr.a ShutRestart: JMP to ROMBase
 * $40800000 + $0A) with caches, MMU and VBR as at a reset and low memory $0-$FFFF cleared, so that
 * the ROM starts cold; stage 2 then runs the Mac part of the check before AmigaOS starts.
 * The MMU goes off as stage 2's takeover turned it on (stage2.S mmu_switch), backwards: tables built
 * in the boot tables' area (../../memmap.h; only a ColdReboot uses them, and none follows) map the
 * handoff page at $F7F000 and at its physical address. bm_macrestart copies the switch to the handoff
 * page's MM_STUB and jumps there; the switch loads those tables, goes on at the page's physical
 * address and turns translation off. Then the ROM's vectors, saved by stage 2 at MM_ROMVEC, go back to
 * $0: the ROM's restart code takes exceptions through low memory. bm_rs: root table (physical), the
 * switch's second half at its physical address, the saved vectors (physical). */
ULONG bm_rs[3];
extern VOID bm_restart(VOID);
__asm__(
"	.globl	bm_restart\n"
"bm_restart:\n"                                /* exec Supervisor (LVO -30): a5 = the code */
"	move.l	4.w,%a6\n"
"	lea	bm_macrestart(%pc),%a5\n"
"	jsr	-30(%a6)\n"
"	rts\n"
"bm_macrestart:\n"
"	ori.w	#0x0700,%sr\n"
"	movem.l	bm_rs,%d2/%a1-%a2\n"
"	moveq	#5,%d1\n"                       /* a PTEST: qemu (target/m68k helper.c HELPER(ptest)) */
"	movec	%d1,%dfc\n"                     /* clears its fault status there; after an MMU fault */
"	suba.l	%a0,%a0\n"                      /* (the write trap) it keeps the ATC bit for later bus */
"	ptestr	(%a0)\n"                        /* errors, which the ROM's slot probing then misreads */
"	move.b	#0x7F,0x50F01C00\n"            /* VIA1 IER: all off */
"	move.b	#0x7F,0x50F03C00\n"            /* VIA2 IER */
"	bclr	#6,0x50F00400\n"                /* VIA1 PB6 an input again, as after a reset: the GLUE's */
"	bset	#6,0x50F00000\n"                /* Mac interrupt mapping, not stage 2's A/UX one */
"	cpusha	%bc\n"
"	moveq	#0,%d0\n"
"	movec	%d0,%cacr\n"
"	cinva	%bc\n"
"	lea	bm_switch(%pc),%a0\n"            /* the switch -> MM_STUB */
"	move.l	#0x00F7FF00,%a3\n"
"	move.w	#(bm_switch_end - bm_switch) / 2 - 1,%d1\n"
"1:	move.w	(%a0)+,(%a3)+\n"
"	dbra	%d1,1b\n"
"	jmp	0x00F7FF00\n"
"	.globl	bm_switch, bm_switch_off\n"
"bm_switch:\n"
"	movec	%d2,%urp\n"
"	movec	%d2,%srp\n"
"	pflusha\n"
"	nop\n"
"	jmp	(%a1)\n"                         /* the same page at its physical address */
"bm_switch_off:\n"
"	moveq	#0,%d0\n"
"	movec	%d0,%tc\n"
"	pflusha\n"
"	nop\n"
"	movec	%d0,%itt0\n"
"	movec	%d0,%itt1\n"
"	movec	%d0,%dtt0\n"
"	movec	%d0,%dtt1\n"
"	movec	%d0,%vbr\n"
"	move.l	#0x10000,%a0\n"                /* low memory cleared: the ROM starts cold (SysEqu.a */
"2:	clr.l	-(%a0)\n"                       /* WarmStart $CFC is AmigaOS data now) */
"	cmpa.l	#0,%a0\n"
"	bne.s	2b\n"
"	move.w	#255,%d1\n"                     /* the ROM's vectors back to $0 */
"3:	move.l	(%a2)+,(%a0)+\n"
"	dbra	%d1,3b\n"
"	move.l	#0x40800000,%a0\n"
"	jmp	0x0A(%a0)\n"
"bm_switch_end:\n");
extern char bm_switch[], bm_switch_off[];

static __attribute__((noinline)) VOID FullCheckPage(struct GlobalData *gd, STRPTR note)
{
struct NewGadget ng;

    PreparePage(gd,&ng,MSG_CHK_TITLE);
    PutText(gd,MSG_CHK_TEXT1,0,50,WIDTH,1);
    PutText(gd,MSG_CHK_TEXT2,0,61,WIDTH,1);
    PutText(gd,MSG_CHK_TEXT3,0,72,WIDTH,1);
    PutText(gd,MSG_CHK_TEXT4,0,94,WIDTH,1);
    if (note)
        PutText(gd,note,0,116,WIDTH,2);

    ng.ng_LeftEdge   = 68;
    ng.ng_GadgetText = MSG_CHK_RESTART;
    ng.ng_GadgetID   = CHECK_RESTART_ID;
    gd->gd_LastAdded = BMCreateGadget2(gd,BUTTON_KIND);

    ng.ng_LeftEdge   = 471;
    ng.ng_GadgetText = MSG_GFX_CANCEL;
    ng.ng_GadgetID   = CHECK_CANCEL_ID;
    gd->gd_LastAdded = BMCreateGadget2(gd,BUTTON_KIND);

    CompletePage(gd);
}

static __attribute__((noinline)) VOID FullCheckRestart(struct GlobalData *gd)
{
ULONG tab[128], s = 0, i, b, page;
volatile ULONG *rec = (volatile ULONG *)MM_REC_ADDR;
struct mm_tab t;

    if (!HWINFO[23] || rec[0] != MM_MAGIC || bmc->disk_io(0,HWINFO[23] - 1,1,tab) || tab[0] != 0x52505454)   /* 'RPTT' */
    {
        FullCheckPage(gd,MSG_CHK_NOTAB);
        return;
    }
    tab[3] |= 2;                                /* RPT_F_CHECK_ONCE */
    for (i = 0; i < 127; i++)
        s += tab[i];
    tab[127] = ~s;
    if (bmc->disk_io(1,HWINFO[23] - 1,1,tab))
    {
        FullCheckPage(gd,MSG_CHK_NOTAB);
        return;
    }
    puts_("[bootmenu] Full Check: Mac restart\n");
    b = rec[3];                                 /* struct mm_rec block: the block's physical address */
    page = b + (MM_HANDOFF - MM_BLOCK);
    mm_tab_init(&t,MM_BOOT_TAB,b + (MM_BOOT_TAB - MM_BLOCK),MM_FULL_TAB - MM_BOOT_TAB);
    mm_map(&t,MM_HANDOFF,page,0x1000,MM_WT);
    mm_map(&t,page,page,0x1000,MM_WT);
    bm_rs[0] = t.p;
    bm_rs[1] = page + (MM_STUB - MM_HANDOFF) + ((ULONG)bm_switch_off - (ULONG)bm_switch);
    bm_rs[2] = b + (MM_ROMVEC - MM_BLOCK);
    bm_restart();
}

/*****************************************************************************/

/* aosmac68k additions: Hardware Options, Joystick Options and Serial Options. They edit the
 * cartridge's settings in the handoff page HWINFO ($F7F000, stage2.c / bootcfg.h / cart/vecs.c
 * boot_settings), which a ColdReboot keeps; like the Display Options above they take effect with the
 * ColdReboot that ends this menu. "Save" also writes them to the settings block of the boot disk
 * (bootcfg.h, HWINFO[23] = its LBA) through macscsi.device, where stage 2 reads them at Mac startup. */

#define HW_MAGIC 0x414F5348
#define DM_MAX 11                          /* video mode list and packing as bootcfg.h DM() */
#define DM_W(m) ((m) >> 20)
#define DM_H(m) (((m) >> 8) & 0xFFF)
#define DM_D(m) ((m) & 0xFF)
#define HW_DM_SLOT(i) ((i) < 4 ? 44 + (i) : 56 + (i) - 4)

static STRPTR chipLabels[]    = { MSG_HW_ORIGINAL, MSG_HW_ECS, MSG_HW_AGA, NULL };
static STRPTR chipAuto[5], p96Auto[4], drivesAuto[6], layerAuto[4], layoutAuto[5], consoleAuto[4], baudAuto[14];
static char   autoText[10][AUTO_TEXT], serAutoText[AUTO_TEXT], midiAutoText[AUTO_TEXT], portAutoText[AUTO_TEXT];
static STRPTR paulaLabels[]   = { MSG_DISABLED, MSG_HW_MINIMUM, MSG_HW_STANDARD, MSG_HW_MAXIMUM, NULL };
static STRPTR paulaAuto[6], midiAuto[6], portAuto[4], updAuto[4];
static STRPTR updLabels[]     = { MSG_HW_EVERY, MSG_HW_EVERY2, NULL };   /* HWINFO[14] render divisor 1, 2 (bootcfg.h) */
static STRPTR midiLabels[]    = { MSG_SER_NONE, MSG_SER_05MHZ, MSG_SER_1MHZ, MSG_SER_2MHZ, NULL };   /* HWINFO[48] bits 16-19 */
static STRPTR portLabels[]    = { MSG_SER_MODEM, MSG_SER_PRINTER, NULL };                             /* HWINFO[48] bit 20 */
static STRPTR enableLabels[]  = { MSG_ENABLED, MSG_DISABLED, NULL };
static STRPTR layerLabels[]   = { MSG_DISABLED, MSG_ENABLED, NULL };
static STRPTR layoutLabels[]  = { MSG_JOY_1BUTTON, MSG_JOY_2BUTTONS, MSG_JOY_CD32, NULL };
static STRPTR baudLabels[]    = { "110", "300", "600", "1200", "2400", "4800", "9600", "14400", "19200", "28800", "38400", "57600", NULL };
static const UBYTE baudIndex[12] = { 1, 2, 3, 4, 5, 6, 0, 7, 8, 9, 10, 11 };   /* HWINFO[48] bits 8-15 per label (devices/serial.c) */
static STRPTR joyFunctions[11] = { "Up", "Down", "Left", "Right", "Red", "Blue", "Green", "Yellow", "Play", "Forward", "Reverse" };
static const UBYTE keysKeypad[11] = { 0x5B, 0x57, 0x56, 0x58, 0x31, 0x52, 0x4C, 0x41, 0x23, 0x45, 0x4E };   /* raw ADB codes */
static const UBYTE keysCursor[11] = { 0x3E, 0x3D, 0x3B, 0x3C, 0x31, 0x7C, 0x4C, 0x41, 0x23, 0x45, 0x4E };

static struct Gadget *ourGad[6];
static STRPTR         dmLabels[DM_MAX + 3];
static ULONG          dmModes[DM_MAX + 2];
static char           dmText[DM_MAX][24];
static struct Gadget *joyListGad;
static UBYTE          joyKeys[11];
static LONG           joySel = -1;
static struct MinList joyList;
static struct Node    joyNodes[11];
static char           joyText[11][36];

static BOOL  hwValid(void) { return HWINFO[0] == HW_MAGIC && HWINFO[1] >= 3; }

/* the capability table (caps.h), or NULL: none handed over (qemu -kernel bench) */
static volatile ULONG *Caps(void)
{
volatile ULONG *c = BMC_HAS(caps) ? (volatile ULONG *)bmc->caps : NULL;

    return c && c[CAPS_ID] == CAPS_MAGIC && c[CAPS_VER] >= 1 ? c : NULL;
}

/* aosmac68k: Automatic, for every page (docs/bootmenu.md "Ghosting and Automatic"; autocfg.h). Every
 * setting has an entry "Automatic (<what it resolves to on this machine>)" first; the automatic mask
 * in HWX[2] holds one bit per setting (AUTO_*), and HWINFO/HWX hold the resolved value. A manual
 * choice clears the bit of its setting; Optimal Settings sets every bit. */
static BOOL  hwxValid(VOID) { return HWX[0] == HWX_MAGIC; }
static ULONG AutoMask(VOID) { return hwxValid() ? HWX[2] : 0; }
static VOID  HwxInit(VOID)
{
    if (!hwxValid())
    {
        HWX[0] = HWX_MAGIC; HWX[1] = 1; HWX[2] = 0; HWX[3] = PAULA_MINIMUM;
    }
}
/* "Automatic (resolved)" into buf (AUTO_TEXT bytes) */
static STRPTR AutoText(char *buf, STRPTR resolved)
{
    sprintf(buf,MSG_AUTO,resolved);
    puts_("[bootmenu] entry: ");
    puts_(buf);
    puts_("\n");
    return buf;
}
/* out: AutoText(buf, resolved), then labels; NULL-terminated */
static STRPTR *AutoLabels(STRPTR *out, STRPTR *labels, STRPTR resolved, char *buf)
{
ULONG i;

    out[0] = AutoText(buf,resolved);
    for (i = 0; labels[i]; i++)
        out[i + 1] = labels[i];
    out[i + 1] = NULL;
    return out;
}
/* the entry to show for setting bit with manual value index value */
static ULONG AutoActive(ULONG bit, ULONG value) { return (AutoMask() & bit) ? 0 : value + 1; }
/* the entry chosen: -1 = Automatic (bit set), else the manual value index (bit cleared) */
static LONG  AutoTake(ULONG bit, ULONG active)
{
    HwxInit();
    if (!active)
    {
        HWX[2] |= bit;
        return -1;
    }
    HWX[2] &= ~bit;
    return (LONG)active - 1;
}
/* the automatic settings' resolved values into HWINFO and HWX (one copy: called from every page's Use) */
static __attribute__((noinline)) VOID AutoResolve(VOID)
{
    if (hwxValid())
        auto_apply((const volatile unsigned int *)Caps(),HWX[2],(volatile unsigned int *)HWINFO,(volatile unsigned int *)HWX);
}

/* what the capability table says this machine lacks (no table: nothing) */
static BOOL capVideo(VOID)  { volatile ULONG *c = Caps(); return !c || c[CAPS_VIDEO] != 0; }
static BOOL capSerial(VOID) { volatile ULONG *c = Caps(); return !c || c[CAPS_SERIAL] != 0; }

#ifndef RELEASE
static VOID CapsLog(VOID)
{
volatile ULONG *c = Caps();
static const UBYTE f[] = { CAPS_MACH, CAPS_CPU, CAPS_FPU, CAPS_MMU, CAPS_RAM, CAPS_VRAM, CAPS_SND, CAPS_SNDBITS,
                           CAPS_VIDEO, CAPS_DEPTHS, CAPS_NET, CAPS_SERIAL, CAPS_FLOPPY, CAPS_SCSI, CAPS_SCSITYPES, CAPS_SCSINET };
char  b[16];
ULONG i;

    puts_("[bootmenu] capabilities:");
    if (!c)
        puts_(" none handed over");
    for (i = 0; c && i < sizeof(f); i++)
    {
        sprintf(b," %lx",c[f[i]]);
        puts_(b);
    }
    puts_("\n");
}
#endif
static ULONG hwChip(void)  { ULONG c = HWINFO[17] & 3; return c ? c - 1 : (ULONG)chip_set; }
static ULONG hwDisplay(void)    /* Display Mode labels from the loader's list; -> active label */
{
ULONG i, n = 2, act = 1, m;

    dmLabels[0] = AutoText(autoText[2],MSG_HW_MACMODE);   /* autocfg.h: the mode the ROM chose from the monitor sense lines */
    dmModes[0] = 0;
    dmLabels[1] = MSG_HW_MACMODE;
    dmModes[1] = 0;
    for (i = 0; HWINFO[1] >= 4 && i < DM_MAX && (m = HWINFO[HW_DM_SLOT(i)]); i++, n++)
    {
        sprintf(dmText[i], "%ldx%ld %ld Bit", (LONG)DM_W(m), (LONG)DM_H(m), (LONG)DM_D(m));
        dmLabels[n] = dmText[i];
        dmModes[n] = m;
        if (m == HWINFO[41])
            act = n;
    }
    dmLabels[n] = NULL;
    return (AutoMask() & AUTO_DISPLAY) ? 0 : act;
}

/* Memory Options: the cartridge's memory figures (cart/vecs.c struct mem_info, same layout, filled by
 * add_fast_ram) and the fast RAM limit HWINFO[18] ($FFFFFFFF all, 0 chip RAM only, else bytes, exec's
 * $C00000 memory counted first: vecs.c patch_extmem). Choices: Maximum (all fast RAM the reserved
 * ranges leave), two tiers below it (the largest power of two not above half and not above a quarter
 * of the maximum, each at least 1 MB, equal tiers merged), Custom (512 KB steps below 4 MB, 1 MB
 * steps above, up to the maximum) and Chip Only. */
struct mem_info
{
    ULONG ram_n, ram_lo[8], ram_sz[8], ram_map[8];
    ULONG fb_lo, fb_hi;
    ULONG n, lo[16], hi[16], used[16];
    ULONG fast_max, fast_used;
    ULONG part_n, part_lo[32], part_hi[32], part_kind[32];  /* physical, kinds as memName */
};

#define MEM_LINES 72
#define MEM_TIER_MIN 0x00100000
static BOOL           hwKept;               /* Hardware Options choices kept over Memory Options */
static ULONG          hwKeep[5];
static struct MinList memList;
static struct Node    memNodes[MEM_LINES];
static char           memText[MEM_LINES][52];
static ULONG          memN;
static STRPTR         memLabels[7];
static char           memLabelText[3][24];
static ULONG          memVal[6];            /* HWINFO[18] per choice; memCustom: the slider's value */
static ULONG          memCustom, memChip, memLevels, memLevel;
/* Chip RAM: HWINFO[17] bits 29-31 (boot/memmap.h mm_chip_bytes: 0 = 2 MB, 1 512 KB .. 5 8 MB), laid out
 * again by the next ColdReboot (cart/vecs.c relayout) */
static STRPTR         chipRamLabels[] = { MSG_MEM_CHIP512, MSG_MEM_CHIP1, MSG_MEM_CHIP2, MSG_MEM_CHIP4, MSG_MEM_CHIP8, NULL };
static const ULONG    chipRamSize[] = { 0x00080000, 0x00100000, 0x00200000, 0x00400000, 0x00800000 };
static STRPTR         chipRamAuto[7];
static char           chipRamText[AUTO_TEXT];
/* Picasso96 Memory: HWX[7] bits 0-2 (boot/memmap.h mm_p96_bytes: 0, 1 the video RAM only,
 * 2 + 1 MB .. 5 + 8 MB of system RAM as board memory), laid out by the next ColdReboot */
static STRPTR         p96MemLabels[] = { MSG_MEM_P96NONE, MSG_MEM_P96PLUS1, MSG_MEM_P96PLUS2, MSG_MEM_P96PLUS4, MSG_MEM_P96PLUS8, NULL };
static STRPTR         p96MemAuto[7];
static char           p96MemText[AUTO_TEXT];

static VOID MemSize(char *out, ULONG b)     /* "57.75 MB", "512 KB" */
{
static STRPTR frac[4] = { "", "25", "5", "75" };

    if (b >= 0x00100000 && !(b & 0x000FFFFF))
        sprintf(out, MSG_MEM_MB, b >> 20);
    else if (b >= 0x00100000 && !(b & 0x0003FFFF))
        sprintf(out, MSG_MEM_MBFRAC, b >> 20, frac[(b >> 18) & 3]);
    else
        sprintf(out, MSG_MEM_KB, b >> 10);
}

static ULONG MemStep(ULONG i)               /* Custom: 512 KB .. 3.5 MB, then 4 MB, 5 MB, ... */
{
    return i < 7 ? (i + 1) << 19 : (i - 3) << 20;
}

static ULONG MemValue(ULONG i)              /* the last level is the maximum itself */
{
    return i + 1 >= memLevels ? MEMINFO->fast_max : MemStep(i);
}

static ULONG MemLevelOf(ULONG v)
{
ULONG i = 0;

    while (i + 1 < memLevels && MemValue(i + 1) <= v)
        i++;
    return i;
}

static ULONG MemPow2(ULONG v)               /* largest power of two not above v (0 for 0) */
{
ULONG p = 1;

    if (!v)
        return 0;
    while (p <= v / 2)
        p <<= 1;
    return p;
}

static VOID MemSummary(char *out)           /* the setting in effect, for Hardware Options */
{
ULONG l = hwValid() ? HWINFO[18] : 0xFFFFFFFF;

    if (AutoMask() & AUTO_MEMORY)
        sprintf(out, MSG_AUTO, MSG_HW_MAXIMUM);
    else if (l == 0xFFFFFFFF || (MEMINFO->fast_max && l >= MEMINFO->fast_max))
        strcpy(out, MSG_HW_MAXIMUM);
    else if (!l)
        strcpy(out, MSG_HW_CHIPONLY);
    else
        MemSize(out, l);
}

static VOID MemLine(struct GlobalData *gd, STRPTR fmt, STRPTR a, STRPTR s, STRPTR name)
{
    if (memN >= MEM_LINES)
        return;
    sprintf(memText[memN], fmt, a, s, name);
    memNodes[memN].ln_Name = memText[memN];
    AddTail((struct List *)&memList, &memNodes[memN]);
    memN++;
}

/* the listview lines: the Mac's RAM ranges, the totals, then every part of that RAM by address */
static VOID MemFill(struct GlobalData *gd)
{
struct mem_info *m = MEMINFO;
ULONG  plo[MEM_LINES], phi[MEM_LINES], t, total = 0, i, j, k, n = 0;
STRPTR pname[MEM_LINES], tn;
char   a[24], s[16], name[16];
static STRPTR memName[] = { MSG_MEM_RESERVED, MSG_MEM_CHIP, MSG_MEM_FAST, MSG_MEM_NOTUSED, MSG_MEM_EXTENSION,
                            MSG_MEM_MMU, MSG_MEM_HANDOFF, MSG_MEM_KICKSTART, MSG_MEM_FB, MSG_MEM_NOTMAPPED, MSG_MEM_P96 };

#define PART(l, h, nm) do { if ((h) > (l) && n < MEM_LINES) { plo[n] = (l); phi[n] = (h); pname[n] = (nm); n++; } } while (0)
    NewList((struct List *)&memList);
    memN = 0;
    for (i = 0; i < m->ram_n && i < 8; i++)
    {
        sprintf(a, MSG_MEM_RANGEFMT, m->ram_lo[i], m->ram_lo[i] + m->ram_sz[i] - 1);
        MemSize(s, m->ram_sz[i]);
        sprintf(name, MSG_MEM_RANGE, i + 1);
        MemLine(gd,MSG_MEM_MAPLINE, a, s, name);
        total += m->ram_sz[i];
    }

    /* the parts of the physical RAM, from the cartridge's layout (memmap.h, cart/vecs.c
     * add_fast_ram): chip RAM, the block (extension, MMU tables, handoff block, Kickstart), fast
     * RAM in use and not used, a frame buffer in RAM, RAM not mapped */
    for (i = 0; i < m->part_n && i < 32; i++)
        PART(m->part_lo[i], m->part_hi[i], memName[m->part_kind[i] < 11 ? m->part_kind[i] : 0]);
    for (i = 1; i < n; i++)                  /* by address */
        for (j = i; j > 0 && plo[j - 1] > plo[j]; j--)
        {
            t = plo[j]; plo[j] = plo[j - 1]; plo[j - 1] = t;
            t = phi[j]; phi[j] = phi[j - 1]; phi[j - 1] = t;
            tn = pname[j]; pname[j] = pname[j - 1]; pname[j - 1] = tn;
        }
#undef PART

    MemSize(s, total);
    MemLine(gd,MSG_MEM_SUMLINE, MSG_MEM_TOTAL, s, "");
    MemSize(s, SysBase->MaxLocMem);
    MemLine(gd,MSG_MEM_SUMLINE, MSG_MEM_CHIP, s, "");
    MemSize(s, m->fast_used);
    MemLine(gd,MSG_MEM_SUMLINE, MSG_MEM_FAST, s, "");
    if (m->fast_max > m->fast_used)
    {
        MemSize(s, m->fast_max - m->fast_used);
        MemLine(gd,MSG_MEM_SUMLINE, MSG_MEM_NOTUSED, s, "");
    }
    t = total - SysBase->MaxLocMem - m->fast_max;
    MemSize(s, t);
    MemLine(gd,MSG_MEM_SUMLINE, MSG_MEM_RESERVED, s, "");
    MemLine(gd,MSG_MEM_SUMLINE, "", "", "");
    for (k = 0; k < n; k++)
    {
        sprintf(a, MSG_MEM_RANGEFMT, plo[k], phi[k] - 1);
        MemSize(s, phi[k] - plo[k]);
        MemLine(gd,MSG_MEM_MAPLINE, a, s, pname[k]);
    }
}

/* the choices from the maximum; -> the active one for HWINFO[18] */
static ULONG MemChoices(VOID)
{
ULONG max = MEMINFO->fast_max, t1, t2, l, i, n = 0, act;

    MemSize(memLabelText[2], max);
    sprintf(memLabelText[0], MSG_MEM_MAXIMUM, memLabelText[2]);
    memLabels[n] = memLabelText[0]; memVal[n++] = 0xFFFFFFFF;
    t1 = MemPow2(max / 2);
    t2 = MemPow2(max / 4);
    if (t1 >= MEM_TIER_MIN && t1 < max)
    {
        MemSize(memLabelText[1], t1);
        memLabels[n] = memLabelText[1]; memVal[n++] = t1;
    }
    if (t2 >= MEM_TIER_MIN && t2 < t1)
    {
        MemSize(memLabelText[2], t2);
        memLabels[n] = memLabelText[2]; memVal[n++] = t2;
    }
    memCustom = n;
    memLabels[n] = MSG_MEM_CUSTOM; memVal[n++] = 0;
    memChip = n;
    memLabels[n] = MSG_HW_CHIPONLY; memVal[n++] = 0;
    memLabels[n] = NULL;

    for (memLevels = 0; MemStep(memLevels) < max; memLevels++)
        ;
    if (max)
        memLevels++;                         /* the maximum itself */

    l = hwValid() ? HWINFO[18] : 0xFFFFFFFF;
    act = memCustom;
    if (l == 0xFFFFFFFF || (max && l >= max))
        act = 0;
    else if (!l)
        act = memChip;
    for (i = 1; i < memCustom; i++)
        if (l == memVal[i])
            act = i;
    memLevel = MemLevelOf(act == memCustom ? l : act == 0 || act == memChip ? max : l);
    for (i = n + 1; i > 0; i--)              /* Automatic first (autocfg.h: Maximum) */
    {
        memLabels[i] = memLabels[i - 1];
        if (i <= n)
            memVal[i] = memVal[i - 1];
    }
    memLabels[0] = AutoText(autoText[3],MSG_HW_MAXIMUM); memVal[0] = 0xFFFFFFFF;
    memCustom++; memChip++;
    return (AutoMask() & AUTO_MEMORY) ? 0 : act + 1;
}

static VOID MemShowSize(struct GlobalData *gd)
{
char s[16], t[24];
ULONG i, n;

    s[0] = 0;
    if (memLevels)
        MemSize(s, MemValue(memLevel));
    n = strlen(s);
    for (i = 0; i < 20; i++)                 /* centred in 20 columns: the spaces clear the last text */
        t[i] = ' ';
    t[20] = 0;
    for (i = 0; i < n; i++)
        t[(20 - n) / 2 + i] = s[i];
    PutText(gd,t,450,157,-1,1);
}
static ULONG hwBaud(void)  { ULONG i, b = (HWINFO[48] >> 8) & 0xFF; for (i = 0; i < 12; i++) if (baudIndex[i] == b) return i; return 6; }

static VOID KeyName(UBYTE k, char *out)     /* raw ADB key code -> name */
{
static const char ch[] = "ASDFHGZXCV?BQWERYT123465=97-80]OU[IP?LJ'K;\\,/NM.";
STRPTR s = NULL;

    if (k < 0x30 && ch[k] != '?') { out[0] = ch[k]; out[1] = 0; return; }
    if (k >= 0x52 && k <= 0x59) { sprintf(out, "Keypad %ld", (LONG)(k - 0x52)); return; }
    switch (k)
    {
        case 0x24: s = "Return"; break;          case 0x30: s = "Tab"; break;
        case 0x31: s = "Space"; break;           case 0x32: s = "`"; break;
        case 0x33: s = "Delete"; break;          case 0x35: s = "Esc"; break;
        case 0x38: s = "Shift"; break;           case 0x39: s = "Caps Lock"; break;
        case 0x3A: s = "Option"; break;          case 0x3B: s = "Left"; break;
        case 0x3C: s = "Right"; break;           case 0x3D: s = "Down"; break;
        case 0x3E: s = "Up"; break;              case 0x41: s = "Keypad ."; break;
        case 0x43: s = "Keypad *"; break;        case 0x45: s = "Keypad +"; break;
        case 0x47: s = "Clear"; break;           case 0x4B: s = "Keypad /"; break;
        case 0x4C: s = "Keypad Enter"; break;    case 0x4E: s = "Keypad -"; break;
        case 0x51: s = "Keypad ="; break;        case 0x5B: s = "Keypad 8"; break;
        case 0x5C: s = "Keypad 9"; break;        case 0x72: s = "Help"; break;
        case 0x73: s = "Home"; break;            case 0x74: s = "Page Up"; break;
        case 0x75: s = "Del"; break;             case 0x77: s = "End"; break;
        case 0x79: s = "Page Down"; break;       case 0x7B: s = "Right Shift"; break;
        case 0x7C: s = "Right Option"; break;    case 0x7D: s = "Right Control"; break;
        case 0x7A: s = "F1"; break;              case 0x78: s = "F2"; break;
        case 0x63: s = "F3"; break;              case 0x76: s = "F4"; break;
        case 0x60: s = "F5"; break;              case 0x61: s = "F6"; break;
        case 0x62: s = "F7"; break;              case 0x64: s = "F8"; break;
        case 0x65: s = "F9"; break;              case 0x6D: s = "F10"; break;
        case 0xFF: s = "None"; break;
    }
    if (s) strcpy(out, s);
    else sprintf(out, "Key %lx", (ULONG)k);
}

static VOID JoyRefreshList(struct GlobalData *gd)
{
char  key[20];
ULONG i;

    if (joyListGad)
        GT_SetGadgetAttrs(joyListGad,window,NULL,GTLV_Labels,~0,TAG_DONE);
    NewList((struct List *)&joyList);
    for (i = 0; i < 11; i++)
    {
        if ((LONG)i == joySel)
            strcpy(key, MSG_JOY_PRESSKEY);
        else
            KeyName(joyKeys[i], key);
        sprintf(joyText[i], "%-10s %s", joyFunctions[i], key);
        joyNodes[i].ln_Name = joyText[i];
        AddTail((struct List *)&joyList, &joyNodes[i]);
    }
    if (joyListGad)
        GT_SetGadgetAttrs(joyListGad,window,NULL,GTLV_Labels,&joyList,TAG_DONE);
}

static VOID OurButtons(struct GlobalData *gd, struct NewGadget *ng, UWORD useID)
{
    ng->ng_LeftEdge   = 68;
    ng->ng_GadgetText = MSG_GFX_USE;
    ng->ng_GadgetID   = useID;
    gd->gd_LastAdded  = BMCreateGadget2(gd,BUTTON_KIND);

    ng->ng_LeftEdge   = 276;
    ng->ng_GadgetText = MSG_SAVE;
    ng->ng_GadgetID   = useID + 1;
    gd->gd_LastAdded  = BMCreateGadget2(gd,BUTTON_KIND);

    ng->ng_LeftEdge   = 471;
    ng->ng_GadgetText = MSG_GFX_CANCEL;
    ng->ng_GadgetID   = useID + 2;
    gd->gd_LastAdded  = BMCreateGadget2(gd,BUTTON_KIND);
}

static VOID HwPage(struct GlobalData *gd)
{
struct NewGadget ng;
ULONG dact, pact, lact, lghost;
char  sum[AUTO_TEXT];

    dact = hwDisplay();
    PreparePage(gd,&ng,MSG_HW_TITLE);
    OurButtons(gd,&ng,HW_USE_ID);

    ng.ng_TopEdge    = 44;
    ng.ng_Flags      = PLACETEXT_RIGHT | NG_HIGHLABEL;
    ng.ng_LeftEdge   = 30;
    ng.ng_GadgetText = MSG_HW_CHIPSET;
    ng.ng_GadgetID   = HW_CHIPSET_ID;
    AutoLabels(chipAuto,chipLabels,chipLabels[BMC_HAS(chip_default) && bmc->chip_default <= 2 ? bmc->chip_default : 2],autoText[0]);
    ourGad[0] = gd->gd_LastAdded = BMCreateGadget(gd,MX_KIND,
                                      GTMX_Labels,     chipAuto,
                                      GTMX_TitlePlace, PLACETEXT_ABOVE,
                                      GTMX_Spacing,    5,
                                      GTMX_Active,     hwKept ? hwKeep[0] : AutoActive(AUTO_CHIPSET,hwChip()),
                                      TAG_DONE);

    /* Memory: the setting in effect and the button of its page (Memory Options); Floppy Options */
    PutText(gd,MSG_HW_MEMORY,208,37,-1,2);
    MemSummary(sum);
    PutText(gd,sum,208,52,-1,1);
    ng.ng_Flags      = 0;
    ng.ng_LeftEdge   = 200;
    ng.ng_TopEdge    = 61;
    ng.ng_Width      = 150;
    ng.ng_GadgetText = MSG_HW_MEMOPT;
    ng.ng_GadgetID   = HW_MEMOPT_ID;
    ourGad[1] = NULL;
    gd->gd_LastAdded = BMCreateGadget2(gd,BUTTON_KIND);
    ng.ng_TopEdge    = 80;
    ng.ng_GadgetText = MSG_HW_FLOPPY;
    ng.ng_GadgetID   = FD_HW_ID;
    gd->gd_LastAdded = BMCreateGadget2(gd,BUTTON_KIND);
    ng.ng_Width      = 87;
    ng.ng_TopEdge    = 44;
    ng.ng_Flags      = PLACETEXT_RIGHT | NG_HIGHLABEL;

    ng.ng_LeftEdge   = 380;
    ng.ng_GadgetText = MSG_HW_P96;
    ng.ng_GadgetID   = HW_P96_ID;
    pact = hwKept ? hwKeep[1] : AutoActive(AUTO_P96,(HWINFO[17] >> 8) & 1);
    if (!capVideo() && pact == 1)
        pact = 0;                               /* Enabled needs a video chip: Automatic (Disabled) */
    AutoLabels(p96Auto,enableLabels,enableLabels[auto_p96_off((const volatile unsigned int *)Caps()) ? 1 : 0],autoText[1]);
    ourGad[2] = gd->gd_LastAdded = BMCreateGadget(gd,MX_KIND,
                                      GTMX_Labels,     p96Auto,
                                      GTMX_TitlePlace, PLACETEXT_ABOVE,
                                      GTMX_Spacing,    5,
                                      GTMX_Active,     pact,
                                      TAG_DONE);
    GhostEntries(gd,ourGad[2],MX_KIND,&ng,p96Auto,5,capVideo() ? 0 : 2,pact);

    /* Paula (cart/paula.c levels; autocfg.h): the levels the sound chip or the CPU cannot take ghosted */
    ng.ng_TopEdge    = 92;
    ng.ng_GadgetText = MSG_HW_PAULA;
    ng.ng_GadgetID   = HW_PAULA_ID;
    lghost = paula_ghost((const volatile unsigned int *)Caps()) << 1;
    lact   = hwKept ? hwKeep[3] : AutoActive(AUTO_PAULA,hwxValid() && HWX[3] < PAULA_LEVELS ? HWX[3] : PAULA_MINIMUM);
    if (lghost & (1 << lact))
        lact = 0;                               /* a level this machine cannot take: Automatic */
    AutoLabels(paulaAuto,paulaLabels,paulaLabels[auto_paula((const volatile unsigned int *)Caps())],autoText[8]);
    ourGad[4] = gd->gd_LastAdded = BMCreateGadget(gd,MX_KIND,
                                      GTMX_Labels,     paulaAuto,
                                      GTMX_TitlePlace, PLACETEXT_ABOVE,
                                      GTMX_Spacing,    4,
                                      GTMX_Active,     lact,
                                      TAG_DONE);
    GhostEntries(gd,ourGad[4],MX_KIND,&ng,paulaAuto,4,lghost,lact);

    ng.ng_LeftEdge   = 260;
    ng.ng_TopEdge    = 157;
    ng.ng_Width      = 240;
    ng.ng_Flags      = PLACETEXT_LEFT | NG_HIGHLABEL;
    ng.ng_GadgetText = MSG_HW_DISPLAY;
    ng.ng_GadgetID   = HW_DISPLAY_ID;
    ourGad[3] = gd->gd_LastAdded = BMCreateGadget(gd,CYCLE_KIND,
                                      GTCY_Labels,     dmLabels,
                                      GTCY_Active,     hwKept ? hwKeep[2] : dact,
                                      TAG_DONE);
    PutText(gd,MSG_HW_DISPLAY_INFO,0,174,WIDTH,1);

    /* Display Updates: the Amiga display drawn onto the Mac screen every frame or every second frame
     * (the cartridge's render divisor, HWINFO[14]; analysis/gap-plan.md G7); the program's frames stay 50 Hz */
    ng.ng_LeftEdge   = 30;
    ng.ng_TopEdge    = 124;
    ng.ng_Width      = 330;
    ng.ng_Flags      = PLACETEXT_ABOVE | NG_HIGHLABEL;
    ng.ng_GadgetText = MSG_HW_UPDATES;
    ng.ng_GadgetID   = HW_UPDATES_ID;
    ourGad[5] = gd->gd_LastAdded = BMCreateGadget(gd,CYCLE_KIND,
                                      GTCY_Labels,     AutoLabels(updAuto,updLabels,updLabels[0],autoText[9]),
                                      GTCY_Active,     hwKept ? hwKeep[4] : AutoActive(AUTO_UPDATES,HWINFO[14] == 2 ? 1 : 0),
                                      TAG_DONE);
    hwKept = FALSE;

    DrawBevelBox(&screen->RastPort,20,30,600,123,
                                    GT_VisualInfo,  visualInfo,
                                    GTBB_Recessed,  TRUE,
                                    GTBB_FrameType, BBFT_RIDGE,
                                    TAG_DONE);
    CompletePage(gd);
    GhostGadget(gd,ourGad[3],!dmLabels[2],MSG_HW_DISPLAY);   /* no video driver mode list: only the Mac's own mode */
}

/* "Save": the settings block of the boot disk (bootcfg.h) through macscsi.device; 0 = done */
static LONG SettingsIO(struct GlobalData *gd, UWORD cmd, ULONG *b)
{
    if (!hwValid() || !HWINFO[23])
        return -1;
    return bmc->disk_io(cmd == CMD_WRITE,HWINFO[23],1,b);
}

/* File picker: a page that finds files on the boot partitions before DOS runs (cart/floppy/
 * adffile.c fdf_search: the AmigaDOS boot partition and the Mac's HFS boot partition) and returns
 * the one chosen. A list passes its title, its default folder and its file test (struct PickSpec);
 * the page offers Search Whole Disk or Folder (a path from the root, "/" between drawers; with or
 * without Subdirectories). The search ends after FDF_SECS seconds, FDF_READS block reads or
 * PICK_MAX files and says so. Each list's search choice (struct PickScope) is kept in the handoff
 * page at $F7F700 across ColdReboot and saved by "Save" in the settings block from byte 256: [0]
 * 'PICK', [1] ~(sum of the scope longs), then PICK_SLOTS scopes of 32 bytes: flags (bit 7 set, bit 0
 * Folder, bit 1 Subdirectories), a pad byte, the folder (30 bytes, NUL-terminated). Slots: 0 floppy
 * disk images. */
#define PICK_MAX    500
#define PICK_SLOTS  4
#define PICK_MAGIC  0x5049434B             /* 'PICK' */
#define PICK_TEXT   72
struct PickScope { UBYTE ps_Flags, ps_Pad; char ps_Folder[30]; };
struct PickRec   { ULONG pr_Magic, pr_Sum; struct PickScope pr_Scope[PICK_SLOTS]; };
#define PICKREC ((struct PickRec *)((ULONG)HWINFO + 0x700))   /* $F7F700 */
struct PickSpec
{
    UBYTE   ps_Slot;                       /* its PickScope */
    STRPTR  ps_Title;
    STRPTR  ps_Folder;                     /* the default folder */
    int   (*ps_Test)(const char *name, int n, unsigned int size);
};

static ULONG PickSum(const struct PickRec *pr)
{
const ULONG *l = (const ULONG *)pr->pr_Scope;
ULONG        i, s = 0;

    for (i = 0; i < sizeof(pr->pr_Scope) / 4; i++)
        s += l[i];
    return ~s;
}

/* the search choices: the handoff copy, else the saved ones, else none (defaults) */
static struct PickRec *PickRecord(struct GlobalData *gd)
{
struct PickRec *pr = PICKREC;
ULONG          *b;

    if (pr->pr_Magic == PICK_MAGIC && pr->pr_Sum == PickSum(pr))
        return pr;
    memset(pr,0,sizeof(*pr));
    if (b = AllocMem(512,MEMF_PUBLIC | MEMF_CLEAR))
    {
        struct PickRec *s = (struct PickRec *)(b + 64);
        if (!SettingsIO(gd,CMD_READ,b) && b[0] == 0x414F5343 && s->pr_Magic == PICK_MAGIC && s->pr_Sum == PickSum(s))
            CopyMem(s,pr,sizeof(*pr));
        FreeMem(b,512);
    }
    pr->pr_Magic = PICK_MAGIC;
    pr->pr_Sum   = PickSum(pr);
    return pr;
}

static struct fdfile    *pickFiles;
static struct Node      *pickNodes;
static char             *pickText;
static UWORD            *pickOrder;
static struct List       pickLabels;
static struct Gadget    *pickGad[4];       /* list, Search, Folder, Subdirectories */
static struct GlobalData *pickGD;
static STRPTR            pickLabelsMX[] = { MSG_PK_WHOLE, MSG_PK_FOLDER, NULL };

static VOID PickStatus(struct GlobalData *gd, STRPTR text)
{
    SetAPen(&screen->RastPort,0);
    RectFill(&screen->RastPort,0,166,WIDTH - 1,179);
    PutText(gd,text,0,175,WIDTH,1);
}

static VOID PickProgress(int found)
{
struct GlobalData *gd = pickGD;
char t[48];

    sprintf(t,MSG_PK_SEARCHING,(LONG)found);
    PickStatus(gd,t);
}

static int PickCmp(const struct fdfile *a, const struct fdfile *b)   /* volume, drawer, name */
{
const char *p, *q;
int         k;

    if (a->kind != b->kind)
        return a->kind < b->kind ? -1 : 1;
    for (k = 0; k < 2; k++)
    {
        p = k ? a->name : a->dir;
        q = k ? b->name : b->dir;
        while (*p && ((*p | 0x20) == (*q | 0x20)))
            p++, q++;
        if ((*p | 0x20) != (*q | 0x20))
            return (*p | 0x20) < (*q | 0x20) ? -1 : 1;
    }
    return 0;
}

static VOID PickSearch(struct GlobalData *gd, const struct PickSpec *ps, const struct PickScope *sc)
{
char   t[80], path[30];
LONG   n, i, j, st;
UWORD  x;
const char *f = sc->ps_Folder;

    GT_SetGadgetAttrs(pickGad[0],window,NULL,GTLV_Labels,~0,TAG_DONE);
    NewList(&pickLabels);
    for (i = 0; f[i] && f[i] != ':'; i++) ;                /* "DH0:Floppies" = "Floppies" */
    if (f[i] == ':')
        f += i + 1;
    while (*f == '/')
        f++;
    for (i = 0; f[i] && i < 29; i++)
        path[i] = f[i];
    while (i > 0 && path[i - 1] == '/')
        i--;
    path[i] = 0;
    pickGD = gd;
    PickStatus(gd,"Searching...");
    n  = fdf_search((sc->ps_Flags & 1) ? path : NULL,(sc->ps_Flags & 2) != 0,ps->ps_Test,pickFiles,PICK_MAX,PickProgress);
    st = fdf_stopped();
    for (i = 0; i < n; i++)                                /* sorted: insertion into pickOrder */
    {
        for (j = i; j > 0 && PickCmp(&pickFiles[pickOrder[j - 1]],&pickFiles[i]) > 0; j--)
            pickOrder[j] = pickOrder[j - 1];
        pickOrder[j] = (UWORD)i;
    }
    for (i = 0; i < n; i++)
    {
        const struct fdfile *e = &pickFiles[x = pickOrder[i]];
        char *s = pickText + i * PICK_TEXT;
        sprintf(s,"%-30s%8ld KB  %s%s",(ULONG)e->name,(LONG)((e->size + 1023) >> 10),(ULONG)fdf_volume(e),(ULONG)e->dir);
        pickNodes[i].ln_Name = s;
        AddTail(&pickLabels,&pickNodes[i]);
    }
    GT_SetGadgetAttrs(pickGad[0],window,NULL,GTLV_Labels,&pickLabels,GTLV_Selected,~0,GTLV_Top,0,TAG_DONE);
    if (st == FDF_STOP_TIME || st == FDF_STOP_READS)
        sprintf(t,MSG_PK_STOPPED,(LONG)FDF_SECS,n);
    else if (st == FDF_STOP_FULL)
        sprintf(t,MSG_PK_FULL,n);
    else if (n)
        sprintf(t,MSG_PK_FOUND,n);
    else
        strcpy(t,MSG_PK_NONE);
    PickStatus(gd,t);
}

static VOID PickGhost(struct GlobalData *gd, const struct PickScope *sc)
{
    GT_SetGadgetAttrs(pickGad[2],window,NULL,GA_Disabled,!(sc->ps_Flags & 1),TAG_DONE);
    GT_SetGadgetAttrs(pickGad[3],window,NULL,GA_Disabled,!(sc->ps_Flags & 1),TAG_DONE);
}

/* the picker page until Use (TRUE, the file in *out) or Cancel; the caller builds its page again */
static BOOL FilePick(struct GlobalData *gd, const struct PickSpec *ps, struct fdfile *out)
{
struct NewGadget     ng;
struct IntuiMessage *msg;
struct PickRec      *pr = PickRecord(gd);
struct PickScope     sc = pr->pr_Scope[ps->ps_Slot];
struct Gadget       *gad;
ULONG                class, size;
UWORD                code;
LONG                 sel = -1, done = -1;
UBYTE               *mem;

    if (!(sc.ps_Flags & 0x80))                             /* not set: Folder, the list's default */
    {
        sc.ps_Flags = 0x81;
        strcpy(sc.ps_Folder,ps->ps_Folder);
    }
    size = PICK_MAX * (sizeof(struct fdfile) + sizeof(struct Node) + PICK_TEXT + sizeof(UWORD));
    if (!(mem = AllocMem(size,MEMF_PUBLIC | MEMF_CLEAR)))
        return FALSE;
    pickFiles = (struct fdfile *)mem;
    pickNodes = (struct Node *)(pickFiles + PICK_MAX);
    pickText  = (char *)(pickNodes + PICK_MAX);
    pickOrder = (UWORD *)(pickText + PICK_MAX * PICK_TEXT);
    NewList(&pickLabels);

    PreparePage(gd,&ng,ps->ps_Title);
    ng.ng_LeftEdge   = 68;
    ng.ng_GadgetText = MSG_GFX_USE;
    ng.ng_GadgetID   = PICK_USE_ID;
    gd->gd_LastAdded = BMCreateGadget2(gd,BUTTON_KIND);
    ng.ng_LeftEdge   = 471;
    ng.ng_GadgetText = MSG_GFX_CANCEL;
    ng.ng_GadgetID   = PICK_CANCEL_ID;
    gd->gd_LastAdded = BMCreateGadget2(gd,BUTTON_KIND);

    PutText(gd,MSG_PK_HEAD,24,28,-1,2);
    ng.ng_LeftEdge   = 20;
    ng.ng_TopEdge    = 31;
    ng.ng_Width      = 600;
    ng.ng_Height     = 92;
    ng.ng_GadgetText = NULL;
    ng.ng_GadgetID   = PICK_LIST_ID;
    pickGad[0] = gd->gd_LastAdded = BMCreateGadget(gd,LISTVIEW_KIND,
                                      GTLV_Labels,       &pickLabels,
                                      GTLV_ShowSelected, NULL,
                                      TAG_DONE);

    ng.ng_LeftEdge   = 90;
    ng.ng_TopEdge    = 138;
    ng.ng_Width      = 87;
    ng.ng_Height     = 14;
    ng.ng_Flags      = PLACETEXT_RIGHT | NG_HIGHLABEL;
    ng.ng_GadgetText = MSG_PK_SEARCH;
    ng.ng_GadgetID   = PICK_SCOPE_ID;
    pickGad[1] = gd->gd_LastAdded = BMCreateGadget(gd,MX_KIND,
                                      GTMX_Labels,     pickLabelsMX,
                                      GTMX_TitlePlace, PLACETEXT_ABOVE,
                                      GTMX_Spacing,    5,
                                      GTMX_Active,     sc.ps_Flags & 1,
                                      TAG_DONE);

    ng.ng_LeftEdge   = 330;
    ng.ng_TopEdge    = 132;
    ng.ng_Width      = 240;
    ng.ng_Flags      = PLACETEXT_LEFT | NG_HIGHLABEL;
    ng.ng_GadgetText = MSG_PK_FOLDER;
    ng.ng_GadgetID   = PICK_FOLDER_ID;
    pickGad[2] = gd->gd_LastAdded = BMCreateGadget(gd,STRING_KIND,
                                      GTST_String,     sc.ps_Folder,
                                      GTST_MaxChars,   29,
                                      GA_Disabled,     !(sc.ps_Flags & 1),
                                      TAG_DONE);

    ng.ng_TopEdge    = 150;
    ng.ng_Width      = 26;
    ng.ng_Height     = 11;
    ng.ng_Flags      = PLACETEXT_RIGHT;
    ng.ng_GadgetText = MSG_PK_SUBDIRS;
    ng.ng_GadgetID   = PICK_SUBDIRS_ID;
    pickGad[3] = gd->gd_LastAdded = BMCreateGadget(gd,CHECKBOX_KIND,
                                      GTCB_Checked,    (sc.ps_Flags & 2) != 0,
                                      GA_Disabled,     !(sc.ps_Flags & 1),
                                      TAG_DONE);
    ng.ng_Width      = 87;
    ng.ng_Height     = 14;
    CompletePage(gd);
    PickSearch(gd,ps,&sc);

    while (done < 0)
    {
        WaitPort(window->UserPort);
        while (done < 0 && (msg = GT_GetIMsg(window->UserPort)))
        {
            class = msg->Class;
            code  = msg->Code;
            gad   = msg->IAddress;
            GT_ReplyIMsg(msg);
            if (class == IDCMP_GADGETDOWN && gad && gad->GadgetID == PICK_SCOPE_ID)
            {
                sc.ps_Flags = (sc.ps_Flags & ~1) | (code ? 1 : 0);
                PickGhost(gd,&sc);
                PickSearch(gd,ps,&sc);
                sel = -1;
            }
            else if (class == IDCMP_GADGETUP) switch (gad->GadgetID)
            {
                case PICK_LIST_ID    : sel = code;
                                       break;

                case PICK_FOLDER_ID  : strcpy(sc.ps_Folder,((struct StringInfo *)gad->SpecialInfo)->Buffer);
                                       PickSearch(gd,ps,&sc);
                                       sel = -1;
                                       break;

                case PICK_SUBDIRS_ID : sc.ps_Flags ^= 2;
                                       PickSearch(gd,ps,&sc);
                                       sel = -1;
                                       break;

                case PICK_USE_ID     : if (sel >= 0 && sel < PICK_MAX)
                                       {
                                           const struct fdfile *e = &pickFiles[pickOrder[sel]];
                                           CopyMem((APTR)e,out,sizeof(*out));
                                           done = 1;
                                       }
                                       break;

                case PICK_CANCEL_ID  : done = 0;
                                       break;
            }
        }
    }
    pr->pr_Scope[ps->ps_Slot] = sc;                        /* kept for the next search and "Save" */
    pr->pr_Sum = PickSum(pr);
    GT_SetGadgetAttrs(pickGad[0],window,NULL,GTLV_Labels,~0,TAG_DONE);
    FreeMem(mem,size);
    if (done)
    {
        puts_("[bootmenu] picked ");
        puts_(out->name);
        puts_("\n");
    }
    return (BOOL)done;
}

/* Floppy disk images: ".adf" or 901120 bytes */
static int AdfTest(const char *name, int n, unsigned int size)
{
    return size == 901120 || (n > 4 && name[n - 4] == '.' && (name[n - 3] | 0x20) == 'a' &&
                              (name[n - 2] | 0x20) == 'd' && (name[n - 1] | 0x20) == 'f');
}
static const struct PickSpec adfPick = { 0, MSG_PK_ADF, "Floppies", AdfTest };

/* Floppy Options (cart/floppy/): the number of drives (HWINFO[17] bits 20-22, bootcfg.h; used at the
 * next start, when disk.resource reads the drive IDs) and the disk in each drive: the one in it, No
 * Disk, the image of a SCSI disk of 1760 blocks (trackdisk.c fd_scsi_images) or an ADF file of a
 * Floppies drawer (floppy/adffile.c: the boot partition, the Mac's HFS boot partition); Write Protected.
 * Use changes the drives at once; the disks stay in them across the Boot ColdReboot. */
static STRPTR         fdDriveLabels[] = { "1 Drive", "2 Drives", "3 Drives", "4 Drives", NULL };
#define FD_ENTRIES 12                       /* the disk in it, No Disk, 7 SCSI IDs, the file chosen, Image File..., NULL */
#define FD_PICKED  (-4)
#define FD_PICKER  (-3)
static STRPTR         fdLabels[4][FD_ENTRIES];
static char           fdText[4][2][32];
static char           fdScsiText[7][12];
static WORD           fdChoice[4][FD_ENTRIES];   /* per entry: -2 the disk in it, -1 No Disk, 0-6 SCSI ID, FD_PICKED, FD_PICKER */
static struct Gadget *fdGad[9];
static ULONG          fdScsi;
static BOOL           fdScanned;
static struct fdfile  fdPicked[4];       /* the file chosen with Image File... (not yet in the drive) */
static BOOL           fdHasPick[4];
static ULONG          fdActive[4];       /* the cycles' entries before Image File... */
static ULONG          fdKeep[9];         /* the page's choices across the picker (FdKeep) */
static BOOL           fdKept;

static VOID FdPage(struct GlobalData *gd)
{
struct NewGadget ng;
ULONG u, n, id, d = (HWINFO[17] >> 20) & 7;
static const char drv[4][5] = { "DF0:", "DF1:", "DF2:", "DF3:" };

    PreparePage(gd,&ng,MSG_FD_TITLE);
    OurButtons(gd,&ng,FD_USE_ID);
    if (!fdScanned)
    {
        fdScsi    = fd_scsi_images();             /* opens macscsi.device units 0-6: once per menu */
        fdScanned = TRUE;
    }
    for (id = 0; id < 7; id++)
    {
        CopyMem(MSG_FD_SCSI,fdScsiText[id],8);
        fdScsiText[id][8] = (char)('0' + id);
        fdScsiText[id][9] = 0;
    }

    ng.ng_Flags      = PLACETEXT_RIGHT | NG_HIGHLABEL;
    ng.ng_LeftEdge   = 16;
    ng.ng_TopEdge    = 72;
    ng.ng_GadgetText = MSG_FD_DRIVES;
    ng.ng_GadgetID   = FD_DRIVES_ID;
    AutoLabels(drivesAuto,fdDriveLabels,fdDriveLabels[1],autoText[4]);     /* autocfg.h: 2 drives */
    fdGad[0] = gd->gd_LastAdded = BMCreateGadget(gd,MX_KIND,
                                      GTMX_Labels,     drivesAuto,
                                      GTMX_TitlePlace, PLACETEXT_ABOVE,
                                      GTMX_Spacing,    5,
                                      GTMX_Active,     fdKept ? fdKeep[0] : AutoActive(AUTO_FLOPPY,(d >= 1 && d <= 4 ? d : 2) - 1),
                                      TAG_DONE);

    for (u = 0; u < 4; u++)
    {
        int fl = fd_menu_info(u,fdText[u][0],sizeof(fdText[u][0]));
        ULONG act = 0;
        n = 0;
        if (fl & 2) { fdLabels[u][n] = fdText[u][0]; fdChoice[u][n++] = -2; }
        if (fl & 1)
        {
            fdLabels[u][n] = MSG_FD_NODISK; fdChoice[u][n++] = -1;
            for (id = 0; id < 7; id++)
                if ((fdScsi >> id) & 1) { fdLabels[u][n] = fdScsiText[id]; fdChoice[u][n++] = (WORD)id; }
            if (fdHasPick[u])
            {
                if (fdKept && fdKeep[1 + u] == (ULONG)FD_PICKED)
                    act = n;
                fdLabels[u][n] = fdPicked[u].name; fdChoice[u][n++] = FD_PICKED;
            }
            fdLabels[u][n] = MSG_FD_IMAGE; fdChoice[u][n++] = FD_PICKER;
        }
        else { fdLabels[u][n] = MSG_FD_NODRIVE; fdChoice[u][n++] = -1; }
        fdLabels[u][n] = NULL;
        if (fdKept && fdKeep[1 + u] < n && fdChoice[u][fdKeep[1 + u]] != FD_PICKER)
            act = fdKeep[1 + u];
        fdActive[u] = act;

        ng.ng_Flags      = PLACETEXT_LEFT | NG_HIGHLABEL;
        ng.ng_LeftEdge   = 252;
        ng.ng_TopEdge    = 62 + u * 18;
        ng.ng_Width      = 180;
        ng.ng_GadgetText = (STRPTR)drv[u];
        ng.ng_GadgetID   = FD_DISK_ID + u;
        fdGad[1 + u] = gd->gd_LastAdded = BMCreateGadget(gd,CYCLE_KIND,
                                      GTCY_Labels,     fdLabels[u],
                                      GTCY_Active,     act,
                                      GA_Disabled,     !(fl & 1),
                                      TAG_DONE);

        ng.ng_Flags      = PLACETEXT_RIGHT;
        ng.ng_LeftEdge   = 442;
        ng.ng_Width      = 26;
        ng.ng_GadgetText = MSG_FD_WPROT;
        ng.ng_GadgetID   = FD_WPROT_ID;
        fdGad[5 + u] = gd->gd_LastAdded = BMCreateGadget(gd,CHECKBOX_KIND,
                                      GTCB_Checked,    fdKept ? fdKeep[5 + u] : (fl & 4) != 0,
                                      GA_Disabled,     !(fl & 1),
                                      TAG_DONE);
    }
    fdKept = FALSE;
    ng.ng_Width = 87;
    PutText(gd,MSG_FD_INFO,0,153,WIDTH,1);
    DrawBevelBox(&screen->RastPort,8,52,624,84,
                                    GT_VisualInfo,  visualInfo,
                                    GTBB_Recessed,  TRUE,
                                    GTBB_FrameType, BBFT_RIDGE,
                                    TAG_DONE);
    CompletePage(gd);
}

static VOID FdUse(struct GlobalData *gd)
{
ULONG d = 1, u, c, w;
LONG  v;
char  name[32];

    GT_GetGadgetAttrs(fdGad[0],window,NULL,GTMX_Active,&d,TAG_DONE);
    if ((v = AutoTake(AUTO_FLOPPY,d)) >= 0)
        HWINFO[17] = (HWINFO[17] & ~0x00700000) | ((v + 1) << 20);
    HWINFO[17] |= 0x20000;
    AutoResolve();
    for (u = 0; u < 4; u++)
    {
        int fl = fd_menu_info(u,name,sizeof(name));
        if (!(fl & 1))
            continue;
        c = 0; w = 0;
        GT_GetGadgetAttrs(fdGad[1 + u],window,NULL,GTCY_Active,&c,TAG_DONE);
        GT_GetGadgetAttrs(fdGad[5 + u],window,NULL,GTCB_Checked,&w,TAG_DONE);
        if (c < FD_ENTRIES && fdChoice[u][c] == -1)
            fd_menu_eject(u);
        else if (c < FD_ENTRIES && fdChoice[u][c] == FD_PICKED)
            fdf_load(u,&fdPicked[u],w != 0);
        else if (c < FD_ENTRIES && fdChoice[u][c] >= 0)
            fd_load_scsi(u,fdChoice[u][c],w != 0);
        if (fd_menu_info(u,name,sizeof(name)) & 2)
            fd_menu_protect(u,w != 0);
    }
}

/* a drive's cycle: Image File... opens the file picker; the page comes back with the file chosen */
static VOID FdCycle(struct GlobalData *gd, ULONG u, UWORD code)
{
ULONG i;

    if (u >= 4 || code >= FD_ENTRIES || fdChoice[u][code] != FD_PICKER)
    {
        if (u < 4)
            fdActive[u] = code;
        return;
    }
    GT_GetGadgetAttrs(fdGad[0],window,NULL,GTMX_Active,&fdKeep[0],TAG_DONE);
    for (i = 0; i < 4; i++)
    {
        fdKeep[1 + i] = fdActive[i];
        fdKeep[5 + i] = 0;
        GT_GetGadgetAttrs(fdGad[5 + i],window,NULL,GTCB_Checked,&fdKeep[5 + i],TAG_DONE);
    }
    if (FilePick(gd,&adfPick,&fdPicked[u]))
    {
        fdHasPick[u]  = TRUE;
        fdKeep[1 + u] = (ULONG)FD_PICKED;
    }
    fdKept = TRUE;
    FdPage(gd);
}

static VOID FdDone(VOID)
{
ULONG u;

    for (u = 0; u < 4; u++)
        fdHasPick[u] = FALSE;
}

/* CPU Options (cart/m68k.c, HWINFO[17] bits 24-27 and HWX[6], autocfg.h AUTO_CPUSEL/CACHES/COMPAT):
 * the CPU programs are told of (exec AttnFlags; the CPUs above the one equipped ghosted), CPU Caches
 * and 68000 Compatibility, each with Automatic (the CPU equipped; the chosen CPU's caches: 68000/
 * 68010 Disabled, 68EC020/68020 Instruction Only, 68030 Write-Through, 68040 Copyback; Enabled).
 * Choosing a CPU puts the other two back on Automatic, which then follows that CPU. A 68000, 68010
 * or 68EC020 also sets 24-bit addressing (HWX[7] bit 8, boot/memmap.h). Used at the next start. */
static STRPTR         cpuNames[7] = { "68000", "68010", "68EC020", "68020", "68030", "68040", NULL };
static STRPTR         cpuLabels[7], cpuAuto[8], cacheAuto[7], compatAuto[4];
static char           cpuEqText[24], cpuAutoText[3][AUTO_TEXT];
static STRPTR         cpuCacheLabels[] = { MSG_CPU_COPYBACK, MSG_CPU_WRITETHROUGH, MSG_CPU_DATAONLY, MSG_CPU_INSTONLY, MSG_DISABLED, NULL };
static STRPTR         cpuCompatLabels[] = { MSG_DISABLED, MSG_ENABLED, NULL };
static struct Gadget *cpuGad[3];

static ULONG CpuEquipped(struct GlobalData *gd)          /* 1-6 */
{
ULONG a = BMC_HAS(cpu_attn) ? *bmc->cpu_attn : ((struct ExecBase *)SysBase)->AttnFlags, c = caps_cpu((const volatile unsigned int *)Caps());

    if (c)
        return c;
    return (a & 8) ? 6 : (a & 4) ? 5 : (a & 2) ? 4 : (a & 1) ? 2 : 1;
}

/* the caches' and the compatibility's label lists, Automatic following CPU c (0: the one equipped) */
static VOID CpuAutoLabels(struct GlobalData *gd, ULONG c)
{
    AutoLabels(cacheAuto,cpuCacheLabels,cpuCacheLabels[auto_cpu_caches[c ? c : CpuEquipped(gd)]],cpuAutoText[1]);
    AutoLabels(compatAuto,cpuCompatLabels,MSG_ENABLED,cpuAutoText[2]);
}

static VOID CpuPage(struct GlobalData *gd)
{
struct NewGadget ng;
ULONG eq = CpuEquipped(gd), f = hwValid() ? HWINFO[17] : 0, c = (f >> 24) & 7, act, i;

    if (c > 6)
        c = 0;
    for (i = 0; i < 6; i++)
        cpuLabels[i] = cpuNames[i];
    strcpy(cpuEqText,cpuNames[eq - 1]);
    strcpy(cpuEqText + strlen(cpuEqText),MSG_CPU_EQUIPPED);
    cpuLabels[eq - 1] = cpuEqText;
    cpuLabels[6] = NULL;
    AutoLabels(cpuAuto,cpuLabels,cpuNames[eq - 1],cpuAutoText[0]);
    CpuAutoLabels(gd,(AutoMask() & AUTO_CPUSEL) ? 0 : c);

    PreparePage(gd,&ng,MSG_CPU_TITLE);
    OurButtons(gd,&ng,CPU_USE_ID);

    act = AutoActive(AUTO_CPUSEL,(c ? c : eq) - 1);
    if (act > eq)
        act = 0;
    ng.ng_TopEdge    = 60;
    ng.ng_LeftEdge   = 110;
    ng.ng_Flags      = PLACETEXT_RIGHT | NG_HIGHLABEL;
    ng.ng_GadgetText = MSG_CPU_CPU;
    ng.ng_GadgetID   = CPU_CPU_ID;
    cpuGad[0] = gd->gd_LastAdded = BMCreateGadget(gd,MX_KIND,
                                      GTMX_Labels,     cpuAuto,
                                      GTMX_TitlePlace, PLACETEXT_ABOVE,
                                      GTMX_Spacing,    4,
                                      GTMX_Active,     act,
                                      TAG_DONE);
    GhostEntries(gd,cpuGad[0],MX_KIND,&ng,cpuAuto,4,0x7E & ~((2u << eq) - 1),act);   /* the CPUs above the one equipped */

    ng.ng_LeftEdge   = 380;
    ng.ng_TopEdge    = 80;
    ng.ng_Width      = 240;
    ng.ng_Flags      = PLACETEXT_LEFT | NG_HIGHLABEL;
    ng.ng_GadgetText = MSG_CPU_CACHES;
    ng.ng_GadgetID   = CPU_CACHES_ID;
    cpuGad[1] = gd->gd_LastAdded = BMCreateGadget(gd,CYCLE_KIND,
                                      GTCY_Labels,     cacheAuto,
                                      GTCY_Active,     AutoActive(AUTO_CACHES,hwxValid() && HWX[6] <= 4 ? HWX[6] : 0),
                                      TAG_DONE);

    ng.ng_TopEdge    = 110;
    ng.ng_GadgetText = MSG_CPU_COMPAT;
    ng.ng_GadgetID   = CPU_COMPAT_ID;
    cpuGad[2] = gd->gd_LastAdded = BMCreateGadget(gd,CYCLE_KIND,
                                      GTCY_Labels,     compatAuto,
                                      GTCY_Active,     AutoActive(AUTO_COMPAT,(f >> 27) & 1 ? 0 : 1),
                                      TAG_DONE);
    ng.ng_Width      = 87;
    PutText(gd,MSG_CPU_INFO,0,174,WIDTH,1);
    DrawBevelBox(&screen->RastPort,10,42,620,120,
                                    GT_VisualInfo,  visualInfo,
                                    GTBB_Recessed,  TRUE,
                                    GTBB_FrameType, BBFT_RIDGE,
                                    TAG_DONE);
    CompletePage(gd);
}

static VOID CpuChosen(struct GlobalData *gd, UWORD a)   /* entry a of CPU: the other two on Automatic for it */
{
    CpuAutoLabels(gd,a);
    GT_SetGadgetAttrs(cpuGad[1],window,NULL,GTCY_Labels,cacheAuto,GTCY_Active,0,TAG_DONE);
    GT_SetGadgetAttrs(cpuGad[2],window,NULL,GTCY_Labels,compatAuto,GTCY_Active,0,TAG_DONE);
}

static VOID CpuUse(struct GlobalData *gd)
{
ULONG a = 0, k = 0, m = 0;
LONG  v;

    GT_GetGadgetAttrs(cpuGad[0],window,NULL,GTMX_Active,&a,TAG_DONE);
    GT_GetGadgetAttrs(cpuGad[1],window,NULL,GTCY_Active,&k,TAG_DONE);
    GT_GetGadgetAttrs(cpuGad[2],window,NULL,GTCY_Active,&m,TAG_DONE);
    if ((v = AutoTake(AUTO_CPUSEL,a)) >= 0)
    {
        HWINFO[17] = (HWINFO[17] & ~0x07000000) | ((ULONG)(v + 1) << 24);
        /* 24-bit addressing (HWX[7] bit 8, boot/memmap.h MM_A24) with the CPUs that have 24 address
         * lines: 68000, 68010, 68EC020 */
        HWX[7] = v + 1 <= 3 ? HWX[7] | 0x100 : HWX[7] & ~0x100;
    }
    if ((v = AutoTake(AUTO_CACHES,k)) >= 0)
        HWX[6] = v % 5;
    if ((v = AutoTake(AUTO_COMPAT,m)) >= 0)
        HWINFO[17] = (HWINFO[17] & ~0x08000000) | (v ? 0 : 0x08000000);
    HWINFO[17] |= 0x20000;
    AutoResolve();
}

static VOID HwUse(struct GlobalData *gd)
{
ULONG c = 0, p = 0, d = 0, a = 0, u = 0;
LONG  v;

    GT_GetGadgetAttrs(ourGad[4],window,NULL,GTMX_Active,&a,TAG_DONE);
    if ((v = AutoTake(AUTO_PAULA,a)) >= 0)
        HWX[3] = v;
    GT_GetGadgetAttrs(ourGad[0],window,NULL,GTMX_Active,&c,TAG_DONE);
    GT_GetGadgetAttrs(ourGad[2],window,NULL,GTMX_Active,&p,TAG_DONE);
    GT_GetGadgetAttrs(ourGad[3],window,NULL,GTCY_Active,&d,TAG_DONE);
    if ((v = AutoTake(AUTO_DISPLAY,d)) >= 0 && HWINFO[1] >= 4 && d <= DM_MAX + 1 && dmLabels[d])
        HWINFO[41] = dmModes[d];
    if ((v = AutoTake(AUTO_CHIPSET,c)) >= 0)
        HWINFO[17] = (HWINFO[17] & ~3) | (v + 1);
    if ((v = AutoTake(AUTO_P96,p)) >= 0)
        HWINFO[17] = (HWINFO[17] & ~0x100) | (v ? 0x100 : 0);
    GT_GetGadgetAttrs(ourGad[5],window,NULL,GTCY_Active,&u,TAG_DONE);
    if ((v = AutoTake(AUTO_UPDATES,u)) >= 0)
        HWINFO[14] = v ? 2 : 1;
    HWINFO[17] = (HWINFO[17] & ~0x30000) | 0x20000;
    AutoResolve();
}

/* Memory Options... leaves the Hardware Options page: its choices not yet in use are kept for its
 * return (HwPage) */
static VOID HwKeep(struct GlobalData *gd)
{
    GT_GetGadgetAttrs(ourGad[0],window,NULL,GTMX_Active,&hwKeep[0],TAG_DONE);
    GT_GetGadgetAttrs(ourGad[2],window,NULL,GTMX_Active,&hwKeep[1],TAG_DONE);
    GT_GetGadgetAttrs(ourGad[3],window,NULL,GTCY_Active,&hwKeep[2],TAG_DONE);
    GT_GetGadgetAttrs(ourGad[4],window,NULL,GTMX_Active,&hwKeep[3],TAG_DONE);
    GT_GetGadgetAttrs(ourGad[5],window,NULL,GTCY_Active,&hwKeep[4],TAG_DONE);
    hwKept = TRUE;
}

static VOID JoyPage(struct GlobalData *gd)
{
struct NewGadget ng;
ULONG i, k;

    PreparePage(gd,&ng,MSG_JOY_TITLE);
    joy_on = 0;                            /* every key reaches this menu while it is open */
    if (joySel < -1)
        joySel = -1;
    for (i = 0; i < 11; i++)
    {
        k = HWINFO[19 + i / 4] >> (24 - 8 * (i % 4));
        joyKeys[i] = hwValid() ? (UBYTE)k : keysKeypad[i];
    }
    joySel     = -1;
    joyListGad = NULL;
    JoyRefreshList(gd);
    OurButtons(gd,&ng,JOY_USE_ID);

    ng.ng_Flags      = PLACETEXT_RIGHT | NG_HIGHLABEL;
    ng.ng_LeftEdge   = 16;
    ng.ng_TopEdge    = 62;
    ng.ng_GadgetText = MSG_JOY_LAYER;
    ng.ng_GadgetID   = JOY_LAYER_ID;
    ourGad[0] = gd->gd_LastAdded = BMCreateGadget(gd,MX_KIND,
                                      GTMX_Labels,     AutoLabels(layerAuto,layerLabels,layerLabels[0],autoText[5]),
                                      GTMX_TitlePlace, PLACETEXT_ABOVE,
                                      GTMX_Spacing,    5,
                                      GTMX_Active,     AutoActive(AUTO_JOYLAYER,(HWINFO[17] >> 9) & 1),
                                      TAG_DONE);

    ng.ng_TopEdge    = 118;
    ng.ng_GadgetText = MSG_JOY_LAYOUT;
    ng.ng_GadgetID   = JOY_LAYOUT_ID;
    ourGad[1] = gd->gd_LastAdded = BMCreateGadget(gd,MX_KIND,
                                      GTMX_Labels,     AutoLabels(layoutAuto,layoutLabels,layoutLabels[2],autoText[6]),
                                      GTMX_TitlePlace, PLACETEXT_ABOVE,
                                      GTMX_Spacing,    5,
                                      GTMX_Active,     AutoActive(AUTO_JOYLAYOUT,hwValid() ? (HWINFO[17] >> 12) & 3 : 2),
                                      TAG_DONE);

    ng.ng_Flags      = PLACETEXT_ABOVE | NG_HIGHLABEL;
    ng.ng_LeftEdge   = 210;
    ng.ng_TopEdge    = 52;
    ng.ng_Width      = 280;
    ng.ng_Height     = 116;
    ng.ng_GadgetText = MSG_JOY_KEYS;
    ng.ng_GadgetID   = JOY_KEYS_ID;
    joyListGad = gd->gd_LastAdded = BMCreateGadget(gd,LISTVIEW_KIND,
                                      GTLV_Labels,       &joyList,
                                      GTLV_ShowSelected, NULL,
                                      TAG_DONE);

    ng.ng_Flags      = 0;
    ng.ng_LeftEdge   = 500;
    ng.ng_Width      = 120;
    ng.ng_Height     = 14;
    ng.ng_TopEdge    = 62;
    ng.ng_GadgetText = MSG_JOY_KEYPAD;
    ng.ng_GadgetID   = JOY_KEYPAD_ID;
    gd->gd_LastAdded = BMCreateGadget2(gd,BUTTON_KIND);

    ng.ng_TopEdge    = 82;
    ng.ng_GadgetText = MSG_JOY_CURSOR;
    ng.ng_GadgetID   = JOY_CURSOR_ID;
    gd->gd_LastAdded = BMCreateGadget2(gd,BUTTON_KIND);

    ng.ng_TopEdge    = 102;
    ng.ng_GadgetText = MSG_JOY_DEFAULTS;
    ng.ng_GadgetID   = JOY_DEFAULTS_ID;
    gd->gd_LastAdded = BMCreateGadget2(gd,BUTTON_KIND);

    CompletePage(gd);
    joyPage = TRUE;
}

static VOID JoyAssign(struct GlobalData *gd, UWORD raw)
{
LONG  k = adb_from_amiga((UBYTE)raw);
ULONG i;

    if (k == 0xFF || k == 0x37 || k == 0x36 || k == 0x7D)    /* Command, Control: the layer's toggle */
        return;
    for (i = 0; i < 11; i++)
        if (joyKeys[i] == k)
            joyKeys[i] = 0xFF;
    joyKeys[joySel] = (UBYTE)k;
    joySel = -1;
    JoyRefreshList(gd);
}

static VOID JoyPreset(struct GlobalData *gd, const UBYTE *keys)
{
ULONG i;

    for (i = 0; i < 11; i++)
        joyKeys[i] = keys[i];
    joySel = -1;
    JoyRefreshList(gd);
}

static VOID JoyUse(struct GlobalData *gd)
{
ULONG l = 0, t = 0, i;
LONG  v;

    GT_GetGadgetAttrs(ourGad[0],window,NULL,GTMX_Active,&l,TAG_DONE);
    GT_GetGadgetAttrs(ourGad[1],window,NULL,GTMX_Active,&t,TAG_DONE);
    if ((v = AutoTake(AUTO_JOYLAYER,l)) >= 0)
        HWINFO[17] = (HWINFO[17] & ~0x200) | (v ? 0x200 : 0);
    if ((v = AutoTake(AUTO_JOYLAYOUT,t)) >= 0)
        HWINFO[17] = (HWINFO[17] & ~0x3000) | (v << 12);
    HWINFO[17] = (HWINFO[17] & ~0x30000) | 0x20000;
    AutoResolve();
    for (i = 0; i < 3; i++)
        HWINFO[19 + i] = ((ULONG)joyKeys[4 * i] << 24) | ((ULONG)joyKeys[4 * i + 1] << 16) | ((ULONG)joyKeys[4 * i + 2] << 8) | (i == 2 ? 0xFF : joyKeys[4 * i + 3]);
}

static VOID SerPage(struct GlobalData *gd)
{
struct NewGadget ng;
const volatile unsigned int *c = (const volatile unsigned int *)Caps();
ULONG ma = auto_midi(c,0), mb = auto_midi(c,1);

    PreparePage(gd,&ng,MSG_SER_TITLE);
    OurButtons(gd,&ng,SER_USE_ID);

    ng.ng_TopEdge    = 75;
    ng.ng_Flags      = PLACETEXT_RIGHT | NG_HIGHLABEL;
    ng.ng_LeftEdge   = 150;
    ng.ng_GadgetText = MSG_SER_CONSOLE;
    ng.ng_GadgetID   = SER_CONSOLE_ID;
    ourGad[0] = gd->gd_LastAdded = BMCreateGadget(gd,MX_KIND,
                                      GTMX_Labels,     AutoLabels(consoleAuto,enableLabels,enableLabels[mb ? 1 : 0],autoText[7]),
                                      GTMX_TitlePlace, PLACETEXT_ABOVE,
                                      GTMX_Spacing,    5,
                                      GTMX_Active,     AutoActive(AUTO_CONSOLE,HWINFO[48] & 1),
                                      TAG_DONE);

    ng.ng_LeftEdge   = 354;
    ng.ng_TopEdge    = 82;
    ng.ng_Width      = 170;
    ng.ng_Flags      = PLACETEXT_ABOVE | NG_HIGHLABEL;
    ng.ng_GadgetText = MSG_SER_BAUD;
    ng.ng_GadgetID   = SER_BAUD_ID;
    ourGad[1] = gd->gd_LastAdded = BMCreateGadget(gd,CYCLE_KIND,
                                      GTCY_Labels,     AutoLabels(baudAuto,baudLabels,baudLabels[6],serAutoText),
                                      GTCY_Active,     AutoActive(AUTO_BAUD,hwBaud()),
                                      TAG_DONE);

    /* MIDI Clock: the clock a Mac MIDI interface drives on the TRxC pin (devices/serial.c MIDI mode);
     * Automatic: per port the clock stage 2 measured (caps.h CAPS_EXTCLK, autocfg.h). Paula Serial: the
     * port behind SERDAT, SERDATR and SERPER. */
    ng.ng_LeftEdge   = 140;
    ng.ng_TopEdge    = 151;
    ng.ng_Width      = 180;
    ng.ng_GadgetText = MSG_SER_MIDICLK;
    ng.ng_GadgetID   = SER_MIDICLK_ID;
    ourGad[2] = gd->gd_LastAdded = BMCreateGadget(gd,CYCLE_KIND,
                                      GTCY_Labels,     AutoLabels(midiAuto,midiLabels,midiLabels[ma ? ma : mb],midiAutoText),
                                      GTCY_Active,     AutoActive(AUTO_MIDICLK,(HWINFO[48] >> 16) & 3),
                                      TAG_DONE);

    ng.ng_LeftEdge   = 332;
    ng.ng_Width      = 205;
    ng.ng_GadgetText = MSG_SER_PAULA;
    ng.ng_GadgetID   = SER_PAULA_ID;
    ourGad[3] = gd->gd_LastAdded = BMCreateGadget(gd,CYCLE_KIND,
                                      GTCY_Labels,     AutoLabels(portAuto,portLabels,portLabels[!ma && mb ? 1 : 0],portAutoText),
                                      GTCY_Active,     AutoActive(AUTO_PAULASER,(HWINFO[48] >> 20) & 1),
                                      TAG_DONE);

    DrawBevelBox(&screen->RastPort,125,52,420,75,
                                    GT_VisualInfo,  visualInfo,
                                    GTBB_Recessed,  TRUE,
                                    GTBB_FrameType, BBFT_RIDGE,
                                    TAG_DONE);
    DrawBevelBox(&screen->RastPort,125,133,420,40,
                                    GT_VisualInfo,  visualInfo,
                                    GTBB_Recessed,  TRUE,
                                    GTBB_FrameType, BBFT_RIDGE,
                                    TAG_DONE);
    CompletePage(gd);
}

static VOID SerUse(struct GlobalData *gd)
{
ULONG c = 0, b = 0, m = 0, p = 0;
LONG  v;

    GT_GetGadgetAttrs(ourGad[0],window,NULL,GTMX_Active,&c,TAG_DONE);
    GT_GetGadgetAttrs(ourGad[1],window,NULL,GTCY_Active,&b,TAG_DONE);
    GT_GetGadgetAttrs(ourGad[2],window,NULL,GTCY_Active,&m,TAG_DONE);
    GT_GetGadgetAttrs(ourGad[3],window,NULL,GTCY_Active,&p,TAG_DONE);
    HWINFO[48] &= 0x1FFF03;                                /* other bits reserved 0 (bootcfg.h) */
    if ((v = AutoTake(AUTO_MIDICLK,m)) >= 0)
        HWINFO[48] = (HWINFO[48] & ~0xF0000) | ((ULONG)v << 16) | ((ULONG)v << 18);   /* both ports */
    if ((v = AutoTake(AUTO_PAULASER,p)) >= 0)
        HWINFO[48] = (HWINFO[48] & ~0x100000) | (v ? 0x100000 : 0);
    if ((v = AutoTake(AUTO_CONSOLE,c)) >= 0)
        HWINFO[48] = (HWINFO[48] & ~3) | (v ? 1 : 0);
    if ((v = AutoTake(AUTO_BAUD,b)) >= 0)
        HWINFO[48] = (HWINFO[48] & ~0xFF00) | ((ULONG)baudIndex[v < 12 ? v : 6] << 8);
    AutoResolve();
}


static VOID __attribute__((noinline)) MemPage(struct GlobalData *gd)
{
struct NewGadget ng;
ULONG act;

    MemFill(gd);
    act = MemChoices();
    PreparePage(gd,&ng,MSG_MEM_TITLE);
    OurButtons(gd,&ng,MEM_USE_ID);

    ng.ng_LeftEdge   = 10;
    ng.ng_TopEdge    = 30;
    ng.ng_Width      = 425;
    ng.ng_Height     = 116;
    ng.ng_Flags      = PLACETEXT_ABOVE | NG_HIGHLABEL;
    ng.ng_GadgetText = MSG_MEM_INSTALLED;
    ng.ng_GadgetID   = MEM_LIST_ID;
    gd->gd_LastAdded = BMCreateGadget(gd,LISTVIEW_KIND,
                                      GTLV_Labels,     &memList,
                                      GTLV_ReadOnly,   TRUE,
                                      GTLV_ScrollWidth,18,
                                      TAG_DONE);

    ng.ng_LeftEdge   = 450;
    ng.ng_TopEdge    = 42;
    ng.ng_Width      = 87;
    ng.ng_Height     = 14;
    ng.ng_Flags      = PLACETEXT_RIGHT | NG_HIGHLABEL;
    ng.ng_GadgetText = MSG_HW_MEMORY;
    ng.ng_GadgetID   = MEM_CHOICE_ID;
    ourGad[0] = gd->gd_LastAdded = BMCreateGadget(gd,MX_KIND,
                                      GTMX_Labels,     memLabels,
                                      GTMX_TitlePlace, PLACETEXT_ABOVE,
                                      GTMX_Spacing,    5,
                                      GTMX_Active,     act,
                                      TAG_DONE);

    ng.ng_TopEdge    = 136;
    ng.ng_Width      = 170;
    ng.ng_Height     = 11;
    ng.ng_Flags      = PLACETEXT_ABOVE | NG_HIGHLABEL;
    ng.ng_GadgetText = MSG_MEM_SIZE;
    ng.ng_GadgetID   = MEM_SIZE_ID;
    ourGad[1] = gd->gd_LastAdded = BMCreateGadget(gd,SLIDER_KIND,
                                      GTSL_Min,        0,
                                      GTSL_Max,        memLevels ? memLevels - 1 : 0,
                                      GTSL_Level,      memLevel,
                                      GA_RelVerify,    TRUE,
                                      GA_Immediate,    TRUE,
                                      GA_Disabled,     !memLevels,
                                      TAG_DONE);
    MemShowSize(gd);

    /* Chip RAM: sizes that leave less than the 1 MB block and 1 MB of fast RAM are ghosted */
    {
    ULONG i, total = 0, ghost = 0, code = HWINFO[17] >> 29, cact;

        for (i = 0; i < MEMINFO->ram_n && i < 8; i++)
            total += MEMINFO->ram_sz[i];
        for (i = 0; i < 5; i++)
            if (total && chipRamSize[i] + 0x00200000 > total)
                ghost |= 1 << (i + 1);
        AutoLabels(chipRamAuto,chipRamLabels,MSG_MEM_CHIP2,chipRamText);
        cact = AutoActive(AUTO_CHIPRAM,code >= 1 && code <= 5 ? code - 1 : 2);
        ng.ng_LeftEdge   = 90;
        ng.ng_TopEdge    = 161;
        ng.ng_Width      = 180;
        ng.ng_Height     = 14;
        ng.ng_Flags      = PLACETEXT_LEFT | NG_HIGHLABEL;
        ng.ng_GadgetText = MSG_MEM_CHIPRAM;
        ng.ng_GadgetID   = MEM_CHIPRAM_ID;
        ourGad[2] = gd->gd_LastAdded = BMCreateGadget(gd,CYCLE_KIND,
                                          GTCY_Labels,     chipRamAuto,
                                          GTCY_Active,     cact,
                                          TAG_DONE);
        GhostEntries(gd,ourGad[2],CYCLE_KIND,&ng,chipRamAuto,0,ghost,cact);

        /* Picasso96 Memory: without a video chip, with 24-bit addressing (its user mode cannot reach
         * the board memory at $3E000000), or more than leaves 4 MB of the RAM: ghosted */
        code = hwxValid() ? HWX[7] & 7 : 0;
        ghost = 0;
        for (i = 1; i < 5; i++)
            if (!capVideo() || (hwxValid() && (HWX[7] & 0x100)) || (total && (0x00080000UL << i) + 0x00400000 > total))
                ghost |= 1 << (i + 1);
        AutoLabels(p96MemAuto,p96MemLabels,MSG_MEM_P96NONE,p96MemText);
        cact = AutoActive(AUTO_P96MEM,code >= 2 && code <= 5 ? code - 1 : 0);
        ng.ng_LeftEdge   = 420;
        ng.ng_Width      = 210;
        ng.ng_GadgetText = MSG_MEM_P96;
        ng.ng_GadgetID   = MEM_P96_ID;
        ourGad[3] = gd->gd_LastAdded = BMCreateGadget(gd,CYCLE_KIND,
                                          GTCY_Labels,     p96MemAuto,
                                          GTCY_Active,     cact,
                                          TAG_DONE);
        GhostEntries(gd,ourGad[3],CYCLE_KIND,&ng,p96MemAuto,0,ghost,cact);
    }
    CompletePage(gd);
}

static VOID MemSlider(struct GlobalData *gd, UWORD level)
{
    memLevel = level;
    MemShowSize(gd);
    GT_SetGadgetAttrs(ourGad[0],window,NULL,GTMX_Active,memCustom,TAG_DONE);
}

static VOID __attribute__((noinline)) MemUse(struct GlobalData *gd)
{
ULONG c = 0;
LONG  l;

    GT_GetGadgetAttrs(ourGad[0],window,NULL,GTMX_Active,&c,TAG_DONE);
    if (AutoTake(AUTO_MEMORY,c) >= 0)
        HWINFO[18] = c == memCustom ? (memLevels ? MemValue(memLevel) : 0xFFFFFFFF) : memVal[c];
    c = 0;
    GT_GetGadgetAttrs(ourGad[2],window,NULL,GTCY_Active,&c,TAG_DONE);
    if ((l = AutoTake(AUTO_CHIPRAM,c)) >= 0)
        HWINFO[17] = (HWINFO[17] & ~0xE0000000) | ((ULONG)(l + 1) << 29);
    c = 0;
    GT_GetGadgetAttrs(ourGad[3],window,NULL,GTCY_Active,&c,TAG_DONE);
    if ((l = AutoTake(AUTO_P96MEM,c)) >= 0)
        HWX[7] = (HWX[7] & ~7) | (ULONG)(l + 1);
    HWINFO[17] = (HWINFO[17] & ~0x30000) | 0x20000;
    AutoResolve();
}

/* the settings in effect as a settings block (bootcfg.h, version 6): the settings block and profiles */
static BOOL BuildSettings(struct GlobalData *gd, ULONG *b)
{
#ifdef RELEASE
static const char tag[] = "Boot settings (Early Startup Control)";
#else
static const char tag[] = "aosmac68k boot settings (Early Startup Control)";
#endif
ULONG            i, l, s = 0, s2 = 0;
struct PickRec   *pr;

    if (!hwValid() || !HWINFO[23])
        return FALSE;
    pr = PickRecord(gd);                     /* the file pickers' search choices (read first) */
    memset(b,0,512);
    b[0] = 0x414F5343;                     /* 'AOSC', version 6 (bootcfg.h) */
    b[1] = 6;
    b[2] = hwChip() + 1;
    l    = HWINFO[18];                     /* bootcfg.h: 0 all, 1 8 MB, 2 chip only, else the limit in bytes */
    b[3] = l == 0xFFFFFFFF ? 0 : l == 0 ? 2 : l == 0x00800000 ? 1 : l;
    b[4] = (HWINFO[17] >> 8) & 3;          /* bit 0 P96 off, bit 1 joystick layer on */
    b[5] = (HWINFO[17] >> 12) & 3;
    b[6] = HWINFO[19]; b[7] = HWINFO[20]; b[8] = HWINFO[21] | 0xFF;
    b[9] = HWINFO[48] & 0x1FFF03;           /* bootcfg.h CFG_SER */
    for (i = 0; i < 10; i++)
        s += b[i];
    b[10] = ~s;
    b[11] = HWINFO[1] >= 4 ? HWINFO[41] : 0;   /* Display Mode; [12] no Mac restart pending */
    for (i = 0; i < 13; i++)
        s2 += b[i];
    b[13] = ~s2;
    b[14] = (((HWINFO[17] >> 20) & 7) << 4) | ((HWINFO[17] >> 24) & 0xF) | ((hwxValid() ? HWX[6] & 7 : 0) << 8)
          | ((HWINFO[17] >> 29) & 7) << 13     /* machine settings: floppy drives, CPU Options, chip RAM size, */
          | (HWINFO[14] == 2 ? 0x10000 : 0);   /* Display Updates (version 6) */
    for (s2 = 0, i = 0; i < 15; i++)
        s2 += b[i];
    b[15] = ~s2;
    b[48] = AutoMask();                      /* versions 4 to 6: automatic mask, Paula level (autocfg.h) */
    b[49] = hwxValid() ? HWX[3] : PAULA_MINIMUM;
    b[50] = ~(b[48] + b[49]);
    CopyMem((APTR)tag,(UBYTE *)b + 64,sizeof(tag));
    CopyMem(pr,b + 64,sizeof(*pr));
    b[51] = 0xFF;                            /* set from no profile (Set As Default: its number) */
    b[52] = ~b[51];
    b[53] = hwxValid() ? HWX[7] & 0x107 : 0; /* the RAM layout's word (boot/memmap.h) */
    b[54] = ~b[53];
    return TRUE;
}

/* "Save": the settings block of the boot disk (bootcfg.h), CMD_WRITE through macscsi.device */
static VOID SaveSettings(struct GlobalData *gd)
{
ULONG *b, lba = HWINFO[23];
LONG   err = -1;

    if (!(b = AllocMem(512,MEMF_PUBLIC | MEMF_CLEAR)))
        return;
    if (BuildSettings(gd,b))
        err = SettingsIO(gd,CMD_WRITE,b);
    FreeMem(b,512);
    puts_(err ? "[bootmenu] settings not saved, error " : "[bootmenu] settings saved to block ");
    dec_(err ? (ULONG)-err : lba);
    puts_("\n");
}

/* aosmac68k: profiles (docs/bootmenu.md "Profiles"). Up to 8 named full configurations per disk, each a
 * settings block (bootcfg.h, version 4 to 6) with its name at byte 128, profile n at the settings
 * block's LBA - 2 - n; "Automatic" is built in (every setting automatic) and cannot be renamed or
 * deleted. Set As Default writes the profile into the settings block ([51] = n). A number key 1-8
 * held at startup chooses a profile without the menu (ProfileKey). */
#define PROF_N    8
#define PROF_NAME 128                       /* byte offset of the name */
static char         profName[PROF_N + 1][32];
static BOOL         profUsed[PROF_N + 1];
static ULONG        profDefault, profSel;
static struct List  profList;
static struct Node  profNodes[PROF_N + 1];
static char         profText[PROF_N + 1][56];
static struct Gadget *profGad[6];           /* list, name, Save As, Rename, Delete, Set As Default */

static ULONG ProfLba(ULONG n) { return HWINFO[23] - BMOD_TABLE - n; }
static BOOL  ProfValid(const ULONG *b) { return b[0] == 0x414F5343 && b[1] >= 4 && b[1] <= 6 && b[50] == ~(b[48] + b[49]); }

/* a profile's RAM layout settings: chip RAM size, Picasso96 memory, 24-bit addressing (boot/memmap.h) */
static VOID __attribute__((noinline)) ProfLayout(const ULONG *b)
{
    HWINFO[17] = (HWINFO[17] & ~0xE0000000) | (((b[14] >> 13) & 7) < 6 ? (b[14] & 0xE000) << 16 : 0);
    HWX[7] = b[54] == ~b[53] ? b[53] & 0x107 : 0;
}

/* a profile's settings into HWINFO and HWX; what does not fit this machine: Automatic */
static VOID ProfileApply(const ULONG *b, ULONG n)
{
    HwxInit();
    if (n)
    {
        HWINFO[17] = (HWINFO[17] & ~0x0F733303) | (b[2] & 3) | ((b[4] & 1) ? 0x100 : 0) | ((b[4] & 2) ? 0x200 : 0)
                   | ((b[5] & 3) << 12) | (((b[14] >> 4) & 7) << 20) | ((b[14] & 7) <= 6 ? (b[14] & 0xF) << 24 : 0);
        HWINFO[18] = b[3] == 0 ? 0xFFFFFFFF : b[3] == 1 ? 0x00800000 : b[3] == 2 ? 0 : b[3];
        HWINFO[19] = b[6]; HWINFO[20] = b[7]; HWINFO[21] = b[8] | 0xFF;
        HWINFO[48] = b[9] & (b[1] >= 5 ? 0x1FFF03 : 0xFF03);   /* bootcfg.h CFG_SER; MIDI bits from version 5 */
        if (HWINFO[1] >= 4)
            HWINFO[41] = b[11];
        HWX[2] = b[48];
        HWX[3] = b[49] < PAULA_LEVELS ? b[49] : PAULA_MINIMUM;
        HWX[6] = ((b[14] >> 8) & 7) <= 4 ? (b[14] >> 8) & 7 : 0;   /* CPU Caches */
        HWINFO[14] = b[1] >= 6 && (b[14] & 0x10000) ? 2 : 1;       /* Display Updates */
        if (b[1] < 5)
            HWX[2] |= AUTO_MIDICLK | AUTO_PAULASER;               /* settings a version does not hold: Automatic */
        if (b[1] < 6)
            HWX[2] |= AUTO_UPDATES;                               /* (as stage 2's cfg_load) */
        ProfLayout(b);
        HWX[2] = auto_fit((const volatile unsigned int *)Caps(),HWX[2],(volatile unsigned int *)HWINFO,(volatile unsigned int *)HWX);
    }
    else
        HWX[2] = AUTO_ALL;
    HWINFO[17] = (HWINFO[17] & ~0x30000) | 0x20000;
    AutoResolve();
    HWX[4] = n;
}

/* the profiles of the disk and the default's number */
static VOID ProfLoad(struct GlobalData *gd)
{
ULONG *b, n, i;

    for (n = 0; n <= PROF_N; n++)
        profUsed[n] = FALSE;
    strcpy(profName[0],MSG_PROF_AUTO);
    profUsed[0]   = TRUE;
    profDefault   = 0;
    if (!hwValid() || !HWINFO[23] || !(b = AllocMem(512 * (PROF_N + 1),MEMF_PUBLIC | MEMF_CLEAR)))
        return;
    if (!bmc->disk_io(0,ProfLba(PROF_N),PROF_N,b))      /* profile 8 first, profile 1 last */
        for (n = 1; n <= PROF_N; n++)
        {
            ULONG *p = b + 128 * (PROF_N - n);
            if (ProfValid(p))
            {
                UBYTE *nm = (UBYTE *)p + PROF_NAME;
                for (i = 0; i < 31 && nm[i]; i++)
                    profName[n][i] = nm[i];
                profName[n][i] = 0;
                profUsed[n] = TRUE;
            }
        }
    if (!SettingsIO(gd,CMD_READ,b) && b[0] == 0x414F5343)     /* saved settings: no default profile, */
    {                                                         /* unless Set As Default wrote them */
        profDefault = ~0;
        if (b[1] >= 4 && b[52] == ~b[51] && b[51] <= PROF_N && profUsed[b[51]])
            profDefault = b[51];
    }
    FreeMem(b,512 * (PROF_N + 1));
}

static VOID ProfRefresh(struct GlobalData *gd)
{
ULONG n;

    if (profGad[0])
        GT_SetGadgetAttrs(profGad[0],window,NULL,GTLV_Labels,~0,TAG_DONE);
    NewList(&profList);
    for (n = 0; n <= PROF_N; n++)
    {
        if (!profUsed[n])
            continue;
        if (n)
            sprintf(profText[n],"%ld  %s",n,profName[n]);
        else
            sprintf(profText[n],"   %s",profName[n]);
        if (n == profDefault)
            strcpy(profText[n] + strlen(profText[n]),MSG_PROF_MARKDEF);
        if (hwxValid() && HWX[4] == n && (n || HWX[2] == AUTO_ALL))
            strcpy(profText[n] + strlen(profText[n]),MSG_PROF_MARKUSE);
        profNodes[n].ln_Name = profText[n];
        AddTail(&profList,&profNodes[n]);
    }
    if (profGad[0])
    {
        GT_SetGadgetAttrs(profGad[0],window,NULL,GTLV_Labels,&profList,TAG_DONE);
        GhostGadget(gd,profGad[3],!profSel,MSG_PROF_RENAME);    /* Automatic is built in */
        GhostGadget(gd,profGad[4],!profSel,MSG_PROF_DELETE);
    }
}

/* list index of a profile (the list leaves empty slots out) and back */
static ULONG ProfIndex(ULONG n) { ULONG i, k = 0; for (i = 0; i < n; i++) if (profUsed[i]) k++; return k; }
static ULONG ProfOfIndex(ULONG k) { ULONG n; for (n = 0; n <= PROF_N; n++) if (profUsed[n] && !k--) return n; return 0; }

static VOID ProfPage(struct GlobalData *gd)
{
struct NewGadget ng;
ULONG i;

    for (i = 0; i < 6; i++)
        profGad[i] = NULL;
    ProfLoad(gd);
    profSel = hwxValid() && HWX[4] <= PROF_N && profUsed[HWX[4]] ? HWX[4] : 0;
    ProfRefresh(gd);
    PreparePage(gd,&ng,MSG_PROF_TITLE);

    ng.ng_LeftEdge   = 40;
    ng.ng_TopEdge    = 44;
    ng.ng_Width      = 360;
    ng.ng_Height     = 84;
    ng.ng_Flags      = PLACETEXT_ABOVE | NG_HIGHLABEL;
    ng.ng_GadgetText = MSG_PROF_LIST;
    ng.ng_GadgetID   = PROF_LIST_ID;
    profGad[0] = gd->gd_LastAdded = BMCreateGadget(gd,LISTVIEW_KIND,
                                      GTLV_Labels,       &profList,
                                      GTLV_ShowSelected, NULL,
                                      GTLV_Selected,     ProfIndex(profSel),
                                      TAG_DONE);

    ng.ng_TopEdge    = 140;
    ng.ng_Height     = 14;
    ng.ng_Width      = 300;
    ng.ng_LeftEdge   = 100;
    ng.ng_Flags      = PLACETEXT_LEFT | NG_HIGHLABEL;
    ng.ng_GadgetText = MSG_PROF_NAME;
    ng.ng_GadgetID   = PROF_NAME_ID;
    profGad[1] = gd->gd_LastAdded = BMCreateGadget(gd,STRING_KIND,
                                      GTST_MaxChars,     31,
                                      GTST_String,       profSel ? profName[profSel] : "",
                                      TAG_DONE);

    ng.ng_Flags      = 0;
    ng.ng_LeftEdge   = 420;
    ng.ng_Width      = 180;
    for (i = 0; i < 4; i++)
    {
        static STRPTR lab[] = { MSG_PROF_SAVEAS, MSG_PROF_RENAME, MSG_PROF_DELETE, MSG_PROF_DEFAULT };
        ng.ng_TopEdge    = 44 + 21 * i;
        ng.ng_GadgetText = lab[i];
        ng.ng_GadgetID   = PROF_SAVEAS_ID + i;
        profGad[2 + i] = gd->gd_LastAdded = BMCreateGadget2(gd,BUTTON_KIND);
    }

    PutText(gd,MSG_PROF_INFO,0,162,WIDTH,1);
    ng.ng_TopEdge    = 183;
    ng.ng_Width      = 87;
    ng.ng_LeftEdge   = 68;
    ng.ng_GadgetText = MSG_GFX_USE;
    ng.ng_GadgetID   = PROF_USE_ID;
    gd->gd_LastAdded = BMCreateGadget2(gd,BUTTON_KIND);
    ng.ng_LeftEdge   = 640 - 68 - 87;
    ng.ng_GadgetText = MSG_GFX_CANCEL;
    ng.ng_GadgetID   = PROF_CANCEL_ID;
    gd->gd_LastAdded = BMCreateGadget2(gd,BUTTON_KIND);
    CompletePage(gd);
    ProfRefresh(gd);
}

static VOID ProfMessage(struct GlobalData *gd, STRPTR msg)
{
    PutText(gd,"                                                    ",0,172,WIDTH,1);
    if (msg)
    {
        PutText(gd,msg,0,172,WIDTH,1);
        puts_("[bootmenu] ");
        puts_(msg);
        puts_("\n");
    }
}

/* Save As, Rename, Delete, Set As Default */
static VOID ProfAction(struct GlobalData *gd, ULONG id)
{
ULONG *b, n = profSel, i;
LONG   err = 0;
STRPTR name = ((struct StringInfo *)profGad[1]->SpecialInfo)->Buffer;

    ProfMessage(gd,NULL);
    if (!(b = AllocMem(512,MEMF_PUBLIC | MEMF_CLEAR)))
        return;
    switch (id)
    {
        case PROF_SAVEAS_ID : if (!name[0])
                              {
                                  ProfMessage(gd,MSG_PROF_NONAME);
                                  break;
                              }
                              for (n = 1; n <= PROF_N && profUsed[n]; n++)
                                  ;
                              if (n > PROF_N)
                              {
                                  ProfMessage(gd,MSG_PROF_FULL);
                                  break;
                              }
                              BuildSettings(gd,b);
                              for (i = 0; i < 31 && name[i]; i++)
                                  ((UBYTE *)b)[PROF_NAME + i] = name[i];
                              if (!(err = bmc->disk_io(1,ProfLba(n),1,b)))
                              {
                                  LOGF("[bootmenu] profile %ld saved: %s\n",n,name);
                                  profSel = n;
                              }
                              break;

        case PROF_RENAME_ID : if (!n || !name[0] || (err = bmc->disk_io(0,ProfLba(n),1,b)))
                                  break;
                              memset((UBYTE *)b + PROF_NAME,0,32);
                              for (i = 0; i < 31 && name[i]; i++)
                                  ((UBYTE *)b)[PROF_NAME + i] = name[i];
                              if (!(err = bmc->disk_io(1,ProfLba(n),1,b)))
                              {
                                  LOGF("[bootmenu] profile %ld renamed: %s\n",n,name);
                              }
                              break;

        case PROF_DELETE_ID : if (!n)
                                  break;
                              if (!(err = bmc->disk_io(1,ProfLba(n),1,b)))     /* zeros: an empty slot */
                              {
                                  LOGF("[bootmenu] profile %ld deleted\n",n);
                                  if (hwxValid() && HWX[4] == n)
                                      HWX[4] = 0;
                                  profSel = 0;
                              }
                              break;

        case PROF_DEFAULT_ID: if (n)
                                  err = bmc->disk_io(0,ProfLba(n),1,b);
                              else
                              {
                                  BuildSettings(gd,b);           /* Automatic: every setting automatic */
                                  b[48] = AUTO_ALL;
                                  b[50] = ~(b[48] + b[49]);
                                  memset((UBYTE *)b + PROF_NAME,0,32);
                              }
                              if (err)
                                  break;
                              b[51] = n; b[52] = ~n;
                              if (!(err = SettingsIO(gd,CMD_WRITE,b)))
                              {
                                  LOGF("[bootmenu] default: profile %ld\n",n);
                              }
                              break;
    }
    FreeMem(b,512);
    if (err)
        ProfMessage(gd,MSG_PROF_IOERR);
    ProfLoad(gd);
    if (!profUsed[profSel])
        profSel = 0;
    ProfRefresh(gd);
    GT_SetGadgetAttrs(profGad[0],window,NULL,GTLV_Selected,ProfIndex(profSel),TAG_DONE);
}

/* Use: the selected profile's settings in effect (like Use on a settings page) */
static VOID ProfUse(struct GlobalData *gd)
{
ULONG *b, n = profSel;

    if (n && (b = AllocMem(512,MEMF_PUBLIC | MEMF_CLEAR)))
    {
        if (!bmc->disk_io(0,ProfLba(n),1,b) && ProfValid(b))
            ProfileApply(b,n);
        FreeMem(b,512);
    }
    else if (!n)
        ProfileApply(NULL,0);
    LOGF("[bootmenu] profile %ld in use\n",n);
}

/* a number key n held at startup (stage 2 or the stub: HWX[5]): profile n in effect, then
 * ColdReboot, which applies it as Boot after Use does; an empty slot starts as usual */
static VOID ProfileKey(ULONG n)
{
struct GlobalData  global;
struct GlobalData *gd = &global;
ULONG             *b;

    memset(gd,0,sizeof(global));
    SysBase = (*((struct ExecBase **) 4));
    if (!hwValid() || !HWINFO[23] || n < 1 || n > PROF_N || !(b = AllocMem(512,MEMF_PUBLIC | MEMF_CLEAR)))
        return;
    if (!bmc->disk_io(0,ProfLba(n),1,b) && ProfValid(b))
    {
        ProfileApply(b,n);
        LOGF("[bootmenu] profile %ld: %s (number key), ColdReboot\n",n,(UBYTE *)b + PROF_NAME);
        ColdReboot();
    }
    LOGF("[bootmenu] Not found: profile %ld (empty slot)\n",n);
    FreeMem(b,512);
}

/*****************************************************************************/


static VOID EventLoop(struct GlobalData *gd, BOOL sysCheck)
{
ULONG                class;
UWORD                icode;
struct IntuiMessage *msg;
struct Custom       *chips = &custom;
struct Gadget       *gad;
BOOLEAN              quit;
struct BMNode       *node;
STRPTR               state;

    quit = FALSE;
    while (!quit)
    {
        WaitPort(window->UserPort);
        if (msg = GT_GetIMsg(window->UserPort))
        {
            class = msg->Class;
            icode = msg->Code;
            gad   = msg->IAddress;
            GT_ReplyIMsg(msg);

            if (class == IDCMP_RAWKEY)
            {
                if (joyPage && joySel >= 0)
                {
                    if (icode < 0x80)
                        JoyAssign(gd,icode);
                }
                else if (icode < 0x80)  /* key down */
                {
                    gd->gd_NTSC = !gd->gd_NTSC;
                    chips->beamcon0 = (gd->gd_NTSC? 0x0000 : 0x0020);
                }
            }
            else if ((class == IDCMP_MOUSEMOVE || class == IDCMP_GADGETDOWN) && gad && gad->GadgetID == MEM_SIZE_ID)
            {
                MemSlider(gd,icode);
            }
            else if ((class == IDCMP_GADGETUP || class == IDCMP_GADGETDOWN) && gad && GhostEvent(gd,gad,&icode))
            {
                /* a ghosted entry: refused (GhostEvent) */
            }
            else if (class == IDCMP_GADGETDOWN && gad && gad->GadgetID == CPU_CPU_ID)
            {
                CpuChosen(gd,icode);
            }
            else if (class == IDCMP_GADGETUP)
            {
                switch (gad->GadgetID)
                {
                    case MAIN_BOOT_ID    : BootPage(gd);
                                           break;

                    case MAIN_GFX_ID     : GfxPage(gd);
                                           break;

#ifndef NO_DIAGNOSTIC
                    case MAIN_DIAG_ID    : DiagnosticPage(gd);
                                           break;
#endif

                    case MAIN_HW_ID      : HwPage(gd);
                                           break;

                    case MAIN_CPU_ID     : CpuPage(gd);
                                           break;

                    case CPU_SAVE_ID     : CpuUse(gd);
                                           SaveSettings(gd);
                                           MainPage(gd);
                                           break;

                    case CPU_USE_ID      : CpuUse(gd);
                    case CPU_CANCEL_ID   : MainPage(gd);
                                           break;

                    case MAIN_JOY_ID     : JoyPage(gd);
                                           break;

                    case MAIN_SER_ID     : SerPage(gd);
                                           break;

                    case MAIN_CHECK_ID   : FullCheckPage(gd,NULL);
                                           break;

                    case CHECK_RESTART_ID: FullCheckRestart(gd);
                                           break;

                    case CHECK_CANCEL_ID : MainPage(gd);
                                           break;

                    case MAIN_HWDIAG_ID  : HwDiagPage(gd);
                                           break;

                    case MAIN_PROF_ID    : ProfPage(gd);
                                           break;

                    case PROF_LIST_ID    : profSel = ProfOfIndex(icode);
                                           GT_SetGadgetAttrs(profGad[1],window,NULL,GTST_String,profSel ? profName[profSel] : "",TAG_DONE);
                                           ProfRefresh(gd);
                                           break;

                    case PROF_SAVEAS_ID  :
                    case PROF_RENAME_ID  :
                    case PROF_DELETE_ID  :
                    case PROF_DEFAULT_ID : ProfAction(gd,gad->GadgetID);
                                           break;

                    case PROF_USE_ID     : ProfUse(gd);
                    case PROF_CANCEL_ID  : MainPage(gd);
                                           break;

                    case MAIN_OPTIMAL_ID : HwxInit();             /* every setting Automatic (autocfg.h) */
                                           HWX[2] = AUTO_ALL;
                                           AutoResolve();
                                           HWINFO[17] = (HWINFO[17] & ~0x30000) | 0x20000;
                                           puts_("[bootmenu] Optimal Settings: every setting Automatic\n");
                                           break;

                    case HW_SAVE_ID      : HwUse(gd);
                                           SaveSettings(gd);
                                           MainPage(gd);
                                           break;

                    case HW_USE_ID       : HwUse(gd);
                    case HW_CANCEL_ID    : MainPage(gd);
                                           break;

                    case HW_MEMOPT_ID    : HwKeep(gd);
                                           MemPage(gd);
                                           break;

                    case FD_HW_ID        : HwKeep(gd);
                                           FdPage(gd);
                                           break;

                    case FD_SAVE_ID      : FdUse(gd);
                                           SaveSettings(gd);
                                           FdDone();
                                           HwPage(gd);
                                           break;

                    case FD_USE_ID       : FdUse(gd);
                    case FD_CANCEL_ID    : FdDone();
                                           HwPage(gd);
                                           break;

                    case FD_DISK_ID      :
                    case FD_DISK_ID + 1  :
                    case FD_DISK_ID + 2  :
                    case FD_DISK_ID + 3  : FdCycle(gd,gad->GadgetID - FD_DISK_ID,icode);
                                           break;

                    case MEM_SAVE_ID     : MemUse(gd);
                                           SaveSettings(gd);
                                           HwPage(gd);
                                           break;

                    case MEM_USE_ID      : MemUse(gd);
                    case MEM_CANCEL_ID   : HwPage(gd);
                                           break;

                    case MEM_SIZE_ID     : MemSlider(gd,icode);
                                           break;

                    case JOY_SAVE_ID     : JoyUse(gd);
                                           SaveSettings(gd);
                                           MainPage(gd);
                                           break;

                    case JOY_USE_ID      : JoyUse(gd);
                    case JOY_CANCEL_ID   : MainPage(gd);
                                           break;

                    case JOY_KEYS_ID     : joySel = icode;
                                           JoyRefreshList(gd);
                                           break;

                    case JOY_KEYPAD_ID   : JoyPreset(gd,keysKeypad);
                                           break;

                    case JOY_CURSOR_ID   : JoyPreset(gd,keysCursor);
                                           break;

                    case JOY_DEFAULTS_ID : JoyPreset(gd,keysKeypad);
                                           GT_SetGadgetAttrs(ourGad[0],window,NULL,GTMX_Active,0,TAG_DONE);
                                           GT_SetGadgetAttrs(ourGad[1],window,NULL,GTMX_Active,0,TAG_DONE);
                                           break;

                    case SER_SAVE_ID     : SerUse(gd);
                                           SaveSettings(gd);
                                           MainPage(gd);
                                           break;

                    case SER_USE_ID      : SerUse(gd);
                    case SER_CANCEL_ID   : MainPage(gd);
                                           break;

                    case MAIN_DOBOOT_ID  : InstallKickTag(gd);
                                           quit = TRUE;
                                           break;

                    case MAIN_DOBOOTNS_ID: gd->gd_Config->bc_StartupSequence = FALSE;
                                           InstallKickTag(gd);
                                           quit = TRUE;
                                           break;

                    case GFX_USE_ID      : GT_GetGadgetAttrs(gd->gd_DisplayTypeGad,window,NULL,GTMX_Active,&gd->gd_Config->bc_Mode,TAG_DONE);
                                           GT_GetGadgetAttrs(gd->gd_ChipTypeGad,window,NULL,GTMX_Active,&gd->gd_Config->bc_Chip,TAG_DONE);

                    case GFX_CANCEL_ID   : MainPage(gd);
                                           break;

                    case DIAG_CONTINUE_ID:
#ifndef NO_DIAGNOSTIC
                                           if (sysCheck)
                                               quit = TRUE;
                                           else
                                               MainPage(gd);
#else
					   quit = TRUE;
#endif
                                           break;

                    case BOOT_USE_ID     : node = (struct BMNode *)gd->gd_Config->bc_Devices.mlh_Head;
                                           while (node->bn_Link.ln_Succ)
                                           {
                                               node->bn_Enabled = node->bn_TempEnabled;
                                               node = (struct BMNode *)node->bn_Link.ln_Succ;
                                           }
                                           gd->gd_Config->bc_BootDevice = (struct BMNode *)((ULONG)gd->gd_BootDev->ln_Name - BNNAMEOFFSET);
                                           Remove(gd->gd_BootDev);
                                           AddHead((struct List *)&gd->gd_BootDevices,gd->gd_BootDev);
                                           GT_GetGadgetAttrs(gd->gd_DisableCaches,window,NULL,GTCB_Checked,&gd->gd_Config->bc_DisableCaches,TAG_DONE);

                    case BOOT_CANCEL_ID  : MainPage(gd);
                                           break;

                    case BOOT_DEVICES_ID : gd->gd_BootDev = FindNum((struct List *)&gd->gd_BootDevices,icode);
                                           break;

                    case BOOT_ACTIVEDEVICES_ID: node = (struct BMNode *)FindNum((struct List *)&gd->gd_Config->bc_Devices,icode);
                                                if (node->bn_TempEnabled)
                                                {
                                                    node->bn_TempEnabled = FALSE;
                                                }
                                                else if (!node->bn_NeverEnable)
                                                {
                                                    node->bn_TempEnabled = TRUE;
                                                }

                                                GT_SetGadgetAttrs(gd->gd_DevicesGad,window,NULL,
                                                                  GTLV_Labels, ~0,
                                                                  TAG_DONE);

                                                state = MSG_BOOT_ENABLED;
                                                if (!node->bn_TempEnabled)
                                                    state = MSG_BOOT_DISABLED;

                                                CopyMem(state,node->bn_Info,strlen(state));

                                                GT_SetGadgetAttrs(gd->gd_DevicesGad,window,NULL,
                                                                  GTLV_Labels, &gd->gd_Config->bc_Devices,
                                                                  TAG_DONE);
                                                break;
                }
            }
        }
    }

#ifdef TEST_VERSION
    CleanupGlobalData(gd);
#endif
}


/*****************************************************************************/


#ifndef NO_DIAGNOSTIC
ULONG SysCheckInit(VOID)
{
struct GlobalData  global;
struct GlobalData *gd;
struct Resident   *res;

    memset(&global,0,sizeof(global));

    gd            = &global;
    SysBase       = (*((struct ExecBase **) 4));
    ExpansionBase = TaggedOpenLibrary(OLTAG_EXPANSION);

    if (ExpansionBase->Flags & EBF_BADMEM)
    {
        /* we don't want to run SysCheck if there is a ROM tag */
        if (res = FindResident(MSG_MAIN_TITLE))
        {
            gd->gd_Config = (struct BMConfig *)((ULONG)res - ROMTAGOFFSET);

            if (gd->gd_Config->bc_SysCheckNode)
            {
                /* remove this so we don't find it again */
                RemoveKickTag(gd);
            }
        }
        else
        {
            InitGlobalData(gd);
            SetRGB4(&screen->ViewPort,0,15,4,4);
            DiagnosticPage(gd);
            EventLoop(gd,TRUE);
            gd->gd_Config->bc_SysCheckNode = TRUE;
            InstallKickTag(gd);
            ColdReboot();
        }
    }

    CloseLibrary(ExpansionBase);

    return(0);
}
#endif


/*****************************************************************************/


ULONG BootMenuInit(VOID)
{
struct GlobalData         global;
struct GlobalData        *gd;
struct BootNode          *bn, *next;
struct DeviceNode        *dn;
struct BMNode            *bnode;
struct Node              *node;
struct FileSysStartupMsg *fssm;
struct DosEnvec          *env;
char                      device[20], pri[30], dosType[5];
UWORD                     len;
UBYTE                     value;
UBYTE                    *ptr;
UWORD                     i;
ULONG                     devices;
ULONG                     bootDevices;
struct BMNode            *devNodes;
struct Node              *bootDevNodes;
BOOLEAN                   mbuttons;
struct Resident          *res;
UWORD                     reg;
struct BMConfig          *config;

    memset(&global,0,sizeof(global));

    gd            = &global;
    SysBase       = (*((struct ExecBase **) 4));

#ifdef CDGS
    if (!ReadGayle())   /* no Gayle chip, so we don't have a computer module */
        return(0);
#endif

    GfxBase       = TaggedOpenLibrary(OLTAG_GRAPHICS);
    ExpansionBase = TaggedOpenLibrary(OLTAG_EXPANSION);
    UtilityBase   = TaggedOpenLibrary(OLTAG_UTILITY);
    mbuttons      = TRUE;

    /* check left mouse button */
    if ((1<<6) & *((char *)0xBFE001))
    {
        mbuttons = FALSE;
    }

    /* set up port to read right mouse button */
    *((UWORD *)0xDFF034) = 0xffff;

    WaitTOF();
    WaitTOF();

    /* check right mouse button: aosmac68k fork, the left (= the Mac's only) button alone opens
     * the menu, so the right one is read but not required */
    reg = *((UWORD *)0xDFF016);
    (void)reg;

    /* if we can find this rom tag, then we've been here before! aosmac68k fork: unless the mouse
     * button is held through the reboot that ended the menu (Boot after Use): then the user asks for
     * the menu again, as a button held at any other reset does; that pass's choices are dropped (the
     * cartridge settings in HWINFO stay) and the menu starts afresh */
    res = FindResident(MSG_MAIN_TITLE);
    if (res && mbuttons)
    {
        gd->gd_Config = (struct BMConfig *)((ULONG)res - ROMTAGOFFSET);
        RemoveKickTag(gd);
        gd->gd_Config = NULL;
        res = NULL;
    }
    if (res)
    {
        gd->gd_Config = config = (struct BMConfig *)((ULONG)res - ROMTAGOFFSET);

        if (config->bc_Chip == BMCHIP_ECS)
        {
            SetChipRev(SETCHIPREV_ECS);
            GfxBase->WantChips = SETCHIPREV_ECS;
        }
        else if (config->bc_Chip == BMCHIP_A)
        {
            SetChipRev(SETCHIPREV_A);
            GfxBase->WantChips = SETCHIPREV_A;
        }

        SetDefaultMonitor(config->bc_Mode == BMMODE_NTSC ? (NTSC_MONITOR_ID >> 16) : (PAL_MONITOR_ID >> 16));

        if (!config->bc_StartupSequence)
            ExpansionBase->Flags |= EBF_DOSFLAG;

        if (config->bc_DisableCaches)
            CacheControl(0,CACRF_EnableI | CACRF_EnableD | CACRF_CopyBack);

        /* enable/disable partitions */
        bn = (struct BootNode *)ExpansionBase->MountList.lh_Head;
        while (next = (struct BootNode *)bn->bn_Node.ln_Succ)
        {
            if (dn = (struct DeviceNode *)bn->bn_DeviceNode)
            {
                sprintf(device,"%b",dn->dn_Name);

                bnode = (struct BMNode *)config->bc_Devices.mlh_Head;
                while (bnode->bn_Link.ln_Succ)
                {
                    if (Stricmp(device,bnode->bn_Name) == 0)
                    {
                        if (bnode->bn_Enabled)
                        {
                            dn->dn_Handler &= (~0x80000000);
                        }
                        else
                        {
                            dn->dn_Handler |= 0x80000000;
                        }

                        /* do the magic needed for the boot partition */
                        if (bnode == config->bc_BootDevice)
                        {
                            Remove((struct Node *)bn);
                            bn->bn_Node.ln_Pri = 127;
                            AddHead(&ExpansionBase->MountList,(struct Node *)bn);
                        }
                        break;
                    }
                    bnode = (struct BMNode *)bnode->bn_Link.ln_Succ;
                }
            }
            bn = next;
        }

        /* remove this so we don't find it again */
        RemoveKickTag(gd);
    }
    else if (mbuttons)   /* if the mouse button is down, put up the GUI */
    {
        puts_("[bootmenu] Early Startup Control (mouse button held)\n");
#ifndef RELEASE
        CapsLog();
#endif
        InitGlobalData(gd);

        devices     = 0;
        bootDevices = 0;
        config      = gd->gd_Config;

        /* count all devices, and also specifically boot devices */
        bn = (struct BootNode *)ExpansionBase->MountList.lh_Head;
        while (bn->bn_Node.ln_Succ)
        {
            if (dn = (struct DeviceNode *)bn->bn_DeviceNode)
            {
                if (bn->bn_Node.ln_Type == NT_BOOTNODE)
                    bootDevices++;
                devices++;
            }
            bn = (struct BootNode *)bn->bn_Node.ln_Succ;
        }

        devNodes     = AllocMem(sizeof(struct BMNode)*devices+8,MEMF_CHIP|MEMF_REVERSE);
        bootDevNodes = AllocMem(sizeof(struct Node)*bootDevices+8,MEMF_CHIP|MEMF_REVERSE);

        config->bc_KickMem.ml_NumEntries = 2;
        config->bc_DevicesMem.me_Addr    = devNodes;
        config->bc_DevicesMem.me_Length  = sizeof(struct BMNode)*devices+8;

        /* skip memory that will be trashed by mem header upon reboot */
        devNodes     = (struct BMNode *)((ULONG)devNodes + 8);
        bootDevNodes = (struct Node *)((ULONG)bootDevNodes + 8);

        devices     = 0;
        bootDevices = 0;

        /* gather all the info on the available devices */
        bn = (struct BootNode *)ExpansionBase->MountList.lh_Head;
        while (bn->bn_Node.ln_Succ)
        {
            if (dn = (struct DeviceNode *)bn->bn_DeviceNode)
            {
                bnode = &devNodes[devices++];

                if (bn->bn_Node.ln_Type == NT_BOOTNODE)
                {
                    node = &bootDevNodes[bootDevices++];
                    node->ln_Name = bnode->bn_Name;
                    AddTail((struct List *)&gd->gd_BootDevices,node);
                    sprintf(pri,"priority %ld",(signed char)bn->bn_Node.ln_Pri);
                }
                else
                {
                    strcpy(pri, "not bootable");
                }

                bnode->bn_Enabled     = (dn->dn_Handler & 0x80000000)?FALSE:TRUE;
                bnode->bn_NeverEnable = !bnode->bn_Enabled;

                fssm = (struct FileSysStartupMsg *)((ULONG)dn->dn_Startup * 4);
                env  = (struct DosEnvec *)((ULONG)fssm->fssm_Environ * 4);
                bnode->bn_Link.ln_Name = bnode->bn_Info;

                i   = 0;
                ptr = (UBYTE *)&env->de_DosType;
                while (i < 4)
                {
                    value = *ptr++;
                    if ((value >= 0x00) && (value <= 0x09))
                        value += '0';
                    else if ((value >= 0x0a) && (value <= 0x1f))
                        value = value - 0x0a + 'a';
                    else if ((value >= 0x80) && (value <= 0x9f))
                        value = value - 0x80 + '@';

                    dosType[i++] = value;
                }

                if (Strnicmp(dosType,"DOS",3) == 0)
                    strcpy(dosType,"ADOS");

                sprintf(device,"%b",fssm->fssm_Device);
                len = strlen(device);
                if ((len > 7) && (Stricmp(&device[len-7],".device") == 0))
                    device[len-7] = 0;

                sprintf(bnode->bn_Name,"%b",dn->dn_Name);
                sprintf(bnode->bn_Info,"         - %-11.11b %-13.13s %4.4s  %s-%ld",dn->dn_Name,pri,dosType,device,fssm->fssm_Unit);
                AddTail((struct List *)&config->bc_Devices,(struct Node *)bnode);
            }
            bn = (struct BootNode *)bn->bn_Node.ln_Succ;
        }
        gd->gd_BootDev = (struct Node *)gd->gd_BootDevices.mlh_Head;
        config->bc_BootDevice = (struct BMNode *)((ULONG)gd->gd_BootDev->ln_Name - BNNAMEOFFSET);

        MainPage(gd);
        EventLoop(gd,FALSE);
        ColdReboot();
    }
#if 0
    else if (!((1<<8) & reg))     /* check middle button */
    {
        ExpansionBase->Flags |= EBF_DOSFLAG;
    }
#endif

    CloseLibrary(GfxBase);
    CloseLibrary(ExpansionBase);
    CloseLibrary(UtilityBase);

    return(0);
}


/*****************************************************************************/


/* aosmac68k: the module's entry, called by the stub (bm_stub.c) at the first byte of the load file
 * (bm_mod.ld puts .text.entry first) with the extension's call table */
__attribute__((section(".text.entry"))) ULONG bm_main(const struct bm_calls *t)
{
    if (t->magic != BMC_MAGIC || t->version < BMC_VERSION)
        return 0;
    bmc = t;
    if (hwxValid() && HWX[5])               /* a number key held at startup: that profile, no menu */
    {
        ULONG n = HWX[5];
        HWX[5] = 0;
        if ((1 << 6) & *((volatile UBYTE *)0xBFE001))  /* unless the mouse button asks for the menu */
            ProfileKey(n);
    }
    return BootMenuInit();
}
