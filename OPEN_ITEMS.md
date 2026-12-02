# What is open in the drag library

What is open, and nothing that is closed: an item that is done is deleted
from here, not marked. What was built and taken back out is
`PARKED.md`; what each platform fact cost is `NOTES.md`.

The library is to serve three hosts — a control panel, a desk accessory
and an application — from System 1.1 up, choosing the Drag Manager
wherever the machine has one. The choice is built and does not move:
below 6.0.4 there is no Gestalt and never a Drag Manager, from 6.0.4 the
library asks.

What is open is of three kinds, and they are kept apart:

- **Part 1, built and not yet run on a real machine** (items 1 to 3):
  the code is there and has run under emulation, or is the same code a
  run has reached; what is missing is a manual test on hardware this
  bench has not got.
- **Part 2, known bugs** (items 4 and 5): each misbehaves on a real
  machine; the cause of item 4 is understood, that of item 5 is not.
- **Part 3, still to build** (item 6): features, ranked, with the
  releases they are planned for.

---

# Part 1. Built, not yet run on a real machine


## 1. A cache with no `_HWPriv` and no flush: a 68000-ROM machine with an accelerator

`tramp_flush` flushes through `_HWPriv` where the trap exists. Where it
does not, the Macintosh II and the IIx-family ROM (IIx, IIcx, SE/30) on
Systems 4.1 to 6.0.4 are covered after all, because their ROM's
`_GetTrapAddress` flushes the instruction cache and `tramp_flush` calls
it (`NOTES.md`, the entries on a machine without `_HWPriv` and
on the SE/30's ROM). What is left is a 68000-ROM machine -- a Plus or
an SE -- with a 68020 or 68030 accelerator, below System 6.0.5: Apple
installs `_HWPriv` there only from 6.0.5 and `_CacheFlush` never, and
whether the cache is on at all is up to the accelerator.

**What closes it:** there is no Apple answer to read for an accelerated
Plus, so it is a bench run with the accelerator's cache on, or a
sentence saying it is unsupported.

## 2. A colour port that may not have been exercised

It is written to be safe by construction, and has not provably met the
machine it is for. The three places that want a port's origin read it
  from the PixMap when the port is a `CGrafPort`. A real SE/30, whose ROM
  has Color QuickDraw, took every drop under System 6.0.8 with and
  without MultiFinder; whether its Finder's windows were colour ports
  there is not known, since nothing records which branch ran. *What
  closes it:* System 6 on a Macintosh II with a colour screen, with and
  without MultiFinder: a drop out of a Finder window, and one onto a
  host whose window is a colour window.

## 3. An ejected MFS disk on the 64K ROM under Finder 5.5

On the emulated 512K, Command-E on a 400K MFS floppy brings the
Finder's own "Please insert the disk" at once, with the floppy's window
open or closed and with no accessory open at all, so the dimmed icons a
drag would start from are never there to press. On the Plus ROM the
same floppy ejects and its files are taken unchecked, as the rule for
an ejected disk says (`NOTES.md`, the entry on Finders 5.4 to
6.1.8 taking a drop from an MFS volume). Read from the code and not
run: the 64K ROM takes the same path.

**What closes it:** a real Macintosh 512K under System 3.3 or 4.1, a
second floppy drive and an MFS floppy ejected with Command-E: a file
off it, and the disk's own icon.

# Part 2. Known bugs

## 4. Two quick drops in succession open the file

On a real Macintosh Plus, System 4.0 (Finder 5.4), a file dropped on
the accessory and pressed again at once is opened by the Finder, as a
double-click: "An application can't be found for this document." The
Finder alone does not do this after a drag that moved something.

*Reproduced on the emulator*, 6.0.8 single Finder on a Plus at 1x
(`DoubleTime` 20 ticks): a drop the accessory takes, then a press on
the same icon about 0.3 s after the release, puts up "The file
"DragMe" could not be opened/printed". A taken drop is ended for the
Finder as a drag of offset zero back into the window it came from
(`fdrop_answer` and `rom_answer` clear the result at A6+30), and the
Finder treats that as a click.

*Not the fix: ending it as an abandoned drag.* With `0x80008000` written
into the result instead, the drop is still taken, but the Finder moves
the icon to the top-left corner of the desktop: no Finder tests for
that value (NOTES.md, "The drag routine is the same in every Finder
from 5.4 to 6.1.8"), so it is applied as an offset. Whatever ends the
drag without a click has to be found in the Finder's own handling of
the result, or in what it keeps of the last click; that has not been
read.

*Not the fix either: forgetting the Finder's click.* Finder 6.1.8
counts presses (A5-relative globals: the count, the last press's tick
and point); a count above 1 opens, and nothing resets it after a drag,
so a drag that moves the icon escapes only because the next press lands
elsewhere. Clearing that count after a taken drop, or moving the last
press's tick back, stops the alert after one drop, and a real
double-click still opens; but two drops in quick succession then a
press are neither opened nor taken, by something else in the Finder not
found. The same code reading that count is in every Finder from System 2.1 to
6.1.8. Finder 1.1g does not have that code; how it tells a double-click,
and whether two quick drops open a file there, has not been read or run.
Changing the system's double-click time was ruled
out: it is the user's setting, not the library's.

It is kept as a known limit of the library.

**What closes it:** a change, a quick double drop on the emulator
under the single Finder and MultiFinder and on Finder 5.4, then on a
real Plus.

## 5. Under MultiFinder, a Finder drag is now and then never recognised

On the real Plus under MultiFinder, a drag the Finder made (its outline
followed the pointer) went back to where it started, and no route
recognised it: the fifth diagnostic word did not move. Seen three
times: 6.0.8, from the bench floppy at 321a89e, onto the example
accessory opened in the application's layer, twice (word 0000, then
taken after clicking the application's window and the accessory's);
6.0.3 on 2026-12-01, from a floppy at c8a5d42, DragMe onto the example
application with the Finder in front, among three drags of DragTwo
that were taken (word 0131). The same sequences worked the next time
and in every emulated run, at full speed and at the Plus's own
(`NOTES.md`, "Walks 1 and 2 on the Plus").

What the photographs could not say: whether the drag routine's
`_FindWindow` calls reached the patch at all, and which test turned
them away. The words that should have said (`kDgRejHeap`,
`kDgRejStack`) were blind under MultiFinder until 9c2cf12 (`NOTES.md`,
"MultiFinder's MemTop").

On the Plus at 9c2cf12, 6.0.3 under MultiFinder (launch the
application, drag its window aside, click the Finder's window, drag
DragTwo from the desktop onto it): no `_FindWindow` call returned to
the drag routine during any press the patch saw, none was turned away
by the heap or stack test, and the Finder's own `_GetMouse` came
through the patch once in the session. So the Finder's drag never
reached the patches. The same steps in the emulator were taken, every
time.

The diagnostic build now has a VBL task in the system heap that looks
every tick, whichever layer is current (`fdrop.c`, `watch_install`):
the two table entries, and the last four button presses, each with
what happened while the button was down: ticks with the Finder
current, `_GetMouse` and `_FindWindow` entries to the patches, calls
returning to the drag routine, and ticks the entries did not lead to
the patches. A drag taken in the emulator reads 119, 20988, 56, 54, 0.

In the example hosts, twelve words a line, counting from 1:
`kDgRejHeap` and `kDgRejStack` are line 2 words 8 and 9; the presses,
newest first, five words each, from line 7 word 12 to line 9 word 7;
every call returning to the drag routine line 9 word 8; the watch's
bad ticks line 9 word 11, ticks line 9 word 12, ticks with the Finder
current line 10 word 1, and at the last bad tick `_FindWindow`'s
entry line 10 words 2 and 3, `_GetMouse`'s words 4 and 5, CurApName's
first bytes words 6 and 7.

**What closes it:** a photograph of those words when it happens again,
then the test that turned the drag away made to hold in that state.

# Part 3. Still to build

## 6. The rest of the Drag Manager, 0.2 and after, ranked by how feasible it is

FinderDrop takes files dropped from the Finder, by the Drag Manager
where there is one (and highlights the window while a drag is over it,
`ShowDragHilite`) and by its own sender where there is not. What
follows is everything else the Drag Manager does, **easiest first**.
Not all of it is for 0.2; the ruling of 2026-11-22 is that 0.2 sends
what the Drag Manager sends itself, and the first four are that. All of
it lives on the Drag Manager route alone: System 7.5 and later, and 7.0
to 7.1 with Apple's Drag and Drop extension. Below that the Finder
accepts drags only from its own icons, and under the single Finder is
not running beside the host at all; the README says so wherever one of
these is described. Whether a given Finder accepts a given kind of drag
is measured on it, not assumed.

1. **Dragging an existing file out to the Finder**, which moves or
   copies it. The host names the file; the Finder does the rest.
2. **Dragging data out (`TEXT`, `PICT` and the rest)**, which the Finder
   turns into a clipping. The host describes what it drags; the Finder
   writes the clipping.
3. **Several items in one drag, each in several flavours** (a picture
   as both `PICT` and `TEXT`, say), the receiver choosing. Part of the
   same call as 1 and 2 rather than a feature of its own.
4. **A promised file** (`flavorTypePromiseHFS`): the host writes the
   file itself where the drop lands, when the Drag Manager calls it
   back (`GetDropLocation`). The writing is the host's and happens
   while the Finder waits; that it takes long on a floppy is said
   where it is described.
5. **Receiving data, not only files**: text, pictures and clippings,
   from another program or from a clipping file dragged out of the
   Finder. The other half of 2; a new kind of queue entry, since
   today's holds a volume, a folder and a name.
6. **Copy or move**: telling the host whether the Option key asked
   for a copy (`GetDragModifiers`), and the feedback to match.
7. **Data supplied only when asked for** (a send-data procedure), so a
   large picture is not copied unless it is dropped.
8. **A drag that ended on the Trash**, so the host can delete what was
   dragged there, as the Finder does.
9. **A drag's look**: a custom outline, and a see-through image of the
   items (`SetDragImage`, Mac OS 8.5 and later). Cosmetic.
10. **Drags inside the host or between two programs** (moving text in
    a document, say). The Drag Manager does it, but no Finder is in
    it: it may be beyond what a library named for the Finder should
    hold, and is listed so that the question is asked, not forgotten.

**Each is a build switch**, off by default, so a host that wants only
today's drops pays nothing for any of them; the rule of the switches
that exist holds for these too (a build holds nothing of a switch that
is off, and `examples/check_switches.sh` checks it). The names are
proposals, to be settled with the code: `FDROP_DRAG_FILE` for 1 and
`FDROP_DRAG_DATA` for 2, over a shared drag core (3) that is built in
whenever either is on, so a host that drags only text carries nothing
for files and the reverse; `FDROP_PROMISE` for 4, `FDROP_RECV_DATA` for
5, `FDROP_COPY_MOVE` for 6, `FDROP_LAZY_DATA` for 7, `FDROP_TRASH` for
8 and `FDROP_DRAG_LOOK` for 9; 10, if it is ever in, its own. A switch
that needs another says so (`FDROP_PROMISE` needs the drag core, and
`FDROP_LAZY_DATA` needs `FDROP_DRAG_DATA`; all of them need `FDROP_RECEIVER`'s Drag Manager),
and the README's cheat sheet gains a column for what they add.

**What closes each:** its call, its switch, a test on 7.5.3 and Mac OS
9 under emulation, then on a real machine.
