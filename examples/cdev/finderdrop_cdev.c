/*
 * finderdrop_cdev.c — FinderDrop in a control panel.
 *
 * SPDX-License-Identifier: 0BSD
 * Copyright (C) 2026 by the FinderDrop authors (LICENSE).
 *
 * A control panel (cdev).  Drag files, folders or disks from the Finder
 * onto its area and it lists each one.  Built with -DFDROP_DIAG=1, it
 * also shows the library's diagnostic words.  It runs wherever the
 * Control Panel takes cdevs, System 4.1 to Mac OS 9.
 *
 * The Control Panel calls finderdrop_cdev with one message at a time:
 * initDev when the panel is chosen, nulDev repeatedly while it shows,
 * updateDev to draw, and closeDev when it goes.  The code resource may
 * be thrown away after closeDev.
 *
 * The FinderDrop calls, and the message where each is made:
 *
 *   fdrop_install    initDev, once the state handle exists
 *   fdrop_idle       nulDev
 *   fdrop_take_drop  nulDev, in take_drops, until it returns false
 *   fdrop_remove     closeDev, before anything else
 *
 * What a cdev must do for FinderDrop:
 *
 *   - Install on the Control Panel's own window: the dialog it passes in.
 *   - Give FinderDrop a queue that does not move until fdrop_remove.
 *     Here it is inside the state handle, locked from initDev to closeDev.
 *   - Call fdrop_remove first in closeDev, since FinderDrop's trap
 *     patches are in this code resource.
 *
 * A cdev is a code resource: no globals (the state is a handle the
 * Control Panel hands back as cdevValue) and no absolute addresses
 * (build.sh checks).  The entry point is cdev_entry.S; the panel's
 * rectangle and its one dialog item are in finderdrop_cdev.r.
 */
#include <Multiverse.h>
#include "fdrop.h"

/* The messages the Control Panel sends, and its special return values. */
#define initDev     0
#define hitDev      1
#define closeDev    2
#define nulDev      3
#define updateDev   4
#define activDev    5
#define deactivDev  6
#define keyEvtDev   7
#define macDev      8

#define cdevGenErr  (-1)
#define cdevMemErr  0
#define cdevResErr  1
#define cdevUnset   3

#define kPanelItem   1      /* our one dialog item: the area we draw in */
#define LINE_HEIGHT  11     /* Geneva 9 */
#define SQUARE_SIZE  10     /* the squares along the bottom */
#define LINE_BYTES   48     /* one line of text, length byte included */

/* How many items one drag may bring.  A drag of more is refused whole. */
#define kDrops      8

/* How many items the list shows: fewer in the diagnostic build, to leave
 * room for the words. */
#if FDROP_DIAG
#define kLines      3
#else
#define kLines      kDrops
#endif

/* Everything the panel keeps.  It has no globals, so this is a handle
 * that the Control Panel passes back as cdevValue. */
typedef struct {
    Boolean        usesDragManager;  /* set once, at install */
    unsigned short received;         /* items received this visit */
    unsigned short nextLine;         /* the entry overwritten next */
    unsigned short lineCount;        /* how many entries hold an item */

    /* Each item takes two lines: "folder  Name" and
     * "    on Volume (-1), directory 2". */
    unsigned char  kindAndName[kLines][LINE_BYTES];
    unsigned char  location[kLines][LINE_BYTES];

    /* FinderDrop's queue.  The handle stays locked while FinderDrop is
     * installed, so it does not move. */
    unsigned char  queue[kDrops * FDROP_ENTRY_BYTES];
} CdevState;

typedef CdevState **CdevStateHandle;

pascal long finderdrop_cdev(short message, short item, short numItems,
                            short cPanelID, EventRecord *event,
                            long cdevValue, DialogPtr dialog);

/* ------------------------------------------------------------------ */
/* Building a line of text                                             */
/* ------------------------------------------------------------------ */

/*
 * Each appends to a Pascal string (what DrawString takes) of LINE_BYTES.
 * Text past the end is dropped.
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
 * name.  An item on an MFS volume has directory 0, and is always a file.
 * For anything else, ask the File Manager.
 */
