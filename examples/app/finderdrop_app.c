/*
 * finderdrop_app.c — FinderDrop in an application.
 *
 * SPDX-License-Identifier: 0BSD
 * Copyright (C) 2026 by the FinderDrop authors (LICENSE).
 *
 * An application with one window.  Drag files, folders or disks from the
 * Finder onto the window and it lists each one.  Built with
 * -DFDROP_DIAG=1, it also shows the library's diagnostic words.
 *
 * The FinderDrop calls, and where this file makes them:
 *
 *   fdrop_install        in main, after the window is made
 *   fdrop_idle           in main, on every pass of the event loop
 *   fdrop_take_drop      in take_drops, after fdrop_idle, until it
 *                        returns false
 *   fdrop_remove         in main, before quitting
 *   fdrop_replace_queue  in grow_queue, when a drag needs a bigger queue
 *
 * fdrop_have_drag_manager and fdrop_can_drop are only asked so the
 * window can say how drops arrive.
 *
 * What the application must do for FinderDrop:
 *
 *   - Give FinderDrop a queue that does not move (a Ptr) until
 *     fdrop_remove, and free it only after that call.
 *   - Ask for background time.  A drop arrives while the Finder is in
 *     front, so the SIZE resource sets canBackground (finderdrop_app.r).
 *   - Keep the code that holds fdrop.c loaded while FinderDrop is
 *     installed, because its trap patches are in it.  A one-segment
 *     application like this one never unloads it.
 *
 * An application can only be dropped on while the Finder runs beside it:
 * under MultiFinder, or on a system with the Drag Manager.  Without
 * MultiFinder, launching an application quits the Finder, so FinderDrop
 * installs nothing and the window says so.
 */
#include <Dialogs.h>
#include <Events.h>
#include <Files.h>
#include <Fonts.h>
#include <Menus.h>
#include <OSUtils.h>
#include <Quickdraw.h>
#include <TextEdit.h>
#include <Windows.h>

#include "fdrop.h"

/* The window: inside a 512 by 342 screen, leaving desktop icons in reach. */
#define WIN_L  60
#define WIN_T  60
#define WIN_W  360
#define WIN_H  248

#define LINE_HEIGHT  11         /* Geneva 9 */
#define SQUARE_SIZE  12         /* the squares along the bottom */
#define LINE_BYTES   96         /* one line of text, length byte included */
#define kLines       8          /* how many received items are shown */

/*
 * The queue's largest size, in entries.  A test builds with
 * -DkQueueMost=1 so that grow_queue has to do the growing.
 */
#ifndef kQueueMost
#define kQueueMost 30000L
#endif

static WindowPtr      gWindow;
static Boolean        gUsesDragManager;    /* set once, at install */
static unsigned short gReceived;           /* items received so far */

/* The last kLines items, as text: a ring, gNextLine is overwritten next. */
static unsigned char  gLines[kLines][LINE_BYTES];
static unsigned short gNextLine;
static unsigned short gLineCount;

/* FinderDrop's queue.  We allocate it; FinderDrop fills it. */
static Ptr            gQueue;
static short          gQueueCapacity;      /* in entries */

/* ------------------------------------------------------------------ */
/* The drop queue                                                      */
/* ------------------------------------------------------------------ */

/*
 * The first queue's size: a sixteenth of the largest free block, in whole
 * entries, from 1 to kQueueMost.  Without the Drag Manager this is the
 * most items one drag can bring; a bigger drag is refused whole.
 */
static short initial_queue_capacity(void)
{
    long entries = MaxBlock() / 16 / FDROP_ENTRY_BYTES;

    if (entries > (long)kQueueMost)
        entries = (long)kQueueMost;
    return (short)(entries < 1 ? 1 : entries);
}

/*
 * FinderDrop calls this when a Drag Manager drag needs `needed` entries
 * and the queue holds fewer.  It runs in this application's context, so
 * allocating is fine.  Returning false refuses the drag.
 */
static Boolean grow_queue(WindowPtr onto, short needed)
{
    Ptr   bigger = NewPtr((Size)needed * FDROP_ENTRY_BYTES);
    void *old = 0;

    if (bigger == 0)
        return false;
    if (!fdrop_replace_queue(onto, bigger, needed, &old)) {
        DisposePtr(bigger);
        return false;
    }
    if (old != 0)
        DisposePtr((Ptr)old);           /* FinderDrop has let go of it */
    gQueue = bigger;
    gQueueCapacity = needed;
    return true;
}

