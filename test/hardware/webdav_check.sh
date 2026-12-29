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
  # The upload runs on the webdav_io worker, so the server may still be
  # draining what was in flight; give it up to 10 s to notice and clean up.
  local n i; for i in $(seq 1 20); do n=$(getlen /sd/zz_chk_abort.bin); [ "$n" = missing ] && break; sleep 0.5; done
  [ "$n" = missing ] || { fail "partial file left, length $n"; dav DELETE /sd/zz_chk_abort.bin >/dev/null; }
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

check_put_chunked_answer() {
  # Finder's uploads are answered before the end of their framing is read. The
  # answer must arrive, and the connection stay usable, whether the client
  # sends that end at once or only after the answer.
  python3 - "$HOST" <<'PY' || fail "answer lost or connection closed after a chunked PUT"
import socket, sys
host = sys.argv[1]
bad = []
for size in (1000, 131072):                        # served by httpd and by the worker
    for wait in (False, True):
        for attempt in range(8):
            s = socket.create_connection((host, 80), timeout=30)
            s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            got = []
            try:
                f = s.makefile("rb")
                def status():
                    got.append(int(f.readline().split()[1]))
                    while f.readline().strip():
                        pass
                s.sendall(("PUT /sd/zz_chk_ca.bin HTTP/1.1\r\nHost: x\r\nUser-Agent: WebDAVFS/3\r\n"
                           "Transfer-Encoding: chunked\r\nX-Expected-Entity-Length: %d\r\n\r\n" % size).encode())
                for at in range(0, size, 16384):
                    n = min(16384, size - at)
                    s.sendall((b"" if at == 0 else b"\r\n") + b"%x\r\n" % n + b"x" * n)
                if wait:
                    status()
                s.sendall(b"\r\n0\r\n\r\n")
                if not wait:
                    status()
                s.sendall(b"HEAD /sd/zz_chk_ca.bin HTTP/1.1\r\nHost: x\r\nUser-Agent: WebDAVFS/3\r\n\r\n")
                status()
            except (OSError, IndexError, ValueError):
                pass
            s.close()
            if len(got) != 2 or got[0] not in (200, 201) or got[1] != 200:
                bad.append((size, wait, got))
print("bad", bad, file=sys.stderr)
sys.exit(1 if bad else 0)
PY
  dav DELETE /sd/zz_chk_ca.bin >/dev/null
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

check_propfind_infinity() {
  local s; s=$(dav PROPFIND /sd/ -H "Depth: infinity")
  [ "$s" = 403 ] || fail "status $s"
  grep -q 'propfind-finite-depth' "$TMP/b" || fail "no propfind-finite-depth in body"
}

check_propfind_collection_href() {
  local s; s=$(dav PROPFIND /sd/ -H "Depth: 1"); [ "$s" = 207 ] || fail "status $s"
  local first; first=$(grep -o '<D:href>[^<]*</D:href>' "$TMP/b" | head -1 | sed 's/<[^>]*>//g')
  [ "$first" = "/sd/" ] || fail "first href [$first]"
  # every collection response's href ends in /
  python3 - "$TMP/b" <<'PY' || fail "a collection href lacks trailing /"
import re,sys
x=open(sys.argv[1]).read()
for r in re.findall(r'<D:response>(.*?)</D:response>', x, re.S):
    if '<D:collection/>' in r:
        h=re.search(r'<D:href>([^<]*)</D:href>', r).group(1)
        if not h.endswith('/'): sys.exit(1)
PY
}

check_propfind_props() {
  printf 'x' > "$TMP/pp.txt"; put_file pp.txt /sd/zz_chk_pp.txt >/dev/null
  local s; s=$(dav PROPFIND /sd/zz_chk_pp.txt -H "Depth: 0"); [ "$s" = 207 ] || fail "file status $s"
  for p in displayname supportedlock lockdiscovery; do grep -q "D:$p" "$TMP/b" || fail "missing $p"; done
  grep -qE 'creationdate>[0-9]{4}-[0-9]{2}-[0-9]{2}T[0-9]{2}:[0-9]{2}:[0-9]{2}Z<' "$TMP/b" || fail "creationdate not ISO 8601"
  grep -q 'displayname>zz_chk_pp.txt<' "$TMP/b" || fail "displayname wrong"
  s=$(dav PROPFIND /sd/ -H "Depth: 0"); [ "$s" = 207 ] || fail "dir status $s"
  local q; q=$(grep -o 'quota-available-bytes>[0-9]*<' "$TMP/b" | grep -o '[0-9]*')
  [ -n "$q" ] && [ "$q" -gt 0 ] || fail "quota-available-bytes [$q]"
  dav DELETE /sd/zz_chk_pp.txt >/dev/null
}

check_names() {
  # '?' cannot be stored (MFile reads it as a query, FAT forbids it) and must
  # be refused rather than silently truncated.
  local s; printf 'h' > "$TMP/hx"
  s=$(put_file hx "/sd/zz%20h%3Fx.txt"); [ "$s" = 403 ] || fail "PUT with ? answered $s, want 403"
  local name='zz a#b+c%é┴.txt'
  local enc; enc=$(python3 -c 'import sys,urllib.parse;print(urllib.parse.quote(sys.argv[1]))' "$name")
  printf 'named' > "$TMP/nm"; s=$(put_file nm "/sd/$enc"); case $s in 200|201) ;; *) fail "PUT $s";; esac
  s=$(dav PROPFIND /sd/ -H "Depth: 1"); [ "$s" = 207 ] || fail "PROPFIND $s"
  python3 - "$TMP/b" "$name" <<'PY' || fail "no href decodes to [$name]"
