/*
 * fdrop.h — FinderDrop's interface: what a host program calls.
 *
 * SPDX-License-Identifier: 0BSD
 * Copyright (C) 2026 by the FinderDrop authors (LICENSE).
 *
 * The host is the program (a desk accessory, a control panel or an
 * application) whose window files are dropped on: the host window.
 *
 * Eight calls, plus three static inline questions a host can ask without
 * loading the library: fdrop_have_drag_manager, fdrop_finder_alongside
 * and fdrop_can_drop.  The rest is in fdrop.c and fdrop.S, including the
 * library's state, which lives in the code resource because a trap patch
 * has no A5 world.  The drop queue belongs to the host, which passes it
 * to fdrop_install.
 *
 * fdrop_install patches nothing where the system has a Drag Manager (it
 * registers handlers with it instead), or where no Finder can be running
 * beside the host (an application, or a desk accessory opened in one,
 * without MultiFinder).  So a host may call all of these unconditionally.
 *
 * The library includes nothing of the program it is built into.
 */
#ifndef FDROP_H
#define FDROP_H

/* The version as a string, and as major * 10000 + minor * 100 + fix
   (which still sorts after 0.1's number, 1). */
#define FDROP_VERSION     "0.1.1"
#define FDROP_VERSION_NUM 101

/*
 * The size of one queued drop: a window (4), a volume (2), a directory
 * (4) and a name (64: a length byte and up to 63 characters, see
 * fdrop_take_drop).  Outside the C declarations so fdrop.S can use it.
 */
#define FDROP_ENTRY_BYTES 74

/*
 * The sender runs inside a _GetMouse patch called by the Finder's drag,
 * so it spends the Finder's stack, not the host's.  It goes deepest the
 * first time a drag reaches the host window, in resolve_own_drag and its
 * File Manager calls; nothing on that path grows with the queue.
 * FDROP_DIAG_STACK (fdrop.c) measures the room left; the README has the
 * figures.
 */

/*
 * FDROP_DIAG_WORDS is the most fdrop_diag writes: the buffer size a
 * caller needs.  FDROP_DIAG_EXTRA_WORDS is how many extra words an
 * FDROP_DIAG build adds; both halves of the library use it.
 */
#define FDROP_DIAG_EXTRA_WORDS  104
#define FDROP_DIAG_WORDS        (11 + FDROP_DIAG_EXTRA_WORDS)

/*
 * The diagnostic watch's block (fdrop.c, watch_install): a VBLTask, then
 * the byte offsets below, then the task's code from fdrop.S, copied in
 * at FDROP_WATCH_CODE.  Here because fdrop.S and fdrop.c both use them.
 */
#define FDROP_WATCH_FINDWINDOW_ENTRY  14  /* address of _FindWindow's entry */
#define FDROP_WATCH_GETMOUSE_ENTRY    18  /*   and of _GetMouse's */
#define FDROP_WATCH_FINDWINDOW_WANT   22  /* what it should hold: trampoline */
#define FDROP_WATCH_GETMOUSE_WANT     26  /*   and the trampoline + 6 */
#define FDROP_WATCH_BAD_TICKS         30  /* ticks either held anything else */
#define FDROP_WATCH_FINDWINDOW_SEEN   32  /* at the last bad tick: */
#define FDROP_WATCH_GETMOUSE_SEEN     36  /*   both entries, and */
#define FDROP_WATCH_APP_NAME          40  /*   CurApName's first four bytes */
#define FDROP_WATCH_TICKS             44  /* ticks watched */
#define FDROP_WATCH_FINDER_TICKS      46  /* of those, with Finder current */
#define FDROP_WATCH_DIAG_AT           48  /* the address of FDROP_DIAG_EXTRA */
#define FDROP_WATCH_BUTTON_DOWN       52  /* the button was down last tick */
#define FDROP_WATCH_PRESS_START       54  /* 3 counters at the press */
#define FDROP_WATCH_PRESSES           60  /* 4 presses, 5 words, newest 1st */
#define FDROP_WATCH_CODE             100

