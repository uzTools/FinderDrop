# History: MacDrag, the probe that came before the library

Before the library there was a throwaway control panel called WProbe,
built under the working name MacDrag to answer one question. This is its
notebook, from the first run to the day the sender went into the control
panel it was built for. It records how the library's mechanisms were
found, in order, including the hypotheses that turned out wrong.

This file is history and is not kept up to date. `NOTES.md` is the
current reference; where the two disagree, `NOTES.md` is right. Names in
this file (`wp_track`, `patch.S`, `WProbe-min.bin` and so on) are those of
the time and may no longer exist, and sizes are those of the probe's
builds. The "run" lines name the probe's own harness (`tools/probe.py`,
`tools/vmac/`), which is not published.

The notebook has been edited for length and readability. The host program
is not named, and references to its files and design rules are replaced
by what they said. Every result below was produced by a run; anything not
recorded here was not measured.

Unless stated otherwise, runs are on an emulated Macintosh Plus (Mini
vMac) with 1 MB and System 6.0.8, using a stock `System6.hfv` stripped to
System and Finder, with a folder named `Alpha` at the volume root and
WProbe as the only control panel.

---

## 1. The question

Can code outside the Finder find out which file the user pressed on in a
System 6 Finder window? If so, a drag sender for System 6 can be built
from public API: the window says which folder, the folder's catalog says
where each icon sits (`fdLocation`), and the mouse says which icon. If
not, the only route is patching the Finder's own mouse handling.

## 2. A Finder window's refCon does not lead to its folder

Hypothesis: a System 6 Finder window's `WindowRecord.refCon` holds a
working directory reference number for the folder it shows. It does not.

Two Finder windows (`Macintosh`, the volume, and `Alpha`) were opened by
hand, then the Control Panel.

```
windows: 4
0 "Control Panel" k-16 vis   rc=0002A470  0003 2F2C 0002 ED86   none
1 "Alpha"         k16  vis   rc=0002A540  0002 E890 0002 E900   none
2 "Macintosh"     k16  vis   rc=0002A578  0002 C198 0002 F946   none
3 "Clipboard"     k17  hid   rc=00000007  FF00 4011 2800 4011   none
```

The refCon is a pointer into the application heap: `0002A540` and
`0002A578` are 56 bytes apart, one allocation. Read as a `wdRefNum`, each
returns `-35` (`nsvErr`); read as a directory ID on the boot volume, `-43`
(`fnfErr`).

The first 64 bytes of each block the refCon points at were then searched.
Every negative short was tried as a `wdRefNum` and every long from 2 to
65535 as a directory ID, and a candidate counted only if the File Manager
turned it into a folder name that matched the window's title. Nothing
matched on any window; the first eight bytes shown above are more
pointers into the same heap.

The search covered one hop and 64 bytes, so the bounded result is that
the folder is not reachable from the window record or from the first 64
bytes of the refCon's block. Resolving candidates to names, rather than
accepting anything that looked like a directory ID, was deliberate: a
plausible wrong answer is worse than none.

## 3. A System 6 cdev needs a Finder bundle to be listed

A Control Panel file holding `cdev`, `nrct`, `mach`, `DITL` and `ICN#`
(all ID −4064, file type `cdev`) was not listed by the System 6.0.8
Control Panel, which said "There are no Control Panel files in the System
Folder." Bisecting showed that a signature resource matching the creator,
an `FREF` for `'cdev'` and a `BNDL` tying them together make it appear.
Adding only a second `ICN#` at ID 128 did not. Whether that `ICN#` is
also required was not tested. The host program's own cdev, installed the
same way, listed correctly, which showed the harness was sound.

## 4. A trap patch on the File Manager reveals each window's folder

Watching works where asking failed. With the Control Panel opened first
(which installs the patch) and Finder windows opened afterwards, a patch
on `_HFSDispatch` logged:

```
windows: 4
0 "Control Panel" k-16 vis rc=0002A508
1 "Alpha"         k16  vis rc=0002A540
2 "Macintosh"     k16  vis rc=0002A578
3 "Clipboard"     k17  hid rc=00000007
old=000087B4 all=17 cat=17
 sel: 48 9 9 9 9 9 9 9 9 9 9 7 7 9 9 7 7
 i=2  d=000000DB Alpha          <- most recent first
 i=1  d=000000DB Alpha
 i=-1 d=000000DB Alpha
 i=7  d=00000002 Macintosh
 i=6  d=00000002 Macintosh
 ...
```

Opening a window is `_HFSDispatch` selector 9 (`PBGetCatInfo`), first with
`ioFDirIndex = -1` on the folder itself and then `1, 2, 3 …` over its
contents. Directory ID `0xDB` (219) resolves to `Alpha`, the title of the
window that appeared. So the folder a window shows can be learned from
outside the Finder with published traps only.

Two things were still open: tying the burst of calls to a specific
`WindowPtr`, and the cost of a resident `INIT`, since a control panel's
patch lives only while the panel is open.

Two runs first reported `cat=0` falsely:

- The panel drew on `nulDev`, and drawing emptied the log ring several
  times a second, including while the Finder opened the window.
- Coming to the front sends an update and an activate together. The first
  read emptied the ring and the photographed redraw showed it empty.

A second counter that is never cleared separated the two cases:
`all=12 cat=0` means the patch runs and the filter is wrong.

Platform facts learned on the way:

- `tst` has no PC-relative form on a 68000 (that arrived with the
  68020), so `tst.w WP_ENABLE(%pc)` does not assemble. Load the flag into
  a saved register.
- `NGetTrapAddress` and `NSetTrapAddress` are library glue; a code
  resource that links no library gets `undefined reference to
  NGETTRAPADDRESS`. `GetOSTrapAddress` and `SetOSTrapAddress` are inline
  traps. `_HFSDispatch` is trap word `0xA260`; bit 11 clear makes it an
  OS trap, addressed by its low byte `0x60`.
- In these headers `ProcPtr` is a pointer to a struct, so
  `(ProcPtr)&some_function` is refused by `-pedantic`. The patch is
  declared `extern unsigned char WP_PATCH[]`; it is installed, never
  called from C.

## 5. Pairing a folder with its window needs no second patch

