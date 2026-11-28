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

# getlen PATH -> getcontentlength from a Depth 0 PROPFIND, or "missing"
getlen() { local s; s=$(dav PROPFIND "$1" -H "Depth: 0")
  [ "$s" = 207 ] || { echo missing; return; }
  grep -o 'getcontentlength>[0-9]*<' "$TMP/b" | grep -o '[0-9]*' | head -1; }

check_put_zero_cl() {
  : > "$TMP/z"; local s; s=$(dav PUT /sd/zz_chk_zero_cl.bin -T "$TMP/z")
  [ "$s" = 201 ] || [ "$s" = 200 ] || fail "PUT status $s"
  local n; n=$(getlen /sd/zz_chk_zero_cl.bin); [ "$n" = 0 ] || fail "length [$n]"
  dav DELETE /sd/zz_chk_zero_cl.bin >/dev/null
}

check_put_zero_chunked() {
  dav DELETE /sd/zz_chk_zero_ch.bin >/dev/null
  local s; s=$(printf '' | curl -s -m 30 -A "$UA" -o /dev/null -w "%{http_code}" -H "Transfer-Encoding: chunked" \
    -H "X-Expected-Entity-Length: 0" -T - "$H/sd/zz_chk_zero_ch.bin")
  [ "$s" = 201 ] || fail "PUT status $s"
  local n; n=$(getlen /sd/zz_chk_zero_ch.bin); [ "$n" = 0 ] || fail "length [$n]"
  dav DELETE /sd/zz_chk_zero_ch.bin >/dev/null
}

check_put_roundtrip_1m() {
  mkfile rt.bin 1048576
  local s; s=$(dav PUT /sd/zz_chk_rt.bin -T "$TMP/rt.bin"); case $s in 200|201) ;; *) fail "CL PUT $s";; esac
  curl -s -m 60 -A "$UA" -o "$TMP/rt.back" "$H/sd/zz_chk_rt.bin"; cmp -s "$TMP/rt.bin" "$TMP/rt.back" || fail "CL content differs"
  s=$(cat "$TMP/rt.bin" | curl -s -m 60 -A "$UA" -o /dev/null -w "%{http_code}" -H "Transfer-Encoding: chunked" \
    -H "X-Expected-Entity-Length: 1048576" -T - "$H/sd/zz_chk_rt.bin"); case $s in 200|201) ;; *) fail "chunked PUT $s";; esac
  curl -s -m 60 -A "$UA" -o "$TMP/rt.back" "$H/sd/zz_chk_rt.bin"; cmp -s "$TMP/rt.bin" "$TMP/rt.back" || fail "chunked content differs"
  dav DELETE /sd/zz_chk_rt.bin >/dev/null
}

check_put_abort() {
  mkfile big.bin 20971520
  curl -s -m 120 -A "$UA" -o /dev/null -T "$TMP/big.bin" "$H/sd/zz_chk_abort.bin" & local pid=$!
  sleep 3; kill $pid 2>/dev/null; wait $pid 2>/dev/null
  local t0=$(date +%s); local s; s=$(curl -s -m 5 -o /dev/null -w "%{http_code}" -X OPTIONS "$H/")
  [ "$s" = 200 ] || fail "OPTIONS after abort: $s"
  sleep 3
  local n; n=$(getlen /sd/zz_chk_abort.bin); [ "$n" = missing ] || { fail "partial file left, length $n"; dav DELETE /sd/zz_chk_abort.bin >/dev/null; }
}

check_put_chunked_status_fast() {
  # Chunked must not cost more than 1 s over Content-Length. SD write time
  # varies by ~1 s run to run, so pass if any of 3 attempts is within bounds.
  mkfile cf.bin 1048576
  local a b sa sb try ok=0
  for try in 1 2 3; do
    read sa a < <(curl -s -m 60 -A "$UA" -o /dev/null -w "%{http_code} %{time_total}" -T "$TMP/cf.bin" "$H/sd/zz_chk_cf.bin")
    read sb b < <(cat "$TMP/cf.bin" | curl -s -m 60 -A "$UA" -o /dev/null -w "%{http_code} %{time_total}" \
      -H "Transfer-Encoding: chunked" -H "X-Expected-Entity-Length: 1048576" -T - "$H/sd/zz_chk_cf.bin")
    case $sb in 200|201) ;; *) fail "chunked status $sb"; break;; esac
    awk -v a="$a" -v b="$b" 'BEGIN{exit !(b <= a + 1.0)}' && { ok=1; break; }
  done
  [ $ok = 1 ] || fail "chunked ${b}s vs CL ${a}s (3 tries)"
  dav DELETE /sd/zz_chk_cf.bin >/dev/null
}

