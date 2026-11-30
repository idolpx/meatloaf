#ifndef IEC_DOS_OPEN_SPEC_H
#define IEC_DOS_OPEN_SPEC_H

// Pure parsers for the CBM DOS OPEN filename spec and the binary "P" (position)
// command. No device includes: this is compiled natively by test_dos_parse.

#include <cstdint>
#include <ios>
#include <string>

enum class DosFileType : char { Default = 0, Prg = 'P', Seq = 'S', Usr = 'U', Rel = 'L', Del = 'D' };

struct OpenRequest {
    std::string name;                 // exactly the string iecDrive::open() ends up with
    std::ios_base::openmode mode = std::ios_base::in;
    bool overwrite = false;
    DosFileType type = DosFileType::Default;
    uint8_t record_length = 0;        // ,L,<len> raw byte; 0 = not given
    bool direct_access = false;       // "#" / "#<n>"
};

OpenRequest parseOpenSpec(uint8_t channel, const std::string& raw);

struct PositionCommand { uint8_t channel; uint16_t record; uint8_t position; };

// data is the raw command bytes starting with 'P'. A trailing CR is dropped
// only when it is not a required parameter byte.
bool parsePositionCommand(const uint8_t* data, uint8_t len, PositionCommand& out);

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

#endif
