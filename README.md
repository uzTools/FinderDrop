# FinderDrop

FinderDrop lets a classic Mac OS program take files, folders and disks
dragged from the Finder onto its window. It works in a desk accessory, a
control panel or an application, on every Macintosh from System 1.1 to
Mac OS 9.2.2, through one set of calls.

Version 0.1.1 (`FDROP_VERSION` in `fdrop.h`). Licence 0BSD. The library
is three files: `fdrop.c`, `fdrop.S` and `fdrop.h`. Everything it
exports starts with `fdrop_` or `FDROP_`. The `main` branch is always
tested; a tag marks a milestone.

## How it works

A drop arrives by one of two routes. The library picks the route by
asking `Gestalt('drag')`, and your program cannot tell which one an item
came by.

- The receiver is used where the system has a Drag Manager (System 7.5
  and later, or 7.0 and 7.1 with Apple's Drag and Drop extension). The
  library registers a tracking handler and a receive handler for your
  window.
- The sender is used where there is no Drag Manager (System 1.1 to
  6.0.8). The library patches two traps. `_FindWindow` recognises the
  Finder's own drag of an icon. `_GetMouse` makes that drag end where it
  began when it is released over your window's content, so the Finder
  moves nothing and the items it carried become the drop. The outline
  follows the pointer as usual, and a drag released anywhere else is
  left to the Finder.

## Which Macs and Systems

| System | Finder | how a drop arrives |
|---|---|---|
| 1.1 to 3.2 | 1.1g to 5.3 | the sender, following the ROM's `DragTheRgn`, which these Finders call |
| 3.3 to 6.0.8 | 5.4 to 6.1.8 | the sender, following the Finder's own drag routine |
| 7.0 to 7.1 | 7.0 to 7.1 | only with Apple's Drag and Drop extension, through the Drag Manager |
| 7.5 to Mac OS 9.2.2 | 7.5 and later | the receiver, through the Drag Manager |

The sender runs on the 64K ROM (Macintosh 128K and 512K) and on the Plus
ROM and every later one, with or without MultiFinder. A System 7.0 or 7.1
machine without the Drag and Drop extension takes nothing: its Finder
drags icons in a different way, and a sender for it could not be made
reliable (`PARKED.md`).

## How it has been tested

Everything ran on emulated Macintoshes first, then on real ones.

- Receiver: emulated System 7.5.3, Mac OS 8.1 and 9.2.2; a real LC475
  under System 7.6.1 and a real iMac G3 under Mac OS 9.
- Sender, emulated: every System from 1.1 to 6.0.8 except 4.0, on a
  128K, 512K, 512Ke and Plus, with and without MultiFinder. System 4.0
  freezes the pointer under emulation. System 6.0.8L starts only on the
  models it names, so it ran on an emulated Macintosh Classic.
- Sender, real machines, all three examples: a Plus under Systems 1.1,
  2.0, 3.2, 4.0, 4.1, 4.3, 6.0.3 and 6.0.8, the last three also under
  MultiFinder; an SE/30 under 6.0.3 and 6.0.8, with and without
  MultiFinder.
- Between them, drops came from every view of a window, the desktop,
  folders, disks, the Trash, MFS floppies, ejected disks and an
  AppleShare volume.
- Never run on real hardware: a 128K or 512K (the 64K ROM), a Plus with
  an accelerator below System 6.0.5, and a colour Macintosh under
  System 6.

`NOTES.md` has every run and how to repeat it. `OPEN_ITEMS.md` lists
what has not been run.

Known limit: if the user presses a file again within the double-click
time after dropping it, the Finder opens it. A short pause avoids it
(`OPEN_ITEMS.md`, item 4).

## Licence

0BSD (`LICENSE`): use, copy, modify and distribute for any purpose, with
no conditions, not even keeping the notice. Every file carries
`SPDX-License-Identifier: 0BSD`, so a file copied on its own still says
what it is under.

---

# Adding FinderDrop to your program

The steps below assume a program you already build with Retro68. The
three examples in `examples/` are complete versions of everything here;
`examples/README.md` describes them.

## 1. Copy three files

Copy `fdrop.c`, `fdrop.S` and `fdrop.h` into your source tree. They
include nothing from your program.

You need Retro68 (<https://github.com/autc04/Retro68>) built on
2026-10-15 or later. Its multiversal interfaces declare the Drag
Manager, which FinderDrop does not declare itself; an older toolchain
fails with ten conflicting-type errors.

## 2. Compile and link

Compile `fdrop.c` and `fdrop.S` as part of your program, with these
flags:

| flag | why |
|---|---|
| the same `-D` flags for `fdrop.c`, `fdrop.S` and your own files | `fdrop.S` holds all the state `fdrop.c` uses. A switch given to one half and not the other gives a link that fails, or one that succeeds and misbehaves. |
| `-mpcrel` | A trap patch runs in whatever A5 world the trapping program had, so the library cannot use A5 globals. Its state is addressed PC-relative. |
| `-ffunction-sections -fdata-sections`, and `--gc-sections` at the link | Lets the linker drop what you do not call. |
| `--param=min-pagesize=0` on every file that includes `fdrop.h` | GCC 12 and later otherwise reports each low-memory global (a read through a literal address) as an out-of-bounds access. This is the whole fix; `-Wno-array-bounds` is not needed. |
| `.text.patch` and `fdrop.o`'s text placed early in the link | The patches reach their state PC-relative, within a 16-bit displacement. |

The examples compile the library with
`-Os -std=c99 -m68000 -mpcrel -ffreestanding -fno-common -ffunction-sections -fdata-sections --param=min-pagesize=0`.

A desk accessory or control panel is a code resource, so it must also
have nothing in `.data` or `.bss` and no absolute addresses. In its
linker script, put the entry first, then `.text.patch`, then `fdrop.o`'s
text; `examples/da/da.ld` and `examples/cdev/cdev.ld` are working
scripts. The examples' `build.sh` scripts link twice at different
addresses, compare the two images, and fail on any byte in `.data` or
`.bss`.

An application can compile its own files normally (A5 globals are fine
there) and only the library with `-mpcrel`. Put the objects from
`fdrop.S` and `fdrop.c` first on the link line, as
`examples/app/build.sh` does.

## 3. Make the calls

The queue is memory you own where drops wait until you take them:
`capacity` entries of `FDROP_ENTRY_BYTES` (74) bytes each. It must not
move until you remove FinderDrop.

```c
#include "fdrop.h"

#define kQueueEntries 8
static Ptr queue;           /* a DA or cdev keeps this in its state block */

/* 1. When the window opens.  A desk accessory sets the window's
      windowKind to its dCtlRefNum before this. */
queue = NewPtr(kQueueEntries * FDROP_ENTRY_BYTES);
fdrop_install(window, queue, queue ? kQueueEntries : 0, 0);

/* 2. On every null event (or every pass of the event loop). */
{
    short vRefNum;
    long  dirID;
    Str63 name;

    fdrop_idle();
    while (fdrop_take_drop(window, &vRefNum, &dirID, name))
        use_item(vRefNum, dirID, name);       /* yours */
    if (fdrop_drag_was_refused(window))
        say_too_many();                       /* yours: why the icons went back */
}

/* 3. When the window closes.  A desk accessory also does this on the
      goodbye kiss, whichever comes first. */
fdrop_remove(window);
DisposePtr(queue);          /* after fdrop_remove, never before */
```

Every call is safe to make unconditionally. Where no drop can happen
(an application without MultiFinder, for example), `fdrop_install`
installs nothing and `fdrop_take_drop` never returns an item.

The last argument of `fdrop_install` is an optional room function. With
a Drag Manager, it is called in your program's context when a drag needs
more entries than the queue holds, and it may install a bigger queue.
Pass 0 for none. The example application's version:

```c
static Boolean grow_queue(WindowPtr onto, short needed)
{
    Ptr   bigger = NewPtr((Size)needed * FDROP_ENTRY_BYTES);
    void *old = 0;

    if (bigger == 0)
        return false;                     /* refuses the drag */
    if (!fdrop_replace_queue(onto, bigger, needed, &old)) {
        DisposePtr(bigger);
        return false;
    }
    if (old != 0)
        DisposePtr((Ptr)old);             /* FinderDrop has let go of it */
    return true;
}
```

## 4. Where the calls go in each kind of program

| | desk accessory | control panel | application |
|---|---|---|---|
| `fdrop_install` | Open, after setting `windowKind` to `dCtlRefNum` | `initDev`, on the dialog the Control Panel passes in | after making the window |
| `fdrop_idle` and `fdrop_take_drop` | `accRun` (set `dNeedTime` and a `drvrDelay`) | `nulDev` | every pass of the event loop, with or without an event |
| `fdrop_remove` | first thing in Close, and on the goodbye kiss; once | first thing in `closeDev` | before quitting |
| the queue | in the state block reached through `dCtlStorage` | in the state handle, locked from `initDev` to `closeDev` | a `Ptr`; may grow through a room function |
| also needed | `dNeedLock` and `dNeedGoodbye` in the driver flags | nothing more | `canBackground` in the `SIZE` resource, since drops arrive while the Finder is in front; the code segment holding `fdrop.c` stays loaded |
| Systems | 1.1 to Mac OS 9 | 4.0 to Mac OS 9 (the example has run from 4.1) | 4.2 to 6.0.8 under MultiFinder; 7.5 and later; 7.0 and 7.1 with the Drag and Drop extension |

An application that keeps FinderDrop in a segment of its own can call
`fdrop_can_drop(window)` first; false means no drop can happen and the
segment need not be loaded.

## 5. What your program must get right

- The queue must not move or be freed until `fdrop_remove`. Use a
  pointer, or a locked handle's contents. The sender writes into it from
  inside the Finder's drag, where nothing could notice a moved block.
  Size it to your own list, or to what the heap can spare when the
  window opens. A drag of more items than fit is refused whole and the
  icons go back. Without a Drag Manager the capacity is all one drag can
  bring; with one, the room function can grow it. The example
  application does both.
- The patches must not outlive your code. The trap table points at a
  small block in the system heap (the trampoline) that jumps into your
  code from `fdrop_install` until `fdrop_remove`. The code must stay
  loaded and locked for exactly that long, or the next mouse movement
  crashes.
- A desk accessory must answer the goodbye kiss. Set `dNeedGoodbye` in
  its driver flags and call `fdrop_remove` on the goodbye (`_Control`
  with `csCode` -1) as well as in Close, once, whichever comes first.
  Under MultiFinder an accessory opened with Option held lives in the
  front application's heap. When that application quits, the goodbye is
  the only call the accessory gets, and without it the Finder's next drag
  writes into freed memory. A control panel needs nothing extra.
- One window per copy of the library. Installing on a second window
  without removing from the first leaves the first window's Drag Manager
  handlers registered with nowhere to put their drops.
- The sender spends the Finder's stack. It runs inside `_GetMouse`,
  called by the Finder's drag, and allocates nothing. The least room
  left that was measured is about 31 KB with the Finder alone on Systems
  4.1 and 6.0.8, 14555 bytes under MultiFinder, and 6705 bytes on a
  Macintosh 128K under System 1.1 (`NOTES.md`, the entries on the
  Finder's stack and on the trimmed builds).

## 6. Choose the build switches

A build switch is a `-D` flag set to 0 or 1 that compiles one part of
the library in or out. All default to 1. Leave them all on to run
everywhere; turn some off only to save bytes when you know where the
program will run. Any combination builds, and a switch only ever adds
support. Code for a switch that is off is removed at compile time.

Find the rows for the machines you target and turn on every switch they
name:

| ROM | System (Finder) | switches |
|---|---|---|
| 64K ROM (Macintosh 128K, 512K) | 1.1 (1.1g); 2.0 (1.1 and 4.1) | `FDROP_ROM_64K`, `FDROP_SYSTEMS_1_1_TO_2_0` |
| 64K ROM | 2.1 to 3.2 (5.0 to 5.3) | `FDROP_ROM_64K`, `FDROP_SYSTEMS_1_1_TO_2_0`, `FDROP_SYSTEMS_2_1_TO_3_2` |
| 64K ROM | 3.3, 4.1 (5.4, 5.5) | `FDROP_ROM_64K`, `FDROP_SYSTEMS_3_3_TO_6_0_8` |
| Plus ROM or later (512Ke, Plus, SE, II and on) | 1.1 (1.1g); 2.0 (1.1 and 4.1) | `FDROP_ROM_PLUS_AND_LATER`, `FDROP_SYSTEMS_1_1_TO_2_0` |
| Plus ROM or later | 2.1 to 3.2 (5.0 to 5.3) | `FDROP_ROM_PLUS_AND_LATER`, `FDROP_SYSTEMS_1_1_TO_2_0`, `FDROP_SYSTEMS_2_1_TO_3_2` |
| Plus ROM or later | 3.3 to 6.0.8 (5.4 to 6.1.8) | `FDROP_ROM_PLUS_AND_LATER`, `FDROP_SYSTEMS_3_3_TO_6_0_8` |
| Plus ROM or later | 7.0 or 7.1 without the Drag and Drop extension | none: nothing takes a drop there |
| any | 7.5 and later; 7.0 or 7.1 with the extension | `FDROP_DRAG_MANAGER` alone |

MultiFinder support comes with `FDROP_ROM_PLUS_AND_LATER`. The ROM
switches matter only to the sender, and `FDROP_DRAG_MANAGER` alone
patches nothing. The full build asks the machine which case it is in and
takes the same path a build for that machine alone would.

Some switches can never be used by a kind of program, so it may leave
them out:

| program | switches it can never use | why |
|---|---|---|
| desk accessory | none | it opens over the Finder on every System from 1.1 on |
| control panel | `FDROP_SYSTEMS_1_1_TO_2_0`, `FDROP_SYSTEMS_2_1_TO_3_2` | there are no control panels before System 4.0 |
| application | `FDROP_SYSTEMS_1_1_TO_2_0`, `FDROP_SYSTEMS_2_1_TO_3_2`, `FDROP_ROM_64K` | without MultiFinder, launching an application quits the Finder, so there is nothing to drag from. MultiFinder begins with System 4.2 and never ran on the 64K ROM. |

A control panel may also leave out `FDROP_ROM_64K` if it will never run
on a 128K or 512K. System 4.1 has control panels and boots on a 512K,
where the sender works, but no control panel has been run there.

On a System or ROM whose switch is off, nothing happens: the drag is the
Finder's alone, and the patches pass it through untouched (run on every
build against Systems 1.1, 3.0, 6.0.8 and 7.5.3).

## 7. What a dropped item is

Each item is a volume reference number, a directory ID and a name: an
FSSpec in all but type, the same by either route.

| item | volume | directory | name |
|---|---|---|---|
| a file or folder on HFS | its volume | its parent directory | its name |
| a file on MFS (a 400K floppy) | its volume | 0 | its name |
| a disk | its volume | 1, the parent of every root | the volume's name |
| a folder on MFS | | | arrives as the files in it, each a separate item |
| the Trash, where the Drag Manager hands it over | the startup disk | 2 | `Trash` |

- The name is a `Str63`: 1 to 31 characters on HFS, up to 63 on MFS. It
  is never shortened, since a shortened name could be another file's; a
  longer name, which no Finder writes, refuses the whole drag.
- Ask the File Manager what kind of item you have. The examples'
  `item_kind` function shows how.
- Without a Trash folder (System 6), the Trash is left out of the drag.
  MFS files in it arrive as files, and the rest of the drag still
  arrives.
- An item on an ejected disk is handed over as the Finder recorded it.
  Your first File Manager call on it puts up "Please insert the disk",
  as the Finder's own copy would.
- Items come in no promised order. Sort them if you need one.

## 8. The examples and built binaries

`examples/` holds a desk accessory, a control panel and an application.
Each does nothing but list what is dropped on it, and each is the
smallest complete use of the library in its form. Start from the one
that matches your program; `examples/README.md` says what to change.

Built copies are in `mac/` as MacBinary files: `FinderDrop desk
accessory.bin` (a Font/DA Mover suitcase), `FinderDrop control
panel.bin` and `FinderDrop App.bin`. They are diagnostic builds
(`-DFDROP_DIAG=1`), rebuilt and committed by GitHub Actions on every push
to `main` (`.github/workflows/examples.yml`), so they always match the
source beside them.

---

# Reference

## The calls

`fdrop.h` is the whole interface.

| call | when |
|---|---|
| `fdrop_install(window, queue, capacity, room)` | the window opens |
| `fdrop_remove(window)` | the window closes, before the code is unloaded; a desk accessory also calls it on the goodbye kiss |
| `fdrop_idle()` | every null event |
| `fdrop_take_drop(window, &vRefNum, &dirID, name)` | after `fdrop_idle`, until it returns false; one item per call |
| `fdrop_drag_was_refused(window)` | whether a drag released over the window was refused for lack of room since the last call |
| `fdrop_forget_drops(window)` | discard everything waiting, for a host whose own list filled up; returns how many items were discarded |
| `fdrop_replace_queue(window, queue, capacity, &old)` | install a bigger queue, from the room function or your own code; the old one is returned for you to free. Returns false and changes nothing if `capacity` is smaller than what is waiting. |
| `fdrop_have_drag_manager()` | whether the receiver is the route, asked as `fdrop_install` asks |
| `fdrop_finder_alongside(window)` | whether a Finder can be running beside you to drag from |
| `fdrop_can_drop(window)` | false means no drop can happen here, so a separate segment holding the library need not be loaded |
| `fdrop_diag(words)` | fills a buffer of `FDROP_DIAG_WORDS` shorts, for a log |

The last three questions are `static inline` in `fdrop.h`, so asking
them links none of `fdrop.c`.

## Build switches

| switch | what it covers | bytes it adds to the example accessory |
|---|---|---|
| `FDROP_SYSTEMS_1_1_TO_2_0` | Systems 1.1 and 2.0 (Finders 1.1g, 1.1, 4.1): the sender, following the ROM's `DragTheRgn` | 2222 |
| `FDROP_SYSTEMS_2_1_TO_3_2` | Systems 2.1 to 3.2 (Finders 5.0 to 5.3): their record layout, and on the Plus ROM their System's patch in front of `DragTheRgn`. Needs `FDROP_SYSTEMS_1_1_TO_2_0`. | 426 |
| `FDROP_SYSTEMS_3_3_TO_6_0_8` | Systems 3.3 to 6.0.8 (Finders 5.4 to 6.1.8): the sender, following the Finder's own drag routine | 3068 |
| `FDROP_DRAG_MANAGER` | System 7.5 and later, and 7.0 or 7.1 with the Drag and Drop extension: the receiver | 856 |
| `FDROP_ROM_64K` | the 64K ROM of the Macintosh 128K and 512K, whose trap table is patched by a path of its own | 588 |
| `FDROP_ROM_PLUS_AND_LATER` | the Plus ROM and later: the longword trap table, MultiFinder, a second copy alongside, cache flushing | 1510 |
| `FDROP_DIAG` | off unless given: `FDROP_DIAG_EXTRA_WORDS` (104) more words after `fdrop_diag`'s eleven, filled as a drag goes, and `FDROP_STEP`, how far a drag got | |
| `FDROP_DIAG_STACK` | off unless given, with `FDROP_DIAG`: how close a drag comes to the Finder's heap | |

`examples/check_switches.sh` checks by name that a build holds no
function or state word of a switch that is off. Two things every sender
build holds anyway, so they are not mistaken for faults:

- A build for the Plus ROM and later patches `_FindWindow` even without
  `FDROP_SYSTEMS_3_3_TO_6_0_8`, because another copy may take over its
  trampoline.
- Two of `fdrop_diag`'s words are kept (the files the last drop carried,
  and the number of drags recognised), so a result can be read from a
  shipping build.

## Build sizes

The example desk accessory as a `DRVR`, of which about 1.5 KB is the
example itself. Measured at 0.1.1. Each configuration has taken its drops on an emulated
Macintosh (`NOTES.md`, the entries on the trimmed builds).

| built for | switches on | bytes |
|---|---|---|
| everything | all | 11728 |
| 64K ROM, Systems 1.1 and 2.0: the smallest sender | `FDROP_ROM_64K`, `FDROP_SYSTEMS_1_1_TO_2_0` | 5760 |
| 64K ROM, Systems 1.1 to 3.2 | `FDROP_ROM_64K`, `FDROP_SYSTEMS_1_1_TO_2_0`, `FDROP_SYSTEMS_2_1_TO_3_2` | 5952 |
| 64K ROM, Systems 3.3 and 4.1 | `FDROP_ROM_64K`, `FDROP_SYSTEMS_3_3_TO_6_0_8` | 7372 |
| Systems 1.1 to 3.2 on any ROM | `FDROP_ROM_64K`, `FDROP_ROM_PLUS_AND_LATER`, `FDROP_SYSTEMS_1_1_TO_2_0`, `FDROP_SYSTEMS_2_1_TO_3_2` | 7634 |
| Systems 3.3 to 6.0.8 alone | `FDROP_ROM_PLUS_AND_LATER`, `FDROP_SYSTEMS_3_3_TO_6_0_8` | 8044 |
| System 4.0 and later (a control panel) | `FDROP_ROM_PLUS_AND_LATER`, `FDROP_SYSTEMS_3_3_TO_6_0_8`, `FDROP_DRAG_MANAGER` | 8934 |
| the Drag Manager alone, patching nothing | `FDROP_DRAG_MANAGER` (the ROM switches have no effect without a sender) | 3120 |

## Two copies side by side

Two programs may each carry a copy of the library and be open at once,
for example a control panel and a desk accessory on one System 6
machine. Each copy keeps its own state and patches. They meet only in
the trap table and the trampolines it points at. The code is in
`fdrop.c`, in the sections "The trampoline" and "Reusing a trampoline"
and in `patch_remove`.

Rules 1, 2 and 4 are permanent: any copy that patches these traps from
unloadable code must follow them, and breaking one would crash the
machine beside an older copy that nobody can recall. Rules 3 and 5 hold
for one trampoline signature. A later revision may change them by
changing the signature; old and new copies then still work side by side
under the other three rules, but do not reuse each other's trampolines.

1. The trap table points at a trampoline, never into the program's code.
   The trampoline is in the system heap. On the 64K ROM it is in
   whichever heap that ROM's 16-bit trap offsets can reach, system heap
   first.
2. On removal, the trampoline first becomes a pass-through: both jumps
   lead to what this copy replaced. It is unhooked and freed only when
   MultiFinder is not running and both table entries still point at this
   copy's trampoline. Otherwise it stays in the chain, since something
   may have saved its address. Under MultiFinder a trampoline is never
   freed.
3. A pass-through is reused. An installing copy follows `_GetMouse`'s
   chain through this library's trampolines in the system heap and takes
   over the first pass-through, so a session holds only as many
   trampolines as copies were ever open at once. This does not happen on
   the 64K ROM, where each copy allocates its own.
4. A call is answered only for this copy's own window. Every other call
   is passed on unchanged.
5. Copies share nothing but the trampoline, which on the Plus ROM and
   later is 32 bytes: a `jmp.l` for `_FindWindow` at +0 and one for
   `_GetMouse` at +6, the signature `'FDt2'` at +12, the block's own
   address at +16, the two jumps' targets at +20 and +24, and the
   copy's host window at +28. Other copies read that window to tell
   whether a point is on another copy's content. A copy that meets a
   block it does not recognise stops looking there and allocates its
   own. Earlier builds wrote `'FDtr'` blocks with no window field, and
   the two kinds do not reuse each other's.

## Which Finders the sender supports

- Finders up to 5.3 (Systems 1.1 to 3.2) call the ROM's `DragTheRgn`,
  which is checked byte for byte before use. On the Plus ROM, Systems
  3.0 to 3.2 put a patch in front of it, which is recognised and
  followed. Ran under emulation on both ROMs; Systems 1.1, 2.0 and 3.2
  on a real Plus.
- Finders 5.4 to 6.1.8 (Systems 3.3 to 6.0.8) carry one drag routine,
  the same in all of them, so there is one recognition and no table per
  version. What arrives is the window's selection, in any view: by
  icon, by small icon or as a list. Ran under emulation on every System
  but 4.0, and 6.0.8L on an emulated Classic; 4.0, 4.1, 4.3, 6.0.3 and
  6.0.8 on a real Plus; 6.0.3 and 6.0.8 on a real SE/30.
- Every item is checked with the File Manager. On HFS it is looked up in
  the catalog where the Finder's record says. MFS (any 400K floppy) has
  no catalog, so an item is checked by name and file number, whether it
  comes from a window, the desktop, a folder or the Trash.
- MultiFinder is supported and has run on every System from 4.2 to
  6.0.8. The patches are written into the trap table directly, and the
  window is found by its visible region (`NOTES.md`).
- A release counts only over the window's content. Released on its
  title bar or frame, the drag is refused and the icons go back where
  they were, on every route; the Finder is not left to move them to the
  desktop under the window.
- On the 64K ROM, a `_GetMouse` already patched in RAM is chained to, as
  on the other ROMs. A machine with `_GetMouse`, `_FindWindow` and
  `_Button` all patched gets no sender, and is not told why.

## Documents

- `NOTES.md`: what the Finder does not tell you (its item records, its
  drag routine in every version, what a press looks like from inside a
  patch), and every run. Read its headings before changing the sender.
- `OPEN_ITEMS.md`: what is missing.
- `BENCH.md`: real machines that would be worth a run if one turns up.
- `PARKED.md`: the System 7 sender, what was tried and why it was
  abandoned.
- `ARCHAEOLOGY.md`: the runs behind some numbers in the code.
- `HISTORY.md`: the notebook of the probe that came before the library,
  wrong turns included. It is not kept current; `NOTES.md` is what to
  believe.