import re,sys,urllib.parse
x=open(sys.argv[1]).read()
names=[urllib.parse.unquote(h).rstrip('/').rsplit('/',1)[-1] for h in re.findall(r'<D:href>([^<]*)</D:href>',x)]
sys.exit(0 if sys.argv[2] in names else 1)
PY
  curl -s -m 30 -A "$UA" -o "$TMP/nmb" "$H/sd/$enc"; cmp -s "$TMP/nm" "$TMP/nmb" || fail "GET content"
  # Finder sends + unencoded: it must still mean +, not space
  s=$(put_file nm "/sd/zz_p+q.txt"); case $s in 200|201) ;; *) fail "PUT plus $s";; esac
  s=$(dav PROPFIND "/sd/zz_p%2Bq.txt" -H "Depth: 0"); [ "$s" = 207 ] || fail "plus name stored as something else ($s)"
  dav DELETE "/sd/zz_p%2Bq.txt" >/dev/null; dav DELETE "/sd/zz_p+q.txt" >/dev/null
  s=$(dav DELETE "/sd/$enc"); case $s in 200|204) ;; *) fail "DELETE $s";; esac
}

check_propfind_speed() {
  # The first listing after idle reads cold SD/FAT caches; time a warm one.
  curl -s -m 30 -A "$UA" -o /dev/null -X PROPFIND -H "Depth: 1" "$H/sd/"
  local t; t=$(curl -s -m 30 -A "$UA" -o "$TMP/b" -w "%{time_total}" -X PROPFIND -H "Depth: 1" "$H/sd/")
  local n; n=$(grep -c '<D:response>' "$TMP/b")
  [ "$n" -ge 30 ] || fail "only $n entries"
  awk -v t="$t" 'BEGIN{exit !(t < 1.0)}' || fail "Depth 1 /sd/ ($n entries) took ${t}s"
}

LOCKBODY='<?xml version="1.0" encoding="utf-8"?><D:lockinfo xmlns:D="DAV:"><D:lockscope><D:exclusive/></D:lockscope><D:locktype><D:write/></D:locktype><D:owner><D:href>check</D:href></D:owner></D:lockinfo>'
# lock PATH -> sets LS (status) and TOK (token); not for use in $(...)
lock() { LS=$(dav LOCK "$1" -H "Content-Type: application/xml" -H "Timeout: Second-60" --data "$LOCKBODY")
  TOK=$(hdr Lock-Token | tr -d '<>'); }
unlock() { dav UNLOCK "$1" -H "Lock-Token: <$2>"; }

