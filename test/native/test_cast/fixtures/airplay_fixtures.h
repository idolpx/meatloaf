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

// /playback-info replies captured from an Apple TV 3rd gen (AppleTV3,1, build 12H1006) on
// 2026-12-07 while playing, paused and after /stop. Oracles for airplayParsePlaybackInfo.
#pragma once
static const char kAirPlayInfoPlaying[] =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
    "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
    "<plist version=\"1.0\">\n"
    "<dict>\n"
    "\t<key>duration</key>\n"
    "\t<real>634.5333333333333</real>\n"
    "\t<key>loadedTimeRanges</key>\n"
    "\t<array>\n"
    "\t\t<dict>\n"
    "\t\t\t<key>duration</key>\n"
    "\t\t\t<real>140.146815369</real>\n"
    "\t\t\t<key>start</key>\n"
    "\t\t\t<real>0.046517964000000002</real>\n"
    "\t\t</dict>\n"
    "\t</array>\n"
    "\t<key>playbackBufferEmpty</key>\n"
    "\t<true/>\n"
    "\t<key>playbackBufferFull</key>\n"
    "\t<false/>\n"
    "\t<key>playbackLikelyToKeepUp</key>\n"
    "\t<true/>\n"
    "\t<key>position</key>\n"
    "\t<real>1.401280512</real>\n"
    "\t<key>rate</key>\n"
    "\t<real>1</real>\n"
    "\t<key>readyToPlay</key>\n"
    "\t<true/>\n"
    "\t<key>readyToPlayMs</key>\n"
    "\t<integer>3737</integer>\n"
    "\t<key>seekableTimeRanges</key>\n"
    "\t<array>\n"
    "\t\t<dict>\n"
    "\t\t\t<key>duration</key>\n"
    "\t\t\t<real>634.5333333333333</real>\n"
    "\t\t\t<key>start</key>\n"
    "\t\t\t<real>0.0</real>\n"
    "\t\t</dict>\n"
    "\t</array>\n"
    "\t<key>stallCount</key>\n"
    "\t<integer>0</integer>\n"
    "\t<key>uuid</key>\n"
    "\t<string>3E9D13CA-816D-46B4-B254-51F51B105C41-41-0000000C3FCB21B7</string>\n"
    "</dict>\n"
    "</plist>\n"
;
static const char kAirPlayInfoPaused[] =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
    "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
    "<plist version=\"1.0\">\n"
    "<dict>\n"
    "\t<key>duration</key>\n"
    "\t<real>634.5333333333333</real>\n"
    "\t<key>loadedTimeRanges</key>\n"
    "\t<array>\n"
    "\t\t<dict>\n"
    "\t\t\t<key>duration</key>\n"
    "\t\t\t<real>142.85725555555555</real>\n"
    "\t\t\t<key>start</key>\n"
    "\t\t\t<real>1.6560777777777778</real>\n"
    "\t\t</dict>\n"
    "\t</array>\n"
    "\t<key>playbackBufferEmpty</key>\n"
    "\t<true/>\n"
    "\t<key>playbackBufferFull</key>\n"
    "\t<false/>\n"
    "\t<key>playbackLikelyToKeepUp</key>\n"
    "\t<true/>\n"
    "\t<key>position</key>\n"
    "\t<real>1.6560777777777778</real>\n"
    "\t<key>rate</key>\n"
    "\t<real>0.0</real>\n"
    "\t<key>readyToPlay</key>\n"
    "\t<true/>\n"
    "\t<key>seekableTimeRanges</key>\n"
    "\t<array>\n"
    "\t\t<dict>\n"
    "\t\t\t<key>duration</key>\n"
    "\t\t\t<real>634.5333333333333</real>\n"
    "\t\t\t<key>start</key>\n"
    "\t\t\t<real>0.0</real>\n"
    "\t\t</dict>\n"
    "\t</array>\n"
    "\t<key>stallCount</key>\n"
    "\t<integer>0</integer>\n"
    "\t<key>uuid</key>\n"
    "\t<string>3E9D13CA-816D-46B4-B254-51F51B105C41-41-0000000C3FCB21B7</string>\n"
    "</dict>\n"
    "</plist>\n"
;
static const char kAirPlayInfoIdle[] =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
    "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
    "<plist version=\"1.0\">\n"
    "<dict/>\n"
    "</plist>\n"
;
