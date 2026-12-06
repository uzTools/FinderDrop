/*
 * finderdrop_cdev.r — the resources of the FinderDrop example control
 * panel: the code, the rectangle it draws in, its one dialog item, a
 * machine mask and an icon, all at ID -4064, where the Control Panel
 * looks.  build.sh runs Rez in the directory holding the code.
 *
 * SPDX-License-Identifier: 0BSD
 * Copyright (C) 2026 by the FinderDrop authors (LICENSE).
 */

#include "Multiverse.r"

/* Locked, so the code does not move while it runs. */
data 'cdev' (-4064, "FinderDrop", locked) {
    $$read("FinderDrop.cdev")
};

/*
 * The panel's rectangle, the same as Apple's General panel on System
 * 6.0.8: left 87, where the icon list ends, to right 321 and bottom 253.
 * System 7 gives the panel a window of this size.
 */
data 'nrct' (-4064, "FinderDrop", purgeable) {
    $"0001"                     /* one rectangle                       */
    $"0000 0057 00FD 0141"      /* top 0, left 87, bottom 253, right 321 */
};

/* softMask $FFFF, hardMask 0: the Control Panel asks the cdev (macDev). */
data 'mach' (-4064, "FinderDrop", purgeable) {
    $"FFFF 0000"
};

/* One disabled user item: the area the panel draws in. */
resource 'DITL' (-4064, "FinderDrop", purgeable) {
    {
        { 4, 90, 249, 318 }, UserItem { disabled }
    }
};

data 'ICN#' (-4064, "FinderDrop", purgeable) {
        $"00000000 00000000 0FFFFFF0 08000010"
        $"08000010 08000010 08000010 08000010"
        $"08018010 08018010 08018010 08018010"
        $"08018010 08018010 08018010 08018010"
        $"08018010 087FFE10 083FFC10 081FF810"
        $"080FF010 0807E010 0803C010 08018010"
        $"08000010 08000010 08000010 08000010"
        $"08000010 0FFFFFF0 00000000 00000000"
        $"00000000 00000000 0FFFFFF0 0FFFFFF0"
        $"0FFFFFF0 0FFFFFF0 0FFFFFF0 0FFFFFF0"
        $"0FFFFFF0 0FFFFFF0 0FFFFFF0 0FFFFFF0"
        $"0FFFFFF0 0FFFFFF0 0FFFFFF0 0FFFFFF0"
        $"0FFFFFF0 0FFFFFF0 0FFFFFF0 0FFFFFF0"
        $"0FFFFFF0 0FFFFFF0 0FFFFFF0 0FFFFFF0"
        $"0FFFFFF0 0FFFFFF0 0FFFFFF0 0FFFFFF0"
        $"0FFFFFF0 0FFFFFF0 00000000 00000000"
};

data 'ICN#' (128, "FinderDrop", purgeable) {
        $"00000000 00000000 0FFFFFF0 08000010"
        $"08000010 08000010 08000010 08000010"
        $"08018010 08018010 08018010 08018010"
        $"08018010 08018010 08018010 08018010"
        $"08018010 087FFE10 083FFC10 081FF810"
        $"080FF010 0807E010 0803C010 08018010"
        $"08000010 08000010 08000010 08000010"
        $"08000010 0FFFFFF0 00000000 00000000"
        $"00000000 00000000 0FFFFFF0 0FFFFFF0"
        $"0FFFFFF0 0FFFFFF0 0FFFFFF0 0FFFFFF0"
        $"0FFFFFF0 0FFFFFF0 0FFFFFF0 0FFFFFF0"
        $"0FFFFFF0 0FFFFFF0 0FFFFFF0 0FFFFFF0"
        $"0FFFFFF0 0FFFFFF0 0FFFFFF0 0FFFFFF0"
        $"0FFFFFF0 0FFFFFF0 0FFFFFF0 0FFFFFF0"
        $"0FFFFFF0 0FFFFFF0 0FFFFFF0 0FFFFFF0"
        $"0FFFFFF0 0FFFFFF0 00000000 00000000"
};

/*
 * The file's bundle, read by the Finder and the Control Panel: the
 * creator's signature, a file reference for type 'cdev', and the bundle
 * tying the icon to it (Inside Macintosh V lists these among a cdev
 * file's resources).  build.sh sets the file's bundle bit, which Rez
 * leaves clear.
 */
type 'FDcp' as 'STR ';

resource 'FDcp' (0, "Signature", purgeable) {
    "FinderDrop"
};

resource 'FREF' (128, purgeable) {
    'cdev', 0, ""
};

resource 'BNDL' (128, purgeable) {
    'FDcp', 0,
    {
        'ICN#', { 0, 128 },
        'FREF', { 0, 128 }
    }
};

/* Version 0.1.1; keep in step with FDROP_VERSION in fdrop.h. */
data 'vers' (1) {
    $"0011 8000 0000 05302E312E31"                  /* 0.1.1, release */
    $"1046696E64657244726F7020302E312E31"          /* "FinderDrop 0.1.1" */
};