Recording the head of `WindowList` (low memory `0x09D6`) on each
selector-9 call gave the window that was in front before: the Finder
reads the folder first and creates the window afterwards. Recording the
head on every call shows the change on the calls after the burst:

```
windows: 4
0 "Control Panel" k-16 v @0002AF2A
1 "Alpha"         k16  v @0002A768
2 "Macintosh"     k16  v @0002A6BC
3 "Clipboard"     k17  h @0002A610

 s7 w=0002A768                 <- after the burst: the NEW window
 s7 w=0002A768
 s9 w=0002A6BC i=2  Alpha      <- during the burst: still the old front
 s9 w=0002A6BC i=1  Alpha
 s9 w=0002A6BC i=-1 Alpha
 s7 w=0002A6BC                 <- after the Macintosh burst
 s7 w=0002A6BC
 s9 w=0002AF2A i=7  Macintosh  <- during it
```

The rule: a burst is `PBGetCatInfo` with `ioFDirIndex = -1` on a
directory, then `1, 2, 3 …` on the same one. The head of `WindowList`
during the burst is the old front window; the head on the next call is
the window the burst belongs to. Resolving the directory ID to a name and
comparing it with that window's title catches a wrong pairing.

The Finder calls `PBGetWDInfo` (selector 7) twice right after creating
the window, so the same patch sees the new head. No patch on `_NewWindow`
or `_GetNewWindow` is needed. That matters because seeing a Toolbox
trap's result needs a tail patch, which must stash the return address and
is not reentrant.

The chain is then: `FindWindow` gives the window, the table gives its
folder, `PBGetCatInfo` over the folder gives each `fdLocation`, and
`fdLocation` plus the mouse gives the file. Still untested at this point:
scrolled windows, and any Finder other than 6.1.x on System 6.0.8.

## 6. A point in a window names the file under it

The panel reads the global mouse, finds the Finder window under it,
enumerates the paired folder and names the item whose icon contains the
point. With the pointer parked on an icon (`--hover 62,105`):

```
mouse 62,105 loc 32,15 "Macintosh"
  0,0   Alpha
  0,0   Desktop
  273,1 Font/DA Mover 4.1
  28,50 Microsoft Word
  143,1 StuffIt Expander™ 4.0.1 Folder
> 22,-1 System Folder
```

The pointer was on System Folder. `build_pairs` applied the pairing rule
in code to produce the pair used.

Measured facts:

- `fdLocation` is the icon's top-left in the window's local coordinates.
  System Folder is at `22,-1`; the local point `32,15` lies inside
  `22,-1`–`54,31`. The window was not scrolled; that case is untested.
- Global to local needs no `SetPort`: `portBits.bounds` holds the negated
  global origin, so `local = global + bounds.topLeft`.
- A folder's position is in `ioDrUsrWds.frLocation`, a file's in
  `ioFlFndrInfo.fdLocation`, at different offsets in the same union.
  `ioFlAttrib` bit 4 says which applies.
- `0,0` means "never placed". `Alpha`, made by `hfsutils`, reads `0,0`
  although the Finder drew it at about x=110. Two unplaced items cannot
  be told apart.
- The enumeration returns invisible items such as `Desktop`; they must be
  skipped (`fInvisible`, `fdFlags` bit 14).

| `WProbe.cdev` code resource | bytes |
|---|---|
| before step 4 | 2003 |
| with step 4 | 3152 |
| step 4 alone | 1149 |
| of which `patch.o` (trap patch and 242-byte ring) | 332 |

The host program's whole control panel was then about 27 KB, and its
Install scan alone 1008 bytes. These figures are for a code resource
loaded only while the panel is open; a resident `INIT` with a table that
grows per window had not been measured.

## 7. A head patch on `_FindWindow` catches the press

The Finder calls `_FindWindow` on every mouse-down, and the point is an
argument on the stack, so a head patch can read it and chain.
`_GetNextEvent` would need a tail patch. Run: `--press 62,105 --hover
110,105`.

```
over 110,105 "Macintosh" > (nothing)
presses: 8
 60,106 "Macintosh" > System Folder
 60,106 "Macintosh" > System Folder
 60,106 "Macintosh" > System Folder
 60,106 "Macintosh" > System Folder
 60,106 "Macintosh" > System Folder
```

