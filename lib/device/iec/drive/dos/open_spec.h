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

#ifndef IEC_DOS_OPEN_SPEC_H
#define IEC_DOS_OPEN_SPEC_H

// Pure parsers for the CBM DOS OPEN filename spec and the binary "P" (position)
// command. No device includes: this is compiled natively by test_dos_parse.

#include <cstdint>
#include <ios>
#include <string>
#include <string_view>

enum class DosFileType : char { Default = 0, Prg = 'P', Seq = 'S', Usr = 'U', Rel = 'L', Del = 'D' };

struct OpenRequest {
    std::string name;                 // exactly the string iecDrive::open() ends up with
    std::ios_base::openmode mode = std::ios_base::in;
    bool overwrite = false;
    DosFileType type = DosFileType::Default;
    uint8_t record_length = 0;        // ,L,<len> raw byte; 0 = not given
    bool direct_access = false;       // "#" / "#<n>"
};

// rawName is for fast-loader requests (Krill/Transwarp): the string is a
// directory name, not a CBM OPEN spec, so commas and leading '@'/':' are part
// of the name.
OpenRequest parseOpenSpec(uint8_t channel, std::string_view raw, bool rawName = false);

struct PositionCommand { uint8_t channel; uint16_t record; uint8_t position; };

// data is the raw command bytes starting with 'P'. A trailing CR is dropped
// only when it is not a required parameter byte.
bool parsePositionCommand(const uint8_t* data, uint8_t len, PositionCommand& out);

// How many bytes an M-R asks for: 1 when it has no count byte, 256 for a count
// of 0. data is the raw command starting at 'M', with its address. One trailing
// CR is dropped first, as a 1541 does: PRINT# adds it to an M-R without a count.
unsigned parseMemoryReadCount(const uint8_t* data, int len);

// Block command parameters (U1/U2, B-R/B-W/B-A/B-F/B-P/B-E), parsed the way
// VICE's vdrive_command_get_block_parameters() does: the parameters start after
// the colon, or after the command word when there is none; separators are
// space, comma, ')', '#' and $1D; each number is decimal. Returns the number
// of parameters found (0-4), or -1 when a parameter is not a number or a
// fifth one follows the fourth (CBM DOS answers 30 for both).
int parseBlockParams(const std::string& command, int out[4]);

// CP<n> (text) and C<shift-P><byte> (binary; the second byte is $D0) - the
// partition commands. data is the raw command starting at 'C'.
bool isPartitionCommand(const uint8_t* data, int len);
// The partition number asked for, or -1 when the argument is not a number.
// The binary byte is taken as is ($0D included); a value over 255 from the
// text form is returned for the caller to reject.
int parsePartitionCommand(const uint8_t* data, int len);

// The 31-byte G-P reply (30 bytes + CR) for media without a partition table,
// which sd2iec presents as a single partition 1: type, $E2, number, a 16-byte
// $A0-padded name, start, reserved, size. Partition 0 is sd2iec's fixed
// SYSTEM entry; any other number gets the empty answer (30 zeros + CR).
void buildSinglePartitionInfo(uint8_t part, uint8_t type, uint8_t out[31]);

// The CMD G-P record for a partition described by values rather than a raw CMD
// table entry (IDE64 CFS): type at 0, number at 2, name (media bytes, $A0
// padded to 16) at 3-18, start and size in 512-byte LBAs big-endian at 19-21
// and 27-29 (clamped to 24 bits), CR at 30.
void buildPartitionInfo(uint8_t number, uint8_t type, const std::string& name,
                        uint32_t startLba, uint32_t sizeLba, uint8_t out[31]);

// Lays a drive's identifying memory bytes (id, at idAddr) over an M-R reply of
// count bytes read at address, of which got came from drive memory. Returns the
// new length: the reply reaches at least the end of the id bytes it overlaps.
// C64 OS 1.08 asks M-R $0002 and takes "E6" for an IDE64, which holds "IDE64"
// at $0000.
size_t overlayMemoryIdentity(const char* id, uint16_t idAddr, uint16_t address,
                             uint8_t* data, size_t got, unsigned count);

// A directory request with a path and/or a name pattern, as CBM/CMD drives and
// sd2iec take them: "$[path:]pattern[=type]". "$:NAME", "$NAME*" (what
// "$0:NAME*" becomes after iecNormalizeDirectoryDrivePrefix()), "$*=P",
// "$//OS/:*", "$/DIR/:PAT=U". A path with no pattern lists everything ("*").
// type is the letter after '=' (P S U R ...), 0 when none. Returns false for a
// plain "$", "$:", a CMD "$=..." partition listing, or anything that is not a
// directory request.
bool parseDirectoryRequest(const std::string& name, std::string& path, std::string& pattern, char& type);

// G-P[<partition>]: the raw command bytes starting at 'G'. Returns the
// partition asked for, -1 for "the current one" (no byte, or 255), -2 when it
// is not a G-P command. One trailing CR is dropped only when it FOLLOWS the
// partition byte, so partition 13 ($0D) is not taken for a CR.
int parseGetPartition(const uint8_t* data, int len);

// sd2iec XE: "XE0".."XE4" set the x00 file-extension mode (modes 3 and 4 also
// turn extension hiding on, as sd2iec does), "XE+"/"XE-" switch hiding alone
// and keep the mode. Returns false for anything else (sd2iec answers 30).
bool parseExtensionMode(const std::string& command, int* mode, bool* hide);

// The text of the 03 status sd2iec gives after XE: "E<mode><+|->".
std::string extensionModeStatus(int mode, bool hide);

// Meatloaf's UTF8 command: UTF8 / UTF8? query; UTF8+ / UTF8:1 / UTF8:ON
// enable; UTF8- / UTF8:0 / UTF8:OFF disable. The command word and argument
// are compared after stripping bit 7 and uppercasing ASCII, so UTF-8, plain
// ASCII and shifted/unshifted PETSCII spellings all match. Returns 0 when not
// a UTF8 command, 1 for a query, 2 when *enable is set, -1 for an invalid
// UTF8 argument (ST_SYNTAX_UNKNOWN).
int parseUtf8Command(const std::string& command, bool* enable);
bool isUtf8Command(const std::string& command);

// The DOS status for a stream's error() after a failed write. Disk images set
// a DOS status (71, 72), but flash, SD, FTP and CFS images set an errno: "no
// space" becomes 72 DISK FULL and anything else 25 WRITE ERROR.
uint8_t writeErrorStatus(int error);

// A command as a log may show it. DOS commands have at most three characters
// before the first ':' or ','. After a longer word ("SETSSID:", "WIFI:",
// "auth:", or one of them mistyped) there may be a password: only the word is kept.
// The raw SSID packet (SSID, NULs, password) gets here too, so nothing is shown
// from the first NUL on, nor past 32 bytes, the longest SSID, which no NUL ends.
// M-R, M-W and M-E show their address and count whatever the bytes.
std::string commandForLog(const std::string& command);

#endif
