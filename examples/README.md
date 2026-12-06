# FinderDrop examples

Three small programs, one for each kind of host FinderDrop supports.
Each one lists what is dropped on its window: what the item is, its
name, its volume and its directory. Each is the smallest complete use of
the library in its form, written to be copied as the start of your own
program.

| example | form | runs on | pick it if your program is |
|---|---|---|---|
| `da/` | desk accessory | System 1.1 to Mac OS 9 | a DA, or must run on Systems before 4.0 |
| `cdev/` | control panel | System 4.1 to Mac OS 9 | a control panel |
| `app/` | application | System 4.2 to 6.0.8 under MultiFinder; 7.5 and later | an application |

On System 7.0 and 7.1 none of them receives anything unless Apple's
Macintosh Drag and Drop extension is installed (`../PARKED.md` explains
why).

Built copies of all three are in `../mac/`, rebuilt on every push to
`main`. They are the diagnostic builds described below.

## How the three are laid out

The three share a layout and helper names, so once you have read one
the others are familiar.

- The comment at the top of each source file lists the FinderDrop calls,
  where the file makes them, and the rules this kind of host must
  follow.
- Every FinderDrop call site has a comment starting `FinderDrop:`.
- `take_drops` calls `fdrop_take_drop` until it returns false and turns
  each item into a line of text. This is the function to replace with
  what your program does with an item.
- `item_kind(vRefNum, dirID, name)` says what an item is: "disk" for
  directory 1, "file" for directory 0 (MFS), otherwise it asks
  `PBGetCatInfo` and answers "folder", "file" or "gone".
- `volume_name(vRefNum, name)` gets a volume's name with `PBGetVInfo`.
- `append_char`, `append_cstring`, `append_pstring`, `append_number`
  and, in diagnostic builds, `append_hex` build a Pascal string of
  `LINE_BYTES`, dropping what does not fit.
- `draw_line`, `draw_window` (`draw_panel` in the control panel) and,
  in diagnostic builds, `draw_diag` do the drawing.

`runtime.c` is shared by the desk accessory and the control panel. They
are code resources and link no C library, so it supplies what the
compiler expects for memory copies and 32-bit arithmetic on a 68000.

## The desk accessory: `da/`

| file | what it is |
|---|---|
| `finderdrop_da.c` | the accessory |
| `da_header.S` | the `DRVR` header: flags `dNeedLock`, `dNeedTime`, `dNeedGoodbye` and `dCtlEnable`; `drvrDelay` 6; the event mask; the entry points |
| `da.ld` | the linker script: header, then `.text.patch`, then the code |
| `suitcase.py` | wraps the `DRVR` in a Font/DA Mover suitcase, as MacBinary |
| `build.sh` | builds it |

The state is a `DAState` block, allocated with `NewPtr` and kept in
`dCtlStorage`. It holds the window, counters, `kDrops` (8) lines of
text, and FinderDrop's queue of `kDrops` entries.

FinderDrop calls, by entry point:

- `da_open` makes the window, sets its `windowKind` to `dCtlRefNum`, then
  calls `fdrop_install(window, queue, kDrops, 0)`.
- `da_control` calls `fdrop_idle` and `take_drops` on `accRun`, and
  `remove_finderdrop` on the goodbye kiss.
- `take_drops` calls `fdrop_take_drop`, then `fdrop_drag_was_refused` to
  count drags too big for the queue; the count is shown on the first
  line.
- `da_close` calls `remove_finderdrop` before disposing of anything.
- `remove_finderdrop` calls `fdrop_remove` once, whichever of the
  goodbye kiss and Close comes first.

To make it yours, keep:

- `windowKind` set before `fdrop_install`;
- the queue in a block that never moves;
- `fdrop_idle` on `accRun`;
- `fdrop_remove` on the goodbye kiss and first in Close;
- the header flags, `dNeedGoodbye` and `dNeedTime` in particular;
- no globals and no absolute addresses (`build.sh` checks both).

Change the name in `da_header.S` and in `suitcase.py`'s defaults, the
window, and what `take_drops` does with an item.

## The control panel: `cdev/`

