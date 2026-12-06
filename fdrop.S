* fdrop.S — the sender's two trap patches, and all of the library's
* state, addressed PC-relative.
*
* SPDX-License-Identifier: 0BSD
* Copyright (C) 2026 by the FinderDrop authors (LICENSE).
*
* The patches are assembly because a trap patch is entered with its
* arguments on the stack and must hand the real trap every register as
* it found it, which no C calling convention describes.
*
* The state is here because a code resource has no A5 world, and a
* patch runs with whatever A5 the trapping code had.  Kept inside the
* code and addressed PC-relative, it travels with the code.
*
* The trap table points at a trampoline in the system heap, which jumps
* here, so the host keeps this code resource loaded and locked from
* fdrop_install to fdrop_remove.  After that the trampoline passes
* straight through (fdrop.c, patch_remove).

* fdrop.h gives both halves the build switches and the diagnostic word
* count; its C declarations are guarded out by __ASSEMBLER__.
#include "fdrop.h"

	.section .text.patch,"ax",@progbits

	.globl	FDROP_PATCHES_ON
	.globl	FDROP_FINDWINDOW_PATCH
	.globl	FDROP_FINDWINDOW_NEXT
	.globl	FDROP_GETMOUSE_PATCH
	.globl	FDROP_GETMOUSE_NEXT
	.globl	FDROP_TRAP_TABLE
	.globl	FDROP_TRAMPOLINE
	.globl	FDROP_ROM64_FINDWINDOW_WORD
	.globl	FDROP_ROM64_GETMOUSE_WORD
	.globl	FDROP_ROM_DRAGTHERGN
	.globl	FDROP_SYS3_DRAG_WRAPPER
	.globl	FDROP_ROM_DRAG_FOLLOWED
	.globl	FDROP_PATCH_BUSY
	.globl	FDROP_DRAG_FRAME
	.globl	FDROP_DRAG_FRAME_RETURN
	.globl	FDROP_DRAG_START
	.globl	FDROP_PRESS_TICKS
	.globl	FDROP_FINDWINDOW_SITE
	.globl	FDROP_OUTLINE_SITE
	.globl	FDROP_LAST_ROUTINE_SITE
	.globl	FDROP_ACTION_ANSWERED
	.globl	FDROP_TARGET_IS_SOURCE
	.globl	FDROP_RELEASED_OVER_HOST
	.globl	FDROP_FINAL_CALL
	.globl	FDROP_DRAG_STATE
	.globl	FDROP_PENDING_COUNT
	.globl	FDROP_PENDING_AT
	.globl	FDROP_QUEUE
	.globl	FDROP_QUEUE_CAPACITY
	.globl	FDROP_QUEUE_DEPTH
	.globl	FDROP_ROOM_HOOK
	.globl	FDROP_REFUSED
	.globl	FDROP_OVERFLOW
	.globl	FDROP_HOST_WINDOW
	.globl	FDROP_LAST_DROP_COUNT
#if FDROP_DIAG
	.globl	FDROP_STEP
#endif
	.globl	FDROP_DRAGS_RECOGNISED

* The patches are assembled only when one of the sender's routes is
* built (FDROP_SENDER, fdrop.h).  Each state word is assembled only in a
* build that has the switch it belongs to; the queue's words are in every
* build.

#if FDROP_SENDER
* The two patches.  Together they make a Finder drag that ends on the
* host window end where it began.  Neither takes the mouse: the drag
* stays the Finder's, and only what it is told changes while the pointer
* is over the host window.  fdrop.c ("How the Finder drags an icon")
* describes the three _GetMouse calls of a drag.
*
* _FindWindow recognises the drag.  fdrop_findwindow_called checks the
* call site (the same twelve bytes in every Finder it is for) and the
* caller's A6 (the drag routine's frame, which holds the start point),
* and records the frame.
*
* _GetMouse answers, only for a caller whose A6 is that frame.  The frame
* is compared here first because every event loop calls _GetMouse, and
* for most calls this comparison is the whole cost.
* fdrop_getmouse_answer decides the rest from the return address.
*
* Both are head patches: _FindWindow's point is read on the way in, and
* _GetMouse is either answered whole or passed on untouched.  Neither
* needs the result, so neither stashes a return address, which keeps
* them reentrant.
*
* Stack on entry to _FindWindow:
* 0(sp)  return address
* 4(sp)  WindowPtr *theWindow
* 8(sp)  Point thePoint      (v in the high word, h in the low)
* 12(sp)  room for the short result
*
* and to _GetMouse:
* 0(sp)  return address
* 4(sp)  Point *mouseLoc
*
* All of D0-D2/A0-A1 are saved: the Toolbox treats D2 as scratch, the C
* called below as callee-saved.  A6 is never touched; it is the caller's
* frame, which is what is being examined.
*
* FDROP_PATCH_BUSY stops the C half being entered while it is running.

