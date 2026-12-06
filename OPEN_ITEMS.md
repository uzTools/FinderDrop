# What is open in FinderDrop

This file lists only what is still open. When an item is done it is
deleted. What was built and then taken out is in
`PARKED.md`; the evidence behind each platform fact is in `NOTES.md`.

The items are of three kinds:

- Part 1, built but not yet run on a real machine (items 1 to 3). The
  code has run under emulation, or is the same code a run has reached.
  What is missing is a test on hardware not yet available.
- Part 2, known bugs (item 4). It misbehaves on a real machine and the
  cause is understood.
- Part 3, still to build (item 5). Features, ranked.

# Part 1. Built, not yet run on a real machine

## 1. An accelerated 68000 machine with a cache and no `_HWPriv`

The trampoline is code written as data, so the processor caches must be
flushed after writing it. `flush_caches` in `fdrop.c` uses `_HWPriv`
where the trap exists. Without it, the Macintosh II and the IIx-family
ROM (IIx, IIcx, SE/30) on Systems 4.1 to 6.0.4 are still covered,
because their ROM's `_GetTrapAddress` flushes the instruction cache and
the library calls it (`NOTES.md`, the entries on a machine without
`_HWPriv` and on the SE/30's ROM).

What remains is a Plus or SE with a 68020 or 68030 accelerator, below
System 6.0.5. Apple installs `_HWPriv` there only from 6.0.5 and
`_CacheFlush` never, and whether the cache is on depends on the
accelerator.

To close it: there is no Apple documentation to read for an accelerated
Plus, so either a run on one with its cache on, or a statement that it
is unsupported.

## 2. Colour ports

Three places in the sender need a port's origin, and read it from the
PixMap when the port is a `CGrafPort`. This is written to be safe but
has not provably run. A real SE/30, whose ROM has Color QuickDraw, took
every drop under System 6.0.8 with and without MultiFinder, but nothing
recorded whether its Finder's windows were colour ports.

To close it: System 6 on a Macintosh II with a colour screen, with and
without MultiFinder. Drop from a Finder window, and drop onto a host
whose window is a colour window.

## 3. An ejected MFS disk on the 64K ROM under Finder 5.5

On the emulated 512K, Command-E on a 400K MFS floppy immediately brings
up the Finder's own "Please insert the disk", whether the floppy's
window is open or not and with no accessory open. So the dimmed icons a
drag would start from never appear. On the Plus ROM the same floppy
ejects and its files are taken unchecked, as the rule for an ejected
disk says (`NOTES.md`, the entry on Finders 5.4 to 6.1.8 taking a drop
from an MFS volume). Reading the code, the 64K ROM takes the same path;
it has not been run.

To close it: a real Macintosh 512K under System 3.3 or 4.1, with a
second floppy drive and an MFS floppy ejected with Command-E. Drop a
file from it, and the disk's own icon.

# Part 2. Known bugs

## 4. Pressing a file again just after dropping it opens it

On a real Macintosh Plus under System 4.0 (Finder 5.4), a file dropped
on the accessory and pressed again at once is opened by the Finder as if
double-clicked: "An application can't be found for this document." The
Finder on its own does not do this after a drag that moved something.

It reproduces on the emulator under System 6.0.8 with the single Finder,
on a Plus at normal speed (`DoubleTime` 20 ticks): after a drop the
accessory takes, a press on the same icon about 0.3 s after the release
puts up "The file "DragMe" could not be opened/printed". The library
ends a taken drop as a drag of offset zero back into the window it came
from (`fdrop_getmouse_answer` and `answer_rom_drag` clear the result at
A6+30), and the Finder treats that as a click.

Two fixes were tried and failed:

- Ending it as an abandoned drag. Writing `0x80008000` into the result
  still lets the drop be taken, but the Finder then moves the icon to
  the top-left corner of the desktop. No Finder tests for that value
  (`NOTES.md`, "The drag routine is the same in every Finder from 5.4 to
  6.1.8"), so it is applied as an offset. A way to end the drag without
  a click would have to be found in the Finder's handling of the result,
  or in what it keeps of the last click; that code has not been read.
- Clearing the Finder's click count. Finder 6.1.8 counts presses in
  A5-relative globals (the count, and the last press's tick and point).
  A count above 1 opens the item, and nothing resets it after a drag; a
  drag that moves the icon escapes only because the next press lands
  elsewhere. Clearing the count after a taken drop, or moving the last
  press's tick back, stops the alert after one drop, and a real
  double-click still opens. But two quick drops followed by a press are
  then neither opened nor taken, because of something else in the
  Finder that was not found.

The same click-counting code is in every Finder from System 2.1 to 6.1.8.
Finder 1.1g does not have it; how that Finder recognises a double-click,
and whether two quick drops open a file there, has not been read or run.
Changing the system's double-click time was ruled out: it is the user's
setting.

For now this is a known limit of the library.

To close it: a change, then a quick double drop on the emulator under
the single Finder, under MultiFinder and on Finder 5.4, then on a real
Plus.

# Part 3. Still to build

## 5. The rest of the Drag Manager, from 0.2, easiest first

FinderDrop takes files dropped from the Finder, through the Drag Manager
where there is one (highlighting the window while a drag is over it,
with `ShowDragHilite`) and through its sender where there is not. The
list below is the rest of what the Drag Manager does, easiest first.

The ruling of 2026-11-22 is that 0.2 sends what the Drag Manager itself
sends, which is items 1 to 4. Everything here works only on the Drag
Manager route: System 7.5 and later, and 7.0 and 7.1 with Apple's Drag
and Drop extension. Below that, the Finder accepts drags only from its
own icons, and under the single Finder it is not running beside the
host at all; the README must say so wherever one of these is described.
Whether a given Finder accepts a given kind of drag is to be measured on
it.

1. Dragging an existing file out to the Finder, which moves or copies
   it. The host names the file and the Finder does the rest.
2. Dragging data out (`TEXT`, `PICT` and others), which the Finder turns
   into a clipping. The host describes what it drags and the Finder
   writes the clipping.
3. Several items in one drag, each in several flavours (a picture as
   both `PICT` and `TEXT`, say), with the receiver choosing. This is
   part of the same call as 1 and 2.
4. A promised file (`flavorTypePromiseHFS`): the host writes the file
   where the drop lands, when the Drag Manager calls it back
   (`GetDropLocation`). The writing happens while the Finder waits, and
   the documentation must say that it is slow on a floppy.
5. Receiving data as well as files: text, pictures and clippings, from
   another program or from a clipping file dragged out of the Finder.
   This is the other half of 2, and needs a new kind of queue entry,
   since today's holds a volume, a folder and a name.
6. Copy or move: telling the host whether the Option key asked for a
   copy (`GetDragModifiers`), with matching feedback.
7. Data supplied only when asked for (a send-data procedure), so a large
   picture is copied only if it is dropped.
8. A drag that ended on the Trash, so the host can delete what was
   dragged there, as the Finder does.
9. A drag's look: a custom outline, and a translucent image of the items
   (`SetDragImage`, Mac OS 8.5 and later). Cosmetic.
10. Drags inside the host or between two programs (moving text in a
    document, say). The Drag Manager does this, but no Finder is
    involved, so it may not belong in a library for Finder drops. It is
    listed so the question gets asked.

Each will be a build switch, off by default, so a host that wants only
today's drops pays nothing. The rule for existing switches applies: a
build holds nothing of a switch that is off, and
`examples/check_switches.sh` checks it.

The names are proposals, to be settled with the code:

| item | switch | needs |
|---|---|---|
| 1 | `FDROP_DRAG_FILE` | the drag core (3) |
| 2 | `FDROP_DRAG_DATA` | the drag core (3) |
| 3 | none: the drag core is built in whenever 1 or 2 is on, so a host that drags only text carries nothing for files, and the reverse | |
| 4 | `FDROP_PROMISE` | the drag core |
| 5 | `FDROP_RECV_DATA` | |
| 6 | `FDROP_COPY_MOVE` | |
| 7 | `FDROP_LAZY_DATA` | `FDROP_DRAG_DATA` |
| 8 | `FDROP_TRASH` | |
| 9 | `FDROP_DRAG_LOOK` | |
| 10 | its own, if it is ever in | |

All of them need `FDROP_DRAG_MANAGER`. The README's switch table gains a
row for each, with what it adds.

To close each: its call, its switch, a test on System 7.5.3 and Mac OS 9
under emulation, then on a real machine.
