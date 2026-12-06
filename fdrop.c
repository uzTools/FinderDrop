/*
 * fdrop.c — FinderDrop: files, folders and disks dragged out of the
 * Finder onto a program's own window, with or without a Drag Manager.
 *
 * SPDX-License-Identifier: 0BSD
 * Copyright (C) 2026 by the FinderDrop authors (LICENSE).
 *
 * "The host" is the program (desk accessory, control panel or
 * application) that wants files dropped on its window; "the host window"
 * is the window it passed to fdrop_install.
 *
 * Where the system has a Drag Manager (System 7.5, or 7.0 and 7.1 with
 * Apple's extension), the host's handlers are registered with it and the
 * Finder sends.  Elsewhere this library is the sender.  Gestalt('drag')
 * decides; the System version is never used for this.
 *
 * The sender is two trap patches, neither of which takes the mouse: the
 * drag stays the Finder's from press to release.
 *
 *   _FindWindow recognises the Finder's drag of an icon, from inside it.
 *
 *   _GetMouse is answered, for that drag only, while the pointer is over
 *   the host window, so that a release there is a drag the Finder puts
 *   back where it started ("A Finder drag that ends on the host window").
 *
 * The dragged items are read from the Finder's own records of the icons
 * it draws: found by walking its heap block by block, tied to their
 * window or the desktop by the Finder's own handle, and every name
 * checked with the File Manager before it is believed ("The Finder's
 * records").
 *
 * NOTES.md holds the evidence for every constant; PARKED.md holds the
 * System 7 sender that could not be made to work.
 *
 * Rules:
 *
 *   - It is built into code resources, so there are no globals, no
 *     absolute addresses and nothing in .data or .bss.  All state lives
 *     in fdrop.S, addressed PC-relative, which is also the only way a
 *     trap patch can reach it.
 *
 *   - Code called from the patches (fdrop_findwindow_called,
 *     fdrop_getmouse_answer and everything below them) runs in the
 *     middle of the Finder's drag.  It allocates nothing and asks the
 *     File Manager nothing that could put up the disk-switch alert
 *     (volume_online).
 *
 *   - The 68000 faults on a misaligned word or long, so anything read
 *     from the Finder's heap or a trampoline is read byte by byte
 *     (read_long, read_word).
 */

#include <Devices.h>
#include <Dialogs.h>
#include <Errors.h>
#include <Events.h>
#include <Files.h>
#include <MacMemory.h>
#include <Quickdraw.h>
#include <Windows.h>

#include "fdrop.h"

/*
 * Build switches (fdrop.h): FDROP_SYSTEMS_1_1_TO_2_0 (with
 * FDROP_SYSTEMS_2_1_TO_3_2) and FDROP_SYSTEMS_3_3_TO_6_0_8 are the
 * sender's two routes, through the ROM's DragTheRgn and through the
 * Finder's own drag routine; FDROP_DRAG_MANAGER is the receiver.
 * FDROP_SENDER is set if either route is built and covers what both
 * share: the patches, the trampoline, reading the
 * Finder's heap and checking MFS files.
 *
 * Code for a switch that is off is removed by #if, here and in fdrop.S,
 * not left to --gc-sections: an unused static function fails a -Werror
 * build, and a host linked without --gc-sections (the example
 * application) would carry it.
 */

#define kWindowListAddr  0x09D6L        /* WindowList */

/* ------------------------------------------------------------------ */
/* The trap patches                                                    */
/* ------------------------------------------------------------------ */

/*
 * fdrop.S holds the two patches and their state; this section installs
 * and removes them.
 *
 * Safety rests on the lifetime: the patches go in when the host window
 * opens and come out when it closes, so nothing points into this code
 * resource while it is not loaded and locked.  That includes a patch
 * somebody else put on top of ours, which is why the trap table points
 * at a trampoline in the system heap rather than at this resource
 * (patch_install).
 *
 * The patches are stored straight into the trap table, not installed
 * with SetTrapAddress.  They must be live while the Finder runs, and
 * under MultiFinder the host is in another layer: MultiFinder records
 * each layer's SetTrapAddress calls and takes those patches out while the
 * layer is switched out (NOTES.md, "Under MultiFinder a trap patch
 * belongs to the layer that called SetTrapAddress, wherever its code
 * is").  An entry written directly stays in every layer.  The same store
 * is made with or without MultiFinder, so there is one path; the cost is
 * one comparison of A6 in every application's _GetMouse (fdrop.S).
 *
 * The table is identified at run time: a 128K ROM keeps 512 Toolbox
 * entries at 0x0C00, later ROMs 1024 at 0x0E00 (fdrop_trap_table).  If
 * neither or both match there is no sender.
 *
 * The patches are declared as byte arrays rather than functions so that
 * no function pointer is converted to an object pointer, which -pedantic
 * refuses.  C never calls them; it only stores their addresses.
 */
#define kFindWindow   FDROP_TRAP_FINDWINDOW
#define kGetMouse     FDROP_TRAP_GETMOUSE

extern short         FDROP_PATCHES_ON;
extern unsigned char FDROP_FINDWINDOW_PATCH[];
extern unsigned long FDROP_FINDWINDOW_NEXT;
extern unsigned char FDROP_GETMOUSE_PATCH[];
extern unsigned long FDROP_GETMOUSE_NEXT;
extern long          FDROP_TRAP_TABLE;
extern long          FDROP_TRAMPOLINE;
extern unsigned short FDROP_ROM64_FINDWINDOW_WORD;
extern unsigned short FDROP_ROM64_GETMOUSE_WORD;
extern long          FDROP_ROM_DRAGTHERGN;
extern long          FDROP_SYS3_DRAG_WRAPPER;
extern short         FDROP_ROM_DRAG_FOLLOWED;
extern long          FDROP_QUEUE;          /* the host's queue */
extern long          FDROP_ROOM_HOOK;      /* its room hook, or 0 */
extern short         FDROP_QUEUE_CAPACITY; /* entries the queue holds */
extern short         FDROP_QUEUE_DEPTH;    /* entries waiting in it */
extern short         FDROP_REFUSED;        /* a refusal for room, unreported */
extern short         FDROP_OVERFLOW;       /* the sender ran out of room */
extern long          FDROP_HOST_WINDOW;    /* the window drops are kept for */

/* The Finder drag being followed; fdrop.S describes each word. */
extern long          FDROP_DRAG_FRAME;
extern long          FDROP_DRAG_FRAME_RETURN;
extern long          FDROP_DRAG_START;
extern long          FDROP_PRESS_TICKS;
extern long          FDROP_FINDWINDOW_SITE;
extern long          FDROP_OUTLINE_SITE;
extern long          FDROP_LAST_ROUTINE_SITE;
extern short         FDROP_ACTION_ANSWERED;
extern short         FDROP_TARGET_IS_SOURCE;
extern short         FDROP_RELEASED_OVER_HOST;
extern short         FDROP_FINAL_CALL;
extern short         FDROP_DRAG_STATE;
extern short         FDROP_PENDING_COUNT;
extern short         FDROP_PENDING_AT;

/*
 * What the last drag carried and how far it got, for fdrop_diag: a trap
 * patch cannot print, so these words are the only view into a drag.
 */
extern short         FDROP_LAST_DROP_COUNT;
extern short         FDROP_DRAGS_RECOGNISED;
#if FDROP_DIAG
extern short         FDROP_STEP;
#define SET_STEP(v)  (FDROP_STEP = (short)(v))
#else   /* diagnostic only: code that acts on a step gets it returned */
#define SET_STEP(v)  ((void)0)
#endif

/*
 * ---- FDROP_STEP: how far a drag got ----
 *
 * fdrop_diag's word 4 is 100 * FDROP_DRAGS_RECOGNISED + FDROP_STEP: how
 * far the last drag got, or why it was refused.  The values are fixed,
 * because hosts display them and NOTES.md cites them by number.
 *
 * Only FDROP_DIAG builds keep the step.  The one value the code acts on,
 * kStepNoRoom, is returned by resolve_own_drag and resolve_rom_drag, and
 * their caller sets FDROP_OVERFLOW from it.
 */
enum {
    /* The route through the Finder's own drag routine (Finders 5.4 to
       6.1.8): resolve_own_drag and fdrop_findwindow_called. */
    kStepRecognised         = 1,    /* a Finder drag recognised */
    kStepFilesFound         = 4,    /* the files it carries found */
    kStepDropTaken          = 5,    /* released over the host window */
    kStepNothingToHand      = 85,   /* nothing to hand over: a Trash with no
                                       folder behind it, dragged alone */
    kStepOneItemTwice       = 86,   /* one item in two records */
    kStepSelectedElsewhere  = 87,   /* something selected in another window,
                                       or on the desktop */
    kStepNotTakeable        = 88,   /* a selected icon that is not a visible
                                       file or folder where its record says,
                                       nor a disk the File Manager knows by
                                       that name */
    kStepHeapUnwalkable     = 90,   /* the Finder's heap not walkable */
    kStepNotInFinderWindow  = 91,   /* not pressed in a Finder window or on
                                       the desktop */
    kStepFolderUnnamed      = 96,   /* the window's record names no folder */
    kStepNoneSelected       = 97,   /* nothing selected in the window, or on
                                       the desktop, under the press */
    /* 98 ("the pressed icon not selected") is retired: the press is no
       longer compared with an icon now that the selection is the drag
       (NOTES.md, "The selection is the drag, in every view"). */
    kStepNoRoom             = 99,   /* more than the queue has room for
                                       (both routes) */

    /* A file or folder of an MFS volume, on either route (mfs_take_file,
       mfs_take_folder). */
    kStepMfsFileUnknown     = 66,   /* a file the File Manager disagrees on */
    kStepMfsTooDeep         = 69,   /* folders nested deeper than
                                       kMfsFolderDepth */
    kStepNameTooLong        = 70,   /* a name longer than kNameMax */

    /* The route through the ROM's DragTheRgn (Finders 1.1g to 5.3). */
    kStepRomArmed           = 60,   /* a ROM drag being followed */
    kStepRomDeskNoIcon      = 62,   /* a press on the desktop, on no icon */
    kStepRomNotFinderWindow = 63,   /* not pressed in a Finder window */
    kStepRomNothingSelected = 64,   /* nothing selected there */
    kStepRomItemsFound      = 65,   /* its items found */
    kStepRomUnknownIcon     = 67,   /* a selected icon that is none of a file,
                                       a folder, a disk or the Trash */
    kStepRomUnknownDisk     = 68    /* a disk the File Manager does not know */
};

/*
 * FDROP_DRAG_STATE: what the drag being followed carries.
 */
enum {
    kDragUnread   = 0,          /* not looked at yet */
    kDragCarries  = 1,          /* files found and written past the depth */
    kDragRefused  = 2,          /* refused: the Finder keeps the drag */
    kDragNotIcons = 3           /* ROM route: not a drag of Finder icons */
};

/*
 * FDROP_FINAL_CALL: whether the drag's final _GetMouse has been seen.
 */
enum {
    kFinalNotYet   = 0,
    kFinalSeen     = 1,         /* the final call: the button is up */
    kFinalBadShape = 2          /* a call that does not fit the drag's
                                   shape: nothing more is answered */
};

/*
 * ---- FDROP_DIAG_EXTRA: the diagnostic words, FDROP_DIAG builds only ----
 *
 * What a drag saw, returned by fdrop_diag after its eleven fixed words.
 * Indices are fixed for the same reason as the steps; gaps stay unused.
 */
enum {
    /* resolve_own_drag */
    kDiagPressV        = 0,     /* the press, in the coordinates its icon */
    kDiagPressH        = 1,     /*   is drawn in (the window's, or global) */
    kDiagRecords       = 2,     /* Finder records the heap walk found */
    kDiagSelectedHere  = 3,     /* selected records in the container */
    kDiagRefusedName   = 4,     /* at kStepNotTakeable, the refused icon: */
    kDiagRefusedParent = 5,     /*   the first two characters of its name, */
    kDiagRefusedVol    = 6,     /*   its parent, its vRefNum, and the test */
    kDiagRefusedTest   = 7,     /*   it failed (kTake...) */
    kDiagDecision      = 10,    /* when a drag that found files ends: 10 if
                                   the Finder's target was the source
                                   window, +1 if released over the host
                                   window; 11 is a drop taken */
    kDiagAnswered      = 11,    /* _GetMouse calls answered */
    kDiagFolder        = 12,    /* the directory and volume the pressed */
    kDiagVolume        = 13,    /*   icon's files were looked for in */
    kDiagStackRoom     = 16,    /* FDROP_DIAG_STACK's two longs, 2 words each */
    kDiagStackLow      = 18,
    kDiagEnd           = 20,    /* how the drag ended: 1 final _GetMouse
                                   seen, +10 if the button still read as
                                   held, +100 if released over the host
                                   window; or 2, a call that did not fit */
    kDiagOutlineSite   = 21,    /* where the outline's and the final */
    kDiagFinalSite     = 22,    /*   _GetMouse return, from the action proc */
    kDiagCatFlags      = 23,    /* the catalog's fdFlags for the last icon
                                   looked up, or the error */

    /* The Drag Manager receiver.  A drag that does nothing looks the same
       whether the handlers were refused or the Finder never sent one. */
    kDiagTrackInstall  = 24,    /* InstallTrackingHandler: 1 for noErr */
    kDiagRecvInstall   = 25,    /* InstallReceiveHandler: 1 for noErr */
    kDiagTrackCalls    = 26,    /* calls of the tracking handler */
    kDiagRecvCalls     = 27,    /* calls of the receive handler */
    kDiagDragItems     = 28,    /* 1000 + CountDragItems' count, or the error */
    kDiagFlavorSize    = 29,    /* 1000 + the last 'hfs ' flavor's size, or
                                   the error */

    /* is_finder_drag_site: calls returning to the drag routine's exact
       call site that the heap or stack test still turned away, and what
       those tests compared for the last one */
    kDiagSiteNotHeap   = 8,     /* how many the heap test turned away */
    kDiagSiteNotStack  = 9,     /* and the stack test */
    kDiagSiteRet       = 31,    /* its return address, two words */
    kDiagSiteA6        = 33,    /* its A6, two words */
    kDiagSiteZone      = 35,    /* ApplZone then, two words */
    kDiagSiteHeapEnd   = 37,    /* HeapEnd then, shifted right by 4 */
    kDiagSiteStackBase = 38,    /* CurStackBase then, shifted right by 4 */

    kDiagOverWay       = 40,    /* how the pointer was last found over the
                                   host window: 1 by the window list, 2 by
                                   the visible region (host_part) */

    /* is_finder_drag_site: every _FindWindow call, and which test turned
       it away */
    kDiagFwCalls       = 41,
    kDiagFwOdd         = 42,    /* an odd return address or A6 */
    kDiagFwNotHeap     = 43,    /* returning outside the Finder's heap */
    kDiagFwNotStack    = 44,    /* a frame not on the stack */
    kDiagFwNotSite     = 45,    /* not the call site */
    kDiagFwNotProc     = 46,    /* the action procedure not just before it */
    kDiagFwSiteDist    = 47,    /* the last site's distance from its proc */
    kDiagFwA6          = 48,    /* at kDiagFwNotStack: A6 and the two bounds */
    kDiagFwHeapEnd     = 49,    /*   it was tested against, each shifted */
    kDiagFwStackBase   = 50,    /*   right by 4 */
    kDiagFwEntries     = 51,    /* fdrop.S: entries to the _FindWindow patch */
    kDiagGmEntries     = 52,    /* fdrop.S: entries to the _GetMouse patch */

    /* fdrop_install */
    kDiagInstall       = 53,    /* 1 patched, +2 through the 64K ROM's word
                                   table, +4 the ROM's DragTheRgn found; or
                                   8, no Finder to drag from */
    kDiagTrampoline    = 54,    /* the trampoline's address, two words */
    kDiagDragTheRgn    = 56,    /* _DragTheRgn's address, two words */
    kDiagTrampolineSys = 58,    /* 64K ROM: where each heap offered a */
    kDiagTrampolineApp = 59,    /*   trampoline, shifted right by 4 */
    kDiagSites         = 60,    /* fdrop_diag_note_site: four _GetMouse call
                                   sites, three words each, to 71 */

    /* watch_install: a VBL task in the system heap that looks every tick
       whichever layer is current, which code called through the patches
       cannot.  fdrop_diag copies these out of its block. */
    kDiagPresses       = 72,    /* the last four button presses, newest
                                   first, five words each, to 91, counted
                                   while the button was down: ticks with
                                   the Finder current, _GetMouse and
                                   _FindWindow entries, calls returning to
                                   the drag routine's call site, and ticks
                                   the table entries did not lead to the
                                   trampoline */
    kDiagSiteCalls     = 92,    /* every call returning to that call site,
                                   found by its bytes anywhere below BufPtr */
    kDiagWatchAt       = 93,    /* the watch block, two words */
    kDiagWatchBad      = 95,    /* ticks the entries did not lead to the
                                   trampoline */
    kDiagWatchTicks    = 96,    /* ticks watched */
    kDiagWatchFinder   = 97,    /* of them, ticks with the Finder current */
    kDiagWatchFw       = 98,    /* at the last bad tick: _FindWindow's entry, */
    kDiagWatchGm       = 100,   /*   _GetMouse's, */
    kDiagWatchName     = 102    /*   and CurApName's first four bytes; to 103 */
};

#if FDROP_DIAG
extern short         FDROP_DIAG_EXTRA[];
#define kDiagExtraWords  FDROP_DIAG_EXTRA_WORDS
#define DIAG_SET(i, v)   (FDROP_DIAG_EXTRA[(i)] = (short)(v))
#define DIAG_COUNT(i)    (FDROP_DIAG_EXTRA[(i)] = \
                          (short)(FDROP_DIAG_EXTRA[(i)] + 1))
#else
#define DIAG_SET(i, v)   ((void)0)
#define DIAG_COUNT(i)    ((void)0)
#endif

#define TRAP_INDEX(t)   FDROP_TRAP_INDEX(t)

#if FDROP_SENDER      /* to the end of patch_remove */

/*
 * The 64K ROM's trap table is 512 word offsets at 0x0400, not longwords.
 * A ROM entry is (addr - ROM base) / 2, the ROM base being kept at
 * 0x02AE; a RAM entry is (addr - RAM base) / 2 with bit 15 set, the RAM
 * base at 0x02B2.  A longword stored there would overwrite two entries,
 * so addresses are read with _GetTrapAddress ($A146) and entries written
 * as words (rom64_encode_entry).  FDROP_TRAP_TABLE holds kTrapTableIsRom64
 * when this is the table patched.
 */
#define kTrapTableIsRom64  1L         /* odd: never a real table address */
#define kRom64Table        0x0400L
#define kRom64RomBaseAddr  0x02AEL      /* holds the ROM base, 0x400000 */
#define kRom64RamBaseAddr  0x02B2L      /* holds the base of RAM entries */

/* FDROP_ROM_64K: from here to rom64_encode_entry, plus
 * patch_install_rom64 and patch_remove_rom64. */
#if FDROP_ROM_64K
static unsigned long rom64_trap_address(unsigned short trap)
{
    register unsigned short d0 __asm__("d0") = trap;
    register unsigned long  a0 __asm__("a0");

    /* _GetTrapAddress.  D0 is an output as well as an input (an OS trap
       returns its result there), or the compiler could assume it still
       holds `trap`.  D1, D2 and A1 are clobbered: an OS trap may use
       them, and on the 64K ROM it goes through a RAM vector that may be
       patched. */
    __asm__ volatile(".short 0xA146" : "+d"(d0), "=a"(a0) : : "d1", "d2", "a1", "cc");
    return a0;
}

static unsigned short *rom64_table_entry(unsigned short trap)
{
    return (unsigned short *)(kRom64Table + ((long)(trap & 0x1FF) << 1));
}

/*
 * Whether this is the 64K ROM's word-offset table: decode a trap's entry
 * at 0x0400 as the ROM would and compare it with the address the trap
 * reports.  On any other ROM the word decodes to something else.  One
 * entry still pointing into ROM is enough, so three traps are tried, any
 * of which may be patched in RAM by another program or another copy of
 * this library.
 */
static Boolean rom64_entry_in_rom(unsigned short trap)
{
    unsigned long rombase = *(unsigned long *)kRom64RomBaseAddr;
    unsigned long entry = (unsigned long)*rom64_table_entry(trap);

    return (Boolean)((entry << 1) + rombase == rom64_trap_address(trap));
}

static Boolean rom64_table_present(void)
{
    return (Boolean)(rom64_entry_in_rom(kGetMouse)
                     || rom64_entry_in_rom(kFindWindow)
                     || rom64_entry_in_rom(0xA974));        /* _Button */
}

/*
 * A RAM address encoded as a 64K ROM trap table entry: bit 15 set, and
 * the low 15 bits the offset from the RAM base (0x02B2) halved.  Only the
 * 64 KB above the RAM base can be encoded; `*ok` is false for anything
 * else.
 */
