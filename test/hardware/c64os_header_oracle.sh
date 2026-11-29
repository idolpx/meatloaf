#!/bin/sh
# VICE oracle for CMD native subdirectory listing headers.
# Usage: c64os_header_oracle.sh <image.dhd> [partition] [dir ...]
# Selects the partition, then for each '/'-separated dir path lists it and
# prints c1541's header line (the 0 "name" id line) - what VICE shows for a
# directory listing inside a CMD native partition.
img=$1; part=${2:-1}; shift 2 2>/dev/null
[ $# -eq 0 ] && set -- "" os os/settings
C1541=${C1541:-c1541}
for d in "$@"; do
    cmds="-attach $img -@ cp$part"
    old_ifs=$IFS; IFS=/
    for c in $d; do cmds="$cmds -@ cd/$c/"; done
    IFS=$old_ifs
    printf '%-14s ' "[${d:-root}]"
    # shellcheck disable=SC2086
    $C1541 $cmds -dir 2>&1 | grep -E '^0 +"' | head -1
done