check_put_expect_prompt() {
  # The server must answer "Expect: 100-continue" before the body arrives;
  # otherwise the client sits out its whole expect timeout (5 s here).
  mkfile ex.bin 262144
  local s t
  read s t < <(curl -s -m 60 -A "$UA" -o /dev/null -w "%{http_code} %{time_total}" --expect100-timeout 5 \
    -H "Expect: 100-continue" -T "$TMP/ex.bin" "$H/sd/zz_chk_ex.bin")
  case $s in 200|201) ;; *) fail "CL status $s";; esac
  awk -v t="$t" 'BEGIN{exit !(t < 4.0)}' || fail "CL took ${t}s"
  read s t < <(cat "$TMP/ex.bin" | curl -s -m 60 -A "$UA" -o /dev/null -w "%{http_code} %{time_total}" --expect100-timeout 5 \
    -H "Transfer-Encoding: chunked" -H "X-Expected-Entity-Length: 262144" -T - "$H/sd/zz_chk_ex.bin")
  case $s in 200|201) ;; *) fail "chunked status $s";; esac
  awk -v t="$t" 'BEGIN{exit !(t < 4.0)}' || fail "chunked took ${t}s"
  dav DELETE /sd/zz_chk_ex.bin >/dev/null
}

# put_file LOCALNAME REMOTEPATH
put_file() { curl -s -m 120 -A "$UA" -o /dev/null -w "%{http_code}" -T "$TMP/$1" "$H$2"; }

check_get_length() {
  mkfile gl.bin 1048576; put_file gl.bin /sd/zz_chk_gl.bin >/dev/null
  local s; s=$(dav GET /sd/zz_chk_gl.bin)
  [ "$s" = 200 ] || fail "status $s"
  [ "$(hdr Content-Length)" = 1048576 ] || fail "Content-Length [$(hdr Content-Length)]"
  [ -z "$(hdr Transfer-Encoding)" ] || fail "Transfer-Encoding [$(hdr Transfer-Encoding)]"
  cmp -s "$TMP/gl.bin" "$TMP/b" || fail "content differs"
  dav DELETE /sd/zz_chk_gl.bin >/dev/null
}

check_get_zero() {
  : > "$TMP/g0"; put_file g0 /sd/zz_chk_g0.bin >/dev/null
  local s; s=$(dav GET /sd/zz_chk_g0.bin)
  [ "$s" = 200 ] || fail "status $s"
  [ "$(hdr Content-Length)" = 0 ] || fail "Content-Length [$(hdr Content-Length)]"
  [ ! -s "$TMP/b" ] || fail "body not empty"
  dav DELETE /sd/zz_chk_g0.bin >/dev/null
}

