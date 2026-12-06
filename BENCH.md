# FinderDrop on real Macintoshes

Every planned session on real hardware has been run, on a Plus, an
SE/30, an LC475 and an iMac G3; the results are in `NOTES.md`. What is
left is a short list of machines that would each be a first if one is
ever to hand. None is needed before the library is used.

Results go in `NOTES.md`, one entry per session. Anything a session
closes is deleted from `OPEN_ITEMS.md`, and a machine that has been run
is deleted from this file. The expectations below were read off an
emulator; if a real machine disagrees, the machine is right and the
step here should be corrected.

Photograph the screen: a Plus has no screenshot, and a bomb box can only
be photographed.

## What to look at

Each example program lists what is dropped on it, one line per item:

    Following the Finder's drag.  Received: 3
    file DragMe   on Work (-2), directory 2

- A drop is taken when the line names the file that was dragged and the
  volume it is on, and the Finder's icon is back where it was.
- A drop is refused when nothing is listed and the Finder puts the icon
  back, or moves it as if the window were not there.
- A diagnostic build (`-DFDROP_DIAG=1`) also draws the library's words
  in hex under the list. On a real machine there is no RAM to read
  afterwards, so these are the only record of how far a refused drag
  got. Photograph them before and after the drag; `fdrop.c` says what
  each word holds.

The bench floppies carry only diagnostic builds.

## The machines so far

| machine | why it was used |
|---|---|
| Macintosh Plus, 1 MB | the only 68000, and the machine every emulated run of the sender imitated; 800K floppies, one drive, not networked |
| SE/30, 4 MB | a 68030 with a cache, and Color QuickDraw in ROM; one floppy drive, not networked |
| LC475, System 7.6.1 | the networked machine, which writes the floppies; run through the Drag Manager |
| iMac G3, Mac OS 9 | a PowerPC running the 68K code under Apple's emulator |

## The floppies

They are in `FinderDropBench`, folder `Bench floppies`, at the top of
the Mac share. Write each with Disk Copy on the LC475, which is the
networked machine, and do not lock them, since the Finder writes to
them. A Plus reads nothing denser than 800K, so one set serves the Plus
and the SE/30.

- `FinderDrop System 4.1`, `4.3`, `6.0.3` and `6.0.8` (800K). Each
  starts the machine from Apple's own disk for that System, with the
  three examples already installed: the desk accessory `FinderDrop` in
  the Apple menu, the control panel `FinderDrop` in the Control Panel,
  and the application `FinderDrop App` at the top of the disk. Each also
  carries the test files: `DragMe`, `DragTwo`, a file with a
  31-character name, `Folder` with `Inside` in it, and `Views` holding
  `Alpha` and `Beta` overlapping by half an icon, and `Gamma`. The
  volume is named for its System.
- `FinderDrop App.bin` and `FinderDrop control panel.bin`, MacBinary,
  for machines that can reach the share and need no floppy.

If the accessory bombs the moment it opens, every time, write that
floppy again before believing anything else. On the Plus one damaged
copy did exactly that and the next copy was fine (`NOTES.md`, the entry
on bench Session 2).

## If one is ever to hand

- A Macintosh 128K or 512K on Systems 1.1 to 3.2. The 64K ROM's path
  has only run emulated. Build the accessory for it
  (`examples/README.md` has the flags) and drop a file from a window,
  two files, the long-named file, a file from the desktop, and the
  disk's icon.
- A 512K with a Hard Disk 20, on System 3.3 or 4.1. The emulated run
  used an 800K disk in place of the drive and left out part of Apple's
  `Hard Disk 20` file.
- A Plus with a 68020 or 68030 accelerator, below System 6.0.5
  (`OPEN_ITEMS.md`, item 1). Start from the `FinderDrop System 6.0.3`
  floppy. Open the accessory, take a drop, close it, open it again and
  take a drop, twenty times. A crash that comes only sometimes is what a
  stale instruction cache looks like.
- A Macintosh II with a colour screen under System 6, with and without
  MultiFinder (`OPEN_ITEMS.md`, item 2).
- A 512K with a second floppy drive, under System 3.3 or 4.1, with an
  MFS floppy ejected with Command-E (`OPEN_ITEMS.md`, item 3).
