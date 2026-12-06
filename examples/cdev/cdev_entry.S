/*
 * cdev_entry.S — the first bytes of the FinderDrop example control panel.
 *
 * SPDX-License-Identifier: 0BSD
 * Copyright (C) 2026 by the FinderDrop authors (LICENSE).
 *
 * The Control Panel calls a cdev at byte zero of its resource.  This
 * branch to the C entry point is in its own section, which cdev.ld
 * places first.  It is a bra, which is PC-relative, because the
 * resource is never relocated.  finderdrop_cdev is declared pascal, so
 * its symbol is in upper case and its arguments are already on the
 * stack in the right order.
 */
	.section .text.cdeventry,"ax",@progbits
	.globl	CdevStart

CdevStart:
	bra.w	FINDERDROP_CDEV
