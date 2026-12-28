#!/bin/bash
# Meatloaf - A Commodore 64/128 multi-device emulator
# https://github.com/idolpx/meatloaf
# Copyright(C) 2026 James Johnston
#
# Meatloaf is free software : you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# Meatloaf is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with Meatloaf. If not, see <http://www.gnu.org/licenses/>.

# WebDAV transfer benchmark against a Meatloaf device.
# Usage: webdav_bench.sh [host] [size...]   (default host meatloaf.local,
#        sizes 0 1024 1048576 20971520). 3 runs per size.
# Prints: <op> <bytes> <http_code> <seconds> <bytes/s> <same|DIFFERENT|->
HOST=${1:-meatloaf.local}; shift
SIZES=${@:-0 1024 1048576 20971520}
H="http://$HOST"
TMP=${TMPDIR:-/tmp}/webdav_bench.$$; mkdir -p "$TMP"
trap 'rm -rf "$TMP"' EXIT
fmt() { awk -v op="$1" -v n="$2" -v s="$3" '{printf "%-11s %9d %s %8.2f %9.0f %s\n", op, n, $1, $2, $3, s}'; }
for n in $SIZES; do
  f="$TMP/src_$n.bin"; head -c "$n" /dev/urandom > "$f"
  for run in 1 2 3; do
    curl -s -m 300 -o /dev/null -w "%{http_code} %{time_total} %{speed_upload}\n" \
      -T "$f" "$H/sd/zz_bench_cl.bin" | fmt PUT-CL "$n" -
    cat "$f" | curl -s -m 300 -o /dev/null -w "%{http_code} %{time_total} %{speed_upload}\n" \
      -H "Transfer-Encoding: chunked" -H "X-Expected-Entity-Length: $n" \
      -T - "$H/sd/zz_bench_ch.bin" | fmt PUT-CHUNK "$n" -
    r=$(curl -s -m 300 -o "$TMP/back.bin" -H "User-Agent: WebDAVFS/3.0.0" \
      -w "%{http_code} %{time_total} %{speed_download}" "$H/sd/zz_bench_cl.bin")
    cmp -s "$f" "$TMP/back.bin" && same=same || same=DIFFERENT
    echo "$r" | fmt GET "$n" "$same"
    curl -s -m 300 -o /dev/null -w "%{http_code} %{time_total} %{speed_upload}\n" \
      -T "$f" "$H/sd/._zzbench.bin" | fmt PUT-DISCARD "$n" -
  done
done
for f in zz_bench_cl.bin zz_bench_ch.bin; do curl -s -m 30 -o /dev/null -X DELETE "$H/sd/$f"; done
