/*
 * finderdrop_da.c — FinderDrop in a desk accessory.
 *
 * SPDX-License-Identifier: 0BSD
 * Copyright (C) 2026 by the FinderDrop authors (LICENSE).
 *
 * A desk accessory with one window.  Drag files, folders or disks from the
 * Finder onto the window and it lists each one.  Built with
 * -DFDROP_DIAG=1, it also shows the library's diagnostic words.  It runs
 * from System 1.1 to Mac OS 9.
 *
 * The FinderDrop calls, and where this file makes them:
 *
 *   fdrop_install           in da_open, after the window is made
 *   fdrop_idle              in da_control, on every accRun
 *   fdrop_take_drop         in take_drops, after fdrop_idle, until it
 *                           returns false
 *   fdrop_drag_was_refused  in take_drops, to report a drag too big for
 *                           the queue
 *   fdrop_remove            in remove_finderdrop, called from da_close
 *                           and on the goodbye kiss in da_control
 *
 * What a desk accessory must do for FinderDrop:
 *
 *   - Give FinderDrop a queue that does not move until fdrop_remove.
 *     Here it is inside the state block, which is a Ptr.
 *   - Set the window's windowKind to the DA's reference number before
 *     fdrop_install.
 *   - Call fdrop_remove before the code goes away: first thing in Close,
 *     and also on the goodbye kiss.  Under MultiFinder a DA opened with
 *     Option held lives in the front application's heap, and when that
 *     application quits the DA gets the goodbye kiss and no Close.
 *
 * A DA is a code resource: no globals (the state is in a block reached
 * through dCtlStorage) and no absolute addresses (build.sh checks).  The
 * DRVR header, with its flags and entry points, is da_header.S.
 */
#include <Multiverse.h>
#include "fdrop.h"

/* The window. */
#define WIN_L   40
#define WIN_T   60
#define WIN_W   368
#define WIN_H   248

#define LINE_HEIGHT  11         /* Geneva 9 */
#define SQUARE_SIZE  12         /* the squares along the bottom */
#define LINE_BYTES   80         /* one line of text, length byte included */

/*
 * How many items one drag may bring, which is also how many lines are
 * shown.  A drag of more is refused whole and the icons go back.
 * -DkDrops=1 builds a DA that takes one file at a time.
 */
#ifndef kDrops
#define kDrops  8
#endif

/* The Control calls the Desk Manager makes. */
#define accEvent  64            /* an event for our window */
#define accRun    65            /* periodic time, every drvrDelay ticks */
#define goodBye   (-1)          /* the heap we live in is about to go */

/* Everything the DA keeps.  It has no globals, so this is a block that
 * dCtlStorage points to. */
typedef struct {
    WindowPtr      window;
    Boolean        usesDragManager;  /* set once, at install */
    unsigned short received;         /* items received since it opened */
    unsigned short refusedDrags;     /* drags refused for being too big */
    unsigned short nextLine;         /* the line overwritten next */
    unsigned short lineCount;        /* how many lines hold an item */
    Boolean        finderDropRemoved;
    unsigned char  lines[kDrops][LINE_BYTES];   /* the last kDrops items */

    /* FinderDrop's queue.  It is inside this block, which is a Ptr and
     * so never moves. */
    unsigned char  queue[kDrops * FDROP_ENTRY_BYTES];
#if FDROP_DIAG
    short          diag[FDROP_DIAG_WORDS];
#endif
} DAState;

/* Called from da_header.S. */
short da_open(void *pb, DCtlPtr dce);
short da_nothing(void *pb, DCtlPtr dce);
short da_control(CntrlParam *pb, DCtlPtr dce);
short da_close(void *pb, DCtlPtr dce);

/* ------------------------------------------------------------------ */
/* Building a line of text                                             */
/* ------------------------------------------------------------------ */

/*
 * Each appends to a Pascal string (what DrawString takes) of LINE_BYTES.
 * Text past the end is dropped: a 63-byte name and a 27-byte volume name
 * with the words around them do not always fit, and the last line sits
 * just before FinderDrop's queue in DAState.
 */
static void append_char(unsigned char *s, char c)
{
    if (s[0] < LINE_BYTES - 1)
        s[++s[0]] = (unsigned char)c;
}

static void append_cstring(unsigned char *s, const char *text)
{
    while (*text)
        append_char(s, *text++);
}