/*
 * ---- build switches ----
 *
 * Each is 1 unless the build defines it 0.  The same values must reach
 * fdrop.c, fdrop.S and the host.  Any combination builds, including none,
 * which is a library that takes nothing.
 *
 * Four switches choose the Systems a drop is taken on:
 *
 *   FDROP_SYSTEMS_1_1_TO_2_0     Finder 1.1g (System 1.1) and System 2.0's
 *                                Finders 1.1 and 4.1, which drag an icon
 *                                with the ROM's _DragGrayRgn.  The sender
 *                                follows the drag inside the ROM routine.
 *
 *   FDROP_SYSTEMS_2_1_TO_3_2     Finders 5.0 to 5.3, which drag the same
 *                                way but moved the name, the selected bit
 *                                and the file number in an icon's record,
 *                                gave a disk's record a name, and on the
 *                                Plus ROM have their System patch
 *                                DragTheRgn.  It extends the switch above
 *                                and does nothing without it.
 *
 *   FDROP_SYSTEMS_3_3_TO_6_0_8   Finders 5.4 to 6.1.8, which have a drag
 *                                routine of their own.  The sender
 *                                recognises it at _FindWindow and checks
 *                                each item against the HFS catalog, or on
 *                                an MFS volume by its file number.
 *
 *   FDROP_DRAG_MANAGER           System 7.5 and later, and 7.0 or 7.1 with
 *                                Apple's Drag and Drop extension: two
 *                                handlers registered with the system's
 *                                Drag Manager.
 *
 * A switch that is off removes its code at compile time, so even a host
 * linked without --gc-sections carries none of it.
 * examples/check_switches.sh checks this by name, for these switches and
 * for FDROP_ROM_64K and FDROP_ROM_PLUS_AND_LATER below.
 *
 * Which to build: a control panel cannot exist before System 4.0, and the
 * sender serves an application only under MultiFinder (4.2 and later), so
 * neither can use the first two.  A desk accessory for a Macintosh 128K
 * needs only FDROP_SYSTEMS_1_1_TO_2_0.  A host for System 7.5 and later
 * needs only FDROP_DRAG_MANAGER, which patches nothing.
 *
 * On a System whose switch is off, a drag is left to the Finder, and
 * fdrop_can_drop says so where it can tell.  With FDROP_DRAG_MANAGER off
 * a machine with a Drag Manager gets nothing, because the sender cannot
 * work beside one.  With FDROP_SYSTEMS_3_3_TO_6_0_8 off and
 * FDROP_SYSTEMS_1_1_TO_2_0 on, _FindWindow is still patched and passes
 * straight on, so the trampoline has the same layout in every build that
 * patches.
 *
 * FDROP_SENDER, worked out below, is not a switch: it is set when
 * FDROP_SYSTEMS_1_1_TO_2_0 or FDROP_SYSTEMS_3_3_TO_6_0_8 is, and covers
 * the trap-patching half.
 */
/* The switches' former names are refused, so that an old
   -D flag is not silently ignored. */
#if defined(FDROP_ROM_ROUTE) || defined(FDROP_FINDER5) \
    || defined(FDROP_OWN_ROUTE) || defined(FDROP_RECEIVER) \
    || defined(FDROP_ROM64K) || defined(FDROP_ROMPLUS) || defined(FDROP_STK)
#error "FinderDrop's build switches were renamed: see fdrop.h"
#endif
#ifndef FDROP_SYSTEMS_1_1_TO_2_0
#define FDROP_SYSTEMS_1_1_TO_2_0    1
#endif
#ifndef FDROP_SYSTEMS_2_1_TO_3_2
#define FDROP_SYSTEMS_2_1_TO_3_2    1
#endif
#ifndef FDROP_SYSTEMS_3_3_TO_6_0_8
#define FDROP_SYSTEMS_3_3_TO_6_0_8  1
#endif
#ifndef FDROP_DRAG_MANAGER
#define FDROP_DRAG_MANAGER          1
#endif