Press to file works end to end with published calls. (60,106 against
62,105 is the emulator's relative pointer landing off by a pixel or two.)

- One click produces at least eight `_FindWindow` calls, filling the
  eight-entry ring. A sender must act on the transition, not on each
  call.
- `(nothing)` at 110,105 is correct: that is `Alpha`, which is at `0,0`
  and now skipped. Unplaced items cannot be picked up; items a user has
  moved can.

The trigger cost 254 bytes (mostly the second patch and its 34-byte press
ring), bringing the code resource to 3406.

## 8. A head patch can hold the mouse and track the drag

On a press that lands on a file, the `_FindWindow` patch now keeps the
mouse until the button comes up, drawing a mark that follows it. Run:
`--disk-icon 475,45 --drag 62,105,250,318`, photographed while held.

```
drags: 1 mb=5 btn=5 it=-7957 mv=8
 62,105 "Macintosh" > System Folder -> 250,318
```

`mv=8` matches the eight steps the harness moved through, and the drop
point matches the release point. `it=-7957` is 57579 iterations,
overflowed in a signed short. The photograph shows an inverted block at
the pointer. The head patch returns afterwards, so the Finder then sees a
click with the button already up and treats it as a selection.

Four early versions looked as if they worked:

1. Without a button check, every `_FindWindow` call from any event loop
   (the panel's own included) was recorded as a drag: 10747 of them.
2. An iteration bound expired part-way through a held drag on the
   emulator, which runs faster than a Plus. The bound is now in ticks.
3. The Window Manager port's `visRgn` is the gray region (the desktop
   with all windows cut out), so nothing drawn over windows showed.
   `OpenPort` on a local `GrafPort` gives the whole screen.
4. A one-pixel XOR frame over the 50% desktop pattern is invisible.
   `InvertRect` on the block shows; a real sender would draw the icon's
   mask.

Taking and tracking the drag cost 1244 bytes; code resource 4650.

## 9. A drop on the control panel's own window is recognised

The same drag, released inside the Control Panel (`--drag
62,105,300,200`):

```
drags: 1 mb=7 btn=7 it=352 mv=8
 62,105 "Macintosh" > System Folder -> 300,200
 dropped System Folder on "Control Panel" k-16 = us
```

A file dragged from a Finder window was dropped on a control panel under
System 6.0.8, which has no Drag Manager, and the panel knew which file.
No registration is needed: the sender looks at the window under the
release point, and `windowKind` is negative for a desk accessory's window
and 16 for the Finder's. The report line ran two characters past the
panel's right edge and was left so.

`it=352` against 57579 for a similar hold over the desktop: the loop's
time goes to `InvertRect`, which is much slower over the panel's text.
Iterations measure drawing cost, which is why the bound is in ticks.

| code resource | bytes |
|---|---|
| window-list probe only | 2003 |
| + point-to-file | 3152 |
| + `_FindWindow` trigger | 3406 |
| + taking and tracking | 4650 |
| + receiving | 5211 |

## 10. The sender allocates nothing in the system heap

`FreeMemSys` and `MaxBlockSys` recorded at install and after a complete
drag:

```
sysfree=00003C92 max=00003BB0
 at install=00003C92/00003BB0
```

Identical: 15506 free, largest block 15280. The only allocation is
`OpenPort`'s two regions, in the front application's heap, freed by
`ClosePort` in the same call.

Code size was measured by linking twice, with and without the diagnostic
report (`make minimal`); the report-free build was run and dragged before
its size was quoted.

| | bytes |
|---|---|
| sender alone (patches, table, point-to-file, drag, drop) | 2392 |
| with the probe's report | 5555 |

Of the 2392, `patch.S` is 564, including about 400 bytes of resident
buffers: GetCatInfo ring 242, press ring 34, drag record 18, drop record
84, plus saved trap addresses and flags.

`wp_track`'s stack frame was about 750 bytes (ring snapshot 240,
`GrafPort` 108, `Str255` 256, `CInfoPBRec` 108, pair table 32), spent on
whatever stack the Finder's event loop uses. `FreeMemSys` cannot show it.

For the host program no `INIT` is needed: the user drags onto the panel,
so the panel is open whenever the patches are needed. The cost there is
about 2.3 KB of System 6 system heap while the panel is open (2392 less
formatting helpers the host already has) plus about 750 bytes of stack
during a drag. For comparison, parking the host's write path freed 3280
bytes, of which `DRVR` code was 2798. The host's rule required a run at
its 1 MB floor inside the host program before this was believed; WProbe
ran at that floor but without the host's driver, list, Standard File and
capture.

## 11. Applying the pairing rule inside the patch: 2392 to 1872 bytes

The pairing rule moved from logging plus `build_pairs` into the patch: on
`ioFDirIndex == -1` remember the folder and the front window; on a later
call where the front window has changed, record the pair. Four slots are
written round-robin and read newest first, so no duplicate check is
needed.

| removed | bytes |
|---|---|
| the 20-entry ring | 242 |
| `build_pairs` | 252 |
| `ring_take` | 76 |
| the stack snapshot | 240 (stack) |
| new assembly | +40 |

It also removes the window in which the patch could write under a reader.
Two smaller cuts: the button is read once (two readings had agreed, 25 and
25), with the `mb`, `it` and `mv` counters moved into the diagnostic
build; and the name buffer shrank from a `Str255` to 40 bytes, since an
HFS name is at most 31 characters.

| | bytes |
|---|---|
| sender alone | 1872 |
| with diagnostic report | 4632 |
| `wp_track` (press, folder, file, hold, track, drop) | 920 |
| `patch.S` (both patches, ~156 of storage) | 396 |
| `WP_CDEV_MAIN` (install, remove, dispatch) | 236 |
| one-line report | 254 |
| entry branch | 4 |

The host would add about 1.4 KB, having its own dispatch and report. Stack
during a drag fell to about 290 bytes. System heap was unchanged at
install and after a drag on both builds.

## 12. Recording the volume fixed a wrong-disk lookup: 1777 bytes