/* ------------------------------------------------------------------ */
/* Building a line of text                                             */
/* ------------------------------------------------------------------ */

/*
 * Each appends to a Pascal string (what DrawString takes) of LINE_BYTES.
 * Text past the end is dropped: a 63-byte name and a 27-byte volume name
 * with the words around them do not always fit.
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

static void append_number(unsigned char *s, long n)
{
    unsigned char digits[16];

    NumToString(n, digits);
    append_pstring(s, digits);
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
    CInfoPBRec pb;
    Str63      nameCopy;                /* PBGetCatInfo may write to it */
    short      i;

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
 * gives several items, in no promised order.  Each item becomes a line:
 * "file NAME   on VOLUME (vRefNum), directory N".
 */
static void take_drops(void)
{
    short         vRefNum;
    long          dirID;
    unsigned char name[64], volume[32];
    Boolean       gotAny = false;

    /* FinderDrop: one item per call, until it returns false. */
    while (fdrop_take_drop(gWindow, &vRefNum, &dirID, name)) {
        unsigned char *line = gLines[gNextLine];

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

        gNextLine = (unsigned short)((gNextLine + 1) % kLines);
        if (gLineCount < kLines)
            gLineCount++;
        gReceived++;
        gotAny = true;
    }
    if (gotAny) {
        Rect r = gWindow->portRect;

        SetPort(gWindow);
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
static short gDiag[FDROP_DIAG_WORDS];

static void draw_diag(void)
{
    unsigned char s[LINE_BYTES];
    short i, row = (short)(2 + kLines);
    Point pen;
    Rect r;

    TextFont(3);
    TextSize(9);
    TextMode(srcCopy);
    fdrop_diag(gDiag);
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
        append_hex(s, (unsigned short)gDiag[i]);
        append_char(s, ' ');
    }
    TextMode(srcOr);
}

/*
 * Some words change whenever anything asks where the mouse is, so they
 * are redrawn on their own: at most once a second, and only if one
 * changed, so the window never shows stale values.
 */
static void refresh_diag(void)
{
    static long lastCheck;
    short now[FDROP_DIAG_WORDS], i;
    GrafPtr savedPort;

    if (TickCount() - lastCheck < 60L)
        return;
    lastCheck = TickCount();
    fdrop_diag(now);
    for (i = 0; i < FDROP_DIAG_WORDS; i++)
        if (now[i] != gDiag[i])
            break;
    if (i == FDROP_DIAG_WORDS)
        return;
    GetPort(&savedPort);
    SetPort(gWindow);
    draw_diag();
    SetPort(savedPort);
}
#endif

static void draw_window(void)
{
    unsigned char s[LINE_BYTES];
    Rect r;
    short i, row = 0;

    r = gWindow->portRect;
    EraseRect(&r);
    TextFont(3);                        /* Geneva */
    TextSize(9);

    /* The status line: how drops arrive, and how many have. */
    s[0] = 0;
    if (gUsesDragManager)
        append_cstring(s, "Through the Drag Manager.  ");
    else if (fdrop_can_drop(gWindow))
        append_cstring(s, "Following the Finder's drag.  ");
    else
        append_cstring(s,
            "No Finder to drag from: run this under MultiFinder.  ");
    append_cstring(s, "Received: ");
    append_number(s, gReceived);
    append_cstring(s, ", room for ");
    append_number(s, (unsigned short)gQueueCapacity);
    draw_line(row++, s);
    row++;

    /* The last kLines items, oldest first. */
    for (i = 0; i < (short)gLineCount; i++) {
        short k = (short)((gNextLine + kLines - gLineCount + i) % kLines);
        draw_line(row++, gLines[k]);
    }

#if FDROP_DIAG
    draw_diag();
#endif

    /* One black square per item along the bottom: a test harness counts
     * them in a screenshot. */
    for (i = 0; i < (short)gReceived
                && 4 + (SQUARE_SIZE + 4) * (i + 1) < WIN_W; i++) {
        SetRect(&r, (short)(4 + (SQUARE_SIZE + 4) * i),
                (short)(WIN_H - SQUARE_SIZE - 4),
                (short)(4 + (SQUARE_SIZE + 4) * i + SQUARE_SIZE),
                (short)(WIN_H - 4));
        PaintRect(&r);
    }
}

/* ------------------------------------------------------------------ */
/* Menus                                                               */
/* ------------------------------------------------------------------ */

/*
 * Ordinary Mac code, nothing to do with FinderDrop: an Apple menu, so
 * desk accessories can be opened from this application, and File > Quit.
 */
#define kAppleMenuID  128
#define kFileMenuID   129
static MenuHandle gAppleMenu;

static void setup_menus(void)
{
    MenuHandle fileMenu;

    gAppleMenu = NewMenu(kAppleMenuID, "\p\024");    /* the apple */
    AppendResMenu(gAppleMenu, 'DRVR');
    InsertMenu(gAppleMenu, 0);
    fileMenu = NewMenu(kFileMenuID, "\pFile");
    AppendMenu(fileMenu, "\pQuit/Q");
    InsertMenu(fileMenu, 0);
    DrawMenuBar();
}

/* Carry out a menu choice.  Returns true for Quit. */
static Boolean do_menu_command(long choice)
{
    short menuID = (short)(choice >> 16), item = (short)choice;
    Boolean quit = false;

    if (menuID == kAppleMenuID) {
        Str255 name;
        GrafPtr savedPort;

        GetPort(&savedPort);
        GetMenuItemText(gAppleMenu, item, name);
        OpenDeskAcc(name);
        SetPort(savedPort);
    } else if (menuID == kFileMenuID && item == 1) {
        quit = true;
    }
    HiliteMenu(0);
    return quit;
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

int main(void)
{
    EventRecord event;
    Rect        r;
    Boolean     quit = false;

    InitGraf(&qd.thePort);
    InitFonts();
    InitWindows();
    InitMenus();
    TEInit();
    InitDialogs(0);
    InitCursor();
    setup_menus();

    SetRect(&r, WIN_L, WIN_T, WIN_L + WIN_W, WIN_T + WIN_H);
    gWindow = NewWindow(0, &r, "\pFinderDrop: drop files, folders or disks",
                        true, noGrowDocProc, (WindowPtr)-1L, true, 0);
    SetPort(gWindow);

    /* FinderDrop: install it on the window, with a queue we allocate.
     * With no memory the capacity is 0 and every drag is refused. */
    gUsesDragManager = fdrop_have_drag_manager();
    gQueueCapacity = initial_queue_capacity();
    gQueue = NewPtr((Size)gQueueCapacity * FDROP_ENTRY_BYTES);
    if (gQueue == 0)
        gQueueCapacity = 0;
    fdrop_install(gWindow, gQueue, gQueueCapacity, grow_queue);

    /*
     * GetNextEvent and SystemTask, which every System has.  Under
     * MultiFinder a canBackground application gets null events through
     * them while in the background too.
     */
    while (!quit) {
        SystemTask();
        if (GetNextEvent(everyEvent, &event)) {
            switch (event.what) {
            case mouseDown: {
                WindowPtr w;
                short part = FindWindow(event.where, &w);

                if (part == inMenuBar)
                    quit = do_menu_command(MenuSelect(event.where));
                else if (part == inGoAway && w == gWindow
                         && TrackGoAway(gWindow, event.where))
                    quit = true;        /* the close box quits */
                else if (part == inDrag && w == gWindow)
                    DragWindow(w, event.where, &qd.screenBits.bounds);
                else if (part == inContent && w != FrontWindow())
                    SelectWindow(w);
                else if (part == inSysWindow)
                    SystemClick(&event, w);
                break;
            }
            case updateEvt:
                if ((WindowPtr)event.message == gWindow) {
                    BeginUpdate(gWindow);
                    draw_window();
                    EndUpdate(gWindow);
                }
                break;
            case keyDown:
                if (event.modifiers & cmdKey)
                    quit = do_menu_command(
                        MenuKey((char)(event.message & charCodeMask)));
                break;
            }
        }

        /* FinderDrop: on every pass, event or not, so a drop is taken
         * even while the Finder is in front. */
        fdrop_idle();
        take_drops();
#if FDROP_DIAG
        refresh_diag();
#endif
    }

    /* FinderDrop: remove it before quitting, then free the queue. */
    fdrop_remove(gWindow);
    if (gQueue != 0)
        DisposePtr(gQueue);
    return 0;
}
