# WebDAV hardware checks

Two scripts drive a running Meatloaf over WebDAV from a development host. They
need `curl`, `python3` and `awk`, and nothing on the device beyond the firmware.
Both use the device's `/sd` (and, for one move check, flash `/`) and clean up
after themselves; every file they create starts with `zz_`.

## `webdav_check.sh` — behaviour

```
./test/hardware/webdav_check.sh [host] [check...]
```

Runs every `check_<name>` function (or only the ones named) and prints
`PASS <name>` / `FAIL <name>: <detail>`. The exit status is the number of
failed checks, so it can gate a script. Default host `meatloaf.local`.

What the checks cover, by group:

| group | checks |
|---|---|
| uploads | `put_zero_cl`, `put_zero_chunked`, `put_roundtrip_1m`, `put_abort`, `put_chunked_status_fast`, `put_chunked_answer`, `put_expect_prompt`, `put_no_parent`, `put_on_collection` |
| downloads | `get_length`, `get_zero`, `get_ranges`, `head`, `webroot_raw`, `etag_full_length` |
| listings | `propfind_infinity`, `propfind_collection_href`, `propfind_props`, `propfind_speed`, `missing_fast`, `names` |
| locking | `lock_create`, `lock_put`, `lock_conflict`, `lock_refresh`, `unlock_unknown`, `lockdiscovery`, `lock_token_header_not_a_pass`, `delete_drops_member_locks`, `move_drops_source_lock` |
| other methods | `move_same_fs`, `move_dir`, `move_cross_fs`, `delete_status`, `proppatch_props`, `options` |
| concurrency | `concurrent_listing` (a listing must answer during a 4 MB GET and PUT) |

The timing checks (`propfind_speed`, `missing_fast`, `put_chunked_status_fast`,
`concurrent_listing`, `move_same_fs`) assume a strong WiFi link. Check
`ifconfig` on the device console first: `RSSI` should be better than about
-60 dBm. A board on a distant mesh node fails them for reasons that have
nothing to do with the firmware.

To add a check, write a `check_<name>` function before the `ALL=` line. Use
`dav METHOD PATH [curl args]` (status on stdout, headers in `$TMP/h`, body in
`$TMP/b`), `hdr NAME`, `put_file`, `getlen` and `fail "detail"`. Note that
`lock PATH` sets `$LS` and `$TOK` and must not be called inside `$(...)`.

## `webdav_bench.sh` — throughput

```
./test/hardware/webdav_bench.sh [host] [size...]
```

Three runs per size (default 0, 1 KB, 1 MB, 20 MB) of: PUT with
Content-Length, PUT chunked the way Finder sends it, GET compared byte for
byte, and a PUT to a `._` name, which the server reads and discards — the
network-only rate, with the SD card out of the path.

## litmus

The standard WebDAV compliance suite. Build it from a release tarball
(`https://notroj.github.io/litmus/litmus-0.18.tar.gz`), `./configure && make`,
then run each suite from the build directory against a scratch folder:

```
curl -X MKCOL http://meatloaf.local/sd/zz_litmus
for t in basic copymove props locks http; do ./$t http://meatloaf.local/sd/zz_litmus/; done
```

(`./litmus` looks for the suites in the install prefix; `TESTROOT=$PWD ./litmus URL`
works too, but stops after the first suite with a failure.) Expected on
2026-11-28: basic 15/16, copymove 13/13, locks 40/40, http 4/4, props 25/33.
The eight `props` failures are deliberate: they need dead-property storage, which
is not implemented. `put_location` in basic failed because it PUTs a name
containing `#`, which the server refused then and stores now.

## Finder

`mount_webdav -S http://meatloaf.local/ <dir>` mounts with the same client
Finder uses (webdavfs), so `cp`, `cp -R`, `mv`, `rm -rf` and `ditto` through
that directory exercise Finder's request pattern without the GUI.