/*
 * Two switches for the machine rather than the System: which ROM's trap
 * table the sender can patch.  They mean nothing without the sender.
 *
 *   FDROP_ROM_64K              the 64K ROM of the Macintosh 128K and
 *                              512K, whose trap table holds word offsets
 *                              and is patched by a path of its own
 *                              (fdrop.c, patch_install_rom64).  Not
 *                              needed if the oldest target is a 512Ke or
 *                              a Plus.
 *
 *   FDROP_ROM_PLUS_AND_LATER   the Plus ROM and later: the longword trap
 *                              table, and what only those machines have
 *                              (MultiFinder, a second copy of the library
 *                              to share a trampoline with, a processor
 *                              cache to flush).  Not needed by a desk
 *                              accessory for the Macintosh 128K alone.
 *
 * On a ROM whose switch is off the sender installs nothing, as on any
 * machine it cannot identify; so without FDROP_ROM_PLUS_AND_LATER nothing
 * is taken on a 512Ke or a Plus, even under System 1.1.  On a supported
 * ROM the patches go in whatever the Finder, and a drag from a Finder
 * whose switch is off is passed through untouched.
 */
#ifndef FDROP_ROM_64K
#define FDROP_ROM_64K             1
#endif
#ifndef FDROP_ROM_PLUS_AND_LATER
#define FDROP_ROM_PLUS_AND_LATER  1
#endif
#if FDROP_SYSTEMS_1_1_TO_2_0 || FDROP_SYSTEMS_3_3_TO_6_0_8
#define FDROP_SENDER  1
#else
#define FDROP_SENDER  0
#endif

/*
 * Two more, worked out rather than passed.
 *
 * FDROP_PATCH_FINDWINDOW: whether _FindWindow is patched.  Only
 * FDROP_SYSTEMS_3_3_TO_6_0_8 uses it, but a build for the Plus ROM and
 * later patches it anyway, because another copy of the library that does
 * use it may take over the trampoline (fdrop.c, "The trampoline").  The 64K ROM
 * shares no trampoline, so a build for it without either patches
 * _GetMouse alone, through a trampoline of one jump.
 *
 * FDROP_ASK_DRAG_MANAGER: whether to ask for a Drag Manager.  The
 * receiver needs to know, and so does a sender that could run beside
 * one, in order to stand aside.  A build for the 64K ROM alone with no
 * receiver never meets one and does not ask.
 */
#if FDROP_SENDER && (FDROP_SYSTEMS_3_3_TO_6_0_8 || FDROP_ROM_PLUS_AND_LATER)
#define FDROP_PATCH_FINDWINDOW  1
#else
#define FDROP_PATCH_FINDWINDOW  0
#endif
#if FDROP_DRAG_MANAGER || (FDROP_SENDER && FDROP_ROM_PLUS_AND_LATER)
#define FDROP_ASK_DRAG_MANAGER  1
#else
#define FDROP_ASK_DRAG_MANAGER  0
#endif

/* The two traps the sender patches, and a trap's index in its table. */
#define FDROP_TRAP_FINDWINDOW  0xA92C
#define FDROP_TRAP_GETMOUSE    0xA972
#define FDROP_TRAP_INDEX(t)    ((long)((t) & 0x3FF))

#ifndef __ASSEMBLER__

#include <Dialogs.h>
#include <Windows.h>

/*
 * ---- questions a host may ask without loading the library ----
 *
 * Static inline, so a host that keeps FinderDrop in a separate segment or
 * code resource can ask whether a drop is possible without loading it.
 * fdrop.c calls the same functions, so the answers cannot disagree.
 * fdrop_table_holds_traps, fdrop_trap_table and fdrop_shell_is_current
 * are helpers of the others; a host does not need them.
 */
