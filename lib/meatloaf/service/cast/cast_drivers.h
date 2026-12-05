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
// Apple TV (mDNS _airplay._tcp, port 7000):
//   POST /play, text/parameters body "Content-Location: <url>\nStart-Position: 0.0";
//   YouTube deep link url = youtube://watch/<video id>. If a password is set, HTTP digest auth
//   with user "AirPlay". POST /rate?value=1.0|0.0, POST /scrub?position=<s>.
//   Devices that demand an on-screen code need AirPlay pairing (SRP), not implemented.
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
