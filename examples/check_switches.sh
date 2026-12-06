#!/bin/sh
# check_switches.sh — that a build holds nothing of a switch that is off.
#
# SPDX-License-Identifier: 0BSD
# Copyright (C) 2026 by the FinderDrop authors (LICENSE).
#
#   sh examples/check_switches.sh
#
# For each build switch in fdrop.h there is a list below of the
# functions and state words that exist only for it.  The library's two
# halves are compiled with every switch on, and each list must be THERE;
# then with that one switch off, and each must be GONE.  Compiled
# -fno-inline and not linked, so that nothing is hidden inside a caller
# or dropped by the linker: what is checked is what the compiler was
# given, which is what a host linked without --gc-sections carries.
#
# It checks names, so it catches a function or a word left behind.  A
# branch inside a function both builds keep is not a name, and is found
# by reading; the lists are where to add a name when one is.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
LIB=$(cd "$HERE/.." && pwd)
T=${RETRO68:-/opt/Retro68-build/toolchain}
CC=$T/bin/m68k-apple-macos-gcc
NM=$T/bin/m68k-apple-macos-nm
OUT=${OUT:-$LIB/build/examples/switches}
mkdir -p "$OUT"

SYS_1_1="answer_rom_drag arm_rom_drag resolve_rom_drag
 rom_desktop_container rom_is_desktop rom_name_offset rom_disk_record
 rom_action_proc known_dragthergn find_rom_dragthergn
 FDROP_ROM_DRAGTHERGN FDROP_SYS3_DRAG_WRAPPER FDROP_ROM_DRAG_FOLLOWED
 take_rom_record"
SYS_3_3="resolve_own_drag is_finder_drag_site why_not_takeable
 container_dir_id is_hfs_volume is_mfs_volume mfs_take_item
 is_disk_record same_gesture arm_own_drag startup_trash_folder
 desktop_record container_shown record_by_handle next_item_record
 FDROP_FINDWINDOW_SITE FDROP_OUTLINE_SITE FDROP_LAST_ROUTINE_SITE
 FDROP_ACTION_ANSWERED
 is_findwindow_call take_own_item"
DRAGMGR="RECEIVE_HANDLER TRACKING_HANDLER count_drag_files
 call_room_hook append_received_drop FDROP_ROOM_HOOK"
# The records of the 1985-86 Finders are branches, not names; their one
# word is the wrapper System 3 puts in front of the ROM routine.
SYS_2_1="FDROP_SYS3_DRAG_WRAPPER"
ROM_64K="rom64_trap_address rom64_table_entry rom64_table_present
 rom64_encode_entry FDROP_ROM64_FINDWINDOW_WORD
 FDROP_ROM64_GETMOUSE_WORD
 rom64_reachable patch_install_rom64 patch_remove_rom64"
ROM_PLUS="trampoline_at trampoline_passes_through trampoline_reusable
 flush_caches trampoline_mark multifinder_running in_window_list
 FDROP_SYS3_DRAG_WRAPPER FDROP_TRAP_TABLE
 patch_install_table patch_remove_table"
# With both sender switches (1.1 to 2.0, 3.3 to 6.0.8) off there is no
# sender, and these go as well; the MFS handling is shared by both.
# (FDROP_STEP belongs to FDROP_DIAG.)
SENDER="patch_install patch_remove fdrop_findwindow_called
 fdrop_getmouse_answer over_host_content window_at_point
 answer_start_point port_origin next_handle_block block_ends_in_name
 item_name_offset file_manager_lookup mfs_take_file mfs_take_folder
 queue_item same_pstring finder_record_of volume_name volume_online
 find_vcb vcb_name_and_sig trampoline_write_jump FDROP_GETMOUSE_PATCH
 FDROP_FINDWINDOW_PATCH FDROP_FINDWINDOW_NEXT FDROP_GETMOUSE_NEXT
 FDROP_TRAMPOLINE FDROP_PATCH_BUSY FDROP_DRAG_FRAME
 FDROP_DRAG_FRAME_RETURN FDROP_DRAG_START FDROP_PRESS_TICKS
 FDROP_TARGET_IS_SOURCE FDROP_RELEASED_OVER_HOST FDROP_FINAL_CALL
 FDROP_DRAG_STATE FDROP_PENDING_COUNT FDROP_PENDING_AT
 FDROP_LAST_DROP_COUNT FDROP_DRAGS_RECOGNISED FDROP_OVERFLOW
 FDROP_PATCHES_ON
 released_since_press reset_drag_state patch_remove_from_table"