* Not patched in a build for the 64K ROM's route alone.
#if FDROP_PATCH_FINDWINDOW
FDROP_FINDWINDOW_PATCH:
* Without the own route nothing is recognised here; it passes on.
#if FDROP_SYSTEMS_3_3_TO_6_0_8
	movem.l	%d0-%d2/%a0-%a1,-(%sp)   | five longs: everything below +20
#if FDROP_DIAG
	lea	FDROP_DIAG_EXTRA+102(%pc),%a1  | kDiagFwEntries: every entry
	addq.w	#1,(%a1)
#endif
	move.w	FDROP_PATCHES_ON(%pc),%d0
	beq	3f
	move.w	FDROP_PATCH_BUSY(%pc),%d0
	bne	3f
	lea	FDROP_PATCH_BUSY(%pc),%a1
	move.w	#1,(%a1)
	move.l	%a6,-(%sp)            | the caller's frame
	move.l	24(%sp),-(%sp)        | the return address: 0, +20, +4
	move.l	36(%sp),-(%sp)        | thePoint: 8, +20, +8
	jsr	fdrop_findwindow_called(%pc)
	lea	12(%sp),%sp
	lea	FDROP_PATCH_BUSY(%pc),%a1
	clr.w	(%a1)
3:
	movem.l	(%sp)+,%d0-%d2/%a0-%a1
#endif
	| The push and the rts cancel, so the arguments are exactly where
	| the real trap expects them.
	move.l	FDROP_FINDWINDOW_NEXT(%pc),-(%sp)
	rts
* the end of FDROP_PATCH_FINDWINDOW
#endif

FDROP_GETMOUSE_PATCH:
	movem.l	%d0-%d2/%a0-%a1,-(%sp)
#if FDROP_DIAG
	lea	FDROP_DIAG_EXTRA+104(%pc),%a1  | kDiagGmEntries: every entry
	addq.w	#1,(%a1)
	move.l	20(%sp),-(%sp)        | and its call site (kDiagSites)
	jsr	fdrop_diag_note_site(%pc)
	addq.l	#4,%sp
#endif
	cmpa.l	FDROP_DRAG_FRAME(%pc),%a6  | the Finder's drag being followed
	beq	1f
#if FDROP_SYSTEMS_3_3_TO_6_0_8
* Or the first _GetMouse of a Finder's action procedure, which runs
* before the procedure can skip its _FindWindow, so a drag not yet
* recognised is recognised here (fdrop.c, action_proc_site).  The test
* is the bytes around the call: move.l sp,-(sp) before the trap and
* move.l (sp)+,d4 after it.
	move.l	20(%sp),%d0           | the return address
	btst	#0,%d0
	bne	4f
	movea.l	%d0,%a0
	cmpi.w	#0x281F,(%a0)
	bne	4f
	cmpi.l	#0x2F0FA972,-4(%a0)
	beq	1f
4:
#endif
#if FDROP_SYSTEMS_1_1_TO_2_0
* A drag made by the ROM's DragTheRgn (Finders up to 5.3).  Its own two
* _GetMouse calls come from inside the ROM routine and its action
* procedure's from a frame of the Finder's, so the test is the caller,
* not the frame.  FDROP_ROM_DRAGTHERGN is the routine if fdrop_install
* found one of the known shape, else 0.
	move.l	FDROP_ROM_DRAGTHERGN(%pc),%d0
	beq	3f                    | no such routine: the usual case
	move.l	20(%sp),%d1           | the return address
	sub.l	%d0,%d1
	cmpi.l	#0x100,%d1            | within kRoutineSpan of it
	bcs	1f                    | a _GetMouse from inside DragTheRgn
	move.w	FDROP_ROM_DRAG_FOLLOWED(%pc),%d0  | following a ROM drag: the
	beq	3f                    | C half decides; otherwise not ours
#else
	bra	3f                    | no ROM route built: not the frame, not ours