check_lock_create() {
  dav DELETE /sd/zz_chk_lk1.txt >/dev/null; dav DELETE /sd/zz_chk_lk2.txt >/dev/null
  local s; lock /sd/zz_chk_lk1.txt; s=$LS; [ "$s" = 201 ] || fail "LOCK missing file: $s"
  local t1=$TOK; [ -n "$t1" ] || fail "no Lock-Token"
  [ "$(getlen /sd/zz_chk_lk1.txt)" = 0 ] || fail "locked file not created empty"
  lock /sd/zz_chk_lk2.txt; s=$LS; local t2=$TOK
  [ -n "$t2" ] && [ "$t1" != "$t2" ] || fail "tokens not unique [$t1] [$t2]"
  unlock /sd/zz_chk_lk1.txt "$t1" >/dev/null; unlock /sd/zz_chk_lk2.txt "$t2" >/dev/null
  dav DELETE /sd/zz_chk_lk1.txt >/dev/null; dav DELETE /sd/zz_chk_lk2.txt >/dev/null
}

check_lock_put() {
  printf 'locked' > "$TMP/lk"
  local s; lock /sd/zz_chk_lkp.txt; s=$LS; case $s in 200|201) ;; *) fail "LOCK $s";; esac
  local t=$TOK
  s=$(put_file lk /sd/zz_chk_lkp.txt); [ "$s" = 423 ] || fail "PUT without token: $s, want 423"
  s=$(curl -s -m 30 -A "$UA" -o /dev/null -w "%{http_code}" -H "If: (<$t>)" -T "$TMP/lk" "$H/sd/zz_chk_lkp.txt")
  case $s in 200|201|204) ;; *) fail "PUT with token: $s";; esac
  s=$(dav DELETE /sd/zz_chk_lkp.txt); [ "$s" = 423 ] || fail "DELETE without token: $s, want 423"
  s=$(unlock /sd/zz_chk_lkp.txt "$t"); [ "$s" = 204 ] || fail "UNLOCK $s"
  s=$(put_file lk /sd/zz_chk_lkp.txt); case $s in 200|201|204) ;; *) fail "PUT after unlock: $s";; esac
  dav DELETE /sd/zz_chk_lkp.txt >/dev/null
}

check_lock_conflict() {
  local s; lock /sd/zz_chk_lkc.txt; s=$LS; local t=$TOK
  lock /sd/zz_chk_lkc.txt; s=$LS; [ "$s" = 423 ] || fail "second LOCK: $s, want 423"
  unlock /sd/zz_chk_lkc.txt "$t" >/dev/null; dav DELETE /sd/zz_chk_lkc.txt >/dev/null
}

check_lock_refresh() {
  local s; lock /sd/zz_chk_lkr.txt; s=$LS; local t=$TOK
  s=$(dav LOCK /sd/zz_chk_lkr.txt -H "If: (<$t>)" -H "Timeout: Second-120")
  [ "$s" = 200 ] || fail "refresh: $s"
  grep -q "$t" "$TMP/b" || fail "refresh body lacks token"
  grep -q "Second-120" "$TMP/b" || fail "refresh timeout not echoed"
  unlock /sd/zz_chk_lkr.txt "$t" >/dev/null; dav DELETE /sd/zz_chk_lkr.txt >/dev/null
}

check_unlock_unknown() {
  printf 'u' > "$TMP/uu"; put_file uu /sd/zz_chk_uu.txt >/dev/null
  local s; s=$(unlock /sd/zz_chk_uu.txt "opaquelocktoken:00000000-0000-4000-8000-000000000000")
  [ "$s" = 409 ] || fail "UNLOCK unknown: $s, want 409"
  dav DELETE /sd/zz_chk_uu.txt >/dev/null
}

check_lockdiscovery() {
  local s; lock /sd/zz_chk_lkd.txt; s=$LS; local t=$TOK
  s=$(dav PROPFIND /sd/zz_chk_lkd.txt -H "Depth: 0"); [ "$s" = 207 ] || fail "PROPFIND $s"
  grep -q "$t" "$TMP/b" || fail "lockdiscovery lacks the token"
  unlock /sd/zz_chk_lkd.txt "$t" >/dev/null; dav DELETE /sd/zz_chk_lkd.txt >/dev/null
}