static void append_pstring(unsigned char *s, const unsigned char *p)
{
    short i;

    for (i = 1; i <= (short)p[0]; i++)
        append_char(s, (char)p[i]);
}

/* A signed number in decimal, by subtraction: a signed 32-bit divide
 * would need __divsi3, which runtime.c does not provide. */
static void append_number(unsigned char *s, long n)
{
    static const long powers[] = { 1000000000L, 100000000L, 10000000L,
                                   1000000L, 100000L, 10000L, 1000L, 100L,
                                   10L, 1L };
    Boolean started = false;
    short   i;

    if (n < 0) {
        append_char(s, '-');
        n = -n;
    }
    for (i = 0; i < 10; i++) {
        char digit = '0';

        while (n >= powers[i]) {
            n -= powers[i];
            digit++;
        }
        if (digit != '0' || started || i == 9) {
            append_char(s, digit);
            started = true;
        }
    }
}

#if FDROP_DIAG
static void append_hex(unsigned char *s, unsigned short n)
{
    static const char hex[] = "0123456789ABCDEF";
    short i;

    for (i = 3; i >= 0; i--)
        append_char(s, hex[(n >> (4 * i)) & 15]);
}
#endif

/* ------------------------------------------------------------------ */
/* What a dropped item is                                              */
/* ------------------------------------------------------------------ */

/*
 * A drop is a volume reference number, a directory ID and a name, like an
 * FSSpec.  A file or folder comes as its volume, the directory it is in,
 * and its name.  A disk comes as its volume, directory 1, and the volume's
 * name.  An item on an MFS volume has directory 0, and is always a file;
 * PBGetCatInfo must not be called there, as the 64K ROM does not have it.
 * For anything else, ask the File Manager.
 */
static const char *item_kind(short vRefNum, long dirID,
                             const unsigned char *name)
{
#if FDROP_SYSTEMS_3_3_TO_6_0_8 || FDROP_DRAG_MANAGER
    CInfoPBRec    pb;
    unsigned char nameCopy[64];         /* PBGetCatInfo may write to it */
    short         i;
#endif

    if (dirID == 1L)
        return "disk";
#if !(FDROP_SYSTEMS_3_3_TO_6_0_8 || FDROP_DRAG_MANAGER)
    /* A build with only the ROM route, for the early Finders: every
     * item that is not a disk is on an MFS volume, so it is a file. */
    (void)vRefNum;
    (void)name;
    return "file";
#else
    if (dirID == 0L)
        return "file";
    for (i = 0; i <= (short)name[0] && i < (short)sizeof nameCopy; i++)
        nameCopy[i] = name[i];
    for (i = 0; i < (short)sizeof pb; i++)
        ((char *)&pb)[i] = 0;
    pb.hFileInfo.ioNamePtr = nameCopy;
    pb.hFileInfo.ioVRefNum = vRefNum;
    pb.hFileInfo.ioDirID   = dirID;
    if (PBGetCatInfoSync(&pb) != noErr)
        return "gone";                  /* moved or deleted since */
    return (pb.hFileInfo.ioFlAttrib & 0x10) ? "folder" : "file";
#endif
}

/* The name of a volume, or an empty string. */
static void volume_name(short vRefNum, unsigned char *name)
{
    ParamBlockRec pb;
    short i;

    for (i = 0; i < (short)sizeof pb; i++)
        ((char *)&pb)[i] = 0;
    name[0] = 0;
    pb.volumeParam.ioNamePtr  = name;
    pb.volumeParam.ioVRefNum  = vRefNum;
    pb.volumeParam.ioVolIndex = 0;
    if (PBGetVInfoSync(&pb) != noErr)
        name[0] = 0;
}

/* ------------------------------------------------------------------ */
/* Taking the drops                                                    */
/* ------------------------------------------------------------------ */

/*
 * Take every waiting drop, one item per call.  A drag of several icons
 * gives several items, in no promised order.  Each item becomes a line:
 * "file NAME   on VOLUME (vRefNum), directory N".
 */