Removed: the window title (40 bytes; the window pointer answers "was it
dropped on me"), the drag's start and end points (diagnostic only now),
and two bytes of slot padding (a slot is window 4 + folder 4 + volume 2 =
10).

Added: the folder had been looked up with `ioVRefNum = 0`, the default
volume, so a window on a second disk would have resolved against the boot
disk. The patch now records the `ioVRefNum` the Finder passed (volume or
working directory reference, whichever it was), and the drop record
carries it:

```
drop System Folder v=-1 d=00000002 on us
```

Volume, folder, name and target are enough to open the file. The cuts
(−90) paid for the volume threading (+120).

A display bug: the pair-table printout kept an 8-byte stride after the
slot grew to 10, and showed a row `@FFFF0000` naming System Folder. `FFFF`
was slot zero's `vRefNum` (−1); the zeros made directory ID 0, which
`PBGetCatInfo` treats as the default directory. The guard is now
`win == 0 || dir == 0`.

Sender 1777 bytes, diagnostic build 4760. Host share about 1.4 KB, no heap
allocation, about 290 bytes of stack.

## 13. A press becomes a drag only when it moves: 1889 bytes

`wp_track` had walked the folder on the press: up to forty `PBGetCatInfo`
calls, possibly from a floppy, before the Finder saw an ordinary click.
Now nothing is looked up until the pointer has moved more than three
pixels from the press. A click that does not move:

```
drags: 0 mb=6 it=0 mv=0
```

Six presses, no folder walked. The drag still works on both builds. This
cost 112 bytes.

One loop that both waits and tracks is 1889 bytes against 1875 for two
separate loops. The single loop was kept for having one mouse read, one
button check and one decision point. (A source comment had claimed the
merge saved 98 bytes before it was linked.) The diagnostic storage
`WP_DRAG`, `WP_HEAP` and `WP_TOTAL` (28 bytes) is now excluded from the
sender build too.

Not done: `blob_long` and `set_blob_long` access the patch's storage a
byte at a time, about 60 bytes in all. Direct long access would be
smaller because every field is at an even offset, but adding one byte
field later would make following longs odd and cause an address error on
a 68000. The byte-wise version cannot break that way.

Sender 1889 bytes, diagnostic build 4852.

## 14. The drag makes no File Manager calls while the mouse moves

The `_HFSDispatch` counter was moved before the enable check so it counts
all File Manager calls, and the sender reads it around the commit and
around the tracking loop:

```
drags: 1 mb=6 mv=10 fm=6/0
```

Six calls to identify the file, zero during the drag. Wall-clock time
cannot be measured on Mini vMac, which runs as fast as the host allows;
a call count is the same on a real Plus.

Each pass of the tracking loop reads two bytes of low memory for the
button and two for the mouse, calls `TickCount`, and only when the
position changes does two `InvertRect`s. No File Manager, no Memory
Manager. The drop target is found once at release by walking the window
list.

The folder walk (one `PBGetCatInfo` per item until the icon is found, six
here) is the only disk work. It used to run before the mark appeared and
now runs after, so the mark is already moving. The price is a mark that
flashes when the press was not on a file. That these lookups hit the
cache, because the Finder just drew the folder, is reasoning only; it was
not measured.

`file_at` stopped after 40 items, which made the 41st item of a large
System Folder impossible to pick up, silently. The guard is now 200; the
walk still stops at the icon found. The `it=` counter, always zero since
the loops merged, was removed.

Sender 1911 bytes, diagnostic build 4932.

## 15. Windows opened before the panel are paired by searching from their refCon

Users open their folder first and the panel second, but the patch learns
a window's folder only by watching the Finder read it. With `--pre-open`:

```
pairs (0 seen), all=2
drags: 0 mb=13 mv=0 fm=0/0
 60,106 "Macintosh" unpaired
```

Every drag was refused, and activating a window cost two File Manager
calls without making the Finder re-read the folder.

The fix searches the Finder's own structures for the folder after all.
What changed since section 2 is the check: for a window on screen, the
folder's name must equal the window's title.

```
deep "Alpha"     1/72 d=000000DB
deep "Macintosh" 1/12 d=00000002
```

`Alpha`'s directory ID 219 is one hop past the refCon at byte 72;
`Macintosh`'s is at byte 12. The offsets differ, so there is no fixed
field. `Macintosh` alone proves little (directory ID 2 is every volume's
root, and any stray 2 passes for that window); `Alpha` is the convincing
case. A candidate that matches on more than one mounted volume is
refused.

This runs once when the panel opens and fills the same table the patch
writes, so a drag still makes no File Manager calls. The first version
tried every long from 2 to 65535 and cost 3458 calls to pair two windows,
seconds on a Plus. Bounding candidates by `ioVNxtCNID` (the next catalog
node ID, from the `PBHGetVInfo` already being made) reduced it to 13. It
had to be measured in isolation: the diagnostic report alone made 8149
calls in a few seconds of the panel being open.

```
pairs (2 seen), pairing cost 13
 @0002A6BC d=00000002 -1 Macintosh
 @0002A768 d=000000DB -1 Alpha

drags: 1 mb=4 mv=9 fm=6/0
 62,105 "Macintosh" > System Folder -> 300,200
 drop System Folder v=-1 d=00000002 on us
```

Sender 1911 to 2619 bytes (708 added).

## 16. The Finder writes auto-placed positions when the window closes

Catalog positions before and after opening and closing the volume window
(`--close-window 28,52`):

```
before                          after
 0,0   Alpha                     64,0  Alpha
 0,0   Desktop                   0,0   Desktop
 273,1 Font/DA Mover 4.1         273,1 Font/DA Mover 4.1
 28,50 Microsoft Word            28,50 Microsoft Word
 143,1 StuffIt Expander™ …       143,1 StuffIt Expander™ …
 22,-1 System Folder             22,-1 System Folder
```

So an item written to disk by something other than a Finder cannot be
dragged until its window has been opened and closed once. `Alpha` was made
by `hmkdir`; files copied in the Finder get a position at copy time. The
harness's own `hfsutils` disks hit this case.

Two remedies were rejected at this stage. Reproducing the Finder's
placement (`Alpha` landed at `64,0`, after System Folder at `22,-1`) has
no independent check. Writing positions ourselves modifies the user's
disk and would disagree with icons the Finder has already drawn. A press
on an unplaced item finds nothing, the mark flashes, and the Finder
handles the click normally.

Harness notes: clicking an inactive window's close box only activates the
window, so closing takes two clicks; and the System 6 close box is at
(28, 52), not (27, 46), which is the title bar and also only activates.

## 17. Dragging an unplaced item leaves the Finder's behaviour intact

Dragging `Alpha` (`--raise-window 60,46 --drag 110,105,300,250`):

```
drags: 0 mb=6 mv=0 fail=1 fm=7/0
```

The sender takes no drag. The Finder then handles the press as usual and
moved the folder (the window went from 5 items to 4 in the photograph).
Nothing is left on screen.

Two fixes followed:

- The mark was drawn for every press that moved, anywhere: on the
  desktop, in other applications' windows, on the panel. The check "is
  this press in a Finder window" walks only the window list, so it now
  runs before drawing.
- Refusing one gesture cost 56 File Manager calls. The Finder's own drag
  calls `_FindWindow` on every pass with a new point, and each call walked
  the folder again: eight refusals of seven calls each. Remembering the
  refused point did not help because the point moves. The refusal is now
  remembered for the gesture and cleared when the button comes up.

```
before   fail=8  fm=7   (56 calls to refuse one drag)
after    fail=1  fm=7   (7)
```

The successful path is unchanged (`drags: 1 mv=8 fail=0 fm=6/0`). The
per-item `fdLocation` listing was removed from the report because it
pushed the pair table into the area `draw_hit` erases.

Sender 2651 bytes, diagnostic build 5780.

## 18. Unplaced files are common, and moving the icon does not place them

Claim: on System 6 without MultiFinder nothing else runs while the user
is in the Finder, so every file has been placed. The relevant condition
is a file whose Finder info no Finder has set, and the usual source is an
application that saved a document before the user returned to the
Finder. The panel created a file with `PBHCreate` at the volume root and
read its position:

```
app-made 0,0
```

(`Create` is library glue, `undefined reference to CREATE`.) Other
sources are disks prepared elsewhere and volumes the host program mounts.

Claim: nudging the icon fixes it. Dragging `Alpha` from 110,105 to
150,135 moved the icon on screen, but:

```
Alpha 0,0
```

The Finder keeps the new position in memory and writes it when the
window closes, the same moment it writes auto-placed positions. Closing
and reopening the window fixes it permanently. Users have no way to
discover this, so anything built on the sender should tell them.

## 19. No programming workaround for unplaced items was found at first

1. Reproducing the Finder's placement was rejected: nothing independent
   says where an icon is, so a computed position could only be trusted.
2. Searching the Finder's memory for a layout was tried, since it can be
   checked against items the catalog does place. The window record's
   block, then every plausible pointer in its first 64 bytes, then every
   plausible pointer in those blocks' first 64 bytes (up to 16 × 16
   blocks, 512 bytes each) were searched for `273,1` in both `(h,v)` and
   `(v,h)` order. Result: `hunt 273,1 : none`.
