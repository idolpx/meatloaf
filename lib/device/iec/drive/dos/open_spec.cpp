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

#include <cctype>
#include <cerrno>
#include "open_spec.h"
#include <cstring>

OpenRequest parseOpenSpec(uint8_t channel, std::string_view rawIn, bool rawName)
{
    // iecDrive::open() receives a C string, so a NUL ends the spec.
    const char *raw = rawIn.data();
    size_t n = rawIn.size();
    for (size_t k = 0; k < n; k++)
        if (raw[k] == '\0') { n = k; break; }

    if (rawName)
    {
        OpenRequest r;
        r.name = std::string(rawIn.substr(0, n));
        r.mode = (channel == 1) ? std::ios_base::out : std::ios_base::in;
        return r;
    }

    OpenRequest r;

    // Fields are split at commas like util_tokenize(): no token after a trailing comma.
    size_t c1 = n;
    for (size_t k = 0; k < n; k++)
        if (raw[k] == ',') { c1 = k; break; }
    size_t c2 = n;
    if (c1 < n)
        for (size_t k = c1 + 1; k < n; k++)
            if (raw[k] == ',') { c2 = k; break; }

    const char *name = raw;
    size_t nameLen = c1;
    const char *f1 = nullptr;
    size_t f1Len = 0;
    if (c1 < n && c1 + 1 < n)
    {
        f1 = raw + c1 + 1;
        f1Len = (c2 < n ? c2 : n) - (c1 + 1);
    }
    const char *f2 = nullptr;
    size_t f2Len = 0;
    if (c2 < n && c2 + 1 < n)
    {
        size_t c3 = n;
        for (size_t k = c2 + 1; k < n; k++)
            if (raw[k] == ',') { c3 = k; break; }
        f2 = raw + c2 + 1;
        f2Len = c3 - (c2 + 1);
    }

    if (f1Len == 1)
    {
        switch (f1[0])
        {
            case 'P': r.type = DosFileType::Prg; break;
            case 'S': r.type = DosFileType::Seq; break;
            case 'U': r.type = DosFileType::Usr; break;
            case 'L': r.type = DosFileType::Rel; break;
            case 'D': r.type = DosFileType::Del; break;
            default: break;
        }
    }

    // determine file mode (read/write)
    // A REL OPEN (,L) is never a write open, whatever the channel: the REL
    // path picks read-write itself, and as 'out' a missing file on channel 1
    // would be created as a plain file before the type check answered 64.
    std::ios_base::openmode mode = std::ios_base::in;
    if (channel == 1 && r.type != DosFileType::Rel) mode = std::ios_base::out;
    if (r.type == DosFileType::Rel)
    {
        // third field is the record-length byte, not a mode token
        if (f2 != nullptr) r.record_length = (uint8_t)raw[c2 + 1];
    }
    else if (f2 != nullptr)
    {
        if (f2Len == 1 && f2[0] == 'R') mode = std::ios_base::in;
        else if (f2Len == 1 && f2[0] == 'W') mode = std::ios_base::out;
    }

    // Network URLs need read-write on channels >= 2 (full-mode protocol).
    bool hasScheme = false;
    for (size_t k = 0; k + 2 < nameLen; k++)
        if (name[k] == ':' && name[k + 1] == '/' && name[k + 2] == '/') { hasScheme = true; break; }
    if (hasScheme && channel >= 2 &&
        mode != (std::ios_base::in | std::ios_base::out))
        mode = std::ios_base::in | std::ios_base::out;

    // A leading '@' or ':' asks CBM DOS to replace an existing file on SAVE.
    // On a read it is part of the file name (Nippon's second-stage file is "@").
    if ((mode & std::ios_base::out) != 0)
    {
        if (nameLen > 0 && name[0] == '@')
        {
            r.overwrite = true;
            name++; nameLen--;
        }
        if (nameLen > 0 && name[0] == ':')
        {
            r.overwrite = true;
            name++; nameLen--;
        }
    }
    if (nameLen >= 2 && name[0] == '0' && name[1] == ':')
    {
        name += 2; nameLen -= 2;
    }

    // "/DIR/:FILE" is relative to the current directory; keyed on "/:" so
    // host-absolute paths such as "/sd/x.d64" are untouched.
    bool hasSlashColon = false;
    for (size_t k = 0; k + 1 < nameLen; k++)
        if (name[k] == '/' && name[k + 1] == ':') { hasSlashColon = true; break; }
    if (nameLen > 1 && name[0] == '/' && name[1] != '/' && hasSlashColon)
    {
        name++; nameLen--;
    }

    if (nameLen > 2 && name[0] == 'C' && name[1] == 'D')
    {
        char c = name[2];
        if (c == ':' || c == '_' || c == '^' || c == '/')
        {
            name += 2; nameLen -= 2;
        }
    }

    // name ends at the first shifted space
    for (size_t k = 0; k < nameLen; k++)
        if ((unsigned char)name[k] == 0xa0) { nameLen = k; break; }

    bool digits = true;
    for (size_t k = 1; k < nameLen; k++)
        if (name[k] < '0' || name[k] > '9') { digits = false; break; }
    r.direct_access = nameLen > 0 && name[0] == '#' && digits;

    if (nameLen > 0) r.name.assign(name, nameLen);
    r.mode = mode;
    return r;
}