static void take_drops(DAState *state)
{
    short         vRefNum;
    long          dirID;
    unsigned char name[64], volume[32];
    Boolean       changed = false;

    /* FinderDrop: one item per call, until it returns false. */
    while (fdrop_take_drop(state->window, &vRefNum, &dirID, name)) {
        unsigned char *line = state->lines[state->nextLine];

        line[0] = 0;
        append_cstring(line, item_kind(vRefNum, dirID, name));
        append_cstring(line, "  ");
        append_pstring(line, name);
        append_cstring(line, "   on ");
        volume_name(vRefNum, volume);
        append_pstring(line, volume);
        append_cstring(line, " (");
        append_number(line, vRefNum);
        append_cstring(line, "), directory ");
        append_number(line, dirID);

        state->nextLine = (unsigned short)(state->nextLine + 1 == kDrops
                                           ? 0 : state->nextLine + 1);
        if (state->lineCount < kDrops)
            state->lineCount++;
        state->received++;
        changed = true;
    }

    /* FinderDrop: was a drag refused because the queue was too small? */
    if (fdrop_drag_was_refused(state->window)) {
        state->refusedDrags++;
        changed = true;
    }

    if (changed) {
        Rect r = state->window->portRect;
        InvalRect(&r);                  /* redrawn at the next update */
    }
}

/* ------------------------------------------------------------------ */
/* Drawing                                                             */
/* ------------------------------------------------------------------ */

static void draw_line(short row, const unsigned char *s)
{
    MoveTo(6, (short)(4 + LINE_HEIGHT * (row + 1)));
    DrawString(s);
}

#if FDROP_DIAG
/*
 * The diagnostic words, in hex, twelve to a line, below the list.
 * fdrop.h and fdrop.c say what each one holds.  Each line is drawn in
 * srcCopy and only the rest of its row erased, so a redraw does not
 * flicker.
 */
static void draw_diag(DAState *state)
{
    unsigned char s[LINE_BYTES];
    short i, row = (short)(2 + kDrops);
    Point pen;
    Rect r;

    TextFont(3);
    TextSize(9);
    TextMode(srcCopy);
    fdrop_diag(state->diag);
    s[0] = 0;
    for (i = 0; i <= FDROP_DIAG_WORDS; i++) {
        if (i == FDROP_DIAG_WORDS || (i > 0 && i % 12 == 0)) {
            draw_line(row, s);
            GetPen(&pen);
            SetRect(&r, pen.h, (short)(pen.v - LINE_HEIGHT + 2), WIN_W,
                    (short)(pen.v + 2));
            EraseRect(&r);
            row++;
            s[0] = 0;
            if (i == FDROP_DIAG_WORDS)
                break;
        }
        append_hex(s, (unsigned short)state->diag[i]);
        append_char(s, ' ');
    }
    TextMode(srcOr);
}

/* Some words change whenever the Finder asks where the mouse is, so they
 * are redrawn on their own whenever one changes. */
static void refresh_diag(DAState *state)
{
    short now[FDROP_DIAG_WORDS];
    short i;

    fdrop_diag(now);
    for (i = 0; i < FDROP_DIAG_WORDS; i++)
        if (now[i] != state->diag[i]) {
            draw_diag(state);
            break;
        }
}
#endif

static void draw_window(DAState *state)
{
    unsigned char s[LINE_BYTES];
    Rect r;
    short i, row = 0;

    TextFont(3);                        /* Geneva */
    TextSize(9);
    r = state->window->portRect;
    EraseRect(&r);

    /* The status line: how drops arrive, how many have, how many were
     * refused. */
    s[0] = 0;
#if FDROP_DRAG_MANAGER
    if (state->usesDragManager)
        append_cstring(s, "Through the Drag Manager.  ");
    else
        append_cstring(s, "Following the Finder's drag.  ");
#else   /* built without Drag Manager support */
    append_cstring(s, "Following the Finder's drag.  ");
#endif
    append_cstring(s, "Received: ");
    append_number(s, state->received);
    if (state->refusedDrags) {
        append_cstring(s, "   Refused, too many: ");
        append_number(s, state->refusedDrags);
    }
    draw_line(row++, s);
    row++;

    /* The last kDrops items, oldest first. */
    for (i = 0; i < (short)state->lineCount; i++) {
        short k = (short)(state->nextLine - state->lineCount + i);

        if (k < 0)
            k = (short)(k + kDrops);
        draw_line(row++, state->lines[k]);
    }

#if FDROP_DIAG
    draw_diag(state);
#endif

    /* One black square per item along the bottom: a test harness counts
     * them in a screenshot. */
    for (i = 0; i < (short)state->received
                && 4 + (SQUARE_SIZE + 4) * (i + 1) < WIN_W; i++) {
        SetRect(&r, (short)(4 + (SQUARE_SIZE + 4) * i),
                (short)(WIN_H - SQUARE_SIZE - 4),
                (short)(4 + (SQUARE_SIZE + 4) * i + SQUARE_SIZE),
                (short)(WIN_H - 4));
        PaintRect(&r);
    }
}