# move SRC DST -> status (Destination as an absolute URL, as clients send it)
move() { dav MOVE "$1" -H "Destination: $H$2" -H "Overwrite: T"; }
rmrf() { dav DELETE "$1" -H "Depth: infinity" >/dev/null; }

check_move_same_fs() {
  rmrf /sd/zz_mva; rmrf /sd/zz_mvb; dav MKCOL /sd/zz_mva >/dev/null; dav MKCOL /sd/zz_mvb >/dev/null
  mkfile mv.bin 4194304; put_file mv.bin /sd/zz_mva/big.bin >/dev/null
  local s t; read s t < <(curl -s -m 60 -A "$UA" -o /dev/null -w "%{http_code} %{time_total}" -X MOVE \
    -H "Destination: $H/sd/zz_mvb/big.bin" "$H/sd/zz_mva/big.bin")
  [ "$s" = 201 ] || fail "status $s"
  awk -v t="$t" 'BEGIN{exit !(t < 1.0)}' || fail "4 MB move within /sd took ${t}s (copied, not renamed?)"
  [ "$(getlen /sd/zz_mva/big.bin)" = missing ] || fail "source still there"
  [ "$(getlen /sd/zz_mvb/big.bin)" = 4194304 ] || fail "destination length wrong"
  rmrf /sd/zz_mva; rmrf /sd/zz_mvb
}

check_move_dir() {
  rmrf /sd/zz_mvd; rmrf /sd/zz_mvd2; dav MKCOL /sd/zz_mvd >/dev/null
  printf 'f' > "$TMP/f1"; local i; for i in $(seq 1 20); do put_file f1 /sd/zz_mvd/f$i.txt >/dev/null; done
  local s; s=$(move /sd/zz_mvd /sd/zz_mvd2); [ "$s" = 201 ] || fail "status $s"
  s=$(dav PROPFIND /sd/zz_mvd2/ -H "Depth: 1"); local n; n=$(grep -c '<D:response>' "$TMP/b")
  [ "$n" = 21 ] || fail "moved folder has $n responses, want 21"
  rmrf /sd/zz_mvd2
}

check_move_cross_fs() {
  mkfile cx.bin 10240; put_file cx.bin /zz_chk_cx.bin >/dev/null
  local s; s=$(move /zz_chk_cx.bin /sd/zz_chk_cx.bin); [ "$s" = 201 ] || fail "status $s"
  curl -s -m 30 -A "$UA" -o "$TMP/cx.back" "$H/sd/zz_chk_cx.bin"; cmp -s "$TMP/cx.bin" "$TMP/cx.back" || fail "content differs"
  [ "$(getlen /zz_chk_cx.bin)" = missing ] || fail "source still on flash"
  dav DELETE /sd/zz_chk_cx.bin >/dev/null; dav DELETE /zz_chk_cx.bin >/dev/null
}

check_rename_case() {
  # FAT finds a file under any case, so the new name "exists": it must be
  # renamed, not deleted as the destination of the move.
  printf 'case' > "$TMP/cs"; dav DELETE /sd/zz_chk_case.txt >/dev/null; put_file cs /sd/zz_chk_case.txt >/dev/null
  local s; s=$(move /sd/zz_chk_case.txt /sd/ZZ_Chk_Case.txt); [ "$s" = 201 ] || fail "status $s"
  dav PROPFIND /sd/ -H "Depth: 1" >/dev/null; grep -q 'ZZ_Chk_Case.txt' "$TMP/b" || fail "new name not listed"
  [ "$(getlen /sd/ZZ_Chk_Case.txt)" = 4 ] || fail "file lost"
  dav DELETE /sd/ZZ_Chk_Case.txt >/dev/null
}

