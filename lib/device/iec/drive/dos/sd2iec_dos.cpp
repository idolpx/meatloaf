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

// The command channel, part 2 of 3: the SD2IEC extensions
// (http://www.n2dvm.com/UIEC.pdf) and the CMD HD/FD partition commands. Tried
// after the CBM DOS commands, before the Meatloaf ones.
//
// https://c64os.com/post/sd2iecdocumentation
//
//   cbm_dos.cpp       CBM DOS 2.6 / 1581
//   sd2iec_dos.cpp    this file
//   meatloaf_dos.cpp  Meatloaf's own commands

#if defined(BUILD_IEC)

#include "cbm_dos.h"
#include "open_spec.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <sys/time.h>
#include <memory>

#include "../../drive.h"
#include "../../../../meatloaf/media/hd/dhd.h"
#include "../../../../meatloaf/media/hd/hdd.h"

#include "mlConfig.h"
#include "utils.h"
#include "time_converter.h"

#include "../../../../../include/debug.h"
#include "../../../../../include/cbm_defines.h"


// Only decides WHICH command it is; each has its own function below.
bool CbmDos::cmdSd2iec(std::string& command, size_t colon_position)
{
    switch ( command[0] )
    {
        case 'C':
            // CP<n> / C{Shift-P}<byte>. The binary form's second byte is $D0 on
            // the wire (C64 OS sends it); testing for 'p' never matched it.
            if ( isPartitionCommand(m_raw, m_rawLen) || command[1] == 'p' )
                return cmdChangePartition(command);
            break;

        case 'E':
            if ( command[1] == '-' )
                Debug_printv("eeprom");                   // E-x: not implemented
            break;

        case 'G':
            // GEOS (CMD HD/FD): CMD's GEOS drivers send "GEOS\0" before their
            // first M-E $040F. The CR-strip leaves the NUL in place.
            if ( command.compare(0, 4, "GEOS") == 0 &&
                 ( command.size() == 4 || (command.size() == 5 && command[4] == '\0') ) )
            {
                cmdGeos();
                return true;
            }
            // G-P[<partition>]: CMD partition info
            if ( command.size() >= 3 && command[1] == '-' && command[2] == 'P' )
            {
                cmdGetPartitionInfo();
                return true;
            }
            break;

        case 'M':
            if ( command[1] == 'D' )
            {
                cmdMakeDirectory(command.substr(colon_position + 1));
                return true;
            }
            break;

        case 'P':
            if ( isBarePwd(command) )
            {
                cmdPrintWorkingDirectory();
                return true;
            }
            break;

        case 'R':
            if ( command[1] == 'D' )
            {
                cmdRemoveDirectory(command.substr(colon_position + 1));
                return true;
            }
            break;

        case 'S':
            // S-D / S-<n> swap drive number, S-C SCSI command: accepted, not implemented
            if ( command[1] == '-' && command.size() > 2 &&
                 (command[2] == 'D' || command[2] == 'C' || mstr::isNumeric(&command[2])) )
            {
                Debug_printv("S-%c not implemented", command[2]);
                return true;
            }
            break;

        case 'T':
            if ( command[1] == '-' && command.size() > 2 )
            {
                if ( command[2] == 'R' )
                    cmdReadTime(command);
                else if ( command[2] == 'W' && command.size() > 3 && command[3] == 'Z' )
                    cmdSetTimezone(command, colon_position);
                else if ( command[2] == 'W' )
                    cmdSetTime(command, colon_position);
                else
                    m_host.dosSetStatus(ST_SYNTAX_INVALID);
                return true;
            }
            break;

        case 'W':
            // W-0 / W-1 write protect off/on.
            if ( command[1] == '-' && command.size() > 2 &&
                 (command[2] == '0' || command[2] == '1') )
            {
                bool enable = command[2] == '1';
                m_host.dosSetWriteProtected(enable);
                Debug_printv("write protect %s", enable ? "enabled" : "disabled");
                m_host.dosSetStatus(ST_OK);
                return true;
            }
            break;

        case 'X':
            // XR:{name} loads a drive ROM. X? answers sd2iec's long version
            // status, 09 (ERROR_LONGVERSION): it is how software tells an
            // sd2iec-class drive from the rest - C64 OS's IEC.LIB.R takes a
            // reply starting "09" as SD2IEC, and nothing else a plain DNP
            // could answer marks the drive as one that holds subdirectories.
            // The other X commands (X{0-4}, XB+/-, X{0-7}={0-15}, XD?,
            // XJ+/-, XF+/-, XS, XW) are not implemented.
            if ( command == "X?" )
            {
                m_host.dosSetStatus(ST_LONGVERSION);
                return true;
            }
            // XE<0-4> / XE+ / XE-: sd2iec's x00 extension mode. The older
            // C64 OS (IEC.LIB.R -> SD2IEC.R) sends XE2 to every drive that
            // answered X? with 09 and loops when it gets 31. The mode is
            // remembered and reported; Meatloaf's x00 handling is still
            // governed by settings.directory.x00_header_names.
            if ( command[1] == 'E' )
            {
                if ( !parseExtensionMode(command, &m_extMode, &m_extHide) )
                {
                    m_host.dosSetStatus(ST_SYNTAX_UNKNOWN);
                    return true;
                }
                char line[32];
                int n = snprintf(line, sizeof(line), "%02d,%s,%02d,00\r", ST_STATUS,
                                 extensionModeStatus(m_extMode, m_extHide).c_str(),
                                 m_host.dosDeviceNumber());
                m_host.dosSetStatusData(line, (uint8_t) n);
                return true;
            }
            if ( command[1] == 'R' && colon_position )
            {
                cmdSetRom(command.substr(colon_position + 1));
                return true;
            }
            break;

        default:
            break;
    }

    return false;
}