| file | what it is |
|---|---|
| `finderdrop_cdev.c` | the panel |
| `cdev_entry.S` | a `bra` at byte 0 to `finderdrop_cdev` (`FINDERDROP_CDEV`, as a Pascal function's symbol) |
| `cdev.ld` | the linker script: entry, then `.text.patch`, then the code |
| `finderdrop_cdev.r` | the resources: `cdev`, `nrct`, `mach`, a `DITL` with one user item, `ICN#`, the signature, `FREF`, `BNDL` and `vers`, all at ID -4064 |
| `build.sh` | builds it, and sets the bundle bit in the MacBinary header |

The state is a `CdevState` handle, locked from `initDev` to `closeDev`
and handed back to the Control Panel as `cdevValue`. Each item takes two
lines; 8 items are shown, or 3 in the diagnostic build. The queue holds
`kDrops` (8) entries.

FinderDrop calls, by message, in `finderdrop_cdev`:

- `initDev` allocates the state with `NewHandleClear`, locks it, and
  calls `fdrop_install((WindowPtr)dialog, queue, kDrops, 0)` on the
  dialog the Control Panel passes in.
- `nulDev` calls `fdrop_idle` and `take_drops`, and redraws if anything
  came.
- `closeDev` calls `fdrop_remove` first, then unlocks and disposes of the
  state.

To make it yours, keep the install on the Control Panel's dialog, the
state handle locked while FinderDrop is installed, `fdrop_idle` on
`nulDev`, and `fdrop_remove` first in `closeDev`. Change the resources
(the panel rectangle, the `DITL`, the icon, the creator `FDcp`, the
names) and what `take_drops` does.

## The application: `app/`

| file | what it is |
|---|---|
| `finderdrop_app.c` | the application |
| `finderdrop_app.r` | the `SIZE` resource, with `canBackground`, and `vers` |
| `build.sh` | builds it |

Functions, in file order:

1. `initial_queue_capacity` sizes the first queue from `MaxBlock`.
2. `grow_queue` is the room function: with a Drag Manager, it allocates
   a bigger queue, calls `fdrop_replace_queue` and frees the old one.
3. `take_drops` calls `fdrop_take_drop` and keeps the last 8 items.
4. `draw_window` draws a status line (from `fdrop_have_drag_manager` and
   `fdrop_can_drop`), the list and the squares.
5. `setup_menus` and `do_menu_command` are an ordinary Apple menu and a
   File menu with Quit.
6. `main` makes the window, allocates the queue and calls
   `fdrop_install(window, queue, capacity, grow_queue)`. Its
   `GetNextEvent` loop calls `fdrop_idle` and `take_drops` on every pass.
   On quitting it calls `fdrop_remove`, then frees the queue.

To make it yours, keep the order of the `fdrop_` calls, the queue as a
`Ptr` freed only after `fdrop_remove`, `canBackground` in the `SIZE`
resource, and `fdrop_idle` on every pass of the loop whether or not an
event came. Replace `take_drops` and the drawing. Keep `grow_queue`, or
pass 0 for a queue that never grows. Keep the library's objects first in
the link.

## Building

From the repository root:

```sh
sh examples/da/build.sh                  # or cdev/, app/
sh examples/da/build.sh -DFDROP_DIAG=1   # the diagnostic build
```

| example | output in `build/examples/` |
|---|---|
| `da` | `da/FinderDrop.bin` (a Font/DA Mover suitcase, MacBinary) and `da/FinderDrop.drvr` (the bare `DRVR` resource) |
| `cdev` | `cdev/FinderDrop.bin` (a Control Panel file, MacBinary) and `cdev/FinderDrop.cdev` (the bare code) |
| `app` | `app/FinderDropApp.bin` (MacBinary) |

- `OUT=dir` puts the output elsewhere.
- `RETRO68=dir` names the toolchain; the default is
  `/opt/Retro68-build/toolchain`. It must be built on 2026-10-15 or
  later.
- `python3` is needed to package the output.
- Any `-D` argument goes to the example and to both halves of the
  library.
- The desk accessory and control panel builds link twice, at 0 and at
  0x40000, and fail unless the two images are identical and `.data` and
  `.bss` are empty.
- The application is compiled one section per function so the linker
  can drop the function names Retro68 writes for MacsBug, about 2.4 KB.
  `MACSBUG=1` keeps them, for stepping through it. The accessory and the
  control panel drop them in their linker scripts.

## Trimmed builds

The switches in `../README.md` work with any of the three build scripts:

| for | build with |
|---|---|
| a Macintosh 128K or 512K on Systems 1.1 and 2.0: the smallest sender | `sh examples/da/build.sh -DFDROP_SYSTEMS_2_1_TO_3_2=0 -DFDROP_SYSTEMS_3_3_TO_6_0_8=0 -DFDROP_DRAG_MANAGER=0 -DFDROP_ROM_PLUS_AND_LATER=0` |
| the same machines up to System 3.2 | `sh examples/da/build.sh -DFDROP_SYSTEMS_3_3_TO_6_0_8=0 -DFDROP_DRAG_MANAGER=0 -DFDROP_ROM_PLUS_AND_LATER=0` |
| Systems 1.1 to 3.2 on any Macintosh | `sh examples/da/build.sh -DFDROP_SYSTEMS_3_3_TO_6_0_8=0 -DFDROP_DRAG_MANAGER=0` |
| a Macintosh 512K on Systems 3.3 and 4.1 (drops come only from an HFS volume, which on that machine means Apple's `Hard Disk 20` file) | `sh examples/da/build.sh -DFDROP_SYSTEMS_1_1_TO_2_0=0 -DFDROP_SYSTEMS_2_1_TO_3_2=0 -DFDROP_DRAG_MANAGER=0 -DFDROP_ROM_PLUS_AND_LATER=0` |
| a control panel, System 4.0 and later | `sh examples/cdev/build.sh -DFDROP_SYSTEMS_1_1_TO_2_0=0 -DFDROP_SYSTEMS_2_1_TO_3_2=0`, plus `-DFDROP_ROM_64K=0` if it will never run on a 64K ROM |
| the Drag Manager alone, patching nothing | `sh examples/app/build.sh -DFDROP_SYSTEMS_1_1_TO_2_0=0 -DFDROP_SYSTEMS_3_3_TO_6_0_8=0` |

A build without the switch a machine needs opens there and receives
nothing. The accessory also leaves out what its build cannot need: built
for Systems 1.1 to 3.2 only, every item that is not a disk is an MFS
file, so `item_kind` makes no catalog call (the 64K ROM has no
`PBGetCatInfo`).

`sh examples/check_switches.sh` compiles the library with each switch
off in turn and fails if a function or state word of that switch is
still there.

## Installing them

- The desk accessory comes in a suitcase. Open it with Font/DA Mover
  (double-clicking does), copy `FinderDrop` into the System file, and
  choose it from the Apple menu. Installing it from this suitcase on
  System 7 and later, where an accessory is a file of its own, has not
  been tried.
- The control panel goes in the System Folder (on System 7 and later,
  the Control Panels folder) and appears in the Control Panel.
- The application goes anywhere. On System 6, run it under MultiFinder:
  without it, launching an application quits the Finder, so there is
  nothing to drag from, and the window says so. A desk accessory opened
  from its Apple menu with Option held opens in the application's own
  layer under MultiFinder.

## Debugging with them

Built with `-DFDROP_DIAG=1`, each window also shows the library's
diagnostic words in hex; `fdrop.c` says what each one holds. The row of
black squares along the bottom, one per item received, is in every build.
It lets a test harness count items from a screenshot without reading
text.

## Where they have run

These runs were on emulated Macintoshes (`NOTES.md`, "The three
examples, and the Drag Manager's disks and folders"). The runs on a real
Plus and SE/30 are listed in `../README.md`.

| example | System | what it received |
|---|---|---|
| desk accessory | 1.1, Macintosh 128K (64K ROM) | a file from the disk's window; the disk |
| desk accessory | 3.0, 512Ke (Plus ROM) | a file from the desktop and the disk, in one drag |
| desk accessory | 6.0.8, Plus at 1 MB | the disk, a folder and a file, in one drag |
| control panel | 4.1 at 512 KB, and 6.0.8 | an image file, through the sender |
| control panel | 7.5.3 | the same file, through the Drag Manager |
| application | 6.0.8 under MultiFinder | a file from the desktop, taken in the background |
| application | 7.5.3 | a file; the disk; the System Folder, through the Drag Manager |