check_copy_move_keep_files() {
  # Requests that must be refused without deleting anything.
  printf 'keep' > "$TMP/kp"; rmrf /sd/zz_kp; dav MKCOL /sd/zz_kp >/dev/null
  put_file kp /sd/zz_kp/a.txt >/dev/null
  local m s
  for m in COPY MOVE; do
    s=$(dav $m /sd/zz_kp/none.txt -H "Destination: $H/sd/zz_kp/a.txt"); [ "$s" = 404 ] || fail "$m of a missing file: $s, want 404"
    s=$(dav $m /sd/zz_kp/a.txt -H "Destination: $H/sd/zz_kp/a.txt"); [ "$s" = 403 ] || fail "$m onto itself: $s, want 403"
    s=$(dav $m /sd/zz_kp/a.txt -H "Destination: $H/sd/zz_kp"); [ "$s" = 403 ] || fail "$m onto its own folder: $s, want 403"
    s=$(dav $m /sd/zz_kp -H "Destination: $H/sd/zz_kp/in"); [ "$s" = 403 ] || fail "$m of a folder into itself: $s, want 403"
    [ "$(getlen /sd/zz_kp/a.txt)" = 4 ] || fail "file lost by $m"
  done
  rmrf /sd/zz_kp
}

check_delete_status() {
  printf 'd' > "$TMP/dd"; put_file dd /sd/zz_chk_dd.txt >/dev/null
  local s; s=$(dav DELETE /sd/zz_chk_dd.txt); [ "$s" = 204 ] || fail "DELETE existing: $s, want 204"
  s=$(dav DELETE /sd/zz_chk_dd.txt); [ "$s" = 404 ] || fail "DELETE missing: $s, want 404"
}

check_proppatch_props() {
  printf 'p' > "$TMP/ppp"; put_file ppp /sd/zz_chk_ppp.txt >/dev/null
  local body='<?xml version="1.0" encoding="utf-8"?><D:propertyupdate xmlns:D="DAV:" xmlns:Z="urn:schemas-microsoft-com:"><D:set><D:prop><Z:Win32LastModifiedTime>Sat, 28 Nov 2026 13:00:00 GMT</Z:Win32LastModifiedTime><Z:Win32FileAttributes>00000020</Z:Win32FileAttributes></D:prop></D:set></D:propertyupdate>'
  local s; s=$(dav PROPPATCH /sd/zz_chk_ppp.txt -H "Content-Type: application/xml" --data "$body")
  [ "$s" = 207 ] || fail "status $s"
  grep -q 'Win32LastModifiedTime' "$TMP/b" || fail "response does not name Win32LastModifiedTime"
  grep -q 'Win32FileAttributes' "$TMP/b" || fail "response does not name Win32FileAttributes"
  grep -q 'HTTP/1.1 200 OK' "$TMP/b" || fail "no 200 propstat"
  dav DELETE /sd/zz_chk_ppp.txt >/dev/null
}

check_concurrent_listing() {
  # A listing must not wait for a big transfer to finish (one httpd task).
  mkfile cc.bin 4194304; put_file cc.bin /sd/zz_chk_cc.bin >/dev/null
  local op t pid
  for op in get put; do
    if [ $op = get ]; then
      curl -s -m 120 -A "$UA" -o /dev/null "$H/sd/zz_chk_cc.bin" & pid=$!
    else
      curl -s -m 120 -A "$UA" -o /dev/null -T "$TMP/cc.bin" "$H/sd/zz_chk_cc2.bin" & pid=$!
    fi
    sleep 1.5
    kill -0 $pid 2>/dev/null || fail "$op finished before the listing was tried (test inconclusive)"
    t=$(curl -s -m 120 -A "$UA" -o /dev/null -w "%{time_total}" -X PROPFIND -H "Depth: 1" "$H/sd/")
    awk -v t="$t" 'BEGIN{exit !(t < 3.0)}' || fail "listing during a 4 MB $op took ${t}s"
    wait $pid
  done
  dav DELETE /sd/zz_chk_cc.bin >/dev/null; dav DELETE /sd/zz_chk_cc2.bin >/dev/null
}