bool parsePositionCommand(const uint8_t* data, uint8_t len, PositionCommand& out)
{
    // One trailing CR is always dropped first, as VICE's command dispatch does
    // (vdrive-command.c) - PRINT# appends one, so BASIC's P"CHR$(98)CHR$(R)
    // CHR$(0) arrives as 5 bytes whose last is the CR, not a position of 13.
    if (data != nullptr && len > 0 && data[len - 1] == 0x0D)
        len--;

    if (data == nullptr || len < 2 || data[0] != 'P')
        return false;

    out.channel = data[1] & 0x0F;
    out.record = 0;
    out.position = 1;

    // Parameters: byte 2 record lo, byte 3 record hi, byte 4 position.
    if (len > 2) out.record = data[2];
    if (len > 3) out.record |= (uint16_t)data[3] << 8;
    if (len > 4) out.position = data[4];
    return true;
}

static bool isBlockParamSeparator(char c)
{
    // vdrive_command_get_block_parameters: "1541 firmware skips 0x20, 0x2c,
    // and 0x1d", and VICE adds ')' and '#'.
    return c == ' ' || c == ',' || c == ')' || c == '#' || c == 0x1d;
}

int parseBlockParams(const std::string& command, int out[4])
{
    // Parameters follow the colon; without one, they follow the command word
    // ("U1 2 0 18 1", "BLOCK-READ 2 0 18 1").
    size_t i = command.find(':');
    if (i != std::string::npos)
        i++;
    else
    {
        i = 0;
        while (i < command.size() && command[i] != ' ' && command[i] != ',')
            i++;
    }

    int n = 0;
    for (; n < 4; n++)
    {
        while (i < command.size() && isBlockParamSeparator(command[i]))
            i++;
        if (i >= command.size())
            break;
        if (command[i] < '0' || command[i] > '9')
            return -1;

        int v = 0;
        while (i < command.size() && command[i] >= '0' && command[i] <= '9')
        {
            if (v < 100000) v = v * 10 + (command[i] - '0');   // saturate, never overflow
            i++;
        }
        out[n] = v;
    }

    // VICE: a letter or digit straight after the fourth number is a syntax
    // error; anything separated from it is ignored.
    if (n == 4 && i < command.size() && isalnum((unsigned char)command[i]))
        return -1;
    return n;
}

// --- UTF8 command ---------------------------------------------------------------

static char utf8NormalizeByte(unsigned char c)
{
    c &= 0x7F;
    if (c >= 'a' && c <= 'z') c -= ('a' - 'A');
    return (char)c;
}

bool isUtf8Command(const std::string& command)
{
    if (command.size() < 4) return false;
    return utf8NormalizeByte((unsigned char)command[0]) == 'U' &&
           utf8NormalizeByte((unsigned char)command[1]) == 'T' &&
           utf8NormalizeByte((unsigned char)command[2]) == 'F' &&
           utf8NormalizeByte((unsigned char)command[3]) == '8';
}