#endif
1:
	move.w	FDROP_PATCHES_ON(%pc),%d0
	beq	3f
	move.w	FDROP_PATCH_BUSY(%pc),%d0
	bne	3f
	lea	FDROP_PATCH_BUSY(%pc),%a1
	move.w	#1,(%a1)
	move.l	%a6,-(%sp)
	move.l	24(%sp),-(%sp)        | the return address: 0, +20, +4
	move.l	32(%sp),-(%sp)        | mouseLoc: 4, +20, +8
	jsr	fdrop_getmouse_answer(%pc)
	lea	12(%sp),%sp
	lea	FDROP_PATCH_BUSY(%pc),%a1
	clr.w	(%a1)
	tst.l	%d0
	beq	3f
	| Answered: the point is written, and the real trap is not called.
	movem.l	(%sp)+,%d0-%d2/%a0-%a1
	move.l	(%sp)+,%a0            | the return address
	addq.l	#4,%sp                | and the one argument, Pascal-style
	jmp	(%a0)
3:
	movem.l	(%sp)+,%d0-%d2/%a0-%a1
	move.l	FDROP_GETMOUSE_NEXT(%pc),-(%sp)
	rts
* the end of FDROP_SENDER
#endif

* ---- the diagnostic watch (FDROP_DIAG) ----
*
* A VBL task that is never run in place: fdrop.c (watch_install) copies
* these bytes into a system-heap block after the fields fdrop.h lays out
* and installs the copy, so it runs every tick whichever layer is
* current.  It therefore addresses nothing PC-relative.  On entry A0 is
* the task, which is the block (128K ROM and later); D0-D3/A0-A3 are free.
*
* Each tick: count it, and count it as a Finder tick if CurApName is
* "Finder".  Compare the two trap table entries with the trampoline; if
* either differs, count a bad tick and keep both entries and CurApName.
* While the button is down: on a press's first tick shift the four press
* slots down and note three diagnostic counters; on every tick store how
* far each has grown since, and add to the slot's Finder and bad ticks.
#if FDROP_SENDER && FDROP_DIAG && FDROP_ROM_PLUS_AND_LATER
	.globl	FDROP_WATCH_TASK
	.globl	FDROP_WATCH_TASK_END
	.set	kCurApName, 0x910
	.set	kMBState, 0x172
	.set	kVblCount, 10
	.set	kDiagFwEntriesAt, 2*51  | kDiagFwEntries, as a byte offset
	.set	kDiagGmEntriesAt, 2*52  | kDiagGmEntries
	.set	kDiagSiteCallsAt, 2*92  | kDiagSiteCalls
	.set	kSlotFinder, FDROP_WATCH_PRESSES
	.set	kSlotGetMouse, FDROP_WATCH_PRESSES+2
	.set	kSlotFindWindow, FDROP_WATCH_PRESSES+4
	.set	kSlotSite, FDROP_WATCH_PRESSES+6
	.set	kSlotBad, FDROP_WATCH_PRESSES+8
	.align	2
FDROP_WATCH_TASK:
	move.w	#1,kVblCount(%a0)     | again next tick
	addq.w	#1,FDROP_WATCH_TICKS(%a0)
	moveq	#0,%d3                | d3: 1 if the Finder is current
	cmpi.l	#0x0646696E,kCurApName  | length 6, "Fin"
	bne.s	2f
	addq.w	#1,FDROP_WATCH_FINDER_TICKS(%a0)
	moveq	#1,%d3
2:	moveq	#0,%d2                | d2: 1 if this tick is a bad one
	movea.l	FDROP_WATCH_FINDWINDOW_ENTRY(%a0),%a1
	move.l	(%a1),%d0
	movea.l	FDROP_WATCH_GETMOUSE_ENTRY(%a0),%a1
	move.l	(%a1),%d1
	cmp.l	FDROP_WATCH_FINDWINDOW_WANT(%a0),%d0
	bne.s	3f
	cmp.l	FDROP_WATCH_GETMOUSE_WANT(%a0),%d1
	beq.s	4f
3:	moveq	#1,%d2
	addq.w	#1,FDROP_WATCH_BAD_TICKS(%a0)
	move.l	%d0,FDROP_WATCH_FINDWINDOW_SEEN(%a0)
	move.l	%d1,FDROP_WATCH_GETMOUSE_SEEN(%a0)
	move.l	kCurApName,FDROP_WATCH_APP_NAME(%a0)
4:	movea.l	FDROP_WATCH_DIAG_AT(%a0),%a1
	tst.b	kMBState              | negative: the button is up
	bmi.s	6f
	tst.w	FDROP_WATCH_BUTTON_DOWN(%a0)
	bne.s	5f
	| a new press: slots 0-2 to 1-3, last word first
	lea	FDROP_WATCH_PRESSES+30(%a0),%a2
	lea	FDROP_WATCH_PRESSES+40(%a0),%a3
	moveq	#14,%d0