// --- MD, RD, PWD ----------------------------------------------------------------

// MD:path. Inside a container a new directory is a fresh image (format), on a
// host filesystem it is mkdir().
void CbmDos::cmdMakeDirectory(const std::string& arg)
{
    if ( m_host.dosWriteProtected() )
    {
        m_host.dosSetStatus(ST_WRITE_PROTECT_ON);
        return;
    }

    std::string path = fromWire(arg);

    // MD:name.hdd makes a new, empty IDE64 CFS image
    if ( HDDImageRegistry::isImageName(path) )
    {
        m_host.dosSetStatus(HDDImageRegistry::createImage(mediaPath(path)));
        invalidateListings();
        return;
    }

    // MD:name.dhd (or .d1m .d2m .d4m) makes a new, empty CMD container
    if ( DHDImageRegistry::isContainerName(path) )
    {
        m_host.dosSetStatus(DHDImageRegistry::createImage(mediaPath(path)));
        invalidateListings();
        return;
    }

    Debug_printv("make directory path[%s]", path.c_str());
    std::unique_ptr<MFile> f(m_host.dosCwd()->cd(path));
    if ( f == nullptr )
    {
        Debug_printv("make directory failed");
        m_host.dosSetStatus(ST_WRITE_VERIFY);
        return;
    }

    // Inside a disk image: a CMD native subdirectory (D64MFile::mkDir()).
    if ( !f->pathInStream.empty() )
    {
        if ( f->exists() )
            m_host.dosSetStatus(ST_FILE_EXISTS);
        else if ( !f->isWritable )
            m_host.dosSetStatus(ST_WRITE_PROTECT_ON);
        else if ( f->mkDir() )
            invalidateListings();
        else
            m_host.dosSetStatus(f->last_status ? f->last_status : ST_WRITE_VERIFY);
        return;
    }

    if ( f->sourceFile != nullptr )
    {
        if ( f->sourceFile->exists() )
        {
            Debug_printv("directory exists");
            m_host.dosSetStatus(ST_FILE_EXISTS);
        }
        else if ( !f->sourceFile->isWritable )
        {
            Debug_printv("not writable");
            m_host.dosSetStatus(ST_WRITE_PROTECT_ON);
        }
        else if ( f->format("meatloaf,01") )
        {
            Debug_printv("format ok");
            return;
        }
    }

    if ( f->exists() )
    {
        Debug_printv("directory exists");
        m_host.dosSetStatus(ST_FILE_EXISTS);
    }
    else if ( !f->isWritable )
    {
        Debug_printv("not writable");
        m_host.dosSetStatus(ST_WRITE_PROTECT_ON);
    }
    else if ( f->mkDir() )
    {
        Debug_printv("mkdir ok");
    }
    else
    {
        Debug_printv("make directory failed");
        m_host.dosSetStatus(ST_WRITE_VERIFY);
    }
}

