// Meatloaf - A Commodore 64/128 multi-device emulator
// https://github.com/idolpx/meatloaf
// Copyright(C) 2020 James Johnston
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

// cast:// player driver factories, one per CastType.
//
// Protocol notes kept from the original example sketches:
//
// Roku (ECP, plain HTTP on port 8060; SSDP ST "roku:ecp", LOCATION http://<ip>:8060/):
//   GET  /query/device-info        device name (user-device-name / friendly-device-name)
//   GET  /query/media-player       playback state, position, duration
//   POST /launch/837?contentID=<id> launch YouTube (channel 837) on a video
//   POST /keypress/<Key>           Play, Fwd, Rev, Select, Home ...
//
// Chromecast (mDNS _googlecast._tcp, TXT fn = friendly name, id = device id):
//   CastV2 over TLS on port 8009, length-prefixed protobuf CastMessage (cast_channel.proto).
//   Namespaces: urn:x-cast:com.google.cast.tp.connection (CONNECT),
//   urn:x-cast:com.google.cast.tp.heartbeat (PING/PONG), urn:x-cast:com.google.cast.receiver
//   (LAUNCH, GET_STATUS -> transportId), urn:x-cast:com.google.cast.media,
//   urn:x-cast:com.google.youtube.mdx. YouTube receiver app id: 233637DE.
//
// AirPlay 1 (mDNS _airplay._tcp, port 7000; Apple TV 2nd/3rd gen with device verification off):
//   one kept-open HTTP/1.1 connection (the receiver stops the video when the connection that sent
//   /play closes), every request with User-Agent MediaControl/1.0 and X-Apple-Session-ID.
//   POST /play (text/parameters "Content-Location: <url>\nStart-Position: 0\n"),
//   POST /rate?value=0.000000|1.000000, POST /stop, GET /scrub ("duration: s\nposition: s"),
//   POST /scrub?position=<s>, GET /playback-info (XML plist). 401/403/470 = pairing required
//   (a receiver with no TXT model then switches to AirPlay 2); 404/501 on /play = a receiver that
//   cannot play links (Roku, LG).
//
// AirPlay 2 (tvOS Apple TV: TXT model AppleTV5,* and later; cast_airplay2.h, gated by
//   DISABLE_AIRPLAY2): HAP over HTTP to port 7000 with X-Apple-HKP: 3 and TLV8 bodies.
//   Pairing: POST /pair-pin-start (the TV shows a PIN), then /pair-setup M1-M6 (SRP-6a 3072 SHA-512,
//   user Pair-Setup) on the SAME connection; the TV's long-term key is kept in /.sys/secrets/airplay.json
//   keyed by TXT deviceid. Every session: /pair-verify M1-M4 (X25519 + Ed25519), then the connection
//   is framed [len LE16 <= 1024][ChaCha20-Poly1305][tag] under HKDF(Control-Salt, Control-Write/
//   Read-Encryption-Key). RTSP SETUP rtsp://<our ip>/<n> (binary plist: deviceID, timingPort ...)
//   gives eventPort (+ optional timingPort); the event connection is framed under Events-Salt (we
//   write with Events-Read, read with Events-Write) and every request on it is answered 200 OK with
//   its CSeq. POST /feedback, RECORD, SETUP of a type-130 remote-control stream -> streamID, then
//   POST /command (bplist, params.data = nested bplist) insertPlayQueueItem, setProperty
//   actionAtItemEnd, setRate 1; /feedback every 2 s. pause/resume = setRate 0/1, status =
//   playbackInfo (answered on the event connection by messageID), stop = close the session. The
//   start counts only once the TV reports playing/paused. A local UDP NTP responder answers the
//   TV's 32-byte timing requests. Reference: node-appletv-remote src/airplay-playback.ts (MIT).
//   YouTube links and seek (2026-12-20): a second route. Companion (OPACK frames, same pairing; wake,
//   _launchApp youtube://www.youtube.com/watch?v=<id>) starts the video, MRP (protobuf tunnelled in
//   the type-130 stream, artworkUpdates ON or no now-playing arrives) gives status and seek. Idle
//   without a title means "waiting" (profile picker), YouTube refuses MRP Stop so stop = pause.
//   See AGENTS.md (December 2026) and docs/cast-appletv.md.
//
// Fire TV (mDNS _amzn-wplay._tcp for discovery; control is ADB over TCP 5555, which the user turns
//   on in Settings > My Fire TV > Developer options > ADB debugging):
//   24-byte LE message header + payload; CNXN -> AUTH TOKEN -> AUTH SIGNATURE (RSA-2048 PKCS#1 v1.5,
//   token as a SHA-1 digest); an unknown key gets AUTH RSAPUBLICKEY, the TV shows "Allow debugging?"
//   and answers CNXN once Allow is pressed. Commands are shell streams (OPEN "shell:<cmd>"): am start
//   -a android.intent.action.VIEW for play (YouTube watch URL; a URL with -t <type>, or without it
//   for the Silk browser), input keyevent for controls, dumpsys media_session for status.
//
// Samsung Tizen (SSDP ST urn:samsung.com:device:RemoteControlReceiver:1, LOCATION -> description
//   XML friendlyName): Samsung Smart TV WS API, https://github.com/NickWaterton/samsung-tv-ws-api
//
// Sonos (SSDP ST urn:schemas-upnp-org:device:ZonePlayer:1, LOCATION
//   http://<ip>:1400/xml/device_description.xml -> roomName): UPnP AVTransport, SOAP POST to
//   /MediaRenderer/AVTransport/Control with SOAPACTION "urn:schemas-upnp-org:service:AVTransport:1#<Action>",
//   InstanceID 0. SetAVTransportURI + Play, Pause, Stop, Seek (REL_TIME H:MM:SS), Next, Previous,
//   GetTransportInfo, GetPositionInfo. A fault is HTTP 500 with a UPnP <errorCode>. Audio only.
//   A speaker that is a group member (not the coordinator) refuses transport commands.
#pragma once
#include "cast_driver.h"
#include <memory>

std::shared_ptr<CastDriver> makeRokuDriver(const CastDevice &dev);
std::shared_ptr<CastDriver> makeChromecastDriver(const CastDevice &dev);
std::shared_ptr<CastDriver> makeAppleTvDriver(const CastDevice &dev);
std::shared_ptr<CastDriver> makeFireTvDriver(const CastDevice &dev);
std::shared_ptr<CastDriver> makeTizenDriver(const CastDevice &dev);
std::shared_ptr<CastDriver> makeSonosDriver(const CastDevice &dev);

std::shared_ptr<CastDriver> castMakeDriver(const CastDevice &dev);
