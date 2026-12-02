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
//   urn:x-cast:com.google.youtube.mdx.
//
// Apple TV (mDNS _airplay._tcp, port 7000):
//   POST /play (Content-Location: <url>), POST /rate?value=1.0|0.0, POST /scrub?position=<s>.
//   Devices that demand an on-screen code need AirPlay pairing (SRP), not implemented.
//
// Fire TV (mDNS _amzn-wplay._tcp; also DIAL, SSDP ST urn:dial-multiscreen-org:service:dial:1):
//   YouTube is driven through the undocumented YouTube lounge API
//   (get_lounge_token_batch, then bc/bind with the lounge token).
//
// Samsung Tizen (SSDP ST urn:samsung.com:device:RemoteControlReceiver:1, LOCATION -> description
//   XML friendlyName): Samsung Smart TV WS API, https://github.com/NickWaterton/samsung-tv-ws-api
#pragma once
#include "cast_driver.h"
#include <memory>

std::shared_ptr<CastDriver> makeRokuDriver(const CastDevice &dev);
std::shared_ptr<CastDriver> makeChromecastDriver(const CastDevice &dev);
std::shared_ptr<CastDriver> makeAppleTvDriver(const CastDevice &dev);
std::shared_ptr<CastDriver> makeFireTvDriver(const CastDevice &dev);
std::shared_ptr<CastDriver> makeTizenDriver(const CastDevice &dev);

std::shared_ptr<CastDriver> castMakeDriver(const CastDevice &dev);