void CbmDos::cmdRemoveDirectory(const std::string& arg)
{
    if ( m_host.dosWriteProtected() )
    {
        m_host.dosSetStatus(ST_WRITE_PROTECT_ON);
        return;
    }

    std::string path = fromWire(arg);
    Debug_printv("remove directory path[%s]", path.c_str());
    std::unique_ptr<MFile> f(m_host.dosCwd()->cd(path));
    if ( f == nullptr )
        return;
    // Inside a disk image: a CMD native DIR. VICE answers 01,FILES SCRATCHED
    // with 1 when it went and 0 when the directory is not empty.
    if ( !f->pathInStream.empty() )
    {
        if ( !f->isWritable )
            m_host.dosSetStatus(ST_WRITE_PROTECT_ON);
        else if ( f->rmDir() )
        {
            m_host.dosSetStatus(ST_SCRATCHED, 1, 0);
            invalidateListings();
        }
        else if ( f->isDirectory() )
            m_host.dosSetStatus(ST_SCRATCHED, 0, 0);    // not empty
        else
            m_host.dosSetStatus(ST_FILE_NOT_FOUND);
        return;
    }
    if ( !f->exists() )
        m_host.dosSetStatus(ST_FILE_NOT_FOUND);
    else if ( !f->isWritable )
        m_host.dosSetStatus(ST_WRITE_PROTECT_ON);
    else if ( !f->rmDir() )
        m_host.dosSetStatus(ST_WRITE_VERIFY);
}

void CbmDos::cmdPrintWorkingDirectory()
{
    Debug_printv("print working directory");
    std::string path = toWire(m_host.dosCwd()->url);
    path += "\r";
    m_host.dosSetStatusData((const char *) path.c_str(), path.length());
}


// --- XR -------------------------------------------------------------------------

void CbmDos::cmdSetRom(const std::string& arg)
{
    std::string name = fromWire(arg);
    Debug_printv("rom[%s]", name.c_str());
    // It used to break out of the switch here, so the final 31 overwrote the 62.
    if ( !m_host.dosMemory().setROM(name) )
        m_host.dosSetStatus(ST_FILE_NOT_FOUND);
}


// --- T-R, T-W ------------------------------------------------------------------

// T-RA / T-RI / T-RD / T-RB read the clock in each format, T-RZ the timezone.
void CbmDos::cmdReadTime(const std::string& command)
{
    time_t tt = time(nullptr);
    struct tm *tinfo = localtime(&tt);

    uint8_t buf[IECFILEDEVICE_STATUS_BUFFER_SIZE];
    size_t len = 0;
    char form = command.size() > 3 ? command[3] : 0;

    switch ( form )
    {
        case 'A': len = TimeConverter::toAsciiTime(tinfo, buf, sizeof(buf));   break;
        case 'I': len = TimeConverter::toIsoTime(tinfo, buf, sizeof(buf));     break;
        case 'D': len = TimeConverter::toDecimalTime(tinfo, buf, sizeof(buf)); break;
        case 'B': len = TimeConverter::toBcdTime(tinfo, buf, sizeof(buf));     break;
        case 'Z':
        {
            const char *tz_value = getenv("TZ");
            std::string tz = toWire(tz_value != nullptr ? tz_value : "UTC");
            Debug_printv("read TIMEZONE [%s]", tz.c_str());
            len = std::min(tz.size(), sizeof(buf));
            memcpy(buf, tz.data(), len);
            break;
        }
        default:
            // vdrive_command_time: anything but A/D/B (and our I/Z)
            m_host.dosSetStatus(ST_SYNTAX_INVALID);
            return;
    }
    m_host.dosSetStatusData((const char *) buf, len);
}

// T-WZ:<IANA name> sets the timezone and keeps it across a reboot.
void CbmDos::cmdSetTimezone(const std::string& command, size_t colon_position)
{
    std::string tz = colon_position ? command.substr(colon_position + 1) : mstr::drop(command, 4);
    tz = fromWire(tz);
    mstr::trim(tz);
    mstr::replaceAll(tz, " ", "_");
    Debug_printv("write TIMEZONE [%s]", tz.c_str());

    const char *posix_tz = iana_to_posix_tz(tz);
    setenv("TZ", posix_tz ? posix_tz : tz.c_str(), 1);
    tzset();

    // Persist the IANA name (not the resolved POSIX string) so mlConfig.load()
    // re-resolves it the same way on the next boot.
    json_object_at(mlConfig.data(), "preferences")["timezone"] = tz;
    mlConfig.save();
}