static unsigned short rom64_encode_entry(unsigned long addr, Boolean *ok)
{
    unsigned long base = *(unsigned long *)kRom64RamBaseAddr;
    unsigned long off = addr - base;

    *ok = (Boolean)(addr >= base && off < 0x10000UL && (off & 1UL) == 0UL);
    return (unsigned short)(0x8000U | (unsigned short)((off >> 1) & 0x7FFFUL));
}
#endif  /* FDROP_ROM_64K */

/*
 * ---- The trampoline ----
 *
 * A block of two jmp.l instructions, _FindWindow's then _GetMouse's.  The
 * trap table points at it rather than at the patches.  On the 64K ROM it
 * is needed for reach (patch_install_rom64); on later ROMs it lets the patch be
 * removed safely when something else patched the same trap after us.
 *
 * That later patch has saved our address as the one it chains to, and
 * may outlive this code resource: another host of this library (each
 * copy has its own state, so the already-installed check cannot see it)
 * or any program patching either trap.  Writing our saved address back
 * into the table would cut it off and its next call would land in freed
 * memory.  So on removal:
 *
 *   - an entry that still points at our block is put back as it was;
 *
 *   - otherwise the block's jumps are pointed at what we replaced and the
 *     block stays in the chain as a pass-through, which the next copy to
 *     install reuses (trampoline_reusable).
 *
 * The block is in the system heap so it outlives the host's application
 * heap.  On the 64K ROM it may have to come from the application heap
 * for reach; a pass-through left there lasts only until the next launch
 * reuses the heap.  That case is not handled.
 */
#if FDROP_ROM_PLUS_AND_LATER
#define kTrampolineBytes     32     /* two jmp.l, then the fields below */
#elif FDROP_PATCH_FINDWINDOW
#define kTrampolineBytes     12     /* two jmp.l; nothing reuses it */
#else
#define kTrampolineBytes     6      /* _GetMouse's jmp.l alone */
#endif
#if FDROP_PATCH_FINDWINDOW
#define kTrampolineGetMouse  6      /* _GetMouse's jump, after _FindWindow's */
#else
#define kTrampolineGetMouse  0
#endif
#define kTrampolineSignature  0x46447432L  /* 'FDt2'.  'FDtr' blocks had no
                                              host window field, so a copy
                                              that writes none must not
                                              reuse an 'FDt2' block */
#define kTrampolineSignatureAt       12  /* where it keeps the signature, */
#define kTrampolineSelfAt            16  /* its own address, */
#define kTrampolineFindWindowNextAt  20  /* where _FindWindow's jump chains, */
#define kTrampolineGetMouseNextAt    24  /* where _GetMouse's jump chains, */
#define kTrampolineHostWindowAt      28  /* and the copy's host window, 0 for
                                            none, which other copies read
                                            (other_copy_content_at) */
#define kTrapHWPriv      0xA198     /* an OS trap: cache control */
#define kTrapUnimpl      0xA89F     /* _Unimplemented */
#define kTrapOSDispatch  0xA88F     /* implemented only under MultiFinder */
#define kTrapDragTheRgn  0xA926

static void  write_long(unsigned char *p, long v);     /* below */
static short read_word(const unsigned char *p);        /* below */
static long  read_long(const unsigned char *p);        /* below */

#if FDROP_ROM_64K || FDROP_ROM_PLUS_AND_LATER       /* a sender for some ROM */
static void trampoline_write_jump(unsigned char *at, unsigned long to)
{
    at[0] = 0x4E;                       /* jmp.l to */
    at[1] = 0xF9;
    write_long(at + 2, (long)to);
}
#endif

/*
 * FDROP_ROM_PLUS_AND_LATER: the cache flush, trampoline reuse,
 * patch_install_table and patch_remove_table.  The 64K ROM has no
 * longword trap table, no MultiFinder, no second copy and no cache.
 */
#if FDROP_ROM_PLUS_AND_LATER
/*
 * The trampoline is code written as data: a 68040's copyback data cache
 * may still hold it, and the instruction cache what was there before.  So
 * flush both, with _HWPriv 3 then 1, where that trap exists.
 *
 * Without _HWPriv: a Macintosh II below System 6.0.5 is covered because
 * its ROM's _GetTrapAddress, which the probe calls, flushes the
 * instruction cache.  An accelerated 68000 machine below 6.0.5 is not
 * (NOTES.md, "A machine without `_HWPriv` can still have a cache").
 */
static void flush_caches(void)
{
    if (GetOSTrapAddress(kTrapHWPriv) != GetToolTrapAddress(kTrapUnimpl)) {
        HWPriv(3L, 0L);                 /* FlushDataCache */
        HWPriv(1L, 0L);                 /* FlushInstructionCache */
    }
}
#endif  /* FDROP_ROM_PLUS_AND_LATER */

/*
 * ---- Reusing a trampoline ----
 *
 * Under MultiFinder a block is never freed (patch_remove), so opening and
 * closing a host window fifty times would leave fifty blocks.  Instead
 * each block is marked, and fdrop_install looks for one to reuse.  The
 * search starts at the trap table's _GetMouse entry and follows the chain
 * through blocks of ours to the first pass-through (a block whose jumps
 * lead where its chain does).  Re-aiming that block inserts this copy at
 * a point the chain already runs through, so every link below still ends
 * where it did: nothing is skipped and nothing loops.
 *
 * A block in use by another copy is passed over.  A block is believed to
 * be ours only if it is in the system heap with both jumps, the signature
 * and its own address in place.
 *
 * Layout: +0 jmp.l, +6 jmp.l, +12 'FDt2', +16 the block's own address,
 * +20 and +24 what its _FindWindow and _GetMouse jumps chain to, +28 the
 * host window.
 */
#if FDROP_ROM_PLUS_AND_LATER
static void trampoline_mark(unsigned char *b, unsigned long fwNext,
                            unsigned long gmNext)
{
    write_long(b + kTrampolineSignatureAt, kTrampolineSignature);
    write_long(b + kTrampolineSelfAt, (long)b);
    write_long(b + kTrampolineFindWindowNextAt, (long)fwNext);
    write_long(b + kTrampolineGetMouseNextAt, (long)gmNext);
}
#endif

#if FDROP_ROM_PLUS_AND_LATER
/* The block of ours whose _GetMouse jump is at `getMouseJump`, or 0. */
static unsigned char *trampoline_at(unsigned long getMouseJump)
{
    Zone          *sysZone = *(Zone **)0x02A6L;     /* SysZone */
    unsigned long  lo = (unsigned long)&sysZone->heapData;
    unsigned long  hi = (unsigned long)sysZone->bkLim;
    unsigned char *block;

    if ((getMouseJump & 1UL) != 0UL || getMouseJump < lo + 6UL
        || getMouseJump - 6UL + kTrampolineBytes > hi)
        return 0;
    block = (unsigned char *)(getMouseJump - 6UL);
    if (read_word(block) != 0x4EF9                  /* jmp.l */
        || read_word(block + 6) != 0x4EF9
        || read_long(block + kTrampolineSignatureAt) != kTrampolineSignature
        || read_long(block + kTrampolineSelfAt) != (long)block)
        return 0;
    return block;
}

/* Whether both jumps (operands at +2 and +8) lead where the block's
   chain does: a pass-through. */
static Boolean trampoline_passes_through(const unsigned char *block)
{
    return (Boolean)(read_long(block + 2)
                         == read_long(block + kTrampolineFindWindowNextAt)
                     && read_long(block + 8)
                         == read_long(block + kTrampolineGetMouseNextAt));
}

/* The first pass-through of ours down _GetMouse's chain, or 0. */
static unsigned char *trampoline_reusable(unsigned long getMouseJump)
{
    short k;

    for (k = 0; k < 16; k++) {          /* a chain is a handful at most */
        unsigned char *block = trampoline_at(getMouseJump);

        if (block == 0)
            return 0;
        if (trampoline_passes_through(block))
            return block;
        getMouseJump =
            (unsigned long)read_long(block + kTrampolineGetMouseNextAt);
    }
    return 0;
}
#endif  /* FDROP_ROM_PLUS_AND_LATER */

/*
 * ---- The diagnostic watch (FDROP_DIAG) ----
 *
 * A VBL task in the system heap that checks the trap table every tick,
 * whichever layer is current.  Its block is a VBLTask, the fields fdrop.h
 * lays out (FDROP_WATCH_...), then the task's code copied from fdrop.S
 * (FDROP_WATCH_TASK), which describes what it does each tick.  CurApName
 * at a tick is whoever has the processor, which under MultiFinder is as
 * often a background application as the Finder.
 */
#if FDROP_SENDER && FDROP_DIAG && FDROP_ROM_PLUS_AND_LATER
extern unsigned char FDROP_WATCH_TASK[], FDROP_WATCH_TASK_END[];

static unsigned char *watch_block(void)
{
    return (unsigned char *)
        (((long)(unsigned short)FDROP_DIAG_EXTRA[kDiagWatchAt] << 16)
         | (long)(unsigned short)FDROP_DIAG_EXTRA[kDiagWatchAt + 1]);
}

static void watch_install(unsigned long *table, unsigned char *trampoline)
{
    unsigned char  *b;
    VBLTask        *v;
    long            n = FDROP_WATCH_TASK_END - FDROP_WATCH_TASK, i;

    if (watch_block() != 0)
        return;
    b = (unsigned char *)NewPtrSysClear(FDROP_WATCH_CODE + n);
    if (b == 0)
        return;
    write_long(b + FDROP_WATCH_FINDWINDOW_ENTRY,
               (long)&table[TRAP_INDEX(kFindWindow)]);
    write_long(b + FDROP_WATCH_GETMOUSE_ENTRY,
               (long)&table[TRAP_INDEX(kGetMouse)]);
    write_long(b + FDROP_WATCH_FINDWINDOW_WANT, (long)trampoline);
    write_long(b + FDROP_WATCH_GETMOUSE_WANT, (long)trampoline + 6L);
    write_long(b + FDROP_WATCH_DIAG_AT, (long)FDROP_DIAG_EXTRA);
    for (i = 0; i < n; i++)
        b[FDROP_WATCH_CODE + i] = FDROP_WATCH_TASK[i];
    flush_caches();
    v = (VBLTask *)b;
    v->qType = vType;
    v->vblAddr = (ProcPtr)(b + FDROP_WATCH_CODE);
    v->vblCount = 1;
    v->vblPhase = 0;
    if (VInstall(v) != noErr) {
        DisposePtr((Ptr)b);
        return;
    }
    DIAG_SET(kDiagWatchAt, (short)((long)b >> 16));
    DIAG_SET(kDiagWatchAt + 1, (short)(long)b);
}

static void watch_remove(void)
{
    unsigned char *b = watch_block();

    if (b == 0)
        return;
    (void)VRemove((VBLTaskPtr)b);
    DisposePtr((Ptr)b);
    DIAG_SET(kDiagWatchAt, 0);
    DIAG_SET(kDiagWatchAt + 1, 0);
}
#else
#define watch_install(table, trampoline) ((void)0)
#define watch_remove()                   ((void)0)
#endif

#if FDROP_ROM_64K
/*
 * `trampoline` if both of its jumps can be encoded in the 64K ROM's word
 * table; otherwise it is disposed of (if not 0) and 0 is returned.
 */