check_put_no_parent() {
  rmrf /sd/zz_chk_np
  printf 'x' > "$TMP/np"; local s; s=$(put_file np /sd/zz_chk_np/missing/f.txt)
  [ "$s" = 409 ] || fail "PUT into a missing folder: $s, want 409"
  [ "$(getlen /sd/zz_chk_np)" = missing ] || { fail "PUT created the missing folder"; rmrf /sd/zz_chk_np; }
}

check_missing_fast() {
  # Finder asks about missing paths around every PUT and DELETE.
  local t i worst=0
  for i in 1 2 3; do
    t=$(curl -s -m 30 -A "$UA" -o /dev/null -w "%{time_total}" -X PROPFIND -H "Depth: 0" "$H/sd/zz_chk_missing_$i.prg")
    awk -v t="$t" 'BEGIN{exit !(t < 0.12)}' || worst=$t
  done
  [ "$worst" = 0 ] || fail "PROPFIND of a missing file took ${worst}s"
}

check_get_plus() {
  # Finder and Explorer send '+' unencoded; on a GET it must still mean '+'.
  printf 'plus' > "$TMP/pl"; put_file pl "/sd/zz_p%2Bg.txt" >/dev/null
  local s; s=$(dav GET "/sd/zz_p+g.txt"); [ "$s" = 200 ] || fail "GET with raw + : $s"
  cmp -s "$TMP/pl" "$TMP/b" || fail "GET with raw + returned other content"
  dav DELETE "/sd/zz_p%2Bg.txt" >/dev/null
}

check_refused_put_body() {
  # An upload refused before its body is read must not leave the body on the
  # connection to be parsed as requests (offloaded PUTs, > 64 KB). It is a race,
  # so try it several times and look at the folder the body asks to delete.
  # '?' in a name is refused; '#' is stored.
  dav MKCOL /sd/zz_chk_refused >/dev/null
  python3 - "$HOST" <<'PY' || fail "body of a refused PUT was parsed as a request"
import socket, sys
host = sys.argv[1]
body = b"DELETE /sd/zz_chk_refused HTTP/1.1\r\n\r\n" * 4000   # ~150 KB of request-like text
bad = []
for attempt in range(20):
    s = socket.create_connection((host, 80), timeout=20)
    data = b""
    try:
        s.sendall(("PUT /sd/zz%3Frefused.bin HTTP/1.1\r\nHost: x\r\nUser-Agent: WebDAVFS/3\r\n"
                   "Content-Length: " + str(len(body)) + "\r\n\r\n").encode() + body)
    except OSError:
        pass                                       # server closed: fine
    try:
        while True:
            d = s.recv(4096)
            if not d:
                break
            data += d
    except OSError:
        pass
    s.close()
    statuses = [l.split(b" ")[1] for l in data.split(b"\r\n") if l.startswith(b"HTTP/1.1 ")]
    if [x for x in statuses if x != b"403"]:
        bad.append(statuses)
print("bad", bad, file=sys.stderr)
sys.exit(1 if bad else 0)
PY
  local s; s=$(dav PROPFIND /sd/zz_chk_refused -H "Depth: 0")
  [ "$s" = 207 ] || fail "folder named in the refused body: $s, want 207"
  dav DELETE /sd/zz_chk_refused >/dev/null
}

check_lock_token_header_not_a_pass() {
  # Only If submits a token on a write; Lock-Token on a PUT means nothing.
  printf 'x' > "$TMP/lk"
  local s; lock /sd/zz_chk_lkh.txt; local t=$TOK
  s=$(curl -s -m 30 -A "$UA" -o /dev/null -w "%{http_code}" -H "Lock-Token: <$t>" -T "$TMP/lk" "$H/sd/zz_chk_lkh.txt")
  [ "$s" = 423 ] || fail "PUT with Lock-Token only: $s, want 423"
  unlock /sd/zz_chk_lkh.txt "$t" >/dev/null; dav DELETE /sd/zz_chk_lkh.txt >/dev/null
}