/*
 * Whether the system has its own Drag Manager.  If it does, the host
 * registers handlers and the Finder sends; everything else in the
 * library is for systems without one.
 *
 * Asked of Gestalt rather than inferred from the System version: 7.5
 * ships a Drag Manager, but 7.0 and 7.1 have one only with Apple's
 * extension installed.
 *
 * The version is read for one thing: _Gestalt does not exist before
 * System 6.0.4.  SysVersion (0x015A, BCD) answers that without a trap.
 * Below System 4.1 the word is still below 0x0604: the Plus ROM clears it
 * at boot, and on the 64K ROM the System's patch writes its own version
 * there (NOTES.md, "SysVersion before System 4.1").
 */
static inline Boolean fdrop_have_drag_manager(void)
{
    register long d0 __asm__("d0") = 0x64726167L;   /* 'drag' */
    register long a0 __asm__("a0");
    short sysv = *(short *)0x015AL;

    if ((unsigned short)sysv < 0x0604)
        return false;                   /* no Gestalt to ask */

    /* A trap may change any of D0-D2/A0-A1, so D1, D2 and A1 are
       declared clobbered too; otherwise the compiler could keep a value
       in one of them across the trap. */
    __asm__ volatile (".short 0xA1AD"
                      : "=d"(d0), "=a"(a0) : "0"(d0)
                      : "d1", "d2", "a1", "memory");
    if ((OSErr)d0 != noErr)
        return false;
    return (Boolean)((a0 & 1L) != 0);   /* gestaltDragMgrPresent */
}

/* Whether the table at `base`, of `entries` longwords, holds `fw` and
   `gm` at _FindWindow's and _GetMouse's entries. */
static inline Boolean fdrop_table_holds_traps(long base, long entries,
                                          unsigned long fw, unsigned long gm)
{
    const unsigned long *t = (const unsigned long *)base;

    return (Boolean)(FDROP_TRAP_INDEX(FDROP_TRAP_FINDWINDOW) < entries
                     && FDROP_TRAP_INDEX(FDROP_TRAP_GETMOUSE) < entries
                     && t[FDROP_TRAP_INDEX(FDROP_TRAP_FINDWINDOW)] == fw
                     && t[FDROP_TRAP_INDEX(FDROP_TRAP_GETMOUSE)] == gm);
}

/* The Toolbox trap table, or 0 if the machine does not show which one
 * it uses: the table whose entries for both traps hold what
 * GetToolTrapAddress reports, which cannot match by accident. */
static inline unsigned long *fdrop_trap_table(void)
{
    unsigned long fw = (unsigned long)GetToolTrapAddress(FDROP_TRAP_FINDWINDOW);
    unsigned long gm = (unsigned long)GetToolTrapAddress(FDROP_TRAP_GETMOUSE);
    /* 128K ROM: 512 entries at 0x0C00.  SE, II and later: 1024 at 0x0E00. */
    Boolean small = fdrop_table_holds_traps(0x0C00L, 512L, fw, gm);
    Boolean large = fdrop_table_holds_traps(0x0E00L, 1024L, fw, gm);

    if (small == large)
        return 0;                       /* neither, or both: not a guess */
    return (unsigned long *)(small ? 0x0C00L : 0x0E00L);
}

/*
 * Whether the current application (CurApName, $0910) is the shell
 * (FinderName, $02E0).  This is the library's only test for "the Finder
 * is running", also used by the ROM route (fdrop.c, arm_rom_drag).  It
 * compares against the shell's name rather than the word "Finder"
 * because that is the name the system launched it by.
 */
static inline Boolean fdrop_shell_is_current(void)
{
    const unsigned char *cur = (const unsigned char *)0x0910L;   /* CurApName */
    const unsigned char *shell = (const unsigned char *)0x02E0L; /* FinderName */
    short i;

    if (shell[0] == 0 || shell[0] > 15 || cur[0] != shell[0])
        return false;
    for (i = 1; i <= (short)shell[0]; i++)
        if (cur[i] != shell[i])
            return false;
    return true;
}