3. Writing positions ourselves was rejected: it changes the user's disk
   and an open window keeps its in-memory layout until reopened.
4. Telling the user to close and reopen the window (optionally after
   nudging the icon) works.

## 20. The Finder keeps every icon's position at a fixed offset from its name

The search in section 19 looked in the wrong place. A moved icon stays
moved on redraw, so its position must be held somewhere. Scanning the
whole application heap (`ApplZone` at `0x02AA` to its `bkLim`) for
`273,1` gave exactly one hit in about 130 KB. All four placed items:

```
273,1  0x00033808   28,50  0x000338FA   143,1  0x0002E8FA   22,-1  0x000339FE
```

Three were 242 and 260 bytes apart, suggesting variable-length records
sized by the name. Searching for names instead and measuring back to the
position:

```
0x00033868 @-96  Font/DA Mover 4.1
0x0003395A @-96  Microsoft Word
0x000339D4 @-96  StuffIt Expander™ 4.0.1 Folder
0x00033A5E @-96  System Folder
```

The position is 96 bytes before the name for files and folders of every
name length. Reading that offset for every item:

```
 0,64        cat 0,0    Alpha
 0,0         cat 0,0    Desktop
 1,273       cat 273,1  Font/DA Mover
 30092,22352 cat 0,0    MadeByProbe
 50,28       cat 28,50  Microsoft Word
 1,143       cat 143,1  StuffIt Expander
```

The value is a `Point` (`v,h`) and matches the catalog for every placed
item. `Alpha` reads `v=0, h=64`; section 16 recorded the Finder later
writing `64,0` for it.

The check can run at runtime, since the sender enumerates the folder
anyway: require the heap position to equal the catalog position for every
placed item before using it for the unplaced ones. A wrong offset or a
different Finder fails immediately. The name search alone is unsafe:
`MadeByProbe` read `30092,22352` because the first occurrence of its name
was not its Finder record. A match needs corroboration, such as falling
inside the window's content or lying near confirmed records. This is an
undocumented offset in one Finder version and the most fragile part of
the project.

## 21. Version sweep: System 7.0.1 runs the sender but first seemed unable to drag

Three portability bugs, each also a System 6 improvement:

1. `windowKind == 16` holds only for System 6's Finder. System 7.0.1 uses
   20, and its desktop is a window of that kind too. Nothing paired and
   the report said only `pairs (0 seen)`. The test is now `>= 8`
   (`userKind`); a window with no folder pair is refused later anyway.
2. The window check ran after the movement gate, so every press entered
   the gate. A click on the Apple menu at `14,10` held the machine for the
   whole tick bound (`for 14,10 gate=62675`), and `WP_BUSY` blocked the
   next drag.
3. `WP_REFUSED` was cleared only by seeing the button up; where that was
   never seen, one refusal disabled the sender for the session (`mb=2`).

System 6 afterwards: `drags: 1 mb=1 mv=8 fail=0`.

On System 7.0.1 the patches install, folders pair and a point resolves
(`over 500,330 "System_7_0_1" > (nothing)`). But the gate appeared never
to see movement or release (`gate=62675` against a frozen `20,40`), and
none of these showed movement: `Mouse` (`0x0830`), `RawMouse`
(`0x082C`), `EventAvail` once per pass, `EventAvail` before the button
read, or `StillDown()`. Sections 22 and 23 show this diagnosis was wrong.

## 22. The harness delivers mouse motion on System 7

With no cdev installed, a rubber-band drag on the bare desktop
(`--system 7 --rubber 150,150,380,260`) photographed the Finder's
rectangle following the pointer. That loop calls `StillDown` and
`GetMouse` without returning to the event loop, the same shape as ours.

Inside the `_FindWindow` head patch on System 7, `Mouse`, `RawMouse`, both
`EventAvail` variants and `GetMouse()` all appeared frozen, and
`StillDown()` stayed true after release. `GetMouse` had been the original
loop's call; the raw low-memory read replaced it during size reduction.
Restoring it did not change System 7. `TickCount` advanced, since the
loop left by its tick bound.

The proposed alternative was to patch `_StillDown` and ride inside the
Finder's own drag loop, letting the Finder refuse the drop and snap the
icon back. It was not needed.

## 23. System 7.0.1 works; the frozen-mouse diagnosis was wrong

```
System 7.0.1:  drags: 1 mb=12 mv=6 fail=1
System 6.0.8:  drags: 1 mb=1 mv=7 fail=0
```

Recording the loop's exit reason gave `why=1/8t`: `StillDown` went false
after eight ticks, a normal exit for a click. The earlier conclusion had
been inferred from the iteration count rather than recorded.

The real faults:

1. `WP_REFUSED` persisted across presses. System 6 calls `_FindWindow`
   about eight times per press, so a button-up was always seen; System 7
   calls it far less, so a refusal (for example a click on the Apple
   menu) carried into the next press. The refused point is now
   remembered too, and a press elsewhere is reconsidered. `mb` went from
   2 to 15.
2. Nothing on the System 7 test disk had ever been placed; every
   `fdLocation` was `0,0`. Opening and closing the volume window fixed it.