7:	move.w	-(%a2),-(%a3)
	dbra	%d0,7b
	clr.w	kSlotFinder(%a0)
	move.w	kDiagGmEntriesAt(%a1),FDROP_WATCH_PRESS_START(%a0)
	move.w	kDiagFwEntriesAt(%a1),FDROP_WATCH_PRESS_START+2(%a0)
	move.w	kDiagSiteCallsAt(%a1),FDROP_WATCH_PRESS_START+4(%a0)
	clr.w	kSlotBad(%a0)
	move.w	#1,FDROP_WATCH_BUTTON_DOWN(%a0)
5:	move.w	kDiagGmEntriesAt(%a1),%d0
	sub.w	FDROP_WATCH_PRESS_START(%a0),%d0
	move.w	%d0,kSlotGetMouse(%a0)
	move.w	kDiagFwEntriesAt(%a1),%d0
	sub.w	FDROP_WATCH_PRESS_START+2(%a0),%d0
	move.w	%d0,kSlotFindWindow(%a0)
	move.w	kDiagSiteCallsAt(%a1),%d0
	sub.w	FDROP_WATCH_PRESS_START+4(%a0),%d0
	move.w	%d0,kSlotSite(%a0)
	add.w	%d2,kSlotBad(%a0)
	add.w	%d3,kSlotFinder(%a0)
	rts
6:	clr.w	FDROP_WATCH_BUTTON_DOWN(%a0)
	rts
FDROP_WATCH_TASK_END:
#endif

* ---- the state ----
*
* Each word is aligned, so the C half may read it as a short or a long.
	.align	2
#if FDROP_PATCH_FINDWINDOW
FDROP_FINDWINDOW_NEXT:
	.long	0                     | what _FindWindow's patch chains to
#endif
	.align	2
#if FDROP_SENDER
FDROP_GETMOUSE_NEXT:
	.long	0                     | what _GetMouse's patch chains to
#endif
	.align	2
#if FDROP_SENDER && FDROP_ROM_PLUS_AND_LATER
FDROP_TRAP_TABLE:
	.long	0                     | the trap table the patches were written into
#endif
	.align	2
#if FDROP_SENDER
FDROP_TRAMPOLINE:
	.long	0                     | the trampoline (fdrop.c, patch_install), or 0
#endif
	.align	2
#if FDROP_PATCH_FINDWINDOW && FDROP_ROM_64K
FDROP_ROM64_FINDWINDOW_WORD:
	.word	0                     | 64K ROM: _FindWindow's saved table word
#endif
	.align	2
#if FDROP_SENDER && FDROP_ROM_64K
FDROP_ROM64_GETMOUSE_WORD:
	.word	0                     | 64K ROM: _GetMouse's saved table word
#endif
	.align	2
#if FDROP_SYSTEMS_1_1_TO_2_0
FDROP_ROM_DRAGTHERGN:
	.long	0                     | the ROM's DragTheRgn, if fdrop_install knew it
#endif
	.align	2
#if FDROP_SYSTEMS_1_1_TO_2_0 && FDROP_ROM_PLUS_AND_LATER \
    && FDROP_SYSTEMS_2_1_TO_3_2
FDROP_SYS3_DRAG_WRAPPER:
	.long	0                     | System 3's action wrapper in front of it, or 0
#endif
	.align	2
#if FDROP_SYSTEMS_1_1_TO_2_0
FDROP_ROM_DRAG_FOLLOWED:
	.word	0                     | a drag through it is being followed
#endif

#if FDROP_SENDER
FDROP_PATCH_BUSY:
	.word	0                     | the C half is running
#endif

* The Finder drag being followed, written by fdrop_findwindow_called or
* arm_rom_drag and read by both patches.
*
* A _GetMouse call belongs to the drag when A6 is the drag routine's
* frame: the routine's own two calls and its action procedure's (which
* does not LINK) all run with A6 there.  The frame's return address and
* the press's MBTicks confirm it is still the same drag, since the next
* call from the same depth reuses the frame address but not its return
* address.
*
* No call site is compiled in.  The action procedure's _FindWindow is
* recognised by its bytes, the outline's _GetMouse is learned as the call
* made in the frame just before each action procedure's, and the final
* call is any other the drag routine makes after that.
	.align	2
