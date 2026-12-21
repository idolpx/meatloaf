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

// Sonos UPnP AVTransport request construction and response parsing (pure).
#pragma once
#include "cast_driver.h"
#include <string>

#define SONOS_ST "urn:schemas-upnp-org:device:ZonePlayer:1"
#define SONOS_AVT_URN "urn:schemas-upnp-org:service:AVTransport:1"
#define SONOS_RC_URN "urn:schemas-upnp-org:service:RenderingControl:1"

// Escape &, <, >, " and ' for an XML text node.
std::string sonosXmlEscape(const std::string &s);
// Undo the five predefined XML entities.
std::string sonosXmlUnescape(const std::string &s);
// A complete SOAP envelope for `action` of service `urn` on InstanceID 0; `args` is extra inner XML.
std::string sonosSoapEnvelope(const std::string &action, const std::string &args, const char *urn = SONOS_AVT_URN);

// "H:MM:SS" (hours may be any width) -> seconds; -1 for NOT_IMPLEMENTED or malformed.
int32_t sonosHmsToSeconds(const std::string &hms);
// Seconds -> "H:MM:SS"; negative clamps to 0.
std::string sonosSecondsToHms(int32_t sec);

// GetTransportInfo response -> state; false when CurrentTransportState is absent.
bool sonosParseTransportState(const std::string &xml, CastState &out);
// GetPositionInfo response -> position, duration and source (TrackURI, unescaped).
void sonosParsePositionInfo(const std::string &xml, CastStatus &out);
// UPnP <errorCode> of a SOAP fault; -1 when there is none.
int sonosFaultCode(const std::string &xml);
// Readable text for a fault code.
std::string sonosFaultText(int code);
// Room name from a device description (roomName, else friendlyName); "" when absent.
std::string sonosRoomName(const std::string &description_xml);
// The room in a _sonos._tcp mDNS instance name, "<uuid>@<room>"; "" if it has none.
std::string sonosMdnsName(const std::string &instance);
// The URI to hand SetAVTransportURI; false (err set) for media a Sonos cannot play.
bool sonosPlayUri(const CastMedia &m, std::string &uri, std::string &err);