check_delete_drops_member_locks() {
  printf 'x' > "$TMP/lk"
  dav DELETE /sd/zz_chk_dl >/dev/null; dav MKCOL /sd/zz_chk_dl >/dev/null
  put_file lk /sd/zz_chk_dl/f >/dev/null
  local s; lock /sd/zz_chk_dl/f; local t=$TOK
  s=$(dav DELETE /sd/zz_chk_dl); [ "$s" = 423 ] || fail "DELETE of a folder with a locked file: $s, want 423"
  s=$(dav DELETE /sd/zz_chk_dl -H "If: <$H/sd/zz_chk_dl/f> (<$t>)")
  [ "$s" = 204 ] || fail "the same with its token: $s, want 204"
  dav MKCOL /sd/zz_chk_dl >/dev/null
  s=$(put_file lk /sd/zz_chk_dl/f); [ "$s" = 201 ] || fail "PUT after folder delete: $s, want 201 (stale lock)"
  dav DELETE /sd/zz_chk_dl >/dev/null
}

check_move_drops_source_lock() {
  printf 'x' > "$TMP/lk"
  dav DELETE /sd/zz_chk_ms.txt >/dev/null; dav DELETE /sd/zz_chk_md.txt >/dev/null
  put_file lk /sd/zz_chk_ms.txt >/dev/null
  local s; lock /sd/zz_chk_ms.txt; local t=$TOK
  s=$(dav MOVE /sd/zz_chk_ms.txt -H "Destination: $H/sd/zz_chk_md.txt" -H "If: (<$t>)")
  [ "$s" = 201 ] || fail "MOVE $s"
  s=$(put_file lk /sd/zz_chk_ms.txt); [ "$s" = 201 ] || fail "PUT to moved-away name: $s, want 201 (stale lock)"
  dav DELETE /sd/zz_chk_ms.txt >/dev/null; dav DELETE /sd/zz_chk_md.txt >/dev/null
}

check_lock_destination() {
  # The token belongs to the destination, so the list is tagged with it.
  printf 'x' > "$TMP/lk"
  put_file lk /sd/zz_chk_ls.txt >/dev/null
  local s; lock /sd/zz_chk_ld.txt; local t=$TOK
  s=$(dav COPY /sd/zz_chk_ls.txt -H "Destination: $H/sd/zz_chk_ld.txt")
  [ "$s" = 423 ] || fail "COPY onto a locked file: $s, want 423"
  s=$(dav COPY /sd/zz_chk_ls.txt -H "Destination: $H/sd/zz_chk_ld.txt" -H "If: <$H/sd/zz_chk_ld.txt> (<$t>)")
  [ "$s" = 204 ] || fail "COPY with its token: $s, want 204"
  s=$(dav MOVE /sd/zz_chk_ls.txt -H "Destination: $H/sd/zz_chk_ld.txt" -H "If: <$H/sd/zz_chk_ld.txt> (<$t>)")
  [ "$s" = 204 ] || fail "MOVE with its token: $s, want 204"
  unlock /sd/zz_chk_ld.txt "$t" >/dev/null; dav DELETE /sd/zz_chk_ld.txt >/dev/null
}

check_lock_other_case() {
  # FAT finds the same file in any case, so its lock holds in any case.
  printf 'x' > "$TMP/lk"
  local s; lock /sd/zz_chk_lkx.txt; local t=$TOK
  s=$(put_file lk /sd/ZZ_CHK_LKX.TXT); [ "$s" = 423 ] || fail "PUT in another case: $s, want 423"
  unlock /sd/zz_chk_lkx.txt "$t" >/dev/null; dav DELETE /sd/zz_chk_lkx.txt >/dev/null
}

check_put_on_collection() {
  printf 'x' > "$TMP/lk"
  dav MKCOL /sd/zz_chk_pc >/dev/null
  local s; s=$(put_file lk /sd/zz_chk_pc); [ "$s" = 405 ] || fail "PUT on a folder: $s, want 405"
  dav DELETE /sd/zz_chk_pc >/dev/null
}

ALL=$(declare -F | awk '{print $3}' | grep '^check_' | sed 's/^check_//')
LIST=${@:-$ALL}
for c in $LIST; do
  CUR=$c; CUR_FAILED=0; "check_$c"
  if [ $CUR_FAILED = 0 ]; then echo "PASS $c"; else FAILS=$((FAILS+1)); fi
done
exit $FAILS