# The early route on the 64K ROM alone patches _GetMouse and nothing else.
ONEPATCH="FDROP_FINDWINDOW_PATCH FDROP_FINDWINDOW_NEXT FDROP_ROM64_FINDWINDOW_WORD"

names() {       # every defined name in a build with the given -D flags
    $CC -c -Os -fno-inline -std=c99 -m68000 -mpcrel -ffreestanding \
        -fno-common --param=min-pagesize=0 -Wall -Wextra -Werror \
        -I"$LIB" "$@" -o "$OUT/c.o" "$LIB/fdrop.c"
    $CC -c -m68000 -I"$LIB" "$@" -o "$OUT/s.o" "$LIB/fdrop.S"
    $NM --defined-only "$OUT/c.o" "$OUT/s.o" | awk 'NF == 3 { print $3 }' \
        | sed 's/\.constprop.*//; s/\.part.*//; s/\.isra.*//' | sort -u
}

bad=0
names > "$OUT/all.txt"
check() {       # check "what is off" "names that must be gone" -D...
    label=$1; list=$2; shift 2
    for n in $list; do
        grep -qx "$n" "$OUT/all.txt" \
            || { echo "check_switches: $n is not in the full build: the list for $label is stale"; bad=1; }
    done
    names "$@" > "$OUT/off.txt"
    for n in $list; do
        if grep -qx "$n" "$OUT/off.txt"; then
            echo "check_switches: $n is still there with $label off"; bad=1
        fi
    done
    echo "check_switches: $label off: $(echo $list | wc -w) names gone, $(wc -l < "$OUT/off.txt") left"
}

check FDROP_SYSTEMS_1_1_TO_2_0   "$SYS_1_1"  -DFDROP_SYSTEMS_1_1_TO_2_0=0
check FDROP_SYSTEMS_3_3_TO_6_0_8 "$SYS_3_3"  -DFDROP_SYSTEMS_3_3_TO_6_0_8=0
check FDROP_DRAG_MANAGER         "$DRAGMGR"  -DFDROP_DRAG_MANAGER=0
check FDROP_SYSTEMS_2_1_TO_3_2   "$SYS_2_1"  -DFDROP_SYSTEMS_2_1_TO_3_2=0
check FDROP_ROM_64K              "$ROM_64K"  -DFDROP_ROM_64K=0
check FDROP_ROM_PLUS_AND_LATER   "$ROM_PLUS" -DFDROP_ROM_PLUS_AND_LATER=0
check "both sender switches" "$SENDER $SYS_1_1 $SYS_3_3 $ROM_64K $ROM_PLUS" \
    -DFDROP_SYSTEMS_1_1_TO_2_0=0 -DFDROP_SYSTEMS_3_3_TO_6_0_8=0
check "FDROP_SYSTEMS_3_3_TO_6_0_8 and FDROP_ROM_PLUS_AND_LATER" \
    "$ONEPATCH $SYS_3_3 $ROM_PLUS" \
    -DFDROP_SYSTEMS_3_3_TO_6_0_8=0 -DFDROP_ROM_PLUS_AND_LATER=0
check "everything after Finder 1.1g and the 64K ROM" \
    "$ONEPATCH $SYS_3_3 $DRAGMGR $ROM_PLUS $SYS_2_1" \
    -DFDROP_SYSTEMS_2_1_TO_3_2=0 -DFDROP_SYSTEMS_3_3_TO_6_0_8=0 \
    -DFDROP_DRAG_MANAGER=0 -DFDROP_ROM_PLUS_AND_LATER=0
check "all six" \
    "$SENDER $SYS_1_1 $SYS_3_3 $DRAGMGR $ROM_64K $ROM_PLUS $SYS_2_1" \
    -DFDROP_SYSTEMS_1_1_TO_2_0=0 -DFDROP_SYSTEMS_3_3_TO_6_0_8=0 \
    -DFDROP_DRAG_MANAGER=0 -DFDROP_ROM_64K=0 \
    -DFDROP_ROM_PLUS_AND_LATER=0 -DFDROP_SYSTEMS_2_1_TO_3_2=0
[ $bad = 0 ] || { echo "check_switches: FAILED"; exit 1; }
echo "check_switches: every build holds nothing of a switch that is off"