A stock disk image is likely to have no placed icons, so a new system can
look completely broken for that reason alone.

## 24. The harness primes icon positions before every run

`prime_icons()` is now a default step: double-click the volume icon,
photograph, click the close box, photograph. `--no-prime` skips it.

```
CLOSE_BOX = {"6": (28, 52), "7": (141, 260), "75": (141, 260)}
```

Both were measured from enlarged screenshots after first being wrong. On
System 6 the box is at `28,52` and the title bar at `28,46`; on System 7
the box starts at x=136 and `133` is the frame. Two runs were lost to
clicks that only activated the window.

The report now lists the first few items of a paired folder with their
`fdLocation` (for example ` -1,-1 Alarm Clock`), so an unprimed disk is
obvious.

At this point System 6.0.8 worked with priming (`drags: 1 mv=7 fail=0`,
`62,105 "Macintosh" > System Folder -> 300,200`). System 7.0.1 had taken
one drag (`drags: 1 mv=6`) that did not reproduce; the suspects were in
the harness, chiefly the panel window covering the icon being pressed.

## 25. System 7.0.1 works reproducibly once pairs are checked by title

```
System 7.0.1   drags: 1 mb=9 mv=6 fail=1
               271,290 "System_7_0_1" > System Folder -> 250,150
               drop System Folder v=-1 d=00000002
System 6.0.8   drags: 1 mb=1 mv=7 fail=0
               62,105 "Macintosh" > System Folder -> 300,200
               drop System Folder v=-1 d=00000002 on us
```

On System 7 the Finder reads folders and changes windows for other
reasons, and the two coincide: the window "Control Panels" was paired
with the folder "Apple Menu Items". A pair is now checked when a drag
commits: one `PBGetCatInfo`, requiring the folder name to equal the
window title. The bad pair now reports `"Control Panels" unpaired`. The
drag itself still makes no File Manager calls.

A harness bug cost the most runs: removing the `--close-window` code also
removed the `--raise-window` implementation but left its option parsing.
Runs passed the flag, nothing happened, the press landed on the panel's
window, and no drag was reported. The missing `window-raised` screenshot
was the clue; the step now always photographs itself.

Moving the drop summary from `draw_hit` to `draw_log` had left it without
the dialog to compare against, so every drop read `elsewhere`. `draw_log`
now takes the dialog.

## 26. System 7.5.3: the pairing works and the file lookup declines

```
pairs (3 seen), pairing cost 415
 @00398DB6 d=00000013 -1 Apple Menu Items     <- rejected, title mismatch
 @00398FB0 d=00000002 -1 System 7.5           <- the volume window, good
 137,9 About System                            <- the disk HAS placed icons
drags: 0 mb=5 mv=0 fail=1
```

`windowKind` is 20, as on 7.0.1, and 19 presses were seen. The mid-drag
photograph shows System Folder selected and the Finder's dashed outline
following the pointer: our sender declined and the Finder took the drag.
`fail=1` places the refusal in `file_at`, which found no icon under the
point. The next step would have been to print the local point beside the
folder's positions; it was never taken (see section 27).

Harness facts for 7.5.3:

- The Apple menu's Control Panels item is at y=131 and is hierarchical;
  releasing on it opens the folder. y=115, correct on 7.0.1, selects
  Chooser.
- WProbe's icon in that 43-item folder is at (357, 95).
- The volume window's close box is at (22, 37).
- The volume window and the Control Panels window overlap almost exactly,
  so the sequence drags while the Finder's window is frontmost rather
  than reaching under the panel.
- `sysfree` is 0x43DE (about 17 KB) against about 196 KB on 7.0.1.

## 27. Only systems before 7.5 lack a Drag Manager

Where a Drag Manager exists, a control panel can register a receive
handler and let the Finder send. The switch is `Gestalt('drag')`:

| system | `Gestalt('drag')` |
|---|---|
| System 6.0.8 | absent (−5551, `gestaltUndefSelectorErr`) |
| System 7.0.1 | absent (−5551) |
| System 7.5.3 | present, `0x80000003` |

`_Gestalt` exists on 6.0.8 (it arrived in 6.0.4); the error is a missing
selector. Gestalt is library glue in these headers, so the trap is called
directly, as with `GetOSTrapAddress` and `PBHCreate`.

So the 7.5.3 `file_at` refusal need not be chased: an application there
uses the Drag Manager. The two systems that need the sender, 6.0.8 and
7.0.1, both work. The open question became how far down the sender goes.
Having two implementations of one feature goes against the host's design
rules; the defence was that the alternative was no support at the floor,
that the receiver is small, and that the switch is a capability probe
rather than a version test.

## 28. System 4.1 runs the cdev but does not pair

Image: System Tools 2.0.1, System 4.1 / Finder 5.5, an 800K floppy
booted directly (`--system 41`). Its System Folder has `General`,
`Keyboard`, `Monitors`, `Mouse`, `Sound` and `Startup Device`, all type
`cdev`, so the plug-in Control Panel exists in April 1987. The
report-free build opens and draws.

```
sys 00000410   dragmgr: no Gestalt
sysfree=00003E12 max=00003BCA
1 "System Tools" k16 v @000F94EA
drags: 0 mb=7 mv=0 fail=7
pairs (0 seen), pairing cost 0
presses: 31790
```

`windowKind` is 16, as on System 6. The Finder calls `_FindWindow`
continuously (31790 calls), not just on presses. Nothing paired. The
guess, that Finder 5.5 reads folders with `PBGetFInfo` on `_GetFileInfo`
(`0xA00C`), proved wrong in section 31.

The diagnostic build first crashed with system error ID = 12
(unimplemented trap), taking down the Control Panel. The cause was the
Gestalt guard: it compared the `_Gestalt` trap address with
`_Unimplemented`, but on a 128K ROM the toolbox trap table has 512 slots,
`0x1AD` is inside it, and an absent trap's slot need not hold
`_Unimplemented`. The guard now reads `SysVersion` (low memory `0x015A`,
BCD, `0x0410` here) and calls Gestalt only from 6.0.4. The same style of
check on two Memory Manager calls was correct and works on 4.1.

