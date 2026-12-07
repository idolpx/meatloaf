<?php
// Meatloaf - A Commodore 64/128 multi-device emulator
// https://github.com/idolpx/meatloaf
// Copyright(C) 2026 James Johnston
//
// Meatloaf is free software : you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// Meatloaf is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with Meatloaf. If not, see <http://www.gnu.org/licenses/>.

// Turns a YouTube link into a media URL a cast receiver can play itself (AirPlay, Sonos, ...).
//
//   youtube.php?url=<youtube link or video id>          the stream URL, as text/plain
//   youtube.php?url=<youtube link or video id>&proxy=1  the video itself, relayed through this server
//
// A googlevideo URL is signed for the IP address that asked for it, so the plain form only plays on
// a receiver behind the same address as this server. Give a receiver anywhere else the proxy form:
// it re-requests the stream from here and passes Range through, so seeking works.
//
// The format is a single file with both audio and video in H.264/AAC mp4, the one thing every
// receiver here decodes. YouTube keeps only low resolutions in that form (often 360p, format 18).

define('YTDLP', getenv('YTDLP') ?: 'yt-dlp');          // or its full path
// yt-dlp needs a JavaScript runtime (deno by default) or YouTube hides the format used here;
// with node instead, set YTDLP_ARGS to "--js-runtimes node".
define('YTDLP_ARGS', getenv('YTDLP_ARGS') ?: '');
const FORMAT    = 'best[ext=mp4][vcodec^=avc1][acodec!=none]/18';
const CACHE_TTL = 3600; // never past the URL's own expire= time

function fail(int $code, string $message): void
{
    http_response_code($code);
    header('Content-Type: text/plain; charset=utf-8');
    echo $message, "\n";
    exit;
}

// The 11-character video id of a YouTube link, or null. Only YouTube is accepted, so this cannot
// be used to make yt-dlp fetch arbitrary URLs.
function videoId(string $link): ?string
{
    $link = trim($link);
    if (preg_match('/^[A-Za-z0-9_-]{11}$/', $link)) return $link;
    if (!preg_match('#^(?:https?://)?([^/?\#]+)(/[^?\#]*)?(?:\?([^\#]*))?#i', $link, $m)) return null;
    $host = strtolower(preg_replace('/^(www|m|music)\./i', '', $m[1]));
    $path = $m[2] ?? '';
    parse_str($m[3] ?? '', $query);
    $id = null;
    if ($host === 'youtu.be') {
        $id = ltrim($path, '/');
    } elseif ($host === 'youtube.com' || $host === 'youtube-nocookie.com') {
        if ($path === '/watch') {
            $id = $query['v'] ?? null;
        } elseif (preg_match('#^/(?:shorts|embed|live|v)/([^/]+)#', $path, $p)) {
            $id = $p[1];
        }
    }
    return (is_string($id) && preg_match('/^[A-Za-z0-9_-]{11}$/', $id)) ? $id : null;
}

function cacheFile(string $id): string
{
    return sys_get_temp_dir() . '/meatloaf-yt-' . $id . '.url';
}

// The stream URL for a video id, from the cache while it is still valid, else from yt-dlp.
function resolve(string $id, bool $fresh = false): string
{
    $cache = cacheFile($id);
    if (!$fresh && is_file($cache)) {
        [$until, $url] = explode("\n", file_get_contents($cache), 2) + [0, ''];
        if ((int)$until > time() && $url !== '') return $url;
    }

    $cmd = YTDLP . ' ' . YTDLP_ARGS . ' --no-warnings --no-playlist -f ' . escapeshellarg(FORMAT) . ' -g '
         . escapeshellarg('https://www.youtube.com/watch?v=' . $id) . ' 2>&1';
    exec($cmd, $out, $rc);
    $url = '';
    $why = '';
    foreach ($out as $line) { // stdout and stderr together: warnings may come first
        $line = trim($line);
        if (preg_match('#^https://#', $line)) $url = $line;
        elseif (strncmp($line, 'ERROR:', 6) === 0) $why = $line;
    }
    if ($rc !== 0 || $url === '') fail(502, 'yt-dlp failed' . ($why !== '' ? ': ' . $why : ''));

    $until = time() + CACHE_TTL;
    parse_str(parse_url($url, PHP_URL_QUERY) ?? '', $q);
    if (isset($q['expire'])) $until = min($until, (int)$q['expire'] - 300);
    @file_put_contents($cache, $until . "\n" . $url, LOCK_EX);
    return $url;
}

// Relay the stream, passing the receiver's Range through. Returns false when the upstream refused
// before anything was sent (an expired URL), so the caller can resolve again and retry.
function relay(string $url): bool
{
    $status  = 0;
    $headers = [];
    $sent    = false;
    $keep    = ['content-type', 'content-length', 'content-range', 'accept-ranges', 'last-modified', 'etag'];

    $send_headers = function () use (&$status, &$headers, &$sent) {
        if ($sent) return;
        $sent = true;
        http_response_code($status);
        foreach ($headers as $h) header($h);
    };

    $ch = curl_init($url);
    $request = [];
    if (!empty($_SERVER['HTTP_RANGE'])) $request[] = 'Range: ' . $_SERVER['HTTP_RANGE'];
    curl_setopt_array($ch, [
        CURLOPT_HTTPHEADER     => $request,
        CURLOPT_NOBODY         => ($_SERVER['REQUEST_METHOD'] ?? 'GET') === 'HEAD',
        CURLOPT_FOLLOWLOCATION => true,
        CURLOPT_CONNECTTIMEOUT => 10,
        CURLOPT_HEADERFUNCTION => function ($ch, $line) use (&$status, &$headers, $keep) {
            if (preg_match('#^HTTP/\S+\s+(\d+)#', $line, $m)) {
                $status  = (int)$m[1]; // a redirect starts the list again
                $headers = [];
            } elseif (($c = strpos($line, ':')) !== false
                      && in_array(strtolower(trim(substr($line, 0, $c))), $keep, true)) {
                $headers[] = trim($line);
            }
            return strlen($line);
        },
        CURLOPT_WRITEFUNCTION  => function ($ch, $data) use (&$status, $send_headers) {
            if ($status >= 400) return 0; // do not pass an error page off as video
            $send_headers();
            echo $data;
            flush();
            return strlen($data);
        },
    ]);
    curl_exec($ch);
    curl_close($ch);

    if ($status === 0 || $status >= 400) {
        if ($status === 403 || $status === 410) return false;
        fail(502, 'upstream answered ' . $status);
    }
    $send_headers(); // a HEAD, or an empty body
    return true;
}

$id = videoId((string)($_GET['url'] ?? $_GET['v'] ?? ''));
if ($id === null) fail(400, 'not a youtube link');

if (empty($_GET['proxy'])) {
    header('Content-Type: text/plain; charset=utf-8');
    header('Cache-Control: no-store');
    echo resolve($id), "\n";
    exit;
}

set_time_limit(0);
ignore_user_abort(false);
while (ob_get_level() > 0) ob_end_clean();
if (!relay(resolve($id)) && !relay(resolve($id, true))) {
    fail(502, 'youtube refused the stream');
}