/* ------------------------------------------------------------------ */
/* The driver's entry points, called from da_header.S                  */
/* ------------------------------------------------------------------ */

short da_open(void *pb, DCtlPtr dce)
{
    DAState *state;
    Rect r;
    unsigned char title[LINE_BYTES];
    unsigned long i;

    (void)pb;
    if (dce->dCtlWindow) {              /* already open: bring it forward */
        SelectWindow(dce->dCtlWindow);
        return noErr;
    }

    /* The state block, in the application heap like most DAs'. */
    state = (DAState *)NewPtr((Size)sizeof(DAState));
    if (!state)
        return memFullErr;
    for (i = 0; i < sizeof(DAState); i++)
        ((unsigned char *)state)[i] = 0;

    title[0] = 0;
    append_cstring(title, "FinderDrop");
    SetRect(&r, WIN_L, WIN_T, WIN_L + WIN_W, WIN_T + WIN_H);
    state->window = NewWindow((void *)0, &r, title, true, noGrowDocProc,
                              (WindowPtr)-1L, true, 0);
    if (!state->window) {
        DisposePtr((Ptr)state);
        return memFullErr;
    }

    /* Marks the window as this DA's, so the Desk Manager sends us its
     * events.  FinderDrop also reads it, so it is set before install. */
    ((WindowPeek)state->window)->windowKind = dce->dCtlRefNum;
    dce->dCtlStorage = (Handle)state;
    dce->dCtlWindow = state->window;

    /* FinderDrop: install it on the window, with the queue in our state
     * block.  No grow function: the queue stays kDrops entries. */
#if FDROP_DRAG_MANAGER
    state->usesDragManager = fdrop_have_drag_manager();
#endif
    fdrop_install(state->window, state->queue, kDrops, 0);
    return noErr;
}

/* Prime and Status: nothing to do. */
short da_nothing(void *pb, DCtlPtr dce)
{
    (void)pb;
    (void)dce;
    return noErr;
}

/* FinderDrop: remove it once, on the goodbye kiss or in Close, whichever
 * comes first. */
static void remove_finderdrop(DAState *state)
{
    if (!state->finderDropRemoved) {
        fdrop_remove(state->window);
        state->finderDropRemoved = true;
    }
}

short da_control(CntrlParam *pb, DCtlPtr dce)
{
    DAState *state = (DAState *)dce->dCtlStorage;
    GrafPtr  savedPort;

    if (!state)
        return noErr;

    if (pb->csCode == goodBye) {
        /*
         * The heap holding our state, window and queue is about to go,
         * and Close may never come.  Remove FinderDrop now.  Nothing is
         * freed, since the heap is going anyway, and a later Close finds
         * FinderDrop already removed.
         */
        remove_finderdrop(state);
        return noErr;
    }

    GetPort(&savedPort);
    SetPort(state->window);
    if (pb->csCode == accEvent) {
        EventRecord *event;

        BlockMove((Ptr)&pb->csParam[0], (Ptr)&event, sizeof event);
        if (event->what == updateEvt) {
            BeginUpdate(state->window);
            draw_window(state);
            EndUpdate(state->window);
        }
    } else if (pb->csCode == accRun && !state->finderDropRemoved) {
        /* FinderDrop: accRun comes every drvrDelay ticks (da_header.S),
         * whichever application is in front.  fdrop_idle finishes a
         * drop the Finder has let go of; then take the items. */
        fdrop_idle();
        take_drops(state);
#if FDROP_DIAG
        refresh_diag(state);
#endif
    }
    SetPort(savedPort);
    return noErr;
}

short da_close(void *pb, DCtlPtr dce)
{
    DAState *state = (DAState *)dce->dCtlStorage;

    (void)pb;
    if (state) {
        /* FinderDrop first: its trap patches are in this DA's code. */
        remove_finderdrop(state);
        DisposeWindow(state->window);
        DisposePtr((Ptr)state);         /* the queue goes with it */
    }
    dce->dCtlWindow = (WindowPtr)0;
    dce->dCtlStorage = (Handle)0;
    return noErr;
}
