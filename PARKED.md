# What FinderDrop tried and could not make work

Each entry here is something that is not in the running code, kept in
enough detail that nobody has to rediscover it. Each says what ran and
what did not.

---

## A sender for System 7.0, 7.0.1 and 7.1

There is no sender for these Systems because one could not be made
reliable. One was written, and it took drops on 7.0.1 in the runs that
were made. But it had to work out the Finder's record layout on the
machine while the user dragged; each rule in that working-out was added
after a wrong answer had got through; and one part, finding which folder
a window shows, was never solved. The maintainer decided on 2026-10-20
that no further work is to be done for these Systems. What follows is a
record of what was learned.

On System 7.5.3, Mac OS 8.1 and 9.2.2, drops work because those Systems
have a Drag Manager and `fdrop.c` registers a receiver with it. On
System 7.0.1 and 7.1 without Apple's Drag and Drop extension nothing is
taken: those Finders lack the call site the sender recognises
(`NOTES.md`, the drag routine across Finders), so the patches stand
aside on their own. With the extension installed, drops arrive through
the Drag Manager. The sender asks `Gestalt('drag')` and stands aside
where there is one, so the two routes are never both active.

`NOTES.md` is the full record; this entry is an index to it.

### The underlying problem

Three Finders keep an item's record differently. System 4.1 and 6.0.8
agree on every number; 7.0.1 differs on every one.

| | 4.1 | 6.0.8 | 7.0.1 |
|---|---|---|---|
| `fdLocation`, from the name | −96 | −96 | −82 |
| selected, from the name | −77 | −77 | −63 |
| what "selected" reads as | `0x02` | `0x02` | bit `0x08` of `0x80` |
| one record to the next | 118 | 118 | 120 |
| the catalog's frame, from the drawn one | same | same | v +28, h +16 |

So a System 7 sender cannot use constants for any of these. It has to
measure them on the machine, and most of that sender's code did so.

### What it needed, in the order it was learned

- A search for the position offset. It tried candidate offsets across
  ±512 bytes of each item's name, against every item in the window at
  once. Each of its defences answers a false positive that was measured:
  - an offset where every item reads the same position is not reading
    positions (name − 104 on 4.1 holds the stride and a zero);
  - an unplaced item's value must at least be a position inside the
    window and not 0,0 (name − 98 on 4.1);
  - something must be under the pointer, or a click on empty space
    settles on a wrong offset and keeps it, and every later drag is
    refused (name − 370 and name − 212 on 6.0.8).

  A press that has moved makes an answer final. A click is provisional,
  and the next drag asks again.
- Measuring the catalog's frame. A System 7 Finder keeps two positions
  in the record, four bytes apart, and writes to the catalog the one it
  does not draw from. So a placed item's value must differ from the
  catalog by a vector that every placed item agrees on; on 4.1 and 6.0.8
  that vector is zero. The candidates come from the first placed item's
  record, a non-zero vector needs two items to agree, and a non-zero one
  is preferred over zero when both are accepted. The old `file_at` then
  added the vector before comparing a catalog position with the pointer,
  and said nothing until a calibration had related the two frames.
  Without this, the two rules contradict each other and every drag on a
  machine that has been shut down once is refused.
- Learning the selected byte and the record stride from what the user
  does. A plain click leaves one item selected and a shift-click adds a
  second, so at those two moments the selected set is known. The byte
  that splits the same way both times is the flag, and the distance
  between the two records is the stride. That is what lets a drag of one
  icon carry the other selected ones; there is no list of them anywhere
  else.
- Reading the button with `StillDown()`. On System 7 the `MBState` byte
  does not refresh while a patch holds the machine: the wait loop spun
  62675 times, never saw the button come up, and held the whole tick on
  the first press. The present sender, which does not run on System 7,
  reads `MBState` (`fdrop.c`, `same_gesture`).
- Remembering a refused press by its gesture (the press as a whole)
  instead of by its point.
  System 6 calls `_FindWindow` about eight times per press, so a
  button-up is always seen in between. System 7 calls it far fewer
  times, so a flag alone lasted into the next press and refused it; only
  two presses were considered in a whole session. The present sender
  does this too (`same_gesture`), since it is cheap and right on both.
- Skipping the host's own window explicitly. Under System 6 a desk
  accessory's window has a negative window kind and is skipped by the
  kind test. Under System 7 the Finder hosts it, so the window is
  compared with the one the library serves (`FDROP_HOST_WINDOW` now).
- Pairing a window with the folder it shows, which on System 7 was never
  solved. The ring of folders the Finder has asked the File Manager
  about never holds a folder whose volume was mounted before the host
  opened; `NOTES.md` has the diagnosis. It happens on 6.0.8 too, where
  the volume-name fallback hides it, but a folder's window has no
  fallback on either System.

The frame vector and the offset search are needed only for System 7.
The drop queue, the `_FindWindow` and `_GetMouse` patches and the whole
receiver are shared and still in the code.

### What has changed since

The sender another attempt would join no longer takes the mouse or
searches for anything, and everything above was built for one that did
both. Since 2026-10-19 the sender lets the Finder drag and answers the
Finder's own `_GetMouse` while the pointer is over the host window. It
finds the Finder's records by walking its heap block by block: on 4.1
and 6.0.8 every icon is a block whose size identifies it, and the block
names the window it is drawn in (`NOTES.md`, the Finder's drag routine
and the Finder's records). The window-to-folder pairing and the
`_HFSDispatch` patch were removed with that change.

Two things about System 7 are now known. Its Finder (7.0, 7.0.1 and
7.1, read statically) drags an icon with a loop of its own that takes C
arguments and calls `_GetMouse` once a pass, and returns the last point
minus the start point rather than a sum. And the action-procedure call
site the sender recognises is not in it (`NOTES.md`, the survey). So
another attempt needs its own recognition and an answer of a different
shape. Two things have not been looked at: whether a System 7 Finder
keeps its icons as heap blocks in the same way (the record offsets above
say its layout differs), and the `Mouse` low-memory global, which the
sender reads and which was found stale on 7.0.1 while a patch held the
machine.

### What it cost

With the System 7 work in it, the sender was 9,694 bytes of a
50,486-byte control panel built on the library. Without it, the sender
was 4,438 bytes of a 71,212-byte build of the same panel, and `fdrop.c`
and `fdrop.S` together were 7,308 bytes of text.

That code is not in the system heap. An earlier version of this entry
said a rebuild would spend system heap at the 1 MB floor; measured, a
49394-byte control panel left a free system heap of 15180 bytes on a
1 MB Plus, so the code resource lives in the Control Panel desk
accessory's own space. The limit another attempt works against is the
code resource's addressing margin: how far a 16-bit PC-relative
displacement reaches.

What it does spend is the Finder's stack. The old `fdrop_track` ran
inside a trap patch, so its 912-byte frame plus `folder_of`'s 388, about
1332 bytes a press, came off the Finder's stack. `FDROP_DIAG_STACK`
measures this, and it found about 31 KB free under the Finder at a press
on System 4.1 and 6.0.8 alike, so the sender used about four per cent.

That is not an answer for System 7. On 7.0.1 a control panel was
measured with 3639 bytes of its own stack under it, and there is no
sender there, so the Finder's stack on that System has not been
measured. Another attempt must measure it before relying on it.