int parseUtf8Command(const std::string& command, bool* enable)
{
    if (!isUtf8Command(command)) return 0;

    std::string arg;
    arg.reserve(command.size() - 4);
    for (size_t i = 4; i < command.size(); i++)
        arg += utf8NormalizeByte((unsigned char)command[i]);

    if (arg.empty() || arg == "?") return 1;
    if (arg == "+") { if (enable) *enable = true; return 2; }
    if (arg == "-") { if (enable) *enable = false; return 2; }
    if (arg.size() > 1 && arg[0] == ':')
    {
        const std::string v = arg.substr(1);
        if (v == "1" || v == "ON") { if (enable) *enable = true; return 2; }
        if (v == "0" || v == "OFF") { if (enable) *enable = false; return 2; }
    }
    return -1;
}

// --- CP / C<shift-P> / G-P ------------------------------------------------------

bool isPartitionCommand(const uint8_t* data, int len)
{
    return data != nullptr && len >= 2 && data[0] == 'C' &&
           (data[1] == 'P' || data[1] == 0xD0);
}

int parsePartitionCommand(const uint8_t* data, int len)
{
    if ( !isPartitionCommand(data, len) )
        return -1;
    if ( data[1] == 0xD0 )                       // binary: the byte, whatever it is
        return len > 2 ? data[2] : -1;

    // text: digits right after "CP", then nothing but spaces / a CR
    int i = 2, v = 0, digits = 0;
    while ( i < len && data[i] >= '0' && data[i] <= '9' && digits < 4 )
        v = v * 10 + (data[i++] - '0'), digits++;
    if ( digits == 0 )
        return -1;
    while ( i < len && (data[i] == ' ' || data[i] == '\r') )
        i++;
    return i == len ? v : -1;
}

void buildSinglePartitionInfo(uint8_t part, uint8_t type, uint8_t out[31])
{
    memset(out, 0, 31);
    out[30] = 0x0D;
    if ( part == 0 )
    {
        static const uint8_t sys[19] = { 0xFF, 0xE2, 0x00, 'S', 'Y', 'S', 'T', 'E', 'M',
                                         0xA0, 0xA0, 0xA0, 0xA0, 0xA0, 0xA0, 0xA0, 0xA0, 0xA0, 0xA0 };
        memcpy(out, sys, sizeof(sys));
        return;
    }
    if ( part != 1 )
        return;
    out[0] = type;
    out[1] = 0xE2;
    out[2] = 1;
    memset(&out[3], 0xA0, 16);
}

// --- $:pattern ------------------------------------------------------------------

bool parseDirectoryRequest(const std::string& name, std::string& path, std::string& pattern, char& type)
{
    if ( name.size() < 2 || name[0] != '$' || name[1] == '=' )
        return false;
    std::string body = name.substr(1);
    std::string p, pat;
    size_t colon = body.rfind(':');
    if ( colon != std::string::npos )
    {
        p = body.substr(0, colon);
        pat = body.substr(colon + 1);
    }
    else
        pat = body;

    char t = 0;
    size_t eq = pat.find('=');
    if ( eq != std::string::npos )
    {
        if ( eq + 1 < pat.size() )
            t = pat[eq + 1];
        pat.erase(eq);
    }
    // "$0" / "$0=P" with no colon: the digits are the DRIVE number, not a name
    if ( colon == std::string::npos && !pat.empty()
         && pat.find_first_not_of("0123456789") == std::string::npos )
        pat.clear();
    if ( pat.empty() )
    {
        if ( p.empty() && t == 0 )
            return false;               // "$:" lists the current directory
        pat = "*";
    }
    path = p;
    pattern = pat;
    type = t;
    return true;
}