static const char *item_kind(short vRefNum, long dirID,
                             const unsigned char *name)
{
    CInfoPBRec    pb;
    unsigned char nameCopy[64];         /* PBGetCatInfo may write to it */
    short         i;

    if (dirID == 1L)
        return "disk";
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
 * gives several items, in no promised order.  Returns true if any came.
 */
static Boolean take_drops(CdevState *state, DialogPtr dialog)
{
    short         vRefNum;
    long          dirID;
    unsigned char name[64], volume[32];
    Boolean       gotAny = false;

    /* FinderDrop: one item per call, until it returns false.  The window
     * is the Control Panel's dialog, the one fdrop_install was given. */
    while (fdrop_take_drop((WindowPtr)dialog, &vRefNum, &dirID, name)) {
        unsigned char *first = state->kindAndName[state->nextLine];
        unsigned char *second = state->location[state->nextLine];

        first[0] = 0;
        append_cstring(first, item_kind(vRefNum, dirID, name));
        append_cstring(first, "  ");
        append_pstring(first, name);

        second[0] = 0;
        append_cstring(second, "    on ");
        volume_name(vRefNum, volume);
        append_pstring(second, volume);
        append_cstring(second, " (");
        append_number(second, vRefNum);
        append_cstring(second, "), directory ");
        append_number(second, dirID);

        state->nextLine = (unsigned short)(state->nextLine + 1 == kLines
                                           ? 0 : state->nextLine + 1);
        if (state->lineCount < kLines)
            state->lineCount++;
        state->received++;
        gotAny = true;
    }
    return gotAny;
}

/* ------------------------------------------------------------------ */
/* Drawing                                                             */
/* ------------------------------------------------------------------ */

/*
 * The rectangle of our dialog item, which is where the panel is.  System
 * 6 draws the items at their DITL coordinates in the Control Panel's
 * window; System 7 gives the panel its own window and moves them.
 * numItems is how many items the Control Panel had before ours.
 */
static void get_panel_rect(DialogPtr dialog, short numItems, Rect *r)
{
    short  kind;
    Handle h;

    GetDialogItem(dialog, (short)(numItems + kPanelItem), &kind, &h, r);
}

static void draw_line(const Rect *panel, short row, const unsigned char *s)
{
    MoveTo((short)(panel->left + 4),
           (short)(panel->top + 2 + LINE_HEIGHT * (row + 1)));
    DrawString(s);
}

static void draw_panel(CdevState *state, DialogPtr dialog, short numItems)
{
    unsigned char s[LINE_BYTES];
    Rect panel, r;
    short i, row = 0;

    SetPort(dialog);
    get_panel_rect(dialog, numItems, &panel);
    TextFont(3);                        /* Geneva */
    TextSize(9);
    EraseRect(&panel);

    /* Two status lines: how drops arrive, and how many have. */
    s[0] = 0;
    append_cstring(s, state->usesDragManager ? "Through the Drag Manager."
                                             : "Following the Finder's drag.");
    draw_line(&panel, row++, s);
    s[0] = 0;
    append_cstring(s, "Received: ");
    append_number(s, state->received);
    draw_line(&panel, row++, s);
    row++;

    /* The last kLines items, oldest first. */
    for (i = 0; i < (short)state->lineCount; i++) {
        short k = (short)(state->nextLine - state->lineCount + i);

        if (k < 0)
            k = (short)(k + kLines);
        draw_line(&panel, row++, state->kindAndName[k]);
        draw_line(&panel, row++, state->location[k]);
    }

#if FDROP_DIAG
    {
        /* The diagnostic words, in hex, eight to a line.  fdrop.h and
         * fdrop.c say what each one holds. */
        short diag[FDROP_DIAG_WORDS];

        row = (short)(4 + 2 * kLines);
        fdrop_diag(diag);
        s[0] = 0;
        for (i = 0; i < FDROP_DIAG_WORDS; i++) {
            if (i > 0 && i % 8 == 0) {
                draw_line(&panel, row++, s);
                s[0] = 0;
            }
            append_hex(s, (unsigned short)diag[i]);
            append_char(s, ' ');
        }
        draw_line(&panel, row, s);
    }
#endif

    /* One black square per item along the bottom: a test harness counts
     * them in a screenshot. */
    for (i = 0; i < (short)state->received
                && panel.left + 4 + (SQUARE_SIZE + 4) * (i + 1) < panel.right;
         i++) {
        SetRect(&r, (short)(panel.left + 4 + (SQUARE_SIZE + 4) * i),
                (short)(panel.bottom - SQUARE_SIZE - 4),
                (short)(panel.left + 4 + (SQUARE_SIZE + 4) * i + SQUARE_SIZE),
                (short)(panel.bottom - 4));
        PaintRect(&r);
    }
}

/* ------------------------------------------------------------------ */
/* The entry point: one call per Control Panel message                 */
/* ------------------------------------------------------------------ */

pascal long finderdrop_cdev(short message, short item, short numItems,
                            short cPanelID, EventRecord *event,
                            long cdevValue, DialogPtr dialog)
{
    CdevStateHandle stateHandle;
    CdevState      *state;

    (void)item;
    (void)cPanelID;
    (void)event;

    /* Asked before initDev: can this panel run on this machine?  Yes,
     * on any machine with a Control Panel. */
    if (message == macDev)
        return 1;

    if (message == initDev) {
        stateHandle = (CdevStateHandle)NewHandleClear((Size)sizeof(CdevState));
        if (stateHandle == 0)
            return cdevMemErr;
        HLock((Handle)stateHandle);     /* FinderDrop keeps a pointer in */
        (*stateHandle)->usesDragManager = fdrop_have_drag_manager();

        /* FinderDrop: install it on the Control Panel's window, with the
         * queue in our state.  This comes last, so a failed initDev
         * (which gets no closeDev) leaves nothing installed. */
        fdrop_install((WindowPtr)dialog, (*stateHandle)->queue, kDrops, 0);
        return (long)stateHandle;       /* comes back as cdevValue */
    }

    /* After a failed initDev, cdevValue is an error code and there is no
     * state.  The Control Panel still sends messages; pass it back. */
    if (cdevValue == cdevMemErr || cdevValue == cdevResErr
        || cdevValue == cdevUnset || cdevValue == cdevGenErr)
        return cdevValue;
    stateHandle = (CdevStateHandle)cdevValue;
    state = *stateHandle;

    switch (message) {
    case updateDev:
        draw_panel(state, dialog, numItems);
        break;

    case nulDev:
        /* FinderDrop: fdrop_idle finishes a drop the Finder has let go
         * of; then take the items, and redraw if any came. */
        fdrop_idle();
        if (take_drops(state, dialog))
            draw_panel(state, dialog, numItems);
        break;

    case closeDev:
        /* FinderDrop first: its trap patches are in this code resource,
         * which may be thrown away as soon as this returns.  Then the
         * queue can go. */
        fdrop_remove((WindowPtr)dialog);
        HUnlock((Handle)stateHandle);
        DisposeHandle((Handle)stateHandle);
        return cdevUnset;

    default:
        break;
    }
    return cdevValue;
}