/*
 * Whether a Finder can be running beside this host, which is the only
 * case the sender serves.
 *
 * Under MultiFinder one always is.  Without it, only when the current
 * application is the shell and the host is a desk accessory or control
 * panel opened over it.  An application (or a desk accessory opened in
 * one) has replaced the Finder, so there is nothing to drag from, and
 * installing nothing also leaves no patch pointing into an application
 * heap that ExitToShell reuses.
 *
 * MultiFinder is detected by _OSDispatch ($A88F), which before System 7
 * is implemented only while it runs.  The 64K ROM never ran it.
 *
 * Systems 1.1 to 3.2 launch the shell by name, so an application renamed
 * Finder matches too.  Without MultiFinder a matching name therefore
 * counts only for a desk accessory's window (a control panel's is one),
 * whose windowKind is the driver's negative reference number.  An `onto`
 * of 0 is answered as for an application.
 */
static inline Boolean fdrop_finder_alongside(WindowPtr onto)
{
#if FDROP_ROM_PLUS_AND_LATER  /* the 64K ROM: no such table, no MultiFinder */
    unsigned long *t = fdrop_trap_table();

    if (t != 0 && t[FDROP_TRAP_INDEX(0xA88F)] != t[FDROP_TRAP_INDEX(0xA89F)])
        return true;                    /* MultiFinder: _OSDispatch is in */
#endif
    if (onto == 0 || ((WindowPeek)onto)->windowKind >= 0)
        return false;                   /* not a desk accessory's window */
    return fdrop_shell_is_current();
}

/*
 * Whether fdrop_install has anything to install: the system's Drag
 * Manager, or, with the sender built, a Finder beside the host.  False
 * means no drop can happen and the library need not be loaded.
 *
 * True is not a promise.  The sender still installs nothing where it
 * cannot identify the trap table, nor on the 64K ROM when neither heap
 * gives a trampoline within the ROM's reach (fdrop.c,
 * patch_install_rom64), or when _GetMouse, _FindWindow and _Button are
 * all patched in RAM, since that ROM's table is recognised by an entry
 * still pointing into ROM (fdrop.c, rom64_table_present).
 *
 * `onto` is the window fdrop_install would be given.
 */
static inline Boolean fdrop_can_drop(WindowPtr onto)
{
#if FDROP_ASK_DRAG_MANAGER
    if (fdrop_have_drag_manager())
        return (Boolean)(FDROP_DRAG_MANAGER != 0);
#endif
#if FDROP_SENDER
    return fdrop_finder_alongside(onto);
#else
    (void)onto;
    return false;
#endif
}

/*
 * `onto` is the host window, here and in fdrop_take_drop and
 * fdrop_forget_drops.  The sender finds it through the window list, but
 * the Drag Manager registers handlers per window, so every call takes it.
 *
 * One window per copy of the library: installing on a second window
 * without removing from the first leaves the first window's Drag Manager
 * handlers registered with nowhere for their drops to go.
 *
 * ---- the queue ----
 *
 * `queue` is `capacity` entries of FDROP_ENTRY_BYTES, both chosen by the
 * host.  A drag of more items than there is room for is refused whole
 * (the icons go back) and fdrop_drag_was_refused reports it; taking part of a
 * selection would hand over something the user did not mean.
 *
 * The queue must not move or be freed until after fdrop_remove (use a
 * pointer or a locked handle's contents): the sender writes into it from
 * inside the Finder's drag.
 *
 * Without a Drag Manager a drag gets the capacity and no more, since
 * nothing can be allocated inside the Finder's drag.  With one, `room`
 * may be given: a host function the receive handler calls, in the host's
 * own context, when a drag needs `needed` entries in all (waiting plus
 * new) and the queue holds fewer.  It may install a bigger queue with
 * fdrop_replace_queue and return true; false, or a queue still too small,
 * refuses the drag.  Pass 0 for none.
 *
 * A desk accessory must set its window's windowKind to its reference
 * number before fdrop_install (as it must for its events anyway); without
 * MultiFinder that is how the sender tells it from an application
 * started as the shell (fdrop_finder_alongside).
 *
 * Call fdrop_remove when the window closes, and a desk accessory must
 * also call it on the goodbye kiss (dNeedGoodbye set; a Control call with
 * csCode -1), whichever comes first.  Under MultiFinder an accessory
 * opened with Option held lives in the front application's layer, and
 * when that application quits its Close routine never runs.  The example
 * accessory does both (examples/da; NOTES.md, "The goodbye kiss: what an
 * accessory gets when its heap goes, and the example now takes it").
 */