static unsigned char *rom64_reachable(unsigned char *trampoline)
{
    Boolean getMouseFits;
#if FDROP_PATCH_FINDWINDOW
    Boolean findWindowFits;

    (void)rom64_encode_entry((unsigned long)trampoline, &findWindowFits);
#endif
    (void)rom64_encode_entry(
        (unsigned long)(trampoline + kTrampolineGetMouse), &getMouseFits);
#if FDROP_PATCH_FINDWINDOW
    if (trampoline != 0 && (!findWindowFits || !getMouseFits)) {
#else
    if (trampoline != 0 && !getMouseFits) {
#endif
        DisposePtr((Ptr)trampoline);
        return 0;
    }
    return trampoline;
}

/*
 * Install on the 64K ROM.  A patched entry in its word table is a 16-bit
 * offset from a low RAM base, 64 KB of reach, and the code resource loads
 * far above that, so the entry points at a trampoline allocated low
 * enough to encode.  The old table words are saved and restored as they
 * are.  _SetTrapAddress is not used: only the table layout is relied on,
 * not the ROM's encoder.
 */
static void patch_install_rom64(void)
{
    unsigned char  *trampoline;
    unsigned short *getMouseEntry;
    unsigned short  getMouseWord;
    Boolean         fits;
#if FDROP_PATCH_FINDWINDOW
    unsigned short *findWindowEntry;
    unsigned short  findWindowWord;
#endif

    if (!rom64_table_present())
        return;
    /*
     * The trampoline must be within the 64 KB the entry can reach.
     * Neither heap promises that, so try the system heap, then the
     * application heap.  If neither fits, install nothing rather than
     * patch a trap to a wild address.
     */
    trampoline = (unsigned char *)NewPtrSys(kTrampolineBytes);
    DIAG_SET(kDiagTrampolineSys, (short)((long)trampoline >> 4));
    trampoline = rom64_reachable(trampoline);
    if (trampoline == 0) {
        trampoline = (unsigned char *)NewPtr(kTrampolineBytes);
        DIAG_SET(kDiagTrampolineApp, (short)((long)trampoline >> 4));
        trampoline = rom64_reachable(trampoline);
    }
    if (trampoline == 0)
        return;                         /* out of the 64 KB reach: refuse */
#if FDROP_PATCH_FINDWINDOW
    findWindowWord = rom64_encode_entry((unsigned long)trampoline, &fits);
#endif
    getMouseWord = rom64_encode_entry(
        (unsigned long)(trampoline + kTrampolineGetMouse), &fits);
#if FDROP_PATCH_FINDWINDOW
    trampoline_write_jump(trampoline, (unsigned long)FDROP_FINDWINDOW_PATCH);
#endif
    trampoline_write_jump(trampoline + kTrampolineGetMouse,
                          (unsigned long)FDROP_GETMOUSE_PATCH);
#if FDROP_ROM_PLUS_AND_LATER  /* only the later ROMs' path reuses a block */
    trampoline_mark(trampoline, rom64_trap_address(kFindWindow),
                    rom64_trap_address(kGetMouse));
#endif

    FDROP_DRAG_FRAME = 0;
    FDROP_PENDING_COUNT = 0;
#if FDROP_PATCH_FINDWINDOW
    findWindowEntry = rom64_table_entry(kFindWindow);
#endif
    getMouseEntry = rom64_table_entry(kGetMouse);
    /* The patches chain to the old handlers by address, so the ..._NEXT
     * words hold decoded addresses; the raw table words, which
     * patch_remove_rom64 puts back, are kept separately. */
#if FDROP_PATCH_FINDWINDOW
    FDROP_FINDWINDOW_NEXT = rom64_trap_address(kFindWindow);
#endif
    FDROP_GETMOUSE_NEXT = rom64_trap_address(kGetMouse);
#if FDROP_PATCH_FINDWINDOW
    FDROP_ROM64_FINDWINDOW_WORD = *findWindowEntry;
#endif
    FDROP_ROM64_GETMOUSE_WORD = *getMouseEntry;
    FDROP_TRAMPOLINE = (long)trampoline;
#if FDROP_PATCH_FINDWINDOW
    *findWindowEntry = findWindowWord;
#endif
    *getMouseEntry = getMouseWord;
#if FDROP_ROM_PLUS_AND_LATER  /* say which table, if this build knows two */
    FDROP_TRAP_TABLE = kTrapTableIsRom64;
#endif
    FDROP_PATCHES_ON = 1;
}
#endif  /* FDROP_ROM_64K */

#if FDROP_ROM_PLUS_AND_LATER
/*
 * Install into the longword trap table `table`: reuse a pass-through
 * trampoline already in the chain if there is one (trampoline_reusable),
 * otherwise make one in the system heap, mark it, flush the caches and
 * point both table entries at it.
 */
static void patch_install_table(unsigned long *table)
{
    unsigned char *trampoline;

    FDROP_DRAG_FRAME = 0;               /* no Finder drag followed yet */
    FDROP_PENDING_COUNT = 0;
    FDROP_TRAP_TABLE = (long)table;
    trampoline = trampoline_reusable(table[TRAP_INDEX(kGetMouse)]);
    if (trampoline != 0) {
        /* A pass-through already in the chain: aim its jumps at this
         * copy, which chains on to where the block led. */
        FDROP_FINDWINDOW_NEXT = (unsigned long)
            read_long(trampoline + kTrampolineFindWindowNextAt);
        FDROP_GETMOUSE_NEXT = (unsigned long)
            read_long(trampoline + kTrampolineGetMouseNextAt);
        trampoline_write_jump(trampoline,
                              (unsigned long)FDROP_FINDWINDOW_PATCH);
        trampoline_write_jump(trampoline + 6,
                              (unsigned long)FDROP_GETMOUSE_PATCH);
        write_long(trampoline + kTrampolineHostWindowAt, FDROP_HOST_WINDOW);
        flush_caches();
        FDROP_TRAMPOLINE = (long)trampoline;
        FDROP_PATCHES_ON = 1;
        watch_install(table, trampoline);
        return;
    }
    trampoline = (unsigned char *)NewPtrSys(kTrampolineBytes);
    if (trampoline == 0) {
        FDROP_TRAP_TABLE = 0;
        return;                         /* no block: no sender */
    }
    FDROP_FINDWINDOW_NEXT = table[TRAP_INDEX(kFindWindow)];
    FDROP_GETMOUSE_NEXT = table[TRAP_INDEX(kGetMouse)];
    trampoline_write_jump(trampoline, (unsigned long)FDROP_FINDWINDOW_PATCH);
    trampoline_write_jump(trampoline + 6, (unsigned long)FDROP_GETMOUSE_PATCH);
    trampoline_mark(trampoline, FDROP_FINDWINDOW_NEXT, FDROP_GETMOUSE_NEXT);
    write_long(trampoline + kTrampolineHostWindowAt, FDROP_HOST_WINDOW);
    flush_caches();
    FDROP_TRAMPOLINE = (long)trampoline;
    table[TRAP_INDEX(kFindWindow)] = (unsigned long)trampoline;
    table[TRAP_INDEX(kGetMouse)] = (unsigned long)(trampoline + 6);
    FDROP_PATCHES_ON = 1;
    watch_install(table, trampoline);
}
#endif  /* FDROP_ROM_PLUS_AND_LATER */

/*
 * Install the two patches, unless this copy already has.  A longword trap
 * table the machine identifies (fdrop_trap_table) is patched by
 * patch_install_table; with none, it is the 64K ROM's word table
 * (patch_install_rom64), or a table this build does not know and nothing
 * is installed.  FDROP_PATCHES_ON is set last, once the patches can run.
 */
static void patch_install(void)
{
#if FDROP_ROM_PLUS_AND_LATER
    unsigned long *table;
#endif

#if FDROP_PATCH_FINDWINDOW
    if (FDROP_FINDWINDOW_NEXT != 0UL)   /* already on: do not chain twice */
#else
    if (FDROP_GETMOUSE_NEXT != 0UL)     /* already on: do not chain twice */
#endif
        return;
#if FDROP_ROM_PLUS_AND_LATER
    table = fdrop_trap_table();
    if (table != 0) {
        patch_install_table(table);
        return;
    }
#endif
#if FDROP_ROM_64K
    patch_install_rom64();
#endif
}

/*
 * Removal first makes the block a pass-through, both jumps leading to
 * what they replaced, so nothing in it leads into this code resource once
 * it is gone.  The block is taken out of the table and freed only if the
 * table still points at it and the table shows every patch.
 *
 * Under MultiFinder it does not: MultiFinder takes a layer's
 * SetTrapAddress patches out of the table while that layer is switched
 * out, so a patch put on top of ours from another layer is invisible here
 * and comes back later, still chaining to this block.  So under
 * MultiFinder the block always stays, for the next copy to reuse, and a
 * session holds as many blocks as copies were ever open at once.
 */
#if FDROP_ROM_PLUS_AND_LATER
static Boolean multifinder_running(void)
{
    unsigned long *table = fdrop_trap_table();

    return (Boolean)(table != 0 && table[TRAP_INDEX(kTrapOSDispatch)]
                              != table[TRAP_INDEX(kTrapUnimpl)]);
}
#endif  /* FDROP_ROM_PLUS_AND_LATER */

#if FDROP_ROM_64K
/*
 * Take the patches out of the 64K ROM's table.  There is no MultiFinder
 * on this ROM, so the table shows every patch.  An entry that is still
 * ours is put back; if either is not, both jumps are pointed back at what
 * they replaced and the block must stay, as a pass-through: returns true.
 */
static Boolean patch_remove_rom64(unsigned char *trampoline)
{
#if FDROP_PATCH_FINDWINDOW
    unsigned short *findWindowEntry = rom64_table_entry(kFindWindow);
#endif
    unsigned short *getMouseEntry = rom64_table_entry(kGetMouse);
    Boolean         ok, kept = false;

#if FDROP_PATCH_FINDWINDOW
    if (*findWindowEntry
        == rom64_encode_entry((unsigned long)trampoline, &ok))
        *findWindowEntry = FDROP_ROM64_FINDWINDOW_WORD;
    else
        kept = true;
#endif
    if (*getMouseEntry == rom64_encode_entry(
            (unsigned long)(trampoline + kTrampolineGetMouse), &ok))
        *getMouseEntry = FDROP_ROM64_GETMOUSE_WORD;
    else
        kept = true;
    if (kept) {
#if FDROP_PATCH_FINDWINDOW
        trampoline_write_jump(trampoline, FDROP_FINDWINDOW_NEXT);
#endif
        trampoline_write_jump(trampoline + kTrampolineGetMouse,
                              FDROP_GETMOUSE_NEXT);
    }
    return kept;
}
#endif  /* FDROP_ROM_64K */

#if FDROP_ROM_PLUS_AND_LATER
/*
 * Take the patches out of the longword table `table`.  The block is made
 * a pass-through first.  Then, only without MultiFinder and with both
 * entries still pointing at it, the table is put back and false returned
 * so the block is freed.  Otherwise it returns true: the block stays in
 * the chain for the next copy to reuse (trampoline_reusable).
 */
static Boolean patch_remove_table(unsigned long *table,
                                  unsigned char *trampoline)
{
    Boolean kept;

    trampoline_write_jump(trampoline, FDROP_FINDWINDOW_NEXT);
    trampoline_write_jump(trampoline + 6, FDROP_GETMOUSE_NEXT);
    write_long(trampoline + kTrampolineHostWindowAt, 0L);
    flush_caches();
    kept = (Boolean)(multifinder_running()
            || table[TRAP_INDEX(kFindWindow)] != (unsigned long)trampoline
            || table[TRAP_INDEX(kGetMouse)]
                   != (unsigned long)(trampoline + 6));
    if (!kept) {
        table[TRAP_INDEX(kFindWindow)] = FDROP_FINDWINDOW_NEXT;
        table[TRAP_INDEX(kGetMouse)] = FDROP_GETMOUSE_NEXT;
    }
    return kept;
}
#endif  /* FDROP_ROM_PLUS_AND_LATER */

/* Whether the patches went into the 64K ROM's word table. */
#if FDROP_ROM_64K && FDROP_ROM_PLUS_AND_LATER
#define PATCHED_ROM64()  (FDROP_TRAP_TABLE == kTrapTableIsRom64)
#elif FDROP_ROM_64K
#define PATCHED_ROM64()  1
#endif

/*
 * Take the patches out of whichever table they went into.  Returns true
 * if the trampoline must stay in place as a pass-through.
 */
static Boolean patch_remove_from_table(unsigned char *trampoline)
{
#if FDROP_ROM_64K
    if (PATCHED_ROM64())
        return patch_remove_rom64(trampoline);
#endif
#if FDROP_ROM_PLUS_AND_LATER
    if (FDROP_TRAP_TABLE != 0)
        return patch_remove_table((unsigned long *)FDROP_TRAP_TABLE,
                                  trampoline);
#endif
    (void)trampoline;                   /* built for no ROM: nothing in */
    return false;
}

static void patch_remove(void)
{
    unsigned char *trampoline = (unsigned char *)FDROP_TRAMPOLINE;
    Boolean        kept = false;

    FDROP_PATCHES_ON = 0;
    watch_remove();
#if FDROP_SYSTEMS_1_1_TO_2_0
    FDROP_ROM_DRAGTHERGN = 0L;
#if FDROP_ROM_PLUS_AND_LATER && FDROP_SYSTEMS_2_1_TO_3_2
    FDROP_SYS3_DRAG_WRAPPER = 0L;
#endif
    FDROP_ROM_DRAG_FOLLOWED = 0;
#endif
    if (trampoline != 0)
        kept = patch_remove_from_table(trampoline);
    /* Removal runs in the host's own context, so DisposePtr is safe. */
    if (trampoline != 0 && !kept)
        DisposePtr((Ptr)trampoline);
    FDROP_TRAMPOLINE = 0L;
#if FDROP_PATCH_FINDWINDOW
    FDROP_FINDWINDOW_NEXT = 0UL;
#endif
    FDROP_GETMOUSE_NEXT = 0UL;
#if FDROP_ROM_PLUS_AND_LATER
    FDROP_TRAP_TABLE = 0;
#endif
    FDROP_DRAG_FRAME = 0;
    FDROP_PENDING_COUNT = 0;
}
#endif  /* FDROP_SENDER */

/*
 * FDROP_DIAG_STACK (needs FDROP_DIAG): how close the sender comes to the
 * Finder's heap.  The sender runs on the Finder's stack, mid-drag, which
 * a host's probe of its own stack cannot see.
 *
 * Two numbers, each a long in two words, 0 meaning "not yet taken":
 *
 *   kDiagStackRoom  the room left when a drag first reaches the host
 *                   window and its files are looked for.
 *
 *   kDiagStackLow   the low-water mark: the least room left between this
 *                   code and the heap across every drag of the session.
 *                   This is the number that matters.
 *
 * The room is measured at the deepest frames rather than by painting the
 * stack, since interrupts land on this stack throughout a drag.  The
 * probe's own frame is below the one it reports on, so the figure errs
 * on the safe side.
 */
#if FDROP_DIAG_STACK && FDROP_DIAG && FDROP_SENDER
#define kDiagStackRoomHi  kDiagStackRoom
#define kDiagStackRoomLo  (kDiagStackRoom + 1)
#define kDiagStackLowHi   kDiagStackLow
#define kDiagStackLowLo   (kDiagStackLow + 1)

static long stack_room(void)
{
    char here;

    return (long)&here - (long)LMGetHeapEnd();
}

/* The room there was when this drag reached the host window. */
static void stack_note_room(void)
{
    long room = stack_room();

    DIAG_SET(kDiagStackRoomHi, (short)((room >> 16) & 0xFFFFL));
    DIAG_SET(kDiagStackRoomLo, (short)(room & 0xFFFFL));
}

/* The least room there has ever been.  Called from the deepest frame
   on the path. */
static void stack_note_low(void)
{
    long room = stack_room();
    long seen =
        ((long)(unsigned short)FDROP_DIAG_EXTRA[kDiagStackLowHi] << 16)
        | (long)(unsigned short)FDROP_DIAG_EXTRA[kDiagStackLowLo];

    if (seen != 0 && room >= seen)
        return;
    DIAG_SET(kDiagStackLowHi, (short)((room >> 16) & 0xFFFFL));
    DIAG_SET(kDiagStackLowLo, (short)(room & 0xFFFFL));
}
#else
#define stack_note_room()  ((void)0)
#define stack_note_low()   ((void)0)
#endif

/* A big-endian long read and written byte by byte: the 68000 faults on
   a misaligned long, and these addresses may be odd. */
static long read_long(const unsigned char *p)
{
    return ((long)p[0] << 24) | ((long)p[1] << 16)
           | ((long)p[2] << 8) | (long)p[3];
}

#if FDROP_SENDER || FDROP_DRAG_MANAGER    /* nothing else writes an entry */
static void write_long(unsigned char *p, long v)
{
    p[0] = (unsigned char)((v >> 24) & 0xFF);
    p[1] = (unsigned char)((v >> 16) & 0xFF);
    p[2] = (unsigned char)((v >> 8) & 0xFF);
    p[3] = (unsigned char)(v & 0xFF);
}
#endif

/* ------------------------------------------------------------------ */
/* The Finder's records                                                */
/* ------------------------------------------------------------------ */

/*
 * Every icon a Finder draws (file, folder, disk or Trash, in a window or
 * on the desktop) is a relocatable block of its own in the Finder's
 * application heap.  For Finders 5.4 to 6.1.8 (NOTES.md, "Every icon a
 * Finder draws is a heap block of its own, and the block's size says
 * so"), the item's name, a Pascal string, starts kRecName bytes into the
 * block's data, and the block's logical size is exactly kRecName + 1 +
 * the name's length.  A block is taken for a record by its size and
 * header, never because some bytes look like one.
 *
 * Fields at fixed offsets from the name:
 *
 *   kRecPosition   where the icon is drawn, v then h: in its window's
 *                  coordinates, or global for an icon on the desktop
 *   kRecContainer  the handle of the record it is drawn in: the folder or
 *                  disk whose window it is in (that window's refCon), or
 *                  the desktop's record
 *   kRecSelected   the selected flag, bit kSelectedBit
 *   kRecVolume     the vRefNum of its volume (0 for the Trash)
 *   kRecFlags      its fdFlags, with fOnDesk set on the desktop
 *   kRecParent     its directory: 1 for a disk, 0 for the Trash, and 0
 *                  for everything on an MFS volume, disk included
 *
 * Finder 5.1's record (the ROM route's) is the same with the name four
 * bytes further in, so fields read by both routes are at one offset from
 * the start of the block's data, as they are in Finder 1.1g's except for
 * the file number (NOTES.md, "Finders 5.4 to 6.1.8 take a drop from an
 * MFS volume"):
 *
 *   kItemKind       what the icon is: 0 a file, kKindDisk, kKindFolder
 *                   (the desktop's own record too) or kKindTrash
 *   kItemContainer  the container's handle (kRecContainer)
 *   kItemVolume     the vRefNum (kRecVolume)
 *   kItemFileNum    an MFS file number or an HFS file's catalog node ID
 *                   (kItemFileNum11 in Finder 1.1g's record)
 *
 * The name is at kRecName, at kName51 in the record of Finders 5.0 to
 * 5.3, and at kName11 in Finder 1.1g's.
 *
 * The heap is walked block by block by each block's own size, as the
 * Memory Manager does in a 24-bit heap, which every machine the sender
 * runs on has.  A size that does not lead to the next block, or runs past
 * the zone's end, stops the walk and refuses the drag.
 */
#define kRecName        98      /* the name, from the start of the data */
#define kRecPosition    (-96)
#define kRecContainer   (-84)
#define kRecSelected    (-77)
#define kSelectedBit    0x02
#define kRecVolume      (-64)
#define kRecFlags       (-60)
#define kRecParent      (-12)
#define kFlagOnDesk     0x0001  /* fOnDesk, in kRecFlags */
#define kRootDirID      2L
#define kRootParID      1L      /* the root's parent: what names a volume */
#define kSigHFS         0x4244  /* 'BD', an HFS volume */
#define kSigMFS         0xD2D7  /* an MFS volume */

#define kItemKind       0x00
#define kKindDisk       4
#define kKindFolder     8
#define kKindTrash      12
#define kItemContainer  0x0E
#define kItemVolume     0x22
#define kItemFileNum    0x3C
#define kItemFileNum11  0x38
#define kName11         0x3E    /* the name in Finder 1.1g's record */
#define kName51         0x5E    /* and in Finder 5.0 to 5.3's */
#define kMfsFolderDepth 32      /* MFS folders within folders, at most */

/* Where a record whose name is at `nameAt` keeps its file number.  Each
   build distinguishes only the layouts it reads. */
#if !FDROP_SYSTEMS_1_1_TO_2_0
#define ITEM_FILE_NUM(nameAt)  kItemFileNum
#elif !FDROP_SYSTEMS_3_3_TO_6_0_8 && !FDROP_SYSTEMS_2_1_TO_3_2
#define ITEM_FILE_NUM(nameAt)  kItemFileNum11
#else
#define ITEM_FILE_NUM(nameAt)  \
    ((nameAt) == kName11 ? kItemFileNum11 : kItemFileNum)
#endif

/*
 * From here to the queue: reading the Finder's heap (ApplZone, $02AA,
 * while the Finder runs) and asking the File Manager about what is found
 * there.  Only the sender does this.
 */
#if FDROP_SENDER
static const unsigned char *finder_zone(void)
{
    return (const unsigned char *)(*(Zone **)0x02AAL);
}

static const unsigned char *finder_zone_end(void)
{
    return (const unsigned char *)((*(Zone **)0x02AAL)->bkLim);
}

/* The zone's first block, just past its header. */
static const unsigned char *finder_first_block(void)
{
    return (const unsigned char *)&(*(Zone **)0x02AAL)->heapData;
}

static short read_word(const unsigned char *p)
{
    return (short)(((unsigned short)p[0] << 8) | p[1]);
}

/*
 * The next relocatable block at or after `*at`: returns its data and
 * sets its logical size and handle, or returns 0 at the end.  `*at`
 * starts as finder_first_block() and is set to 0 if the heap cannot be
 * walked to its end, which the caller must treat as a refusal.  Both
 * routes use this walk.
 *
 * A block header is a tag byte (top two bits the kind, 10 for
 * relocatable; low four the size correction), a 24-bit physical size,
 * and for a relocatable block its handle as an offset from the zone.
 */
static const unsigned char *next_handle_block(const unsigned char **at,
                                              long *handle, long *logical)
{
    const unsigned char *p = *at;
    const unsigned char *end = finder_zone_end();

    while (p != end) {
        long size;
        unsigned char tag;

        if (p + 8 > end) {
            *at = 0;
            return 0;
        }
        tag  = p[0];
        size = read_long(p) & 0x00FFFFFFL;
        if (size < 8L || size > (long)(end - p)) {
            *at = 0;                    /* not a heap this can walk */
            return 0;
        }
        *at = p + size;
        if ((tag & 0xC0) == 0x80) {
            *logical = size - 8L - (long)(tag & 0x0F);
            *handle = (long)finder_zone() + read_long(p + 4);
            return p + 8;
        }
        p = *at;
    }
    return 0;
}

/*
 * Whether the block whose data is at `d`, `logical` bytes long, ends
 * exactly where a name of 1 to 63 characters at offset `off` ends: how an
 * item record is recognised, in every Finder's layout.
 */
static Boolean block_ends_in_name(const unsigned char *d, long logical,
                                  short off)
{
    return (Boolean)(logical >= (long)off + 2 && d[off] >= 1 && d[off] <= 63
                     && logical == (long)off + 1 + d[off]);
}

/* Whether two Pascal strings are the same, byte for byte.  Neither may be
   0: every caller has a string in hand. */
static Boolean same_pstring(const unsigned char *a, const unsigned char *b)
{
    short i;

    if (a[0] != b[0])
        return false;
    for (i = 1; i <= (short)a[0]; i++) {
        if (a[i] != b[i])
            return false;
    }
    return true;
}

#if FDROP_SYSTEMS_3_3_TO_6_0_8
/*
 * FDROP_SYSTEMS_3_3_TO_6_0_8: next_item_record, is_hfs_volume and the catalog
 * lookups below, and everything from is_finder_drag_site to the end of
 * resolve_own_drag, are the route for Finders 5.4 to 6.1.8, which have a
 * drag routine of their own.
 */

/* The next item record at or after `*at` (next_handle_block): returns a
   pointer to its name and sets its handle; 0 at the end. */
static const unsigned char *next_item_record(const unsigned char **at,
                                             long *handle)
{
    const unsigned char *d;
    long logical, h;

    while ((d = next_handle_block(at, &h, &logical)) != 0) {
        if (block_ends_in_name(d, logical, kRecName)) {
            *handle = h;
            return d + kRecName;
        }
    }
    return 0;
}

#endif  /* FDROP_SYSTEMS_3_3_TO_6_0_8 */

/*
 * ---- Volumes, and which may be asked about ----
 *
 * Every volume the sender asks about comes from the Finder's records, and
 * an ejected disk is still there: its icon is dimmed and its VCB kept.
 * Reading such a volume (PBGetCatInfo, PBGetFInfo) puts up the
 * disk-switch alert, which inside the _GetMouse patch would be in the
 * middle of the Finder's drag.
 *
 * So during a drag an offline volume is read only from its VCB, which
 * holds its name and signature: enough for a disk's icon.  A file or
 * folder on it is not checked; it is handed over as the Finder recorded
 * it, and the host's first File Manager call on it asks for the disk, in
 * the host's context, as the Finder's own copy does (NOTES.md, "A drag
 * from an ejected disk is taken, and the program's own first call asks
 * for the disk").
 *
 * Offline means a drive number of 0: "If the value returned in
 * ioVDrvInfo is 0, the volume is either offline or ejected" (Inside
 * Macintosh: Files, 2-47).  It is read from the VCB's vcbDrvNum because
 * every ROM has that: PBHGetVInfo is missing on the 64K ROM, and
 * _GetVolInfo's block stops short of ioVDrvInfo.  A vRefNum that is not
 * negative is not a volume reference number (0 would be the default
 * volume, which no Finder record means).
 *
 * The VCB queue's head is at $0358, in VCBQHdr ($0356); the offsets are
 * the same for MFS and HFS (Inside Macintosh: Files, 2-77).  The walk is
 * bounded so a queue that never ends cannot hang the drag.
 */
#define kVCBQHead     0x0358L
#define kVcbSigWord   8
#define kVcbVN        44        /* the volume's name, a Str27 */
#define kVcbDrvNum    72        /* 0 when offline */
#define kVcbVRefNum   78
#define kVcbMost      64        /* the most VCBs walked */

static const unsigned char *find_vcb(short vRefNum)
{
    const unsigned char *v = *(const unsigned char **)kVCBQHead;
    short                k;

    if (vRefNum >= 0)
        return 0;                       /* not a volume reference number */
    for (k = 0; v != 0 && k < kVcbMost; k++) {
        if (*(const short *)(v + kVcbVRefNum) == vRefNum)
            return v;
        v = *(const unsigned char * const *)v;
    }
    return 0;
}

static Boolean volume_online(short vRefNum)
{
    const unsigned char *v = find_vcb(vRefNum);

    return (Boolean)(v != 0 && *(const short *)(v + kVcbDrvNum) > 0);
}

/* A volume's name and signature, from its VCB as _GetVolInfo reads
   them; 0 if there is no such volume. */
static unsigned short vcb_name_and_sig(short vRefNum, unsigned char *name)
{
    const unsigned char *v = find_vcb(vRefNum);
    short                i, len;

    if (v == 0)
        return 0;
    len = (short)(v[kVcbVN] > 27 ? 27 : v[kVcbVN]);    /* a Str27 */
    name[0] = (unsigned char)len;
    for (i = 1; i <= len; i++)
        name[i] = v[kVcbVN + i];
    return *(const unsigned short *)(v + kVcbSigWord);
}

/*
 * The directory ID that stands for "a window of an MFS volume" (the
 * disk's or one of its folders'): MFS has no directories, so each item is
 * checked by its file number (mfs_take_item).  Passed to
 * file_manager_lookup, it asks for a file on an MFS volume.
 */
#define kMfsDirID (-2L)

static OSErr file_manager_lookup(const unsigned char *name, short vRefNum,
                                 long dirID, Boolean *isDir, long *num,
                                 unsigned short *flags);

#if FDROP_SYSTEMS_3_3_TO_6_0_8
/*
 * Whether the volume `vRefNum` is mounted and HFS, and its name, read
 * from its VCB so that an offline volume is not touched.  An HFS item is
 * believed because PBGetCatInfo finds it where its record says; an MFS
 * volume has no directories, so its items are believed by file number
 * instead (mfs_take_file).
 */
static Boolean is_hfs_volume(short vRefNum, unsigned char *name)
{
    return (Boolean)(vcb_name_and_sig(vRefNum, name) == kSigHFS);
}

/* Whether the volume `vRefNum` is MFS, from its VCB. */
static Boolean is_mfs_volume(short vRefNum)
{
    unsigned char vn[32];

    return (Boolean)(vcb_name_and_sig(vRefNum, vn) == kSigMFS);
}

#endif  /* FDROP_SYSTEMS_3_3_TO_6_0_8 */

/*
 * The name of the mounted volume `vRefNum`, on any file system: what a
 * disk's icon is checked against.  It comes from the VCB, so nothing asks
 * for an offline disk.
 */
static Boolean volume_name(short vRefNum, unsigned char *name)
{
    return (Boolean)(vcb_name_and_sig(vRefNum, name) != 0);
}

#if FDROP_SYSTEMS_3_3_TO_6_0_8
/*
 * The startup disk's Trash folder, which is how the Drag Manager hands
 * over a dragged Trash: a folder at the root of the startup volume
 * (BootDrive, $0210) with the Trash icon's own name, so a renamed Trash
 * is still found.  False if there is no such folder, and the Trash is
 * then left out.
 */

static Boolean startup_trash_folder(const unsigned char *name, short *vol)
{
    unsigned char  vn[32];
    Boolean        isDir = false;
    long           own;
    unsigned short fl;

    /* From the VCB, which every ROM has (PBHGetVInfo is missing on the
       64K ROM, where an MFS startup disk has no Trash folder anyway). */
    *vol = *(short *)0x0210L;           /* BootDrive */
    if (!is_hfs_volume(*vol, vn) || !volume_online(*vol))
        return false;
    return (Boolean)(file_manager_lookup(name, *vol, kRootDirID, &isDir,
                                         &own, &fl) == noErr
                     && isDir);
}

/*
 * A folder's window on an offline volume: its directory cannot be found
 * without reading the catalog, so each item is handed over in the
 * directory its own record names.
 */
#define kEachRecordsDirID (-1L)

/*
 * The directory a container record's window shows, with its volume in
 * `*vol`; 0 if the record does not check out.
 *
 * A disk's record (parent 1) shows the root, and its name must be the
 * volume's.  A folder's record must be a folder the File Manager finds
 * where the record says, and its own directory ID is the answer.  Either
 * way the number comes from the File Manager, never straight from the
 * heap.
 *
 * On an MFS volume the answer is kMfsDirID, for the disk's record if its
 * name is the volume's and for any folder's (the File Manager has no name
 * for a folder there); the window's items are then checked one by one.
 */
static long container_dir_id(const unsigned char *rec, short *vol)
{
    unsigned char vn[32];
    short recVol = read_word(rec + kRecVolume);
    long  parent = read_long(rec + kRecParent), ownID = 0;
    Boolean isDir = false;
    unsigned short flags;
    unsigned short sig = vcb_name_and_sig(recVol, vn);
    short kind = read_word(rec - kRecName + kItemKind);

    if (sig == kSigMFS) {
        if (parent != 0L || !(kind == kKindFolder
                           || (kind == kKindDisk && same_pstring(vn, rec))))
            return 0;
        *vol = recVol;
        return kMfsDirID;
    }
    if (sig != kSigHFS)
        return 0;
    if (parent == kRootParID) {          /* a disk */
        if (!same_pstring(vn, rec))
            return 0;
        *vol = recVol;
        return kRootDirID;
    }
    *vol = recVol;
    if (!volume_online(recVol))
        return kEachRecordsDirID;                 /* each item's record says */
    if (file_manager_lookup(rec, recVol, parent, &isDir, &ownID, &flags)
            != noErr
        || !isDir)
        return 0;
    return ownID;
}

/*
 * Whether a record is an item the host can be handed from directory
 * `dirID` of volume `vol`: in that directory by its own record, a file or
 * folder the File Manager finds there by that name, and visible.  A
 * folder is handed over as a file is (volume, directory, name: an
 * FSSpec), as the Drag Manager would.
 *
 * `onDesk` asks for an icon on the desktop, which only the record can
 * say: the Finder writes its information back to the catalog when it
 * chooses (NOTES.md, "An icon on the desktop is a record like any other,
 * and the catalog does not know it is there").
 *
 * On an offline volume only the record is checked (volume_online).
 * Returns 0 if the item may be taken, otherwise which test failed
 * (kTake...), for the diagnostic words.
 */
#define kTakeElsewhere    1     /* its record puts it somewhere else */
#define kTakeDeskWrong    2     /* its fOnDesk is not what was asked for */
#define kTakeMissing      3     /* the catalog has no such name there */
#define kTakeInvisible    5     /* fInvisible */
#define kTakeWrongVolume  6     /* resolve_own_drag: not the volume it names */

static short why_not_takeable(const unsigned char *rec, short vol,
                              long dirID, Boolean onDesk)
{
    Boolean isDir = true;
    long own;
    unsigned short flags = 0;
    OSErr err;

    if (read_word(rec + kRecVolume) != vol
        || (dirID != kEachRecordsDirID && read_long(rec + kRecParent) != dirID))
        return kTakeElsewhere;          /* somewhere else, by its record */
    if (onDesk != ((read_word(rec + kRecFlags) & kFlagOnDesk) != 0))
        return kTakeDeskWrong;          /* on the desktop, or not, wrongly */
    if (!volume_online(vol))
        return 0;                       /* not asked: see volume_online */
    err = file_manager_lookup(rec, vol, dirID, &isDir, &own, &flags);
    DIAG_SET(kDiagCatFlags, err == noErr ? (short)flags : err);
    if (err != noErr)
        return kTakeMissing;            /* not there */
    (void)own;
    if ((flags & 0x4000) != 0)          /* fInvisible */
        return kTakeInvisible;
    return 0;
}
#endif  /* FDROP_SYSTEMS_3_3_TO_6_0_8 */
#endif  /* FDROP_SENDER */

/* ------------------------------------------------------------------ */
/* The drop queue                                                      */
/* ------------------------------------------------------------------ */

/*
 * The queue belongs to the host, which passes it and its capacity to
 * fdrop_install.  It is a queue rather than a single slot because one
 * drag can carry several files.  Its depth and capacity are kept here so
 * nothing depends on a number compiled into the host.  A drag of more
 * than fits is refused whole and fdrop_drag_was_refused reports it.
 *
 * An entry is FDROP_ENTRY_BYTES: the window at +0 (4), the vRefNum at +4
 * (2), the directory at +6 (4) and the name, a Str63, at +10.
 */
#define kEntryBytes  FDROP_ENTRY_BYTES

static unsigned char *queue_entry(short i)
{
    return (unsigned char *)FDROP_QUEUE + (long)i * kEntryBytes;
}

static short queue_depth(void)
{
    return FDROP_QUEUE_DEPTH;
}

static void set_queue_depth(short n)
{
    FDROP_QUEUE_DEPTH = n;
}

/* Entries the queue can hold; 0 if the host gave none.  Built only if
 * something writes to the queue (the sender or the receiver). */
#if FDROP_SENDER || FDROP_DRAG_MANAGER
static short queue_capacity(void)
{
    return FDROP_QUEUE != 0L && FDROP_QUEUE_CAPACITY > 0
           ? FDROP_QUEUE_CAPACITY : 0;
}
#endif

/*
 * The longest name a drop may carry: a Str63, as fdrop_take_drop and
 * Standard File return.  HFS names stop at 31; MFS names reach 63, and the
 * File Manager opens such a file only by its whole name.  A longer name
 * (MFS allows one; no Finder writes it) is refused, never shortened,
 * since a shortened name may be another file's.  Every caller of
 * write_entry checks first.
 */
#define kNameMax 63

/*
 * Write a drop at entry `at` without moving the depth.  The sender writes
 * a drag's items past the depth while the drag is going on, and the depth
 * moves only once the Finder has let go over the host window
 * (fdrop_idle).  append_received_drop, for the receiver, writes at the
 * depth and moves it.
 */
#if FDROP_SENDER || FDROP_DRAG_MANAGER
static void write_entry(short at, short vol, long dirID,
                        const unsigned char *name)
{
    unsigned char *e = queue_entry(at);
    short          len, i;

    write_long(&e[0], FDROP_HOST_WINDOW);                 /* the window */
    e[4] = (unsigned char)((vol >> 8) & 0xFF);      /* the vRefNum */
    e[5] = (unsigned char)(vol & 0xFF);
    write_long(&e[6], dirID);                    /* the directory */
    len = (short)name[0];
    if (len > kNameMax)                 /* callers refuse these; this only */
        len = kNameMax;                 /* keeps the entry within bounds */
    for (i = 0; i <= len; i++)                      /* the name */
        e[10 + i] = (i == 0) ? (unsigned char)len : name[i];
}
#endif  /* FDROP_SENDER || FDROP_DRAG_MANAGER */

#if FDROP_DRAG_MANAGER
/*
 * Append a drop from the Drag Manager receiver.
 *
 * The sender and the Drag Manager both write to the one queue, and the
 * host cannot tell which a drop came from.  The sender writes with
 * write_entry and moves the depth itself (fdrop_idle).
 *
 * A drop that does not fit is discarded rather than written over what is
 * waiting, which would lose the first file and keep the last.  The
 * caller checks the room beforehand, so this only happens if that check
 * was skipped.
 *
 * A drop for any window but the host window is not kept: nobody is
 * waiting for it.
 */
static void append_received_drop(long window, short vol, long dirID,
                                 const unsigned char *name)
{
    short n = queue_depth();

    if (window != FDROP_HOST_WINDOW || window == 0)
        return;
    if (n < 0 || n >= queue_capacity())
        return;
    write_entry(n, vol, dirID, name);
    set_queue_depth((short)(n + 1));
}

#endif  /* FDROP_DRAG_MANAGER */

/*
 * Remove the front entry by shifting the rest down.  Keeping a read index
 * beside the count would give two numbers, written by a trap patch and
 * read by the host, that could disagree.  The cost is a copy of what is
 * waiting per file taken.
 */
static void pop_front_entry(void)
{
    short          n = queue_depth();
    unsigned char *q = queue_entry(0);
    long           i, bytes;

    if (n <= 0)
        return;
    bytes = (long)(n - 1) * kEntryBytes;
    for (i = 0; i < bytes; i++)
        q[i] = q[i + kEntryBytes];
    set_queue_depth((short)(n - 1));
}

/* ------------------------------------------------------------------ */
/* An MFS volume's files and folders, on both routes                   */
/* ------------------------------------------------------------------ */

/*
 * An MFS volume has no directories.  Its folders exist only in the
 * Finder, which keeps them in its Desktop file and draws a record for
 * each; the File Manager sees one flat list of files.  So a file is
 * believed when the File Manager finds that name on that volume with the
 * file number in the Finder's record, and it is handed over as volume,
 * directory 0, name.  A folder is handed over as the files in it.
 */
#if FDROP_SENDER
#if FDROP_SYSTEMS_1_1_TO_2_0
static short rom_name_offset(const unsigned char *d, long logical);  /* below */
#endif

/*
 * The offset of an item record's name in the block at `d`, or 0 if the
 * block is not one: in the layout of Finders 5.4 to 6.1.8 when `layout`
 * is kRecName, otherwise in either layout the ROM route reads
 * (rom_name_offset).  A heap holds one Finder's records, so the route
 * says which.
 */
static short item_name_offset(const unsigned char *d, long logical,
                              short layout)
{
#if FDROP_SYSTEMS_3_3_TO_6_0_8
    if (layout == kRecName)
        return block_ends_in_name(d, logical, kRecName) ? kRecName : 0;
#else
    (void)layout;
#endif
#if FDROP_SYSTEMS_1_1_TO_2_0
    return rom_name_offset(d, logical);
#else
    (void)d;
    (void)logical;
    return 0;
#endif
}

/*
 * Look an item up by name: whether it exists, whether it is a folder,
 * its number (a folder's directory ID or a file's file number, one field
 * in both parameter blocks) and its Finder flags (also one field).
 *
 * On HFS, in directory `dirID` by PBGetCatInfo.  On MFS (`dirID`
 * kMfsDirID) by _GetFileInfo, which the 64K ROM has; there the volume
 * must exist (volume_name) and the name must not be empty, and the
 * caller checks the file number (mfs_take_file).  The name is copied out
 * of the Finder's heap first, since it is in a relocatable block.
 */
#if FDROP_SYSTEMS_3_3_TO_6_0_8
#define LOOKS_UP_MFS(dirID) ((dirID) == kMfsDirID)
#else   /* the ROM route's Finders only ever ask about MFS files */
#define LOOKS_UP_MFS(dirID) ((void)(dirID), 1)
#endif

static OSErr file_manager_lookup(const unsigned char *name, short vRefNum,
                                 long dirID, Boolean *isDir, long *num,
                                 unsigned short *flags)
{
    CInfoPBRec    pb;
    unsigned char nameCopy[64];         /* a Str63: MFS names reach 63 */
    short         i;
    OSErr         err;

    /* The deepest frame on the drag path (a parameter block and a name,
       under resolve_own_drag), so the stack's low-water mark is taken
       here. */
    stack_note_low();
    if (name[0] > 63)
        return bdNamErr;                /* would not fit the buffer */
    if (LOOKS_UP_MFS(dirID) && (name[0] < 1 || !volume_name(vRefNum, nameCopy)))
        return nsvErr;                  /* no such volume, or no name */
    for (i = 0; i <= (short)name[0]; i++)
        nameCopy[i] = name[i];
    for (i = 0; i < (short)sizeof(pb); i++)
        ((char *)&pb)[i] = 0;
    pb.hFileInfo.ioNamePtr   = (StringPtr)nameCopy;
    pb.hFileInfo.ioVRefNum   = vRefNum;
#if FDROP_SYSTEMS_3_3_TO_6_0_8
    if (dirID != kMfsDirID) {
        pb.hFileInfo.ioDirID = dirID;
        err = PBGetCatInfoSync(&pb);
    } else
#endif
        err = PBGetFInfoSync((ParmBlkPtr)&pb);
    if (err != noErr)
        return err;
    *isDir = (Boolean)((pb.hFileInfo.ioFlAttrib & 0x10) != 0);  /* a folder */
    *num   = pb.hFileInfo.ioDirID;  /* dirInfo.ioDrDirID, fileParam.ioFlNum */
    *flags = (unsigned short)pb.hFileInfo.ioFlFndrInfo.fdFlags;  /* frFlags */
    return noErr;
}

/*
 * Queue one item at entry `base + *n`, unless the same item (volume,
 * directory and name) is already queued or there is no room.  Returns 0,
 * or the step that refuses the drop.  An MFS file's directory is 0.
 */
static short queue_item(short v, long dir, const unsigned char *name,
                        short base, short *n, short room)
{
    short i;

    for (i = 0; i < *n; i++) {          /* the same item already queued? */
        const unsigned char *e = queue_entry((short)(base + i));

        if (read_word(e + 4) == v && read_long(e + 6) == dir
            && same_pstring(e + 10, name))
            return kStepOneItemTwice;
    }
    if (*n >= room)
        return kStepNoRoom;             /* more than the list can take */
    write_entry((short)(base + *n), v, dir, name);
    *n = (short)(*n + 1);
    return 0;
}

/*
 * One file of the drop, whose record's data is at `d` and name at
 * `d + nameAt`: believed once the File Manager finds that name on that
 * volume with that file number, then queued at `base + *n`.  On an
 * offline volume nothing is asked (volume_online) and it is queued as its
 * record says.  Returns 0, or the step that refuses the drop.
 */
static short mfs_take_file(const unsigned char *d, short nameAt, short base,
                           short *n, short room)
{
    short   v = read_word(d + kItemVolume);
    long    num = read_long(d + ITEM_FILE_NUM(nameAt));
    Boolean offline = (Boolean)!volume_online(v);

    if (offline) {
        if (find_vcb(v) == 0)
            return kStepMfsFileUnknown;  /* no such volume */
    } else {
        Boolean        isDir;
        long           fileNum;
        unsigned short flags;

        if (file_manager_lookup(d + nameAt, v, kMfsDirID, &isDir, &fileNum,
                                &flags) != noErr
            || fileNum != num || (flags & 0x4000) != 0)    /* fInvisible */
            return kStepMfsFileUnknown; /* not a visible file it agrees on */
    }
    if (d[nameAt] > kNameMax)
        return kStepNameTooLong;        /* a name a drop cannot carry */
    return queue_item(v, 0L, d + nameAt, base, n, room);
}

/*
 * The block a handle refers to, with its logical size, or 0 if `h` is
 * not the handle of a relocatable block in zone `z`.  This is
 * next_handle_block's header reading run backwards and checked to come
 * back to the same place: the master pointer and its block are in the
 * zone, the block is relocatable and of a size that fits, and its header
 * names `h` as its handle.  A value that is not a live handle cannot pass
 * all of that.  24-bit addresses only, as everywhere in the sender.
 */
static const unsigned char *zone_record_of(const Zone *z, long h, long *logical)
{
    const unsigned char *lo = (const unsigned char *)&z->heapData;
    const unsigned char *end = (const unsigned char *)z->bkLim;
    const unsigned char *mp = (const unsigned char *)h;
    const unsigned char *p;
    long size;

    if (mp < lo || mp + 4 > end || (h & 1L) != 0L)
        return 0;
    {
        /* Check the master pointer before subtracting 8: a NIL or purged
           handle holds 0 to 7, which would wrap below zero and pass both
           bounds. */
        unsigned long v = (unsigned long)read_long(mp) & 0x00FFFFFFUL;

        if (v < (unsigned long)lo + 8UL || v > (unsigned long)end)
            return 0;
        p = (const unsigned char *)v - 8;
    }
    if (p + 8 > end || ((long)p & 1L) != 0L)
        return 0;
    size = read_long(p) & 0x00FFFFFFL;
    if ((p[0] & 0xC0) != 0x80 || size < 8L || size > (long)(end - p)
        || (long)z + read_long(p + 4) != h)
        return 0;
    *logical = size - 8L - (long)(p[0] & 0x0F);
    return p + 8;
}

/* The same, in the Finder's heap. */
static const unsigned char *finder_record_of(long h, long *logical)
{
    return zone_record_of(*(Zone **)0x02AAL, h, logical);
}

/*
 * A folder of an MFS volume, or the Trash, handed over as the files in
 * it, each a drop of its own, including files in folders within it up to
 * kMfsFolderDepth deep.  The folder's handle is enough: each file in it
 * is a record whose container is that handle, and the File Manager knows
 * each file even though it has no name for the folder.  `layout` is the
 * record layout (item_name_offset).
 *
 * One pass over the heap.  Each file found is followed up through its
 * containers until the dragged folder or something that is not a folder,
 * so nothing has to be remembered.  A chain still all folders past
 * kMfsFolderDepth refuses the drag: it cannot be resolved without going
 * further, and a loop of folders would never end.
 *
 * On Finders 5.4 to 6.1.8 the Trash also holds HFS items; only MFS files
 * are taken here.
 */
static short mfs_take_folder(long folder, short layout, short base, short *n,
                             short room)
{
    const unsigned char *at = finder_first_block();
    const unsigned char *d;
    long h, logical;

    while ((d = next_handle_block(&at, &h, &logical)) != 0) {
        const unsigned char *folderData;
        long  cont, folderLogical;
        short nameAt, step, up;

        if (logical < (long)kItemContainer + 4
            || read_word(d + kItemKind) == kKindFolder)
            continue;
        nameAt = item_name_offset(d, logical, layout);
        if (nameAt == 0)
            continue;                   /* not an item */
#if FDROP_SYSTEMS_3_3_TO_6_0_8
        if (layout == kRecName && !is_mfs_volume(read_word(d + kItemVolume)))
            continue;                   /* an HFS item: not taken here */
#endif
        /* Up through its folders, until the dragged one or a non-folder. */
        cont = read_long(d + kItemContainer);
        for (up = 0; cont != folder; up++) {
            if (up >= kMfsFolderDepth)
                return kStepMfsTooDeep; /* nested too deep */
            folderData = finder_record_of(cont, &folderLogical);
            if (folderData == 0 || folderLogical < (long)kItemContainer + 4
                || read_word(folderData + kItemKind) != kKindFolder)
                break;                  /* reached something not a folder */
            cont = read_long(folderData + kItemContainer);
        }
        if (cont != folder)
            continue;                   /* in some other folder */
        step = mfs_take_file(d, nameAt, base, n, room);
        if (step != 0)
            return step;
    }
    if (at == 0)
        return kStepHeapUnwalkable;     /* the heap could not be walked */
    return 0;
}
#endif  /* FDROP_SENDER */

/* ------------------------------------------------------------------ */
/* Following a Finder's drag                                           */
/* ------------------------------------------------------------------ */

/*
 * From here to the end of fdrop_getmouse_answer: following a Finder's
 * drag, which only the sender does.
 */
#if FDROP_SENDER
/*
 * The window a global point is in, by the real _FindWindow's test: the
 * first visible window, front to back, whose structure region holds it.
 * So the answer is the window the Finder would be told of, title bar and
 * all, and a point where another window covers the host window is not
 * over it.  Under MultiFinder the list is the current layer's only
 * (host_part).
 */
static WindowPeek window_at_point(long packed)
{
    WindowPeek w;
    Point      p;

    p.v = (short)((packed >> 16) & 0xFFFFL);
    p.h = (short)(packed & 0xFFFFL);
    for (w = *(WindowPeek *)kWindowListAddr; w != 0;
         w = (WindowPeek)w->nextWindow) {
        if (!w->visible || w->strucRgn == 0)
            continue;
        if (PtInRgn(p, w->strucRgn))
            return w;
    }
    return 0;
}

/*
 * The top left of a port's bounds: what a global point is offset by to
 * be in that port's coordinates.
 *
 * A CGrafPort keeps its bounds in its PixMap.  It sets the top two bits
 * of the word where a GrafPort has rowBytes (portVersion), and the long
 * before that word is then the PixMap's handle.  Reading it rather than
 * asking avoids calling Color QuickDraw; without Color QuickDraw no
 * rowBytes reaches 0x4000.
 */
static Point port_origin(GrafPtr port)
{
    const BitMap *b = &port->portBits;
    Point         o;

#if FDROP_ROM_PLUS_AND_LATER       /* no Color QuickDraw on a 64K ROM machine */
    if (((unsigned short)b->rowBytes & 0xC000U) == 0xC000U) {
        PixMapHandle pm = (PixMapHandle)b->baseAddr;

        o.v = (**pm).bounds.top;
        o.h = (**pm).bounds.left;
        return o;
    }
#endif
    o.v = b->bounds.top;
    o.h = b->bounds.left;
    return o;
}

/*
 * Mouse ($0830), the Event Manager's copy of the pointer, which the real
 * _GetMouse reads before converting to the port.  The sender decides from
 * the number the Finder would be given, so it reads this and not
 * RawMouse.  System 6 keeps it current during a drag; System 7 does not
 * (PARKED.md).
 */
#define kMouseAddr 0x0830L

/*
 * MBTicks, the tick of the mouse button's last change, and MBState, what
 * that change left it at (0x80 up, 0 down).  The ROM's VBL task writes
 * both together, so they always agree.  While the button is down MBTicks
 * is the press: the same throughout one drag and different for the next.
 * After the release it is the release, which the drag's final _GetMouse
 * sees.
 */
#define kMBTicksAddr 0x016EL
#define kMBStateAddr 0x0172L
#define kButtonUp    0x80     /* in MBState */

/* HeapEnd and CurStackBase: the bounds a caller's A6 must lie between
   before anything is read through it. */
#define kHeapEndAddr      0x0114L
#define kCurStackBaseAddr 0x0908L

/* userKind: an application window's windowKind and above, which the
   Finder's windows have.  A desk accessory's is negative. */
#define kUserKind 8

/*
 * ---- How the Finder drags an icon ----
 *
 * No Finder from 5.4 (System 4.0) to 6.1.8 (System 6.0.8) calls
 * _DragGrayRgn or _DragTheRgn.  Each has a drag routine of its own with
 * _DragTheRgn's parameters, and each pass it makes until the button comes
 * up is the same in all of them (NOTES.md, "The drag routine is the same
 * in every Finder from 5.4 to 6.1.8"):
 *
 *   the outline: _GetMouse; the outline follows the point, and the move
 *     since the last pass is added to the result at A6+30, which is
 *     therefore the sum of all the moves;
 *   the action procedure: _GetMouse again, then _FindWindow at that
 *     point, which decides the target;
 *   the button: if it is up, the final _GetMouse, which only tests the
 *     point against the slop region (outside it, the result becomes
 *     0x80008000), and the routine returns the result.
 *
 * The target is whatever the last action procedure decided, and every
 * target does something: a Finder window or folder icon is a move into
 * it, and a desk accessory's window counts as the desktop.  The only
 * drag the Finder treats as nothing is one that ends where it began: the
 * target is the window the icons came from, the offset is zero, and
 * nothing moves.
 *
 * So while the pointer is over the host window, two of the three
 * _GetMouse calls are answered:
 *
 *   the action procedure's gets the drag's start point, so the target is
 *     the window the icons are in;
 *   the final one, if that is the target, also gets the start point
 *     (inside any slop region, since the press was there), and the
 *     summed offset in the frame is cleared;
 *   the outline's gets the real point, so the Finder's outline follows
 *     the pointer over the host window as it does everywhere else.
 *
 * All other calls reach the real trap untouched, so a drag to the Trash
 * or the desktop stays the Finder's.
 *
 * The three calls are told apart without any compiled-in address.  The
 * action procedure's returns into the action procedure, which starts at
 * the address the frame holds at A6+8 and ends at the _FindWindow call
 * site recognised below.  The other two return into the drag routine: the
 * outline's site is learned as the call made just before each action
 * procedure's (the same site every pass, or the drag is not understood),
 * and the final call is one from any other site after that, within the
 * same routine.  A drag whose calls do not fit that pattern is not
 * answered again and its drop is not taken.
 *
 * ---- Recognising the drag ----
 *
 * The drag is recognised at the action procedure's _FindWindow by two
 * things a wrong caller cannot both have:
 *
 *   its call site: the twelve bytes around the trap, which occur exactly
 *     once in every Finder from 5.1 to 6.1.8 and nowhere in System 7's
 *     (NOTES.md, "Neither Finder calls `_DragGrayRgn`: each drags an icon
 *     with a routine of its own, and every target it can choose does
 *     something");
 *
 *   its frame: the drag routine links A6 and the action procedure does
 *     not, so the caller's A6 is the drag routine's frame, whose first
 *     parameter is the action procedure, which must start just before
 *     the call site.
 *
 * Such a frame holds the drag's start point (the press) at A6+22 and its
 * result at A6+30.
 */
#define kFrameActionProc  8       /* the action procedure, from A6 */
#define kFrameStartPt     22      /* startPt, global, v then h */
#define kFrameResult      30      /* the offset, v then h, summed by outline */
#define kFrameBytes       34      /* up to and including the result */
#define kRoutineSpan      0x100L  /* the most one routine's call sites span */

#if FDROP_SYSTEMS_3_3_TO_6_0_8
/*
 * Whether the twelve bytes around return address `r` are the drag
 * routine's _FindWindow call: move.l d4,-(sp); pea 6(sp); _FindWindow;
 * then move.w (sp)+,d0; movea.l (sp)+,a1.  The caller has checked that
 * r - 8 to r + 4 may be read.
 */
static Boolean is_findwindow_call(const unsigned char *r)
{
    return (Boolean)(read_long(r - 8) == 0x2F04486FL
                     && read_long(r - 4) == 0x0006A92CL
                     && read_long(r) == 0x301F225FL);
}

/* Whether a _FindWindow call returning to `ret`, with the caller's A6
   `a6`, is made by the action procedure of a Finder's drag (above). */
static Boolean is_finder_drag_site(long ret, long a6)
{
    const unsigned char *r = (const unsigned char *)ret;
    const unsigned char *f = (const unsigned char *)a6;
    long proc;

    /* Nearly every call is somebody else's and fails the heap test, so
       the diagnostic counts only mean something relative to each other. */
    DIAG_COUNT(kDiagFwCalls);
    if ((ret & 1L) != 0 || (a6 & 1L) != 0) {
        DIAG_COUNT(kDiagFwOdd);
        return false;
    }
#if FDROP_DIAG
    if (ret >= 0x1000L && ret + 4 <= *(long *)0x010CL
        && is_findwindow_call(r))
        DIAG_COUNT(kDiagSiteCalls);
    /* The drag routine's call site, by its bytes, anywhere in RAM below
       BufPtr, and what the two tests below say about it.  Not MemTop:
       MultiFinder sets that to the current layer's, and the Finder's
       code is above it (NOTES.md). */
    if (ret >= 0x1000L && ret + 4 <= *(long *)0x010CL
        && is_findwindow_call(r)
        && (r - 8 < finder_zone() || r + 4 > finder_zone_end()
            || a6 < *(long *)kHeapEndAddr
            || a6 + kFrameBytes > *(long *)kCurStackBaseAddr)) {
        if (r - 8 < finder_zone() || r + 4 > finder_zone_end())
            DIAG_COUNT(kDiagSiteNotHeap);
        else
            DIAG_COUNT(kDiagSiteNotStack);
        DIAG_SET(kDiagSiteRet, (short)(ret >> 16));
        DIAG_SET(kDiagSiteRet + 1, (short)ret);
        DIAG_SET(kDiagSiteA6, (short)(a6 >> 16));
        DIAG_SET(kDiagSiteA6 + 1, (short)a6);
        DIAG_SET(kDiagSiteZone, (short)((long)finder_zone() >> 16));
        DIAG_SET(kDiagSiteZone + 1, (short)(long)finder_zone());
        DIAG_SET(kDiagSiteHeapEnd, (short)(*(long *)kHeapEndAddr >> 4));
        DIAG_SET(kDiagSiteStackBase, (short)(*(long *)kCurStackBaseAddr >> 4));
    }
#endif
    if (r - 8 < finder_zone() || r + 4 > finder_zone_end()) {
        DIAG_COUNT(kDiagFwNotHeap);
        return false;
    }
    if (a6 < *(long *)kHeapEndAddr
        || a6 + kFrameBytes > *(long *)kCurStackBaseAddr) {
        DIAG_COUNT(kDiagFwNotStack);
        DIAG_SET(kDiagFwA6, (short)(a6 >> 4));
        DIAG_SET(kDiagFwHeapEnd, (short)(*(long *)kHeapEndAddr >> 4));
        DIAG_SET(kDiagFwStackBase, (short)(*(long *)kCurStackBaseAddr >> 4));
        return false;
    }
    if (!is_findwindow_call(r)) {
        DIAG_COUNT(kDiagFwNotSite);
        return false;
    }
    proc = read_long(f + kFrameActionProc);
    DIAG_SET(kDiagFwSiteDist, (short)(ret - proc));
    if (!(ret - proc > 0L && ret - proc < kRoutineSpan)) {
        DIAG_COUNT(kDiagFwNotProc);
        return false;
    }
    return true;
}

/*
 * Whether a record is a disk's.  On HFS its parent is 1, which only a
 * volume's root can have.  On MFS every record, the disk's included, has
 * parent 0: there the record's kind must say disk and the VCB must say
 * MFS.
 */
static Boolean is_disk_record(const unsigned char *rec)
{
    long parent = read_long(rec + kRecParent);

    if (parent == kRootParID)
        return true;
    return (Boolean)(parent == 0L
                     && read_word(rec - kRecName + kItemKind) == kKindDisk
                     && is_mfs_volume(read_word(rec + kRecVolume)));
}

/*
 * The handle of the desktop's own record, which every disk is drawn in.
 * Every disk's record (is_disk_record) must name the same container; 0 if
 * they do not, if there is none, or if the heap cannot be walked.
 */
static long desktop_record(void)
{
    const unsigned char *at = finder_first_block();
    const unsigned char *rec;
    long h, desk = 0;

    while ((rec = next_item_record(&at, &h)) != 0) {
        long cont;

        if (!is_disk_record(rec))
            continue;
        cont = read_long(rec + kRecContainer);
        if (desk != 0 && cont != desk)
            return 0;
        desk = cont;
    }
    return at == 0 ? 0 : desk;
}

/*
 * Whether icons in this container are on the screen: the desktop, or a
 * visible window's.  A record stays selected after its window is closed,
 * so only these count when the selection is read.
 */
static Boolean container_shown(long cont, long desk)
{
    WindowPeek w;

    if (cont == desk)
        return true;
    for (w = *(WindowPeek *)kWindowListAddr; w != 0;
         w = (WindowPeek)w->nextWindow) {
        if (w->visible && w->windowKind >= kUserKind && w->refCon == cont)
            return true;
    }
    return false;
}

/*
 * A selected item of an MFS volume, in a window of volume `vol` or on the
 * desktop (`onDesk`): a folder is taken as the files in it
 * (mfs_take_folder), a file once the File Manager agrees on its number
 * (mfs_take_file).  Its record must put it on that volume, and a file's
 * must have fOnDesk set exactly when it is on the desktop, as
 * why_not_takeable requires of an HFS item.  Returns 0, or the step that
 * refuses the drag.
 */
static short mfs_take_item(const unsigned char *rec, long h, short vol,
                           Boolean onDesk, short base, short *n, short room)
{
    const unsigned char *d = rec - kRecName;

    if (read_word(rec + kRecVolume) != vol)
        return kStepNotTakeable;        /* somewhere else, by its record */
    if (read_word(d + kItemKind) == kKindFolder)
        return mfs_take_folder(h, kRecName, base, n, room);
    if (onDesk != ((read_word(rec + kRecFlags) & kFlagOnDesk) != 0))
        return kStepNotTakeable;        /* on the desktop, or not, wrongly */
    return mfs_take_file(d, kRecName, base, n, room);
}

/*
 * The record (its name) that a handle refers to, or 0.  Looked up by
 * handle rather than found by walking the Finder's heap, because under
 * MultiFinder the Finder may keep a disk's record in the system heap
 * (NOTES.md, the entry on a disk's record in the system heap).  Either
 * way the block must point back at the handle and end in a name.
 */
static const unsigned char *record_by_handle(long want)
{
    const unsigned char *d;
    long logical;

    d = zone_record_of(*(Zone **)0x02AAL, want, &logical);     /* ApplZone */
    if (d == 0)
        d = zone_record_of(*(Zone **)0x02A6L, want, &logical); /* SysZone */
    if (d == 0 || !block_ends_in_name(d, logical, kRecName))
        return 0;
    return d + kRecName;
}

/*
 * One selected record of the container a drag started in, `rec` (its
 * name) with handle `h`: queued at `base + *n` if the host can take it,
 * as the steps of resolve_own_drag describe.  `vol` and `dirID` are the
 * container's (container_dir_id); `vn` is scratch for a volume name.
 * Returns 0 if the item was queued or is left out, otherwise the step
 * that refuses the whole drag.
 */
static short take_own_item(const unsigned char *rec, long h, Boolean onDesk,
                           short vol, long dirID, short base, short *n,
                           short room, unsigned char *vn)
{
    short v = vol;
    long  dir = dirID;
    short step;

    if (onDesk && read_word(rec + kRecVolume) == 0
        && read_long(rec + kRecParent) == 0L) {
        /*
         * The Trash: no volume and no parent, since one icon stands for
         * every disk's.  What was thrown away stays where it was, drawn
         * in the Trash, until the Trash is emptied.  The MFS files in it
         * are handed over as files, as an MFS folder's are.  The Trash
         * itself is handed over as the Drag Manager does, as the startup
         * disk's Trash folder; if there is none it is left out and the
         * rest of the drag still arrives.
         */
        step = mfs_take_folder(h, kRecName, base, n, room);
        if (step != 0)
            return step;
        if (!startup_trash_folder(rec, &v))
            return 0;
        dir = kRootDirID;
        step = 0;
    } else if (onDesk && is_disk_record(rec)) {
        /*
         * A disk, its vRefNum the volume's.  Handed over as the Drag
         * Manager does (the volume, directory 1 and the volume's name)
         * once the File Manager has the volume mounted under the icon's
         * name.  Any file system: no catalog is read.
         */
        v = read_word(rec + kRecVolume);
        dir = kRootParID;
        if (!volume_name(v, vn) || !same_pstring(vn, rec)) {
            DIAG_SET(kDiagRefusedTest, kTakeWrongVolume);
            return kStepNotTakeable;
        }
        step = 0;
    } else {
        if (onDesk) {
            v = read_word(rec + kRecVolume);
            dir = is_mfs_volume(v) ? kMfsDirID : kRootDirID;
            if (dir == kRootDirID && !is_hfs_volume(v, vn))
                return kStepNotTakeable;
        }
        if (dir == kMfsDirID)           /* queued by mfs_take_item */
            return mfs_take_item(rec, h, v, onDesk, base, n, room);
        step = why_not_takeable(rec, v, dir, onDesk);
    }
    if (step != 0) {
        DIAG_SET(kDiagRefusedName,
                 (short)(((unsigned short)rec[1] << 8) | rec[2]));
        DIAG_SET(kDiagRefusedParent,
                 (short)(read_long(rec + kRecParent) & 0xFFFFL));
        DIAG_SET(kDiagRefusedVol, read_word(rec + kRecVolume));
        DIAG_SET(kDiagRefusedTest, step);
        return kStepNotTakeable;
    }
    if (dir == kEachRecordsDirID)
        dir = read_long(rec + kRecParent);
    return queue_item(v, dir, rec, base, n, room);
}

/*
 * Which files the drag carries, and whether the host can take them.
 *
 * Called once per drag, the first time the pointer is over the host
 * window, from inside the drag.  The Finder stays in its own loop until
 * the button comes up, so the selection read here is the one being
 * dragged and cannot change meanwhile.  What is found is written past
 * the queue's depth and counted in only once the drop is known to have
 * been on the host window (fdrop_idle).
 *
 * Where the drag started decides the container.  In a Finder window, the
 * window's refCon is the handle of its folder's or disk's record; that
 * record's name must be the window's title, and the directory comes from
 * the File Manager (container_dir_id).  With no window under the press it
 * is the desktop, whose record every disk is drawn in, and each item is
 * in the root of its own volume.  An MFS item is checked by its file
 * number instead, and an MFS folder is taken as its files
 * (mfs_take_item).
 *
 * The files are the selection, because that is what the Finder drags.
 * One walk of the Finder's records checks that:
 *
 *   - at least one record in the container is selected.  The press is
 *     not compared with an icon's position: the Finder selects what was
 *     pressed before its drag routine runs, in every view, and a press
 *     that starts no icon drag (a rubber band) never gets here.  Comparing
 *     positions refused good drags in list views, for names and small
 *     icons drawn outside their squares, and for the System and Finder
 *     records kept in the startup disk's window but not drawn (NOTES.md,
 *     "The selection is the drag, in every view");
 *
 *   - every selected record in the container can be taken: a visible
 *     file or folder the File Manager finds where the record says
 *     (why_not_takeable), and on the desktop one whose record has
 *     fOnDesk, or a disk, or the Trash;
 *
 *   - nothing is selected anywhere else on the screen, because the Finder
 *     would be carrying that too and the host could take only part of
 *     the drag.
 *
 * All or nothing: a refused drop costs the user a second try, a wrong one
 * hands the host a file nobody dropped.
 *
 * Steps: find the desktop's record; find the container under the press;
 * walk every record, writing the takeable ones past the depth; then check
 * what the walk saw.
 */
static short resolve_own_drag(void)
{
    WindowPeek w;
    Point      start, at, org;
    const unsigned char *rec, *walk;
    unsigned char vn[32];
    long       cont, desk, dirID = 0, h;
    short      vol = 0, base, room, n = 0, step, seen = 0, selectedCount = 0;
    Boolean    onDesk;

    FDROP_DRAG_STATE = kDragRefused;    /* refused unless every check passes */
    FDROP_PENDING_COUNT = 0;
    stack_note_room();

    desk = desktop_record();
    if (desk == 0) {
        return kStepHeapUnwalkable;
    }
    start.v = (short)((FDROP_DRAG_START >> 16) & 0xFFFFL);
    start.h = (short)(FDROP_DRAG_START & 0xFFFFL);
    w = window_at_point(FDROP_DRAG_START);
    if (w == 0) {
        /* No window there: the desktop, the only other place a Finder
           icon can be pressed.  Its icons are drawn in global
           coordinates, as the press is. */
        onDesk = true;
        cont = desk;
        at = start;
    } else {
        const unsigned char *contRec;

        if (w->windowKind < kUserKind || (long)w == FDROP_HOST_WINDOW
            || w->refCon == 0 || w->titleHandle == 0 || *w->titleHandle == 0) {
            return kStepNotInFinderWindow;
        }
        onDesk = false;
        cont = w->refCon;
        org = port_origin(&w->port);
        at.h = (short)(start.h + org.h);
        at.v = (short)(start.v + org.v);
        if (!PtInRect(at, &w->port.portRect)) {
            return kStepNotInFinderWindow;
        }
        contRec = record_by_handle(cont);
        if (contRec == 0
            || !same_pstring(contRec, (const unsigned char *)*w->titleHandle)
            || (dirID = container_dir_id(contRec, &vol)) == 0) {
#if FDROP_DIAG
            /* Which check failed: no record (1), the title (2), the
               record (3); and the record's name, parent, volume, kind,
               and what the volume's VCB says it is. */
            DIAG_SET(kDiagRefusedTest,
                     contRec == 0 ? 1
                     : !same_pstring(contRec,
                                     (const unsigned char *)*w->titleHandle)
                       ? 2 : 3);
            if (contRec != 0) {
                DIAG_SET(kDiagRefusedName,
                         (short)(((unsigned short)contRec[1] << 8)
                                 | contRec[2]));
                DIAG_SET(kDiagRefusedParent,
                         (short)(read_long(contRec + kRecParent) & 0xFFFFL));
                DIAG_SET(kDiagRefusedVol, read_word(contRec + kRecVolume));
                DIAG_SET(kDiagFolder,
                         read_word(contRec - kRecName + kItemKind));
                DIAG_SET(kDiagVolume, (short)vcb_name_and_sig(
                             read_word(contRec + kRecVolume), vn));
            }
#endif
            return kStepFolderUnnamed;
        }
    }
    DIAG_SET(kDiagPressV, at.v);
    DIAG_SET(kDiagPressH, at.h);
    DIAG_SET(kDiagFolder, (short)(dirID & 0xFFFFL));
    DIAG_SET(kDiagVolume, vol);

    base = queue_depth();
    room = (short)(queue_capacity() - base);
    walk = finder_first_block();
    while ((rec = next_item_record(&walk, &h)) != 0) {
        long    c = read_long(rec + kRecContainer);
        Boolean selected = (Boolean)((rec[kRecSelected] & kSelectedBit) != 0);

        seen = (short)(seen + 1);
        if (c != cont) {
            if (selected && container_shown(c, desk)) {
                return kStepSelectedElsewhere;
            }
            continue;
        }
        if (!selected)
            continue;
        selectedCount = (short)(selectedCount + 1);
        step = take_own_item(rec, h, onDesk, vol, dirID, base, &n, room, vn);
        if (step != 0)
            return step;
    }
    DIAG_SET(kDiagRecords, seen);
    DIAG_SET(kDiagSelectedHere, selectedCount);
    if (walk == 0) {
        return kStepHeapUnwalkable;
    }
    if (selectedCount == 0) {
        return kStepNoneSelected;
    }
    if (n == 0) {
        return kStepNothingToHand;
    }
    FDROP_PENDING_COUNT = n;
    FDROP_PENDING_AT = base;
    FDROP_DRAG_STATE = kDragCarries;
    return kStepFilesFound;
}

#endif  /* FDROP_SYSTEMS_3_3_TO_6_0_8 */

/*
 * Whether the button is up and its last change (`mb`, from MBTicks) came
 * after the press being followed: the release of that press.
 */
static Boolean released_since_press(long mb)
{
    return (Boolean)((*(unsigned char *)kMBStateAddr & kButtonUp) != 0
                     && mb - FDROP_PRESS_TICKS > 0L);
}

/*
 * Reset the state of the drag being followed for a new drag in frame
 * `f`, pressed at tick `mb`, and count it.  The caller sets the route's
 * own words, then FDROP_DRAG_FRAME last, since that arms the _GetMouse
 * patch.
 */
static void reset_drag_state(const unsigned char *f, long mb)
{
    FDROP_DRAG_FRAME_RETURN  = read_long(f + 4);
    FDROP_DRAG_START         = read_long(f + kFrameStartPt);
    FDROP_PRESS_TICKS        = mb;
#if FDROP_SYSTEMS_3_3_TO_6_0_8
    FDROP_LAST_ROUTINE_SITE  = 0;
    FDROP_ACTION_ANSWERED    = 0;
#endif
    FDROP_DRAG_STATE         = kDragUnread;
    FDROP_PENDING_COUNT      = 0;
    FDROP_TARGET_IS_SOURCE   = 0;
    FDROP_RELEASED_OVER_HOST = 0;
    FDROP_FINAL_CALL         = kFinalNotYet;
    FDROP_DRAGS_RECOGNISED   = (short)(FDROP_DRAGS_RECOGNISED + 1);
}

#if FDROP_SYSTEMS_3_3_TO_6_0_8
/*
 * ---- A drag released within a pass ----
 *
 * A quick flick of an icon can end before the drag routine's second
 * pass, or between two calls of one pass.  Two rules keep such a drag
 * the same drag:
 *
 *   The release of the press being followed is not a new drag.  MBTicks
 *   moves on, but the button is up, later than the press, the final call
 *   has not been seen, and the frame holds the same start point
 *   (same_gesture).  A new press moves MBTicks with the button down, or
 *   follows a drag whose final call was seen.
 *
 *   A new drag in a routine already recognised is armed at its first
 *   action-procedure _GetMouse (fdrop_getmouse_answer), not at the
 *   _FindWindow after it: the frame's action procedure must contain the
 *   call site recognised before (FDROP_FINDWINDOW_SITE, checked again by
 *   is_finder_drag_site), and the call must return into it.  The
 *   outline's site, learned in the same routine, is kept.  Before this, a
 *   drag released before its first pass had no answered call at all, and
 *   the Finder took the host window for the desktop (NOTES.md, "A quick
 *   drag is taken").
 */
static Boolean same_gesture(const unsigned char *f, long mb)
{
    if (mb == FDROP_PRESS_TICKS)
        return true;
    return (Boolean)(released_since_press(mb)
                     && FDROP_FINAL_CALL == kFinalNotYet
                     && read_long(f + kFrameStartPt) == FDROP_DRAG_START);
}

/* Start following a new drag in the frame at `a6`, whose action
   procedure's _FindWindow returns to `fw`. */
static void arm_own_drag(const unsigned char *f, long a6, long fw, long mb)
{
    if (fw != FDROP_FINDWINDOW_SITE)
        FDROP_OUTLINE_SITE = 0;         /* another routine: learn it again */
    reset_drag_state(f, mb);
    FDROP_FINDWINDOW_SITE = fw;
    SET_STEP(kStepRecognised);
    FDROP_DRAG_FRAME = a6;              /* last: this arms _GetMouse's patch */
}
#endif  /* FDROP_SYSTEMS_3_3_TO_6_0_8 */

/*
 * Called from the _FindWindow patch with the point, the caller's return
 * address and the caller's A6.  It only watches; the answer is never
 * changed.
 *
 * Nearly every call is somebody else's and fails the first test.  A call
 * from a Finder drag's action procedure starts following the drag if it
 * is new, and records whether the action procedure's _GetMouse was
 * answered with the start point (FDROP_TARGET_IS_SOURCE).  If so, the
 * Finder's target, should the button come up now, is the window the
 * icons came from, and only then is the drop ours.
 */
void fdrop_findwindow_called(long packed, long ret, long a6);

void fdrop_findwindow_called(long packed, long ret, long a6)
{
#if FDROP_SYSTEMS_3_3_TO_6_0_8
    const unsigned char *f = (const unsigned char *)a6;
    long mb;

    /* A drag through the ROM's DragTheRgn is followed from the ROM side
     * (answer_rom_drag).  Finder 5.1 has this call site too, and two
     * followers of one drag would undo each other's decisions. */
#if FDROP_SYSTEMS_1_1_TO_2_0
    if (FDROP_ROM_DRAG_FOLLOWED != 0)
        return;
#endif
    if (!is_finder_drag_site(ret, a6))
        return;
    mb = *(long *)kMBTicksAddr;
    if (a6 != FDROP_DRAG_FRAME || read_long(f + 4) != FDROP_DRAG_FRAME_RETURN
        || !same_gesture(f, mb))
        arm_own_drag(f, a6, ret, mb);   /* a new drag */
    else if (ret != FDROP_FINDWINDOW_SITE
             || FDROP_FINAL_CALL != kFinalNotYet) {
        FDROP_FINAL_CALL = kFinalBadShape;  /* a second call site, or a
                                               pass after the release */
    }
    FDROP_TARGET_IS_SOURCE = (short)(FDROP_ACTION_ANSWERED != 0
                                     && packed == FDROP_DRAG_START
                                     && FDROP_FINAL_CALL == kFinalNotYet);
#else   /* nothing is recognised at _FindWindow: fdrop.S never calls this */
    (void)packed;
    (void)ret;
    (void)a6;
#endif
}

/*
 * The drag's start point in the caller's port: what _GetMouse would
 * return had the pointer been there.
 */
static void answer_start_point(Point *pt)
{
    GrafPtr port;
    Point   org;

    GetPort(&port);
    org = port_origin(port);
    pt->v = (short)(((FDROP_DRAG_START >> 16) & 0xFFFFL) + org.v);
    pt->h = (short)((FDROP_DRAG_START & 0xFFFFL) + org.h);
}

/*
 * ---- Where the pointer is on the host window ----
 *
 * Asked from inside the Finder's drag, in one of two arrangements:
 *
 *   The host window is in the window list the drag runs with: no
 *   MultiFinder, or a desk accessory opened into the Finder's layer.  The
 *   pointer is on the host when window_at_point finds it there.
 *
 *   It is not in that list: MultiFinder, with the host in another layer.
 *   Each layer has its own window list, so the Finder's holds only the
 *   Finder's windows.  What MultiFinder does maintain is every window's
 *   visRgn, clipped by every window in front of it in any layer.  So the
 *   pointer is on the host when no Finder window is there and the
 *   host's structure region holds it, and over its content when its
 *   visRgn does too (NOTES.md, "Under MultiFinder each layer has a window
 *   list of its own, and a background window's visRgn is clipped by every
 *   layer in front").
 *
 * The title bar and frame take no drop, but a release there is refused
 * rather than left to the Finder: the Finder cannot tell the host window
 * from the desktop, and would move the icons onto the desktop under the
 * window (NOTES.md, "A release on the host's title bar is refused").  So
 * anywhere on the host the Finder is told the pointer is where the drag
 * began, and the drop is taken only if the release is over the content
 * (FDROP_RELEASED_OVER_HOST).  Under MultiFinder part of the host's
 * structure region may be covered by another layer's window, which this
 * copy cannot see; a release there is refused too, which loses nothing,
 * since the Finder would have dropped the icons on the desktop under
 * that window as well.
 *
 * kDiagOverWay records which arrangement found the pointer over the
 * content.
 */
#if FDROP_ROM_PLUS_AND_LATER  /* the host in another layer: MultiFinder only */
static Boolean in_window_list(WindowPeek want)
{
    WindowPeek w;

    for (w = *(WindowPeek *)kWindowListAddr; w != 0;
         w = (WindowPeek)w->nextWindow) {
        if (w == want)
            return true;
    }
    return false;
}
#endif

/* Which part of the host window the pointer is on. */
enum { kPartNone = 0, kPartContent = 1, kPartFrame = 2 };

#if FDROP_ROM_PLUS_AND_LATER
/*
 * Whether another copy's host window shows its content at global point
 * `g`.  A window of another layer in front of this host covers its frame
 * and title bar too, and this copy cannot see it, so a point on this
 * host's structure but outside its visRgn may be that window's.  Each
 * copy's trampoline says which window it serves
 * (kTrampolineHostWindowAt); the chain from the trap table is walked as
 * trampoline_reusable walks it, through blocks of ours only.
 */
static Boolean other_copy_content_at(Point g)
{
    unsigned long *table = (unsigned long *)FDROP_TRAP_TABLE;
    unsigned long  getMouseJump;
    short          k;

    if (table == 0)
        return false;
    getMouseJump = table[TRAP_INDEX(kGetMouse)];
    for (k = 0; k < 16; k++) {
        unsigned char *block = trampoline_at(getMouseJump);
        WindowPeek     other;

        if (block == 0)
            return false;
        other = (WindowPeek)read_long(block + kTrampolineHostWindowAt);
        if (block != (unsigned char *)FDROP_TRAMPOLINE && other != 0
            && other != (WindowPeek)FDROP_HOST_WINDOW && other->visible
            && other->port.visRgn != 0) {
            Point org = port_origin(&other->port), p;

            p.v = (short)(g.v + org.v);
            p.h = (short)(g.h + org.h);
            if (PtInRgn(p, other->port.visRgn))
                return true;
        }
        getMouseJump =
            (unsigned long)read_long(block + kTrampolineGetMouseNextAt);
    }
    return false;
}
#endif

static short host_part(void)
{
    long       packed = *(long *)kMouseAddr;
    WindowPeek host = (WindowPeek)FDROP_HOST_WINDOW;
    WindowPeek w;
    Point      g;
#if FDROP_ROM_PLUS_AND_LATER
    Point      p, org;
#endif

    if (host == 0)
        return kPartNone;
    g.v = (short)((packed >> 16) & 0xFFFFL);
    g.h = (short)(packed & 0xFFFFL);
    w = window_at_point(packed);
    if (w == host) {
        if (host->contRgn == 0 || !PtInRgn(g, host->contRgn))
            return kPartFrame;
        DIAG_SET(kDiagOverWay, 1);
        return kPartContent;
    }
#if !FDROP_ROM_PLUS_AND_LATER
    return kPartNone;                   /* no MultiFinder: the list is all */
#else
    if (w != 0 || in_window_list(host) || !host->visible
        || host->strucRgn == 0 || !PtInRgn(g, host->strucRgn))
        return kPartNone;
    if (host->port.visRgn == 0)
        return other_copy_content_at(g) ? kPartNone : kPartFrame;
    org = port_origin(&host->port);
    p.v = (short)(g.v + org.v);
    p.h = (short)(g.h + org.h);
    if (!PtInRgn(p, host->port.visRgn))
        return other_copy_content_at(g) ? kPartNone : kPartFrame;
    DIAG_SET(kDiagOverWay, 2);
    return kPartContent;
#endif
}

static Boolean over_host_content(void)
{
    return (Boolean)(host_part() == kPartContent);
}

#if FDROP_DIAG
/*
 * kDiagSites: up to four distinct _GetMouse call sites, each as the
 * return address's high word, low word and a count.  It shows which loop
 * a machine is in from a memory snapshot rather than the screen.  Called
 * from fdrop.S.
 */
void fdrop_diag_note_site(long ret);

void fdrop_diag_note_site(long ret)
{
    short i;

    for (i = 0; i < 4; i++) {
        short *slot = &FDROP_DIAG_EXTRA[kDiagSites + 3 * i];
        long   have = ((long)(unsigned short)slot[0] << 16)
                      | (long)(unsigned short)slot[1];

        if (have == ret) {
            slot[2] = (short)(slot[2] + 1);
            return;
        }
        if (have == 0L) {
            slot[0] = (short)((ret >> 16) & 0xFFFFL);
            slot[1] = (short)(ret & 0xFFFFL);
            slot[2] = 1;
            return;
        }
    }
}
#endif

/* ------------------------------------------------------------------ */
/* Following a drag made by the ROM's DragTheRgn                       */
/* ------------------------------------------------------------------ */

/*
 * FDROP_SYSTEMS_1_1_TO_2_0: this section, up to fdrop_getmouse_answer, is the
 * route for Finders 1.1g to 5.3.
 */
#if FDROP_SYSTEMS_1_1_TO_2_0

/*
 * Finders up to 5.3 have no drag routine of their own: they call the
 * ROM's _DragGrayRgn.  Its DragTheRgn has the frame the later Finders
 * copied (action procedure at A6+8, start point at +22, result at +30)
 * and calls _GetMouse in two places: in its loop for the outline
 * (returning to +0x50) and once after the release (+0xCA).  The 64K ROM
 * and the Plus ROM have the same routine (NOTES.md, "System 1.1 takes a
 * drop: Finder 1.1g's drag is followed from the ROM end").
 *
 * The action procedure has no _FindWindow to recognise the drag by, and
 * runs with A6 on the Finder's frame, not DragTheRgn's.  So the drag is
 * followed from the ROM side:
 *
 *   it is armed by the outline's _GetMouse, whose caller is DragTheRgn
 *     itself, once the frame checks out (arm_rom_drag);
 *   the action procedure's _GetMouse is recognised by its return address
 *     lying inside the procedure the frame names;
 *   the final one by its own call site.
 *
 * The answers are the same as on the own route.
 */
#define kRomOutlineReturn  0x50L    /* the outline's _GetMouse returns here */
#define kRomFinalReturn    0xCAL    /* the one after the release */

/*
 * An item's record, as offsets into the block's data, in the two layouts
 * these Finders keep:
 *
 *   Finder 1.1g's: System 1.1, and System 2.0's Finders 1.1 and 4.1;
 *   Finder 5.1's: System 3.0, and Finders 5.0, 5.2 and 5.3 (Systems 2.1,
 *     3.1 and 3.2).
 *
 * They agree up to the container and on the volume; 5.1 moved the
 * selected bit and the file number, and its name is 0x20 further in.  A
 * block is recognised as a record, and its layout known, by the same
 * test as the later Finders' records: the block ends exactly where the
 * name does.  Then the container is checked and the File Manager asked
 * (NOTES.md, "Every System from 1.1 to 3.2 takes a drop: two record
 * layouts cover every Finder that drags through the ROM").
 */
#define kRomIconAt    0x02      /* the icon's top left, v then h; global on
                                   the desktop */
/* The byte whose bit kSelectedBit means selected. */
#if FDROP_SYSTEMS_2_1_TO_3_2
#define ROM_SELECTED_BYTE(nameAt)  ((nameAt) == kName11 ? 0x0B : 0x15)
#else                  /* only Finder 1.1g's layout */
#define ROM_SELECTED_BYTE(nameAt)  0x0B
#endif
#define kRomFinderWindowKind 16   /* a Finder window, as its hit test asks */
#define kRomIconSize         32   /* an icon's square, in pixels */
#define kSelected11          0x0B /* 1.1g's selected byte, nameless blocks */

/*
 * Whether a block is a disk's record: kind kKindDisk, with a volume
 * reference number the File Manager knows.  `name` receives the volume's
 * name from its VCB, because Finder 1.1g's disk record has none.  Finder
 * 5.1's does (at `nameAt`, nonzero), and it must then match.
 */
static Boolean rom_disk_record(const unsigned char *d, long logical,
                               short nameAt, unsigned char *name)
{
    short v;
    short i;

    if (logical < (long)kItemVolume + 2
        || read_word(d + kItemKind) != kKindDisk)
        return false;
    v = read_word(d + kItemVolume);
    if (!volume_name(v, name))
        return false;
#if FDROP_SYSTEMS_2_1_TO_3_2  /* only Finder 5.1's disk record has a name */
    if (nameAt != 0)                    /* a named record: the same name */
        for (i = 0; i <= (short)name[0]; i++)
            if (d[nameAt + i] != name[i])
                return false;
#else
    (void)nameAt;
    (void)i;
#endif
    return true;
}

/* The offset of the name if the block is a record of either layout; else 0. */
static short rom_name_offset(const unsigned char *d, long logical)
{
    short off = kName11;

    for (;;) {
        if (block_ends_in_name(d, logical, off))
            return off;
#if FDROP_SYSTEMS_2_1_TO_3_2
        if (off == kName51)
            return 0;
        off = kName51;
#else
        return 0;                       /* the only layout this build reads */
#endif
    }
}

/*
 * Whether the container `cont` is the desktop: the root, the one record
 * whose own container is not a handle in the heap.  Disks' records are
 * in it, every window's container is a disk or folder in turn, and all
 * of those containers are handles.
 */
static Boolean rom_is_desktop(long cont)
{
    const unsigned char *lo = finder_zone();
    const unsigned char *hi = finder_zone_end();
    const unsigned char *r;
    long up;

    if ((cont & 1L) != 0 || cont < (long)lo || cont + 4 > (long)hi)
        return false;
    r = (const unsigned char *)(*(long *)cont & 0x00FFFFFFL);
    if (r < lo + 8 || r + kItemContainer + 4 > hi)
        return false;
    up = read_long(r + kItemContainer) & 0x00FFFFFFL;
    return (Boolean)(up < (long)lo || up >= (long)hi);
}

/*
 * The desktop's container, found from the press: the container of the
 * selected record in the root whose icon the press was on.  Positions
 * there are global, like the start point, so no record in a window can
 * match.  Returns 0 if none does; `*layout` is that record's layout,
 * which is the Finder's.
 */
static long rom_desktop_container(short *layout)
{
    const unsigned char *at = finder_first_block();
    const unsigned char *d;
    long  h, logical;
    short startV = (short)((FDROP_DRAG_START >> 16) & 0xFFFFL);
    short startH = (short)(FDROP_DRAG_START & 0xFFFFL);

    while ((d = next_handle_block(&at, &h, &logical)) != 0) {
        short nameAt = rom_name_offset(d, logical);
        short v, x;
        unsigned char vn[32];

        if (nameAt == 0 && logical > (long)kItemContainer + 4
            && ((read_word(d + kItemKind) == kKindDisk
                 && rom_disk_record(d, logical, 0, vn))
                || read_word(d + kItemKind) == kKindFolder
                || read_word(d + kItemKind) == kKindTrash))
            nameAt = kName11;   /* 1.1g's nameless disk, folder or Trash */
        else if (nameAt == 0)
            continue;
        if ((d[ROM_SELECTED_BYTE(nameAt)] & kSelectedBit) == 0)
            continue;
        v = read_word(d + kRomIconAt);
        x = read_word(d + kRomIconAt + 2);
        if (startV >= v && startV < v + kRomIconSize
            && startH >= x && startH < x + kRomIconSize
            && rom_is_desktop(read_long(d + kItemContainer))) {
            *layout = nameAt;
            return read_long(d + kItemContainer);
        }
    }
    return 0L;
}

/* `addr` if the DragTheRgn there is the routine whose frame is known
 * (LINK A6,#-20; LEA 22(A6),A0; _GetMouse at +0x4E and +0xC8), else 0. */
static long known_dragthergn(unsigned long addr)
{
    const unsigned char *p = (const unsigned char *)addr;

    if (addr == 0UL || (addr & 1UL) != 0UL)
        return 0L;
    if (read_word(p) != 0x4E56 || read_word(p + 2) != (short)0xFFEC
        || read_word(p + 8) != 0x41EE || read_word(p + 10) != 0x0016
        || read_word(p + 0x4E) != (short)0xA972
        || read_word(p + 0xC8) != (short)0xA972)
        return 0L;
    return (long)addr;
}

/*
 * The ROM routine, either as the trap names it or behind System 3's
 * patch on the Plus ROM, which is exactly:
 *
 *     LINK    A6,#-24
 *     LEA     wrapper,A0
 *     MOVE.L  8(A6),-24(A6)      ; the caller's action procedure, kept
 *     MOVE.L  A0,8(A6)           ; and the wrapper put in its place
 *     JMP     rom+4              ; past the ROM's own LINK
 *
 * So the frame is the ROM routine's with one more long, every _GetMouse
 * still returns inside the ROM routine, and the caller's procedure is at
 * A6-24 whenever the slot holds the wrapper, whose address is kept in
 * FDROP_SYS3_DRAG_WRAPPER.
 */
static long find_rom_dragthergn(unsigned long addr)
{
    const unsigned char *p = (const unsigned char *)addr;
    long rom;

    if (addr == 0UL || (addr & 1UL) != 0UL)
        return 0L;
#if !(FDROP_ROM_PLUS_AND_LATER && FDROP_SYSTEMS_2_1_TO_3_2)
    /* That patch is System 3's, on the Plus ROM, so without both it
     * cannot occur.  No System patches the 64K ROM's routine. */
    (void)p;
    (void)rom;
    return known_dragthergn(addr);
#else
    if (read_word(p) != 0x4E56 || read_word(p + 2) != (short)0xFFE8
        || read_word(p + 4) != 0x41FA
        || read_word(p + 8) != 0x2D6E || read_word(p + 10) != 0x0008
        || read_word(p + 12) != (short)0xFFE8
        || read_word(p + 14) != 0x2D48 || read_word(p + 16) != 0x0008
        || read_word(p + 18) != 0x4EF9)
        return known_dragthergn(addr);
    rom = known_dragthergn((unsigned long)read_long(p + 20) - 4UL);
    if (rom != 0L)
        FDROP_SYS3_DRAG_WRAPPER = (long)addr + 6L + read_word(p + 6);
    return rom;
#endif
}

#define kSys3KeptProc  (-24)    /* where System 3's patch keeps the proc */

/* The caller's action procedure, from a frame of the ROM routine. */
static long rom_action_proc(const unsigned char *f)
{
    long proc = read_long(f + kFrameActionProc);

/* System 3's wrapper, on the Plus ROM */
#if FDROP_ROM_PLUS_AND_LATER && FDROP_SYSTEMS_2_1_TO_3_2
    if (FDROP_SYS3_DRAG_WRAPPER != 0L && proc == FDROP_SYS3_DRAG_WRAPPER)
        proc = read_long(f + kSys3KeptProc);
#endif
    return proc;
}

/*
 * One block of the container the press was in, `d`, `logical` bytes long
 * with handle `h`: if it is a selected item, queued at `base + *n` (a
 * disk on the desktop as itself, a folder or the Trash as its files, a
 * file once the File Manager agrees on its number).  `onDesk` says the
 * container is the desktop, and `layout` is the desktop record's layout
 * (rom_desktop_container).  Sets FDROP_DRAG_STATE to kDragRefused once a
 * selected icon is met.  Returns 0 to go on, or the step that refuses
 * the whole drag.
 */
static short take_rom_record(const unsigned char *d, long logical, long h,
                             Boolean onDesk, short layout, short base,
                             short *n, short room)
{
    short nameAt = rom_name_offset(d, logical);

#if !FDROP_SYSTEMS_2_1_TO_3_2
    (void)layout;                       /* one layout: the selected byte is fixed */
#endif
    if (onDesk && read_word(d + kItemKind) == kKindDisk
        && (d[ROM_SELECTED_BYTE(nameAt != 0 ? nameAt : layout)]
            & kSelectedBit) != 0) {
        /*
         * A selected disk on the desktop: handed over as the Drag Manager
         * does (its vRefNum, directory 1 and its name) once the File
         * Manager knows a volume by that number.
         */
        unsigned char vn[32];

        FDROP_DRAG_STATE = kDragRefused;
        if (!rom_disk_record(d, logical, nameAt, vn))
            return kStepRomUnknownDisk;
        if (*n >= room)
            return kStepNoRoom;
        write_entry((short)(base + *n), read_word(d + kItemVolume),
                    kRootParID, vn);
        *n = (short)(*n + 1);
        return 0;
    }
    if ((read_word(d + kItemKind) == kKindFolder
         || read_word(d + kItemKind) == kKindTrash)
        && (d[nameAt != 0 ? ROM_SELECTED_BYTE(nameAt) : kSelected11]
            & kSelectedBit) != 0) {
        /*
         * A selected folder, or the Trash, which on an MFS disk is the
         * same kind of thing: what arrives is the files in it.  An empty
         * one adds nothing, and the rest of the drag still arrives.
         */
        FDROP_DRAG_STATE = kDragRefused;
        return mfs_take_folder(h, 0, base, n, room);
    }
    if (nameAt == 0) {
        if (!onDesk || (d[ROM_SELECTED_BYTE(layout)] & kSelectedBit) == 0)
            return 0;                   /* not an item's record */
        FDROP_DRAG_STATE = kDragRefused;
        return kStepRomUnknownIcon;
    }
    if ((d[ROM_SELECTED_BYTE(nameAt)] & kSelectedBit) == 0)
        return 0;
    FDROP_DRAG_STATE = kDragRefused;    /* Finder icons: all or nothing */
    return mfs_take_file(d, nameAt, base, n, room);
}

/*
 * What the press was on: every selected item of the window it was in, or
 * of the desktop, each a file the File Manager finds by its number.
 * FDROP_DRAG_STATE ends as kDragNotIcons if this is not a drag of Finder
 * icons at all, and the drag is left alone; kDragRefused if it is but is
 * refused whole, so the Finder is told the drop was where it began and
 * puts the icons back; kDragCarries if everything checks out.
 */
static short resolve_rom_drag(void)
{
    WindowPeek           w = window_at_point(FDROP_DRAG_START);
    const unsigned char *at = finder_first_block();
    const unsigned char *d;
    long                 cont, h, logical;
    short                base = queue_depth();
    short                room = (short)(queue_capacity() - base);
    short                n = 0;
    short                layout = 0;

    FDROP_DRAG_STATE = kDragNotIcons;
    FDROP_PENDING_COUNT = 0;
    stack_note_room();
    if (w == 0) {
        cont = rom_desktop_container(&layout);
        if (cont == 0L) {
            return kStepRomDeskNoIcon;
        }
    } else if (w->windowKind != kRomFinderWindowKind
               || (long)w == FDROP_HOST_WINDOW || w->refCon == 0) {
        return kStepRomNotFinderWindow;
    } else
        cont = w->refCon;
    while ((d = next_handle_block(&at, &h, &logical)) != 0) {
        short step;

        if (logical < (long)kName11 || read_long(d + kItemContainer) != cont)
            continue;
        step = take_rom_record(d, logical, h, (Boolean)(w == 0), layout,
                               base, &n, room);
        if (step != 0)
            return step;
    }
    if (at == 0) {
        FDROP_DRAG_STATE = kDragNotIcons;
        return kStepHeapUnwalkable;
    }
    if (n == 0) {
        return kStepRomNothingSelected;
    }
    FDROP_PENDING_COUNT = n;
    FDROP_PENDING_AT = base;
    FDROP_DRAG_STATE = kDragCarries;
    return kStepRomItemsFound;
}

/*
 * The outline's _GetMouse, from inside DragTheRgn: the first one of a
 * drag starts following it.  The frame must be on the stack, DragTheRgn
 * called from the Finder's heap with an action procedure there too, the
 * button down, and the current application the Finder.  This rules out
 * other callers of the same ROM routine (DragWindow, other programs).
 */
static void arm_rom_drag(long a6, long mb)
{
    const unsigned char *f = (const unsigned char *)a6;
    long caller, proc;

    if ((a6 & 1L) != 0 || a6 < *(long *)kHeapEndAddr
        || a6 + kFrameBytes > *(long *)kCurStackBaseAddr)
        return;
    caller = read_long(f + 4);
    proc = rom_action_proc(f);
    if (caller < (long)finder_zone() || caller >= (long)finder_zone_end()
        || proc < (long)finder_zone() || proc >= (long)finder_zone_end()
        || (*(unsigned char *)kMBStateAddr & kButtonUp) != 0
        || !fdrop_shell_is_current())
        return;
    reset_drag_state(f, mb);
#if FDROP_SYSTEMS_3_3_TO_6_0_8  /* the own route's words, as it expects */
    FDROP_FINDWINDOW_SITE = 0;
    FDROP_OUTLINE_SITE = FDROP_ROM_DRAGTHERGN + kRomOutlineReturn;
#endif
    SET_STEP(kStepRomArmed);
    FDROP_DRAG_FRAME = a6;
    FDROP_ROM_DRAG_FOLLOWED = 1;
}

/* fdrop_getmouse_answer for a drag through the ROM's DragTheRgn. */
static long answer_rom_drag(Point *pt, long ret, long a6)
{
    const unsigned char *f;
    long    mb = *(long *)kMBTicksAddr;
    long    proc;
    short   part;
    Boolean held = (Boolean)(mb == FDROP_PRESS_TICKS);
    Boolean released;

    if (ret == FDROP_ROM_DRAGTHERGN + kRomOutlineReturn) {
        /* The outline's: never answered, so the outline follows the
           pointer. */
        if (FDROP_ROM_DRAG_FOLLOWED == 0 || a6 != FDROP_DRAG_FRAME || !held
            || read_long((const unsigned char *)a6 + 4)
                   != FDROP_DRAG_FRAME_RETURN)
            arm_rom_drag(a6, mb);
        return 0;
    }
    if (FDROP_ROM_DRAG_FOLLOWED == 0)
        return 0;
    f = (const unsigned char *)FDROP_DRAG_FRAME;
    released = (Boolean)(!held && released_since_press(mb));
    if (read_long(f + 4) != FDROP_DRAG_FRAME_RETURN || (!held && !released)) {
        FDROP_ROM_DRAG_FOLLOWED = 0;    /* not the drag being followed */
        FDROP_DRAG_FRAME = 0;
        return 0;
    }
    if (ret == FDROP_ROM_DRAGTHERGN + kRomFinalReturn
        && a6 == FDROP_DRAG_FRAME) {
        /* The last one, after the release. */
        FDROP_ROM_DRAG_FOLLOWED = 0;
        FDROP_DRAG_FRAME = 0;
        if (!released) {
            FDROP_FINAL_CALL = kFinalBadShape;
            return 0;
        }
        FDROP_FINAL_CALL = kFinalSeen;
        FDROP_RELEASED_OVER_HOST = over_host_content();
        DIAG_SET(kDiagEnd, (short)(1 + (FDROP_RELEASED_OVER_HOST ? 100 : 0)));
        if (!FDROP_TARGET_IS_SOURCE)
            return 0;                   /* the Finder's own target */
        write_long((unsigned char *)f + kFrameResult, 0L);
        DIAG_COUNT(kDiagAnswered);
        answer_start_point(pt);
        return 1;
    }
    proc = rom_action_proc(f);
    if (ret - proc > 0L && ret - proc < kRoutineSpan) {
        /*
         * The action procedure's, on whatever frame it uses.  Its hit
         * test uses this point only, so answering the start point makes
         * the source window the target, and not answering lets the real
         * target stand.  FDROP_TARGET_IS_SOURCE is decided afresh on
         * every call.
         */
#if FDROP_SYSTEMS_3_3_TO_6_0_8
        FDROP_ACTION_ANSWERED = 0;
#endif
        FDROP_TARGET_IS_SOURCE = 0;
        part = host_part();
        if (part == kPartNone)
            return 0;
        if (FDROP_DRAG_STATE == kDragUnread) {
            short k = resolve_rom_drag();

            SET_STEP(k);
            FDROP_OVERFLOW = (short)(k == kStepNoRoom);
        }
        if (FDROP_DRAG_STATE == kDragNotIcons)
            return 0;                   /* not the Finder's icons */
        DIAG_COUNT(kDiagAnswered);
#if FDROP_SYSTEMS_3_3_TO_6_0_8
        FDROP_ACTION_ANSWERED = 1;
#endif
        FDROP_TARGET_IS_SOURCE = 1;
        answer_start_point(pt);
        return 1;
    }
    return 0;
}

#endif  /* FDROP_SYSTEMS_1_1_TO_2_0 */

/*
 * Called from the _GetMouse patch, for a caller whose A6 is the frame
 * fdrop_findwindow_called or arm_rom_drag recorded (or that fdrop.S let
 * through for another reason), with the return address.  Returns 1 having
 * written the point, or 0 to let the real trap answer.
 *
 * The frame is checked against what it held when recorded: the next
 * routine called from the same depth reuses the frame address, but not
 * its return address or the press's tick.  The tick is MBTicks, which the
 * release moves on too, so the final call (after the release) is matched
 * by a button that is up and a tick later than the press.
 *
 * Then which of the drag's three calls this is, by where it returns
 * ("How the Finder drags an icon", above):
 *
 *   the action procedure's, returning between the procedure's start and
 *     its _FindWindow: answered with the start point while the pointer is
 *     on the host window, once the outline's site is known;
 *   the outline's, from the site learned before the action procedure's:
 *     never answered;
 *   the final one, from any other site after the outline's: answered, and
 *     the offset cleared, if the last action procedure's call was,
 *     wherever the pointer is, because the Finder's target is then the
 *     one this code chose.  FDROP_RELEASED_OVER_HOST records whether the
 *     release was over the host window, the other half of a drop.
 *
 * Any other call in this frame means a drag of a shape this code does not
 * know: nothing more is answered and its drop is not taken.
 */
#if FDROP_SYSTEMS_3_3_TO_6_0_8
/*
 * The first _GetMouse of a Finder's action procedure, recognised by its
 * bytes (fdrop.S lets only that shape through): the procedure begins
 * movem.l d3-d7/a2-a6,-(sp); subq.w #4,sp; move.l sp,-(sp); _GetMouse,
 * it is the procedure the drag routine's frame names, and the drag
 * routine's _FindWindow call site lies within kRoutineSpan after it.
 * Returns that call site's return address if is_finder_drag_site accepts
 * it, else 0.
 *
 * Why not only at _FindWindow: under MultiFinder the action procedure
 * asks MultiFinder which layer owns the window under the pointer, and
 * over another program's window skips its _FindWindow.  The drag routine
 * makes its first pass only once the pointer has moved, so a quick drag
 * from an icon beside the host window reached the host before any
 * _FindWindow, was never recognised, and the icon went back (NOTES.md,
 * "The action procedure asks MultiFinder").  Only the first drag after
 * the host opened was exposed; later ones are recognised here already
 * through FDROP_FINDWINDOW_SITE.
 */
static long action_proc_site(long ret, long a6)
{
    const unsigned char *r = (const unsigned char *)ret;
    const unsigned char *p;
    long proc;

    if ((ret & 1L) != 0 || (a6 & 1L) != 0
        || a6 < *(long *)kHeapEndAddr
        || a6 + kFrameBytes > *(long *)kCurStackBaseAddr)
        return 0;
    proc = ret - 10L;
    if (read_long(r - 10) != 0x48E71F3EL || read_long(r - 6) != 0x594F2F0FL
        || read_long((const unsigned char *)a6 + kFrameActionProc) != proc)
        return 0;
    for (p = r; p + 12 <= r + kRoutineSpan; p += 2) {
        if (is_findwindow_call(p + 8))
            return is_finder_drag_site((long)(p + 8), a6) ? (long)(p + 8) : 0L;
    }
    return 0;
}
#endif

long fdrop_getmouse_answer(Point *pt, long ret, long a6);

long fdrop_getmouse_answer(Point *pt, long ret, long a6)
{
#if FDROP_SYSTEMS_3_3_TO_6_0_8
    const unsigned char *f = (const unsigned char *)a6;
    long proc, site, mb;
    short part;
    Boolean held;
#endif

#if FDROP_SYSTEMS_1_1_TO_2_0
    if (FDROP_ROM_DRAG_FOLLOWED != 0
        || (FDROP_ROM_DRAGTHERGN != 0L
            && (unsigned long)(ret - FDROP_ROM_DRAGTHERGN) < 0x100UL))
        return answer_rom_drag(pt, ret, a6);
#endif
#if FDROP_SYSTEMS_3_3_TO_6_0_8
    mb = *(long *)kMBTicksAddr;
    if (a6 != FDROP_DRAG_FRAME || read_long(f + 4) != FDROP_DRAG_FRAME_RETURN) {
        long fw = action_proc_site(ret, a6);

        if (fw == 0L)
            return 0;
        arm_own_drag(f, a6, fw, mb);    /* a new drag, at its action
                                           procedure's first call */
    }
    proc = read_long(f + kFrameActionProc);
    if (!same_gesture(f, mb) && FDROP_FINDWINDOW_SITE != 0L
        && ret - proc > 0L && ret < FDROP_FINDWINDOW_SITE
        && is_finder_drag_site(FDROP_FINDWINDOW_SITE, a6))
        arm_own_drag(f, a6, FDROP_FINDWINDOW_SITE, mb);  /* a new drag, at
                                                        its first action
                                                        procedure */
    /*
     * The same press, still held, or the release that ends it, which
     * moves MBTicks on: the button up, and a tick later than the press.
     */
    held = (Boolean)(mb == FDROP_PRESS_TICKS);
    if (!held && !released_since_press(mb))
        return 0;
    if (FDROP_FINAL_CALL != kFinalNotYet) {
        FDROP_FINAL_CALL = kFinalBadShape;  /* a call after the final one */
        return 0;
    }

    if (ret - proc > 0L && ret < FDROP_FINDWINDOW_SITE) {
        /* The action procedure's, held or released. */
        site = FDROP_LAST_ROUTINE_SITE;
        FDROP_LAST_ROUTINE_SITE = 0;
        FDROP_ACTION_ANSWERED = 0;
        FDROP_TARGET_IS_SOURCE = 0;
        if (site == 0) {
            if (FDROP_OUTLINE_SITE == 0)
                return 0;               /* no outline call seen yet */
        } else if (FDROP_OUTLINE_SITE == 0) {
            FDROP_OUTLINE_SITE = site;
            DIAG_SET(kDiagOutlineSite, (short)(site - proc));
        } else if (site != FDROP_OUTLINE_SITE) {
            FDROP_FINAL_CALL = kFinalBadShape;
            DIAG_SET(kDiagEnd, 2);
            return 0;
        }
        part = host_part();
        if (part == kPartNone)
            return 0;
        if (FDROP_DRAG_STATE == kDragUnread) {
            short k = resolve_own_drag();

            SET_STEP(k);
            FDROP_OVERFLOW = (short)(k == kStepNoRoom);
        }
        DIAG_COUNT(kDiagAnswered);
        FDROP_ACTION_ANSWERED = 1;
        answer_start_point(pt);
        return 1;
    }

    /* The drag routine's own. */
    if (FDROP_OUTLINE_SITE == 0 || ret == FDROP_OUTLINE_SITE) {
        FDROP_LAST_ROUTINE_SITE = ret;  /* the outline: the real point */
        return 0;
    }
    DIAG_SET(kDiagFinalSite, (short)(ret - proc));
    if (ret - FDROP_OUTLINE_SITE <= 0L
        || ret - FDROP_OUTLINE_SITE >= kRoutineSpan) {
        FDROP_FINAL_CALL = kFinalBadShape;
        DIAG_SET(kDiagEnd, 2);
        return 0;
    }
    FDROP_FINAL_CALL = kFinalSeen;      /* the final call: the button is up */
    FDROP_RELEASED_OVER_HOST = over_host_content();
    DIAG_SET(kDiagEnd, (short)(1 + (held ? 10 : 0)
                               + (FDROP_RELEASED_OVER_HOST ? 100 : 0)));
    if (!FDROP_TARGET_IS_SOURCE)
        return 0;                       /* the Finder's own target */
    write_long((unsigned char *)f + kFrameResult, 0L);
    DIAG_COUNT(kDiagAnswered);
    answer_start_point(pt);
    return 1;
#else   /* only ROM drags are followed, and this was not one */
    (void)pt;
    (void)ret;
    (void)a6;
    return 0;
#endif
}
#endif  /* FDROP_SENDER */

/* ------------------------------------------------------------------ */
/* The receiver: the system's Drag Manager                             */
/* ------------------------------------------------------------------ */

/*
 * FDROP_DRAG_MANAGER: this section and append_received_drop.  Where a Drag
 * Manager exists, two handlers on the host window replace everything
 * above, and the system does the sending.  The sender and the receiver
 * fill the same queue, so the host cannot tell which a file came by.
 *
 * The Drag Manager declarations come from Retro68's multiversal
 * interfaces, through <Devices.h>.
 */
#if FDROP_DRAG_MANAGER

/*
 * flavorTypeHFS data: what the Finder puts in a drag for a file.  A
 * struct is safe here, unlike in the Finder's heap: the Drag Manager
 * copies the data into a buffer of ours, so it is aligned as the
 * compiler expects.
 */
typedef struct {
    OSType         fileType;
    OSType         fileCreator;
    unsigned short fdFlags;
    FSSpec         fileSpec;
} FDropHfsFlavor;

/*
 * The smallest 'hfs ' flavor that still identifies the file.  An
 * HFSFlavor ends in a Str63, and a Finder may send only as many name
 * bytes as the name has (NOTES.md, "The Finder's `hfs ` flavor is SHORTER
 * than an `HFSFlavor`").  The minimum is everything up to and including
 * the name's length byte; the rest of the name is checked against the
 * size received.  Computed from the struct, so there is no second number
 * to keep in step.
 */
static long hfs_min_bytes(void)
{
    FDropHfsFlavor shape;

    return (long)((unsigned char *)shape.fileSpec.name
                  - (unsigned char *)&shape) + 1;
}

/*
 * How many files this drag carries, or 0 if it is not a drag of files.
 *
 * Asked before the window is highlighted as well as before the drop is
 * taken, so dragging text over the host window does not highlight it.
 *
 * Every item must be a file: a drag holding anything else is refused
 * whole, never partly taken.
 *
 * `most` is the most it may carry; more returns 0.  A drag larger than
 * the queue is refused the same way, unless the host's room hook enlarges
 * the queue first (receive_handler); the icons go back and
 * fdrop_drag_was_refused tells the host.
 */
static short count_drag_files(DragRef drag, short most)
{
    unsigned short items = 0;
    unsigned short i;

    {
        OSErr e = CountDragItems(drag, &items);

        /* 1000 + the count, so an unwritten word (0) cannot be read as a
           drag of no items. */
        DIAG_SET(kDiagDragItems, e == noErr ? (short)(1000 + items) : e);
        if (e != noErr)
            return 0;
    }
    if (items == 0 || most <= 0 || items > (unsigned short)most)
        return 0;
    for (i = 1; i <= items; i++) {
        unsigned long item = 0;
        long          size = 0;

        if (GetDragItemReferenceNumber(drag, i, &item) != noErr)
            return 0;
        {
            OSErr e = GetFlavorDataSize(drag, item, flavorTypeHFS, &size);

            DIAG_SET(kDiagFlavorSize, e == noErr ? (short)(1000 + size) : e);
            if (e != noErr)
                return 0;
        }
        if (size < hfs_min_bytes())
            return 0;
    }
    return (short)items;
}

/*
 * Call the host's room hook.  The receive handler runs in the host's own
 * context, the one place the queue may be enlarged while a drag arrives.
 * The hook's address is kept as a long in fdrop.S, and ISO C has no
 * conversion between the two, hence the union.
 */
static Boolean call_room_hook(WindowPtr w, short needed)
{
    union {
        long          addr;
        FDropRoomProc proc;
    } r;

    r.addr = FDROP_ROOM_HOOK;
    return (Boolean)(r.proc != 0 && r.proc(w, needed));
}

/* The tracking handler: highlights the host window for a drag it can
   take. */
static pascal OSErr tracking_handler(short message, WindowPtr w,
                                     void *refCon, DragRef drag)
{
    GrafPtr   save;
    RgnHandle rgn;
    Rect      r;

    (void)refCon;
    if (w == 0)
        return noErr;

    DIAG_COUNT(kDiagTrackCalls);
    if (message == kDragTrackingLeaveWindow) {
        (void)HideDragHilite(drag);
        return noErr;
    }
    if (message != kDragTrackingEnterWindow)
        return noErr;
    /*
     * No highlight for a drag the queue cannot take, unless the host can
     * make room when it arrives, so the user sees the refusal before
     * letting go.  The free room is computed as receive_handler computes
     * it, so the window never highlights for a drag it then refuses.
     */
    if (count_drag_files(drag, FDROP_ROOM_HOOK != 0L ? 0x7FFF
                         : (short)(queue_capacity() - queue_depth())) == 0)
        return noErr;                   /* not ours: no highlight */

    /*
     * Set the port before drawing and restore it after: a tracking
     * handler runs inside somebody else's event loop, with whatever
     * port that loop was using.
     */
    GetPort(&save);
    SetPort(w);
    r = w->portRect;
    rgn = NewRgn();
    if (rgn != 0) {
        RectRgn(rgn, &r);
        (void)ShowDragHilite(drag, rgn, true);
        DisposeRgn(rgn);
    }
    SetPort(save);
    return noErr;
}

/* The receive handler: queues every file of the drop, or none. */
static pascal OSErr receive_handler(WindowPtr w, void *refCon, DragRef drag)
{
    FDropHfsFlavor hfs;
    short          n, i, before;
    Point          mouse, pinned;

    (void)refCon;
    DIAG_COUNT(kDiagRecvCalls);
    (void)HideDragHilite(drag);

    /*
     * Released on the title bar or frame: refused and the icons go
     * back, as with the sender (host_part).
     */
    if (GetDragMouse(drag, &mouse, &pinned) != noErr
        || ((WindowPeek)w)->contRgn == 0
        || !PtInRgn(mouse, ((WindowPeek)w)->contRgn))
        return dragNotAcceptedErr;

    n = count_drag_files(drag, 0x7FFF);
    if (n == 0)
        return dragNotAcceptedErr;
    /*
     * Room for all of them, asked at the moment of the drop, since the
     * host drains the queue on its own schedule.  A drag that will not
     * fit is refused whole and the icons go back.
     */
    before = queue_depth();
    if (n > (short)(queue_capacity() - before)
        && (FDROP_ROOM_HOOK == 0L || (long)w != FDROP_HOST_WINDOW
            || !call_room_hook(w, (short)(before + n))
            || n > (short)(queue_capacity() - queue_depth()))) {
        FDROP_REFUSED = 1;              /* reported by fdrop_drag_was_refused */
        return dragNotAcceptedErr;
    }
    before = queue_depth();

    for (i = 0; i < n; i++) {
        unsigned long  item = 0;
        long           size = (long)sizeof hfs;
        long           nameOff = hfs_min_bytes() - 1;
        unsigned char *p = (unsigned char *)&hfs;
        unsigned short j;

        /*
         * Zeroed first: only the front is written, since the name
         * arrives only as long as it is.
         */
        for (j = 0; j < (unsigned short)sizeof hfs; j++)
            p[j] = 0;

        if (GetDragItemReferenceNumber(drag, (unsigned short)(i + 1), &item)
                != noErr
            || GetFlavorData(drag, item, flavorTypeHFS, &hfs, &size, 0)
                != noErr
            || size < hfs_min_bytes()
            || (long)hfs.fileSpec.name[0] + 1 > size - nameOff
            || hfs.fileSpec.name[0] > kNameMax) {
            /*
             * All or nothing: entries are only appended, so restoring
             * the depth removes the files already recorded.  Every item's
             * flavor size was checked above, so this should not happen;
             * it guards against a partial drag.
             */
            set_queue_depth(before);
            return dragNotAcceptedErr;
        }
        /*
         * An FSSpec is a volume, a parent directory and a name: what
         * fdrop_take_drop returns.
         */
        append_received_drop((long)w, hfs.fileSpec.vRefNum, hfs.fileSpec.parID,
                    hfs.fileSpec.name);
    }
    return noErr;
}

#endif  /* FDROP_DRAG_MANAGER */

/* ------------------------------------------------------------------ */
/* The calls the host makes                                            */
/* ------------------------------------------------------------------ */

/*
 * fdrop.h documents this for the host.  In order:
 *
 *   1. Record the window and the queue, and empty the queue.
 *   2. With a Drag Manager: register the two handlers (FDROP_DRAG_MANAGER),
 *      and install nothing else.
 *   3. Otherwise, if a Finder can be running beside the host: install the
 *      trap patches (patch_install), and find the ROM's DragTheRgn for
 *      the Finders that drag through it (FDROP_SYSTEMS_1_1_TO_2_0).
 */
void fdrop_install(WindowPtr onto, void *queue, short capacity,
                   FDropRoomProc room)
{
#if FDROP_DRAG_MANAGER
    union {
        long          addr;
        FDropRoomProc proc;
    } r;
#else
    (void)room;                         /* only the receiver uses it */
#endif

    /*
     * Record the window and its queue before anything can deliver to
     * it.  The queue starts empty: a drop from a previous visit is not
     * something the user still wants.
     */
#if FDROP_DRAG_MANAGER
    r.addr = 0L;
    r.proc = room;
#endif
    FDROP_QUEUE = (long)queue;
    FDROP_QUEUE_CAPACITY = queue != 0 && capacity > 0 ? capacity : 0;
#if FDROP_DRAG_MANAGER
    FDROP_ROOM_HOOK = r.addr;
#endif
    FDROP_REFUSED = 0;
#if FDROP_SENDER
    FDROP_OVERFLOW = 0;
#endif
    FDROP_HOST_WINDOW = (long)onto;
    set_queue_depth(0);

    /*
     * The Drag Manager where there is one, the patches only where there
     * is not.  This is the only place the choice is made.
     */
#if FDROP_ASK_DRAG_MANAGER
    if (fdrop_have_drag_manager()) {
#if FDROP_DRAG_MANAGER
        if (onto != 0) {
            OSErr te = InstallTrackingHandler(tracking_handler, onto,
                                              (void *)0);
            OSErr re = InstallReceiveHandler(receive_handler, onto, (void *)0);

            /*
             * 1 rather than 0 for noErr, so an unwritten word and an
             * installed handler read differently.
             */
            DIAG_SET(kDiagTrackInstall, te == noErr ? 1 : te);
            DIAG_SET(kDiagRecvInstall, re == noErr ? 1 : re);
            (void)te;
            (void)re;
        }
#endif  /* without the receiver, nothing: the sender cannot work beside
           a Drag Manager */
        return;
    }
#endif  /* FDROP_ASK_DRAG_MANAGER */
#if FDROP_SENDER
    if (!fdrop_finder_alongside(onto)) {
        DIAG_SET(kDiagInstall, 8);      /* no Finder to drag from */
        return;
    }
    patch_install();
    /*
     * The ROM's DragTheRgn, for the Finders that drag through it: asked
     * of the trap and believed only if it is the known routine byte for
     * byte, or System 3's patch in front of it (find_rom_dragthergn).
     * Otherwise FDROP_ROM_DRAGTHERGN stays 0 and that route is off.
     */
#if FDROP_SYSTEMS_1_1_TO_2_0
    FDROP_ROM_DRAGTHERGN = 0L;
#if FDROP_ROM_PLUS_AND_LATER && FDROP_SYSTEMS_2_1_TO_3_2
    FDROP_SYS3_DRAG_WRAPPER = 0L;
#endif
    FDROP_ROM_DRAG_FOLLOWED = 0;
    if (FDROP_PATCHES_ON) {
#if FDROP_ROM_64K && FDROP_ROM_PLUS_AND_LATER
        unsigned long dt = (FDROP_TRAP_TABLE == kTrapTableIsRom64)
                           ? rom64_trap_address(kTrapDragTheRgn)
                           : (unsigned long)GetToolTrapAddress(kTrapDragTheRgn);
#elif FDROP_ROM_64K
        unsigned long dt = rom64_trap_address(kTrapDragTheRgn);
#else
        unsigned long dt = (unsigned long)GetToolTrapAddress(kTrapDragTheRgn);
#endif

        FDROP_ROM_DRAGTHERGN = find_rom_dragthergn(dt);
        DIAG_SET(kDiagDragTheRgn, (short)(dt >> 16));
        DIAG_SET(kDiagDragTheRgn + 1, (short)dt);
    }
#endif
    /* What was installed (kDiagInstall, kDiagTrampoline). */
#if FDROP_SYSTEMS_1_1_TO_2_0
#define kDiagInstallRomFound (FDROP_ROM_DRAGTHERGN != 0L ? 4 : 0)
#else
#define kDiagInstallRomFound 0
#endif
#if FDROP_ROM_64K && FDROP_ROM_PLUS_AND_LATER
#define kDiagInstallRom64 (FDROP_TRAP_TABLE == kTrapTableIsRom64 ? 2 : 0)
#elif FDROP_ROM_64K
#define kDiagInstallRom64 (FDROP_PATCHES_ON ? 2 : 0)
#else
#define kDiagInstallRom64 0
#endif
    DIAG_SET(kDiagInstall, (FDROP_PATCHES_ON ? 1 : 0) | kDiagInstallRom64
           | kDiagInstallRomFound);
    DIAG_SET(kDiagTrampoline, (short)(FDROP_TRAMPOLINE >> 16));
    DIAG_SET(kDiagTrampoline + 1, (short)FDROP_TRAMPOLINE);
#endif
}

void fdrop_remove(WindowPtr onto)
{
    /*
     * Leave nothing pointing at a window about to go away.  A queued
     * drop names its window by address, and the host's next window may
     * get the same address, so a leftover entry would arrive in a window
     * it was never dropped on.
     */
    FDROP_HOST_WINDOW = 0;
    set_queue_depth(0);
    FDROP_QUEUE = 0L;                   /* the host may free it now */
    FDROP_QUEUE_CAPACITY = 0;
#if FDROP_DRAG_MANAGER
    FDROP_ROOM_HOOK = 0L;
#endif

    /*
     * A handler left registered would point into a code resource about
     * to be unloaded, as a trap patch left installed would.
     */
#if FDROP_ASK_DRAG_MANAGER
    if (fdrop_have_drag_manager()) {
#if FDROP_DRAG_MANAGER
        if (onto != 0) {
            (void)RemoveTrackingHandler(tracking_handler, onto);
            (void)RemoveReceiveHandler(receive_handler, onto);
        }
#else
        (void)onto;
#endif
        return;
    }
#else
    (void)onto;
#endif
#if FDROP_SENDER
    patch_remove();
#endif
}

/*
 * fdrop.h lists the eleven words.  Words 1 and 5 to 10 are always zero
 * and are not reused, so older logs still read correctly.
 */
void fdrop_diag(short *out)
{
    out[0] = kRecPosition;
    out[1] = 0;
    out[2] = kRecSelected;
#if FDROP_SENDER
    out[3] = FDROP_LAST_DROP_COUNT;
#if FDROP_DIAG
    out[4] = (short)(FDROP_DRAGS_RECOGNISED * 100 + FDROP_STEP);
#else
    out[4] = (short)(FDROP_DRAGS_RECOGNISED * 100);
#endif
#else   /* the sender's words: zero without it */
    out[3] = 0;
    out[4] = 0;
#endif
    out[5] = 0;
    out[6] = 0;
    out[7] = 0;
    out[8] = 0;
    out[9] = 0;
    out[10] = 0;
#if FDROP_DIAG
    {
        short k;

#if FDROP_SENDER && FDROP_ROM_PLUS_AND_LATER
        unsigned char *b = watch_block();

        if (b != 0) {
            for (k = 0; k < 20; k++)
                DIAG_SET(kDiagPresses + k,
                         read_word(b + FDROP_WATCH_PRESSES + 2 * k));
            DIAG_SET(kDiagWatchBad, read_word(b + FDROP_WATCH_BAD_TICKS));
            DIAG_SET(kDiagWatchTicks, read_word(b + FDROP_WATCH_TICKS));
            DIAG_SET(kDiagWatchFinder, read_word(b + FDROP_WATCH_FINDER_TICKS));
            for (k = 0; k < 2; k++) {
                DIAG_SET(kDiagWatchFw + k,
                         read_word(b + FDROP_WATCH_FINDWINDOW_SEEN + 2 * k));
                DIAG_SET(kDiagWatchGm + k,
                         read_word(b + FDROP_WATCH_GETMOUSE_SEEN + 2 * k));
                DIAG_SET(kDiagWatchName + k,
                         read_word(b + FDROP_WATCH_APP_NAME + 2 * k));
            }
        }
#endif
        for (k = 0; k < kDiagExtraWords; k++)
            out[11 + k] = FDROP_DIAG_EXTRA[k];
    }
#endif
}

/*
 * A Finder drag that ended on the host window: its items were written
 * past the queue's depth during the drag (resolve_own_drag), and here
 * they are counted in or discarded.
 *
 * This runs at the host's idle time because it cannot run inside the
 * drag.  The Finder's drag loop gives a desk accessory no null events, so
 * by the time this runs the button is up.
 *
 * The items are counted in only if both ends agree the drop was ours and
 * the drag was seen to its end:
 *
 *   FDROP_TARGET_IS_SOURCE: the Finder's last target was the one this
 *     code gave it, the window the icons came from;
 *   FDROP_FINAL_CALL is kFinalSeen: the final _GetMouse was seen, so the
 *     offset was cleared and the Finder is putting the icons back;
 *   FDROP_RELEASED_OVER_HOST: the pointer was over the host window when
 *     the button came up.
 *
 * The ends can disagree only if the pointer crossed the window's edge in
 * the last pass, and either way nothing is taken: off the window with
 * the target ours, the Finder puts the icons back; on it with the
 * Finder's target, the Finder has moved them.
 *
 * The depth may have gone down since the drag was resolved, if the host
 * took or discarded entries first.  Neither touches what lies past the
 * depth, so the drag's entries are moved down to the depth and counted
 * in.  A depth that has gone up past where they begin means something
 * was written over them, and the drag is refused whole.
 */
void fdrop_idle(void)
{
#if FDROP_SENDER
    if (FDROP_PENDING_COUNT > 0) {
        short at = queue_depth();

        DIAG_SET(kDiagDecision, (short)(FDROP_TARGET_IS_SOURCE * 10
                                        + FDROP_RELEASED_OVER_HOST));
        if (FDROP_TARGET_IS_SOURCE && FDROP_RELEASED_OVER_HOST
            && FDROP_FINAL_CALL == kFinalSeen
            && at >= 0 && at <= FDROP_PENDING_AT) {
            if (at < FDROP_PENDING_AT) {
                unsigned char *to = queue_entry(at);
                unsigned char *from = queue_entry(FDROP_PENDING_AT);
                long           i;
                long           bytes = (long)FDROP_PENDING_COUNT * kEntryBytes;

                for (i = 0; i < bytes; i++)
                    to[i] = from[i];
            }
            set_queue_depth((short)(at + FDROP_PENDING_COUNT));
            FDROP_LAST_DROP_COUNT = FDROP_PENDING_COUNT;
            SET_STEP(kStepDropTaken);
        }
        FDROP_PENDING_COUNT = 0;
    }
    /*
     * A drag the sender refused for lack of room is reported only if it
     * was a drop: released over the host window with the Finder's target
     * ours (the icons going back), by the same tests as above.
     */
    if (FDROP_OVERFLOW && FDROP_FINAL_CALL != kFinalNotYet) {
        if (FDROP_TARGET_IS_SOURCE && FDROP_RELEASED_OVER_HOST
            && FDROP_FINAL_CALL == kFinalSeen)
            FDROP_REFUSED = 1;
        FDROP_OVERFLOW = 0;
    }
#endif  /* FDROP_SENDER: without the sender there is nothing to do here */
}

/*
 * Take the next file dropped on this window, if there is one: an FSSpec
 * in all but type (volume reference number, directory, name).  One file
 * per call.
 *
 * An entry for another window is discarded rather than skipped: a drop
 * elsewhere will never become this window's.
 */
Boolean fdrop_take_drop(WindowPtr onto, short *vRefNum, long *dirID,
                        StringPtr name)
{
    const unsigned char *e;
    short i, len;

    while (queue_depth() > 0) {
        e = queue_entry(0);
        if (read_long(&e[0]) != (long)onto) {
            pop_front_entry();
            continue;
        }

        *vRefNum = (short)(((unsigned short)e[4] << 8) | e[5]);
        *dirID   = read_long(&e[6]);    /* the layout: write_entry */

        len = (short)e[10];
        if (len > kNameMax)             /* never: write_entry stops here */
            len = kNameMax;
        for (i = 0; i <= len; i++)
            name[i] = (i == 0) ? (unsigned char)len : e[10 + i];
        pop_front_entry();
        return true;
    }
    return false;
}

/*
 * Swap the host's queue for another.  What is waiting, and what the
 * sender has written past it for a drag not yet counted in
 * (FDROP_PENDING_COUNT), is copied across, and the old queue is returned
 * in *old for the host to free.
 *
 * Safe from the host's own code at any time: the sender writes only
 * inside the Finder's drag, which never runs while the host does, and
 * the receive handler calls this only through `room`.
 */
Boolean fdrop_replace_queue(WindowPtr onto, void *queue, short capacity,
                      void **old)
{
    unsigned char *from = (unsigned char *)FDROP_QUEUE;
    unsigned char *to = (unsigned char *)queue;
    short          keep = queue_depth();
    long           i, bytes;

    if ((long)onto != FDROP_HOST_WINDOW || onto == 0 || queue == 0)
        return false;
#if FDROP_SENDER
    if (FDROP_PENDING_COUNT > 0
        && FDROP_PENDING_AT + FDROP_PENDING_COUNT > keep)
        keep = (short)(FDROP_PENDING_AT + FDROP_PENDING_COUNT);
#endif
    if (capacity < keep)
        return false;
    bytes = (long)keep * kEntryBytes;
    for (i = 0; i < bytes; i++)
        to[i] = from[i];
    FDROP_QUEUE = (long)queue;
    FDROP_QUEUE_CAPACITY = capacity;
    if (old != 0)
        *old = from;
    return true;
}

/*
 * Whether a drag onto this window was refused for lack of room since the
 * last call: set by the receive handler, and by fdrop_idle for a drag the
 * sender refused that the user released over the window.
 */
Boolean fdrop_drag_was_refused(WindowPtr onto)
{
    Boolean was = (Boolean)(FDROP_REFUSED != 0
                            && (long)onto == FDROP_HOST_WINDOW);

    FDROP_REFUSED = 0;
    return was;
}

/*
 * Discard everything still waiting and return how many entries were this
 * window's, for a host whose own list filled up part-way through a drag:
 * it can report the number once rather than have the rest arrive later
 * when nobody expects them.
 */
short fdrop_forget_drops(WindowPtr onto)
{
    short n = queue_depth();
    short mine = 0;
    short i;

    for (i = 0; i < n; i++)
        if (read_long(queue_entry(i)) == (long)onto)
            mine = (short)(mine + 1);
    set_queue_depth(0);
    return mine;
}
