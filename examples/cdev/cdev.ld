/*
 * cdev.ld — layout of the FinderDrop example control panel's cdev resource.
 *
 * SPDX-License-Identifier: 0BSD
 * Copyright (C) 2026 by the FinderDrop authors (LICENSE).
 *
 * The entry branch comes first, placed by its section name.  Then the
 * library's trap patches and the storage they use (.text.patch), which
 * must stay together because the patches reach their storage
 * PC-relative.  .data and .bss are not placed: build.sh fails if either
 * has a byte in it.
 */
ENTRY(CdevStart)

SECTIONS
{
    /DISCARD/ : { *(.text.*.macsbug) }

    . = CDEV_BASE;

    .text : {
        *(.text.cdeventry)
        *(.text.patch)
        *fdrop.o(.text .text.* .rodata .rodata.*)
        *(.text .text.* .rodata .rodata.*)
    }

    /DISCARD/ : {
        *(.comment)
        *(.note*)
    }
}
