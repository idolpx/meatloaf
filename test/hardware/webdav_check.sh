#!/bin/bash
# WebDAV behaviour checks against a Meatloaf device.
# Usage: webdav_check.sh [host] [check...]   Exit status = number of failures.
# Each check is a function check_<name>; it prints nothing on success and
# calls fail "<detail>" on failure.
HOST=${1:-meatloaf.local}; shift
H="http://$HOST"
UA="WebDAVFS/3.0.0 (03008000) Darwin/22.6.0"
TMP=${TMPDIR:-/tmp}/webdav_check.$$; mkdir -p "$TMP"
trap 'rm -rf "$TMP"' EXIT
FAILS=0; CUR=""; CUR_FAILED=0
fail() { echo "FAIL $CUR: $*"; CUR_FAILED=1; }
# dav METHOD PATH [curl args...] -> writes $TMP/h (headers) $TMP/b (body), echoes status
dav() { local m=$1 p=$2; shift 2
  curl -s -m 120 -A "$UA" -X "$m" -D "$TMP/h" -o "$TMP/b" -w "%{http_code}" "$@" "$H$p"; }
hdr() { grep -i "^$1:" "$TMP/h" | head -1 | cut -d: -f2- | tr -d '\r' | sed 's/^ *//'; }
mkfile() { head -c "$2" /dev/urandom > "$TMP/$1"; }

check_options() {
  local s; s=$(dav OPTIONS /)
  [ "$s" = 200 ] || fail "status $s"
  hdr DAV | grep -q 1 && hdr DAV | grep -q 2 || fail "DAV header [$(hdr DAV)]"
}

ALL=$(declare -F | awk '{print $3}' | grep '^check_' | sed 's/^check_//')
LIST=${@:-$ALL}
for c in $LIST; do
  CUR=$c; CUR_FAILED=0; "check_$c"
  if [ $CUR_FAILED = 0 ]; then echo "PASS $c"; else FAILS=$((FAILS+1)); fi
done
exit $FAILS
