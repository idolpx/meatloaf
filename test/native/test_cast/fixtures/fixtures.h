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

// Fixtures for test_cast protocol parsers.
#pragma once
#include <cstddef>
#include <cstdint>

// CastMessage body (no length prefix) produced by:
//   protoc --encode=CastMessage cast_channel.proto
// from a text-format message (CASTV2_1_0, sender-0 -> receiver-0,
// urn:x-cast:com.google.cast.tp.connection, STRING, {"type":"CONNECT"}).
// This is the oracle for castV2Encode; never regenerate it with our encoder.
static const uint8_t kConnectBody[] = {
  0x08, 0x00, 0x12, 0x08, 0x73, 0x65, 0x6e, 0x64, 0x65, 0x72, 0x2d, 0x30,
  0x1a, 0x0a, 0x72, 0x65, 0x63, 0x65, 0x69, 0x76, 0x65, 0x72, 0x2d, 0x30,
  0x22, 0x28, 0x75, 0x72, 0x6e, 0x3a, 0x78, 0x2d, 0x63, 0x61, 0x73, 0x74,
  0x3a, 0x63, 0x6f, 0x6d, 0x2e, 0x67, 0x6f, 0x6f, 0x67, 0x6c, 0x65, 0x2e,
  0x63, 0x61, 0x73, 0x74, 0x2e, 0x74, 0x70, 0x2e, 0x63, 0x6f, 0x6e, 0x6e,
  0x65, 0x63, 0x74, 0x69, 0x6f, 0x6e, 0x28, 0x00, 0x32, 0x12, 0x7b, 0x22,
  0x74, 0x79, 0x70, 0x65, 0x22, 0x3a, 0x22, 0x43, 0x4f, 0x4e, 0x4e, 0x45,
  0x43, 0x54, 0x22, 0x7d
};

// SSDP response as a Roku sends it (format per UPnP 1.1 / Roku ECP docs);
// header names deliberately lowercase to exercise case-insensitivity.
static const char kSsdpRoku[] =
    "HTTP/1.1 200 OK\r\n"
    "cache-control: max-age=3600\r\n"
    "st: roku:ecp\r\n"
    "usn: uuid:roku:ecp:YG00AB123456\r\n"
    "location: http://192.168.1.50:8060/\r\n"
    "server: Roku/9.4.0 UPnP/1.0 Roku/9.4.0\r\n"
    "\r\n";

// UPnP device description (device_description.xml), per UPnP DA 1.1.
static const char kUpnpDesc[] =
    "<?xml version=\"1.0\"?><root xmlns=\"urn:schemas-upnp-org:device-1-0\">"
    "<device><deviceType>urn:dial-multiscreen-org:device:dial:1</deviceType>"
    "<friendlyName>Living Room TV</friendlyName><manufacturer>Roku</manufacturer>"
    "</device></root>";

// Roku ECP GET /query/media-player (format per developer.roku.com ECP docs).
static const char kRokuPlaying[] =
    "<?xml version=\"1.0\" encoding=\"UTF-8\" ?>\n"
    "<player error=\"false\" state=\"play\">\n"
    "  <plugin id=\"837\" name=\"YouTube\" bandwidth=\"20000 kbps\"/>\n"
    "  <format audio=\"aac\" video=\"mpeg4_10\" captions=\"none\"/>\n"
    "  <position>12345 ms</position>\n"
    "  <duration>212000 ms</duration>\n"
    "  <is_live>false</is_live>\n"
    "</player>\n";
static const char kRokuPaused[] =
    "<player error=\"false\" state=\"pause\"><position>5999 ms</position>"
    "<duration>10000 ms</duration></player>";
static const char kRokuNone[] =
    "<player error=\"false\" state=\"none\"></player>";

// Roku ECP GET /query/device-info (subset of fields).
static const char kRokuDeviceInfo[] =
    "<device-info><friendly-device-name>Roku Ultra</friendly-device-name>"
    "<user-device-name>Den</user-device-name></device-info>";
static const char kRokuDeviceInfoFriendlyOnly[] =
    "<device-info><friendly-device-name>Roku Ultra</friendly-device-name>"
    "<user-device-name></user-device-name></device-info>";

// Chromecast receiver-namespace RECEIVER_STATUS (shape per the CastV2 docs).
static const char kCcReceiverStatus[] =
    "{\"type\":\"RECEIVER_STATUS\",\"requestId\":1,\"status\":{\"applications\":["
    "{\"appId\":\"CC1AD845\",\"sessionId\":\"sess-1\",\"transportId\":\"trans-1\","
    "\"displayName\":\"Default Media Receiver\"}],\"volume\":{\"level\":1,\"muted\":false}}}";
static const char kCcReceiverIdle[] =
    "{\"type\":\"RECEIVER_STATUS\",\"requestId\":2,\"status\":{\"volume\":{\"level\":1}}}";

// Chromecast media-namespace MEDIA_STATUS (shape per the CastV2 docs).
static const char kCcMediaPlaying[] =
    "{\"type\":\"MEDIA_STATUS\",\"status\":[{\"mediaSessionId\":1,"
    "\"playerState\":\"PLAYING\",\"currentTime\":42.7,\"media\":{"
    "\"contentId\":\"http://192.168.1.9/song.mp3\",\"contentType\":\"audio/mpeg\","
    "\"duration\":212.3}}],\"requestId\":0}";
static const char kCcMediaYoutube[] =
    "{\"type\":\"MEDIA_STATUS\",\"status\":[{\"mediaSessionId\":3,"
    "\"playerState\":\"PAUSED\",\"currentTime\":1,\"media\":{"
    "\"contentId\":\"dQw4w9WgXcQ\",\"duration\":10}}],\"requestId\":0}";
static const char kCcMediaEmpty[] =
    "{\"type\":\"MEDIA_STATUS\",\"status\":[],\"requestId\":0}";
