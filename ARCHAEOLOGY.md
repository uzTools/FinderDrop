# FinderDrop archaeology

The runs that measured a number, and the approaches tried and dropped,
moved out of the code so the functions read cleanly. Entries are keyed
by function, including functions that no longer exist. Nothing here is
needed to use or change the library; where an entry contradicts the
code, the code is right.

---

## fdrop.c

### `fdrop_track`: why it was not split up

`fdrop_track` belonged to the earlier sender, which took the mouse from
the Finder (`PARKED.md`). It is gone, but the measurements explain why
the code is shaped as it is and where `FDROP_DIAG_STACK` came from.

Asked whether the sender could be made smaller, a symbol listing pointed
at `fdrop_track`: 2282 bytes of a 5828-byte object, 39% of the file and
more than three times the next function.

It was already six routines. `-Os` inlines every static function with
one call site, and `fdrop_track` had six. Built with
`-fno-inline-functions-called-once` it fell to 1684 bytes, and
`file_at` (312) and `folder_from_record` (310) reappeared as separate
symbols. The folder walk and the heap sweep had been counted as part of
the tracking loop.

Measured on the object, `-Os -mpcrel`, text only:

| build | fdrop.o |
|---|---|
| as shipped | 5828 |
| `-fno-inline-functions-called-once` | 5968 (+140) |
| `-fno-inline` | 6496 (+668) |
| `-fconserve-stack` | 6066 (+238) |

So splitting it cost bytes, and the compiler's choice was right. About
100 bytes could have been saved inside the function:

- nine of the eleven `FDROP_STEP` writes, which cost 82 bytes across the
  file but were the only report, in a shipping build, of where a refused
  gesture stopped;
- one of the three loops over `nMark`. Only the offset pass could be
  folded; the other two had to stay separate because every mark had to
  come off before any went back on (the comment at "InvertRect rather
  than a framed rectangle").

### The stack figure that came out of it

`fdrop_track` opened with `linkw %fp,#-912` and `folder_of` added 388,
so a press cost about 1332 bytes of the Finder's stack, since it ran
inside a trap patch. Two documents had this wrong and were corrected in
the same commit: `fdrop.h` put the drag path's share at about 290 bytes
of the host's stack (the sizes of `mark[]` and `carry[]`, added up on
the wrong stack), and `PARKED.md` said a rebuild of the System 7 sender
would spend system heap, which had already been measured not to be so.

Un-inlining would not have helped the stack either. `fdrop_track` fell
to a 660-byte frame, but `folder_from_record` took a 400-byte frame of
its own, so the peak only moved from about 1332 to about 1092 bytes: 240
bytes saved for 140 bytes of code.

Moving `mark[]` and `carry[]` into the static block `fdrop.S` owns would
have helped, at the cost of about 292 bytes of the host control panel's
addressing margin, which stood at 1036. Spending a quarter of a scarce,
measured resource on an unmeasured risk was the wrong way round, so
nothing was moved and the stack probe (now `FDROP_DIAG_STACK`) was
written instead.

The machine's answer was about 31 KB free under the Finder at a press,
on System 4.1 and 6.0.8, so 1332 bytes was about four per cent. The
alarm had come from comparing 912 with 3639, which is a control panel's
own stack under its window on System 7.0.1 and a different stack
altogether: two figures in the same units about different things.