// CP / C{Shift-P} on media with no partition table (anything but a CMD or CFS
// image). sd2iec presents such a device as ONE partition, number 1: CP1 answers
// 02,PARTITION SELECTED,01,00 and changes nothing, any other number 77. C64 OS
// selects the partition of every file reference this way before its CD and
// requires the 02 - a 31 here stopped it loading its drivers from a plain DNP.
// CmdHdDos and Ide64Dos override this.
bool CbmDos::cmdChangePartition(const std::string& command)
{
    int pnum = parsePartitionCommand(m_raw, m_rawLen);
    if ( pnum < 0 && command.size() > 2 && command[1] == 'p' )   // already-decoded form
        pnum = (uint8_t) command[2];
    if ( pnum < 0 || pnum > 255 )
        m_host.dosSetStatus(ST_SYNTAX_UNKNOWN);                 // 30 - not a partition number
    else if ( pnum == 1 )
        m_host.dosSetStatus(ST_PARTITION_SELECTED, 1, 0);
    else
        m_host.dosSetStatus(ST_PARTITION_ILLEGAL, (uint8_t) pnum, 0);
    return true;
}


// CP<n> (text) and C{Shift-P}<byte> (binary), for media that have partitions.
bool CbmDos::partitionFromCommand(const std::string& command)
{
    // Binary arguments come from m_raw: `command` is CR-stripped, and $0D is a
    // valid partition byte in the C{Shift-P} form.
    int pnum = parsePartitionCommand(m_raw, m_rawLen);
    if ( pnum < 0 && command.size() > 2 && command[1] == 'p' )
        pnum = (uint8_t) command[2];
    // -1 (unparseable) and >255 are rejected by changePartition() with 30.
    m_host.dosChangePartition(pnum);
    return true;
}


// T-WA / T-WI take text, T-WD / T-WB the 8 binary bytes T-RD / T-RB return.
// The clock is the system clock; there is no RTC to keep it across a reboot.
void CbmDos::cmdSetTime(const std::string& command, size_t colon)
{
    struct tm t = {};
    bool ok = false;
    char form = command.size() > 3 ? command[3] : 0;

    if ( form == 'A' || form == 'I' )
    {
        // The text follows the four command letters (sd2iec: T-WA<text>). Not
        // the first colon: the time itself has colons, so that took "04:05"
        // out of "T-WI2030-01-02T03:04:05". One leading ':' is allowed.
        (void) colon;
        std::string text = command.substr(4);
        if ( !text.empty() && text[0] == ':' )
            text.erase(0, 1);
        mstr::trim(text);
        ok = form == 'A' ? TimeConverter::fromAsciiTime((const uint8_t *) text.data(), text.size(), &t)
                         : TimeConverter::fromIsoTime((const uint8_t *) text.data(), text.size(), &t);
    }
    else if ( (form == 'D' || form == 'B') && m_raw != nullptr && m_rawLen > 4 )
    {
        // raw: any of the eight bytes may be $0D
        ok = form == 'D' ? TimeConverter::fromDecimalTime(m_raw + 4, m_rawLen - 4, &t)
                         : TimeConverter::fromBcdTime(m_raw + 4, m_rawLen - 4, &t);
    }
    else
    {
        m_host.dosSetStatus(ST_SYNTAX_INVALID);
        return;
    }

    time_t when = ok ? mktime(&t) : (time_t) -1;
    if ( when == (time_t) -1 )
    {
        m_host.dosSetStatus(ST_SYNTAX_UNKNOWN);
        return;
    }

    struct timeval tv = { when, 0 };
    settimeofday(&tv, nullptr);
    Debug_printv("clock set to %s", ctime(&when));
    m_host.dosSetStatus(ST_OK);
}



// R-P, D-P and GEOS on media with no partition table: 31. CmdHdDos overrides
// them and G-P.
// G-P[<partition>] with no partition table: sd2iec's single-partition answer
// (buildSinglePartitionInfo()). No byte, or 255, means the current one - 1.
void CbmDos::cmdGetPartitionInfo()
{
    int arg = parseGetPartition(m_raw, m_rawLen);
    if ( arg == -2 )
    {
        m_host.dosSetStatus(ST_SYNTAX_INVALID);
        return;
    }
    uint8_t part = (arg < 0) ? 1 : (uint8_t) arg;
    uint8_t reply[31];
    buildSinglePartitionInfo(part, 1 /* native */, reply);
    m_host.dosSetStatusData((const char *) reply, sizeof(reply));
}

void CbmDos::cmdGeos() { m_host.dosSetStatus(ST_SYNTAX_INVALID); }
void CbmDos::cmdRenamePartition(const std::string& arg) { (void) arg; m_host.dosSetStatus(ST_SYNTAX_INVALID); }
void CbmDos::cmdDeletePartition() { m_host.dosSetStatus(ST_SYNTAX_INVALID); }

#endif // BUILD_IEC