| | |
|---|---|
| System 4.1 | cdev and sender run; no pairing, so no drag |
| System 6.0.8 | works |
| System 7.0.1 | works |
| System 7.5.3 | has a Drag Manager |

## 29. The heap position is found on System 7.0.1 too, so the offset must be calibrated

| system | `SysVersion` | position offset from the name |
|---|---|---|
| System 6.0.8 | `0x0607` | −96 |
| System 7.0.1 | `0x0701` | −136 (later shown unreliable, section 31) |

The offset differs between Finders, so it has to be discovered at
runtime: take items the catalog places, find their names in the heap,
measure back to the known position, and require several items to agree.
Every input comes from the machine and a wrong offset fails to reproduce
known positions. The result is then applied to the items the catalog does
not place.

Each run calibrated from one item and failed (`nooff`) on the second,
because the first occurrence of a name in the heap is not always its
record. Calibration has to scan every occurrence and keep the offsets
that recur.

## 30. System 4.1 uses −96; its pairing is intermittent

```
sys 00000410  hunt -96      128,0 Alpha      pairs (1 seen)
```

| system | `SysVersion` | offset |
|---|---|---|
| System 4.1 | `0x0410` | −96 |
| System 6.0.8 | `0x0607` | −96 |
| System 7.0.1 | `0x0701` | −136 (unreliable) |

The record layout held from 1987 through System 6. This run, which opened
the volume window with the panel already up and did not drag, paired one
window, so "System 4.1 never pairs" (one run) was wrong. The drag run
still paired nothing.

Heap and catalog complement each other:

| | positions | names | calibration | check |
|---|---|---|---|---|
| catalog `fdLocation` | placed items only | yes | — | ground truth |
| Finder's heap | every item | no | needs the catalog | needs the catalog |

## 31. Calibration by agreement; Finder 5.5 does not use `_GetFileInfo`

Calibration now scans every occurrence of every name, collects each
offset that reproduces that item's catalog position, and tallies across
items:

```
System 4.1     cal 4it  -96 x3   -94 x2   of 4
System 6.0.8   cal 4it  -96 x3            of 4
System 7.0.1   cal 4it  -86 x2  -136 x1   of 5
```

On 4.1 and 6.0.8, −96 wins with three of four items; on 4.1 the runner-up
is the neighbouring −94. On 7.0.1 no offset explains all items, −136 was
the minority, and the offset was treated as unknown. (Section 34 found the
cause in the test disk.)

Counting `_GetFileInfo` calls on 4.1:

```
sys 00000410   gfi 7
```

Seven calls in a session, including opening a window, so it is not how
Finder 5.5 reads a folder. The next guess was the `DeskTop` file
(`FNDR`/`ERIK`) at the volume root.

## 32. System 4.1 takes a drag after two System 6 assumptions were removed

```
System 4.1     drags: 1 mb=1 mv=7 fail=0
               105,105 "System Tools" > System Folder -> 250,265
               drop System Folder v=-1 d=00000002 on us
System 6.0.8   drags: 1 mb=1 mv=7 fail=0
System 7.0.1   drags: 1 mb=7 mv=6 fail=1
```

After three wrong guesses, a census of `_HFSDispatch` selectors settled
it:

```
sys 00000410   gfi 7   hfs 129
sel 9:127  10:1  11:1
```

Finder 5.5 uses `PBGetCatInfo` (127 of 129 calls). The rule had two
System 6 assumptions:

- It required a leading `ioFDirIndex = -1` to start a burst. Finder 5.5
  does not make that call.
- It recorded the pair only on a call other than GetCatInfo. On 4.1 there
  are three such calls in a session.

The rule now does two steps on every call, in this order: if the front
window has changed, record the pending folder against it; then remember
this call's folder. The looser rule is safe because pairs are checked
against the window title (section 25).

Two silent bugs of the author's own: the census scaled `D0`, the selector
the real trap still needs and that the pairing compares with 9; it was
restored before the trap ran, but everything in between saw a doubled
selector (found by reading the code). And two edits had not applied
(anchor text no longer matched and the replace changed nothing), so runs
measured the old build.

## 33. One sender binary pairs on all three systems once the panel finalises pairs at idle

The section 32 result came from the diagnostic build. The sender-only
build took no drag on 4.1: the report's folder walks on every redraw were
supplying the `PBGetCatInfo` call the rule needed after the window was
made. Systems 6 and 7 provide that call (two `PBGetWDInfo` calls after
creating a window); Finder 5.5 does not (`sel 9:127 10:1 11:1`).

The panel now finalises pairs on its idle time: if the front window has
changed since the patch remembered a folder, it records the pair. The
same `WProbe-min.bin`, unchanged between runs:

| | |
|---|---|
| System 4.1 | `dropped System Folder on us` |
| System 6.0.8 | `dropped System Folder elsewhere` |
| System 7.0.1 | `dropped System Folder on us` |

(`elsewhere` on 6.0.8 was correct: the drop landed on the Finder's
window, frontmost in that run.) The sender has no version test. Its only
system-specific constants are `windowKind >= 8` and selector 9;
`SysVersion` appears only in the diagnostic build, to guard Gestalt.
Sender 3181 bytes.

Drops on the panel's own window, sender only:

| | drop point | result |
|---|---|---|
| System 4.1 | 250,265 | `dropped System Folder on us` |
| System 6.0.8 | 300,275 | `dropped System Folder on us` |
| System 7.0.1 | 250,150 | `dropped System Folder on us` |

On 6.0.8 the Finder's window was frontmost and covered `300,200`; at
`300,275` the panel, behind it, was the frontmost window containing the
point, and the drop resolved to the panel. That is the behaviour a user
expects and the Drag Manager provides.

## 34. Unplaced items can be dragged on 4.1 and 6.0.8; the 7.0.1 failure came from the test disk

The calibrated heap lookup moved into the sender:

- calibrate once from items the catalog places, requiring two to agree;
- if the source folder has no placed items, calibrate from the volume
  root, since the offset belongs to the Finder;
- in `file_at`, an item at `0,0` takes its position from the heap.

Dragging an item whose catalog position is `0,0`:

| | |
|---|---|
| System 4.1 | `dropped Alpha on us` |
| System 6.0.8 | `dropped Alpha on us` |
| System 7.0.1 | no drag |