typedef Boolean (*FDropRoomProc)(WindowPtr onto, short needed);

void    fdrop_install(WindowPtr onto, void *queue, short capacity,
                      FDropRoomProc room);
void    fdrop_remove(WindowPtr onto);

/*
 * Replace the queue for the same window.  What is waiting is copied into
 * `queue`, and the old queue is returned in *old for the host to free.
 * Returns false, changing nothing, if `capacity` is smaller than what is
 * waiting or `onto` is not the installed window.  Call it from `room` or
 * any time the host's own code runs: the Finder's drag never runs then.
 */
Boolean fdrop_replace_queue(WindowPtr onto, void *queue, short capacity,
                      void **old);

/*
 * Whether a drag onto this window was refused for lack of room since the
 * last call, so the host can tell the user why the icons went back.  Only
 * a drag released over the window counts.  It says whether, not how
 * many: the sender stops counting at the first item that does not fit.
 */
Boolean fdrop_drag_was_refused(WindowPtr onto);

/*
 * Call often: every pass of an application's event loop, every accRun of
 * a desk accessory, every nulDev of a control panel.  A Finder drag that
 * ended on the host window is added to the queue here, after the Finder
 * has let go; then call fdrop_take_drop until it returns false.
 */
void    fdrop_idle(void);

/*
 * Diagnostic words about the sender, for a host to show or log:
 *
 *   0  the record position offset (fdrop.c, kRecPosition)
 *   1  zero
 *   2  the selected flag's offset (fdrop.c, kRecSelected)
 *   3  how many files the last drop carried
 *   4  100 times the Finder drags recognised, plus, in an FDROP_DIAG
 *      build, how far the last one got (fdrop.c, kStep...)
 *   5-10  zero
 *
 * The zero words stay unused so older logs, which cite words by number,
 * still read correctly.  An FDROP_DIAG build appends FDROP_DIAG_EXTRA_WORDS
 * more (fdrop.c, kDiag...); the buffer must be FDROP_DIAG_WORDS long.
 */
void    fdrop_diag(short *out);

/*
 * Take the next dropped item: one per call, so call until it returns
 * false.  A drag of several files is several drops.
 *
 * `name` is a Str63 (64 bytes), as Standard File's are: HFS names are 1
 * to 31 characters, MFS names up to 63.  A name is never shortened (the
 * shortened name could be another file's), so a longer one, which no
 * Finder writes, refuses the whole drag.
 *
 * An item may come from an ejected disk whose icons the Finder still
 * shows.  Nothing may ask for the disk during the drag, so the item is
 * handed over as the Finder recorded it; the host's first File Manager
 * call on it asks for the disk, as the Finder's own copy does, and
 * reports any error.
 */
Boolean fdrop_take_drop(WindowPtr onto, short *vRefNum, long *dirID,
                      StringPtr name);

/*
 * Discard everything still waiting (for a host whose own list filled up
 * part-way through a drag) and return how many entries were this
 * window's, so the host can tell the user how many were dropped.
 */
short   fdrop_forget_drops(WindowPtr onto);

#endif  /* __ASSEMBLER__ */

#endif