int parseGetPartition(const uint8_t* data, int len)
{
    if ( data == nullptr || len < 3 || data[0] != 'G' || data[1] != '-' || data[2] != 'P' )
        return -2;
    if ( len == 5 && data[4] == 0x0D )
        len = 4;                        // "G-P" + byte + CR
    else if ( len == 4 && data[3] == 0x0D )
        len = 3;                        // "G-P" + CR
    if ( len == 3 )
        return -1;
    if ( len != 4 )
        return -2;
    return data[3] == 0xFF ? -1 : data[3];
}

size_t overlayMemoryIdentity(const char* id, uint16_t idAddr, uint16_t address,
                             uint8_t* data, size_t got, unsigned count)
{
    size_t idLen = strlen(id);
    for ( unsigned i = 0; i < count; i++ )
    {
        uint32_t a = (uint32_t) address + i;
        if ( a >= idAddr && a < (uint32_t) idAddr + idLen )
        {
            data[i] = (uint8_t) id[a - idAddr];
            if ( i + 1 > got ) got = i + 1;
        }
    }
    return got;
}

void buildPartitionInfo(uint8_t number, uint8_t type, const std::string& name,
                        uint32_t startLba, uint32_t sizeLba, uint8_t out[31])
{
    memset(out, 0, 31);
    out[0] = type;
    out[2] = number;
    memset(&out[3], 0xA0, 16);
    memcpy(&out[3], name.data(), name.size() < 16 ? name.size() : 16);
    if ( startLba > 0xFFFFFF ) startLba = 0xFFFFFF;
    if ( sizeLba > 0xFFFFFF ) sizeLba = 0xFFFFFF;
    out[19] = (uint8_t)(startLba >> 16); out[20] = (uint8_t)(startLba >> 8); out[21] = (uint8_t)startLba;
    out[27] = (uint8_t)(sizeLba >> 16);  out[28] = (uint8_t)(sizeLba >> 8);  out[29] = (uint8_t)sizeLba;
    out[30] = 0x0D;
}

bool parseExtensionMode(const std::string& command, int* mode, bool* hide)
{
    if ( command.size() != 3 || command[0] != 'X' || command[1] != 'E' )
        return false;
    char c = command[2];
    if ( c == '+' || c == '-' ) { *hide = (c == '+'); return true; }
    if ( c < '0' || c > '4' )
        return false;
    *mode = c - '0';
    *hide = (*mode >= 3);
    return true;
}

std::string extensionModeStatus(int mode, bool hide)
{
    std::string s = "E";
    s += (char)('0' + mode);
    s += hide ? '+' : '-';
    return s;
}

uint8_t writeErrorStatus(int error)
{
    if ( error == 71 || error == 72 )   // ST_DIR_ERROR, ST_DISK_FULL
        return (uint8_t)error;
    return error == ENOSPC ? 72 : 25;   // ST_DISK_FULL, ST_WRITE_VERIFY
}

bool isBurstCommand(const uint8_t* data, int len)
{
    return len > 2 && data[0] == 'U' && data[1] == '0' && !(len == 3 && data[2] == 0x0D);
}

bool parseBurstUtility(const uint8_t* data, int len, BurstUtility& out)
{
    if ( len < 4 || !isBurstCommand(data, len) || (data[2] & 0x1F) != BURST_CMD_UTILITY )
        return false;

    // Nothing but one CR may follow the last byte of the command.
    auto ends = [&](int size) { return len == size || (len == size + 1 && data[size] == 0x0D); };

    uint8_t c = data[3];
    if ( c >= 4 && c <= 30 )
    {
        out = { '#', c };
        return ends(4);
    }

    switch ( c )
    {
        case 'B': case 'H': case 'M': case 'V':
            if ( c == 'M' && len > 4 && (data[4] == 'R' || data[4] == 'W') )
            {
                out = { '@', 0 };
                return true;
            }
            if ( len < 5 || (data[4] != '0' && data[4] != '1') )
                return false;
            out = { (char) c, (uint8_t) (data[4] - '0') };
            return ends(5);

        case 'I': case 'R': case 'S':
            if ( len < 5 )
                return false;
            out = { (char) c, data[4] };
            return ends(5);

        case 'T':
            out = { 'T', 0 };
            return ends(4);
    }
    return false;
}