A missing or wrong offset means the item is not found; it never picks up
another file. `cal 0it none` in the diagnostic build is the calibration
declining when the source folder held only one unplaced file. Sender 3899
bytes (+718).

Per-item detail on 7.0.1:

```
d 256,0   -136 -86 -84   Alpha
f 300,20   -             Placed
f  64,0   -86            Read Me
```

Every icon on that primed disk had `v = 0`. The search pattern for such a
point is `00 00 00 hh`, which occurs all over a heap; `Alpha` matched at
−136, −86 and −84. System 6's items are at `v = 1`, `50` and `−1`:

```
d  64,0   -96 -94   Alpha
f 273,1   -96       Font/DA Mover
d  28,50  -96       Microsoft Word
```

There, `Alpha` at `64,0` also produced a spurious neighbour while the
others gave only −96. The disagreement came from the 7.0.1 disk being
primed into a single row; earlier sections that attributed it to the
System 7 Finder were wrong.

Fix: calibrate only from positions with both components non-zero, and
decline if none remain. Results: 4.1 and 6.0.8 `dropped Alpha on us`;
7.0.1 declines (no usable item on that disk). `Placed` has catalog
position `300,20`, written by the panel itself, and yields nothing
because the Finder never drew it there. 7.0.1's Control Panels folder
(13 items, several rows) could calibrate, but only the source folder and
the root were tried.

## 35. Using the press as calibration evidence still does not fix 7.0.1

Two additions for disks with nothing well placed:

1. A candidate offset must fit every item whose name is found in the
   heap: exactly for placed items, and inside the showing window for
   unplaced ones. Items whose name is not found are skipped; requiring
   all names made every offset fail on disks where some never appear.
2. The press locates the dragged icon to within 32 pixels on a 512 × 342
   screen. The press picks the candidate and one placed item
   corroborating it is enough, where three agreeing items are needed
   otherwise. Because the source folder may hold nothing else, a second
   folder is read just to corroborate.

| | |
|---|---|
| System 4.1 | `dropped Alpha on us` |
| System 6.0.8 | `dropped Alpha on us` |
| System 7.0.1 | still no drag |

On 7.0.1 `off 0/0`: no candidate survived, although the paired folder and
the root were both read. The cause was not found; the next step would
have been to print the candidates the press admits.

## 36. The selection is not stored near the name

Idea: a pressed icon is selected, and if the selection were marked near
the name, the dragged item could be found without any position. The 128
bytes before each name were checksummed in two runs with different icons
clicked:

```
clicked System Folder        clicked Alpha
 0280 Alpha                   0280 Alpha
 0004 Desktop                 0004 Desktop
 EDC2 Font/DA M               EDC2 Font/DA M
```

Identical. Because the panel can look only after the Finder's window has
been deactivated, the test was repeated from inside the `_FindWindow`
patch, with name addresses cached at idle. The Finder selects after
`_FindWindow` returns, so the harness pressed twice and the second press
read the first one's selection:

```
selected Alpha, then pressed     snap 0280 6682 EDC2 96D6
selected StuffIt, then pressed   snap 0280 6682 EDC2 96D6
```

Identical again. The records found by name hold positions (including
unplaced items', which is why 4.1 and 6.0.8 work) but not selection.
`Placed` gave nothing because its catalog entry was changed behind the
Finder's back and the heap did not follow. Finding the selection would
need a heap-wide search for bytes that change between presses, and was
not pursued.

## 37. The sender stands aside where a Drag Manager exists

`patch_install` probes `Gestalt('drag')` and installs nothing if it is
present:

```
System 7.5.3   Drag Manager present: standing aside
System 7.0.1   dropped System Folder on us
System 6.0.8   dropped Alpha on us
System 4.1     dropped Alpha on us
```

A version rule would be wrong: 7.5 ships a Drag Manager, but 7.0 and 7.1
have one only if Apple's extension is installed, and stock 7.0.1 answers
−5551. The version is read only to decide whether `_Gestalt` may be called
(from 6.0.4), from `SysVersion` at `0x015A`.

Two bugs found:

- The inline `Gestalt` listed only its two argument registers as
  clobbered. A trap may use D0–D2 and A0–A1. It did no harm on 7.5.3,
  which returns straight away.
- Calibration swept the whole application heap (a megabyte or several)
  inside the trap patch while holding the mouse. System 6 got away with
  it; on 7.0.1 the drag stopped working, while the diagnostic build,
  already calibrated, hid it. Calibration now runs at idle. As with the
  folder walk in section 14, expensive work must not run while the sender
  holds the machine.

## 38. Stock System 7.0.1 is reliable for placed files

After the calibration fix there had been one successful 7.0.1 run, so it
was repeated:

| case | result |
|---|---|
| a file the catalog places | 4 runs, 4 successes (`dropped System Folder on us`) |
| a file the catalog does not place | still fails |

The earlier failures had two causes: the harness aiming at a window the
panel covered, and calibration sweeping a 4 MB heap inside the drag.
Moving calibration to idle did not fix the unplaced case, so it is not a
timing problem; the disk gives the calibration nothing to discriminate
with. A disk image a user keeps on their Mac has normally been placed by
the Finder; a freshly written file can be fixed by closing and reopening
its window.

## 39. Plan for the host program

The original named the host's files line by line; this is a summary.
Integration waited because the files involved held another session's
uncommitted work.

The host's cdev was 38740 bytes of code resource and the sender 4676, so
the panel would grow to about 43.4 KB, a 12% increase in something that
lives in the System 6 system heap on a machine where the panel had once
failed to install with `memFullErr`. A run at the 1 MB floor was required
before believing it, since such failures are intermittent (fragmentation
as much as exhaustion).

- Stage one, the sender: two new files and three calls in the panel:
  install at `initDev`, remove at `closeDev`, finish pairing at `nulDev`.
  A drop arrives as vRefNum, dirID and name, which is what the panel's
  Load button already passes to its loading path.
- Stage two, a Drag Manager receive handler for 7.5 and later, where the
  sender stands aside. The switch is the same Gestalt call. A separate
  piece of work and a separate commit.