check_get_ranges() {
  mkfile gr.bin 1000; put_file gr.bin /sd/zz_chk_gr.bin >/dev/null
  local s
  s=$(dav GET /sd/zz_chk_gr.bin -H "Range: bytes=0-0"); [ "$s" = 206 ] || fail "0-0 status $s"
  [ "$(hdr Content-Range)" = "bytes 0-0/1000" ] || fail "0-0 Content-Range [$(hdr Content-Range)]"
  cmp -s <(head -c 1 "$TMP/gr.bin") "$TMP/b" || fail "0-0 bytes"
  s=$(dav GET /sd/zz_chk_gr.bin -H "Range: bytes=-1"); [ "$s" = 206 ] || fail "-1 status $s"
  cmp -s <(tail -c 1 "$TMP/gr.bin") "$TMP/b" || fail "-1 bytes"
  s=$(dav GET /sd/zz_chk_gr.bin -H "Range: bytes=999-"); [ "$s" = 206 ] || fail "999- status $s"
  cmp -s <(tail -c 1 "$TMP/gr.bin") "$TMP/b" || fail "999- bytes"
  s=$(dav GET /sd/zz_chk_gr.bin -H "Range: bytes=100-299"); [ "$s" = 206 ] || fail "100-299 status $s"
  cmp -s <(tail -c +101 "$TMP/gr.bin" | head -c 200) "$TMP/b" || fail "100-299 bytes"
  s=$(dav GET /sd/zz_chk_gr.bin -H "Range: bytes=1000-"); [ "$s" = 416 ] || fail "1000- status $s"
  [ "$(hdr Content-Range)" = "bytes */1000" ] || fail "416 Content-Range [$(hdr Content-Range)]"
  s=$(dav GET /sd/zz_chk_gr.bin -H "Range: bytes=-0"); [ "$s" = 416 ] || fail "-0 status $s"
  s=$(dav GET /sd/zz_chk_gr.bin -H "Range: bytes=0-1,4-5"); [ "$s" = 200 ] || fail "multi status $s"
  cmp -s "$TMP/gr.bin" "$TMP/b" || fail "multi bytes"
  dav DELETE /sd/zz_chk_gr.bin >/dev/null
}

check_head() {
  mkfile hd.bin 4321; put_file hd.bin /sd/zz_chk_hd.bin >/dev/null
  dav GET /sd/zz_chk_hd.bin >/dev/null; local etag=$(hdr ETag) lm=$(hdr Last-Modified)
  local s; s=$(dav HEAD /sd/zz_chk_hd.bin -I)
  [ "$s" = 200 ] || fail "status $s"
  [ "$(hdr Content-Length)" = 4321 ] || fail "Content-Length [$(hdr Content-Length)]"
  [ "$(hdr Accept-Ranges)" = bytes ] || fail "Accept-Ranges [$(hdr Accept-Ranges)]"
  [ -n "$etag" ] && [ "$(hdr ETag)" = "$etag" ] || fail "ETag [$(hdr ETag)] vs GET [$etag]"
  [ -n "$lm" ] && [ "$(hdr Last-Modified)" = "$lm" ] || fail "Last-Modified differs"
  dav DELETE /sd/zz_chk_hd.bin >/dev/null
}

check_webroot_raw() {
  printf 'A{{DEVICE_HOSTNAME}}B' > "$TMP/tpl.html"; put_file tpl.html /.www/zz_tpl.html >/dev/null
  dav GET /.www/zz_tpl.html >/dev/null
  cmp -s "$TMP/tpl.html" "$TMP/b" || fail "DAV client got [$(cat "$TMP/b")], want raw"
  curl -s -m 30 -A "Mozilla/5.0 (Macintosh)" -o "$TMP/br" "$H/.www/zz_tpl.html"
  grep -q '{{' "$TMP/br" && fail "browser got the raw template [$(cat "$TMP/br")]"
  dav DELETE /.www/zz_tpl.html >/dev/null
}

check_etag_full_length() {
  # ETags are a SHA-1 in hex: always 40 digits, even when the digest has 0x00 bytes.
  local s; s=$(dav PROPFIND /sd/ -H "Depth: 1"); [ "$s" = 207 ] || fail "status $s"
  local bad; bad=$(grep -o 'getetag>[^<]*<' "$TMP/b" | sed 's/getetag>//; s/<$//' | grep -cvE '^[0-9A-F]{40}$')
  [ "$bad" = 0 ] || fail "$bad of $(grep -c getetag "$TMP/b") etags not 40 hex digits"
}

ALL=$(declare -F | awk '{print $3}' | grep '^check_' | sed 's/^check_//')
LIST=${@:-$ALL}
for c in $LIST; do
  CUR=$c; CUR_FAILED=0; "check_$c"
  if [ $CUR_FAILED = 0 ]; then echo "PASS $c"; else FAILS=$((FAILS+1)); fi
done
exit $FAILS