#if FDROP_SENDER
FDROP_DRAG_FRAME:
	.long	0                     | A6 of the Finder's drag routine
#endif
	.align	2
#if FDROP_SENDER
FDROP_DRAG_FRAME_RETURN:
	.long	0                     | that frame's return address
#endif
	.align	2
#if FDROP_SENDER
FDROP_DRAG_START:
	.long	0                     | its startPt, global, v then h
#endif
	.align	2
#if FDROP_SENDER
FDROP_PRESS_TICKS:
	.long	0                     | MBTicks of the press it was made of
#endif
	.align	2
#if FDROP_SYSTEMS_3_3_TO_6_0_8
FDROP_FINDWINDOW_SITE:
	.long	0                     | where the action proc's _FindWindow returns
#endif
	.align	2
#if FDROP_SYSTEMS_3_3_TO_6_0_8
FDROP_OUTLINE_SITE:
	.long	0                     | where the outline's _GetMouse returns
#endif
	.align	2
#if FDROP_SYSTEMS_3_3_TO_6_0_8
FDROP_LAST_ROUTINE_SITE:
	.long	0                     | the routine's last _GetMouse site
#endif
	.align	2
#if FDROP_SYSTEMS_3_3_TO_6_0_8
FDROP_ACTION_ANSWERED:
	.word	0                     | the action proc's last _GetMouse answered
#endif
	.align	2
#if FDROP_SENDER
FDROP_TARGET_IS_SOURCE:
	.word	0                     | so the Finder's target is the source window
#endif
	.align	2
#if FDROP_SENDER
FDROP_RELEASED_OVER_HOST:
	.word	0                     | the release was over the host window
#endif
	.align	2
#if FDROP_SENDER
FDROP_FINAL_CALL:
	.word	0                     | the final _GetMouse: fdrop.c, kFinalNotYet...
#endif
	.align	2
#if FDROP_SENDER
FDROP_DRAG_STATE:
	.word	0                     | what the drag carries: fdrop.c, kDragUnread...
#endif
	.align	2
#if FDROP_SENDER
FDROP_PENDING_COUNT:
	.word	0                     | files written past the queue's depth
#endif
	.align	2
#if FDROP_SENDER
FDROP_PENDING_AT:
	.word	0                     | the depth they were written at
#endif

* What the last drag carried and how far it got, for fdrop_diag.
	.align	2
#if FDROP_SENDER
FDROP_LAST_DROP_COUNT:
	.word	0                     | files the last gesture carried
#endif
	.align	2
#if FDROP_SENDER && FDROP_DIAG
FDROP_STEP:
	.word	0                     | how far the last drag got: fdrop.c, kStep...
#endif
	.align	2
#if FDROP_SENDER
FDROP_DRAGS_RECOGNISED:
	.word	0                     | Finder drags recognised
#endif


* The host window, set by fdrop_install and cleared by fdrop_remove.  The
* sender answers only over it, and every queued drop names it.
	.align	2
FDROP_HOST_WINDOW:
	.long	0                     | the window drops are kept for

* The drop queue belongs to the host; fdrop_install is told where it is
* and how many entries it holds.  Its address is kept here so the sender
* can reach it from inside the Finder's drag.  Entries are
* FDROP_ENTRY_BYTES each; fdrop.c appends at the depth and
* fdrop_take_drop takes from the front.
	.align	2
FDROP_QUEUE:
	.long	0                     | the host's queue, or 0
#if FDROP_DRAG_MANAGER
FDROP_ROOM_HOOK:
	.long	0                     | the host's room hook, or 0
#endif
FDROP_QUEUE_CAPACITY:
	.word	0                     | how many entries it holds
FDROP_QUEUE_DEPTH:
	.word	0                     | entries waiting in the queue
FDROP_REFUSED:
	.word	0                     | a drag refused for room, not yet asked about
#if FDROP_SENDER
FDROP_OVERFLOW:
	.word	0                     | the sender found more than fits, this drag
#endif


	.align	2
#if FDROP_SENDER
FDROP_PATCHES_ON:
	.word	0                     | 0 until fdrop_install turns the patches on
#endif

* The diagnostic words, FDROP_DIAG builds only: what a drag saw, read by
* the host through fdrop_diag.  fdrop.c names each one (kDiag...).
* FDROP_DIAG must be given to both halves.
#if FDROP_DIAG
	.globl	FDROP_DIAG_EXTRA
	.align	2
FDROP_DIAG_EXTRA:
	.space	2 * FDROP_DIAG_EXTRA_WORDS
#endif
