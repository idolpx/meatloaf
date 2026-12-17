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

// The disk-image model of the IEC host's "iec dump/write/copy": image
// formats and their geometry, the physical drive type, which image a drive
// dumps to or can be written from, and D64-style error bytes. Pure data with
// no device includes, so test/native/test_iec_disk_image compiles it directly.

#ifndef IEC_DISK_IMAGE_H
#define IEC_DISK_IMAGE_H

#include <stddef.h>
#include <stdint.h>

enum IECImageFormat : uint8_t {
    IEC_IMG_D64,      // 1541: 35 tracks, 683 blocks
    IEC_IMG_D71,      // 1571 double-sided: 70 tracks, 1366 blocks
    IEC_IMG_D81,      // 1581: 80 tracks x 40, 3200 blocks
    IEC_IMG_DNP,      // CMD native partition: N tracks x 256
    IEC_IMG_DHD,      // a whole CMD HD
    IEC_IMG_UNKNOWN
};

enum IECDriveType : uint8_t {
    IEC_DRV_UNKNOWN,
    IEC_DRV_1541,
    IEC_DRV_1571,
    IEC_DRV_1581,
    IEC_DRV_CMD_HD,
    IEC_DRV_CMD_FD,
    IEC_DRV_CMD_RAMLINK,
    IEC_DRV_CMD_RD,
    IEC_DRV_SD2IEC      // named by its UI reply; serves image files, not a fixed disk
};

struct IECGeometry {
    IECImageFormat fmt;
    uint16_t       tracks;
    uint32_t       blocks;  // 256-byte blocks; 0 when the size is not fixed (DHD)
};

// nativeTracks is the track count of a DNP (a CMD native partition); ignored
// for every other format.
IECGeometry    iecGeometry(IECImageFormat fmt, uint16_t nativeTracks = 0);
// Sectors on a track, 0 for a track the format does not have. D71 side 2
// (tracks 36-70) repeats the 1541 zones.
uint16_t       iecSectorsPerTrack(IECImageFormat fmt, uint16_t track);
// Image file size: 256 bytes per block, plus one error byte per block.
uint32_t       iecImageSize(const IECGeometry& g, bool withErrors);
// By the file extension, case-insensitive; UNKNOWN for anything else.
IECImageFormat iecFormatFromName(const char* filename);
// The type byte of a CMD G-P record: 1 native, 2 1541, 3 1571, 4 1581.
IECImageFormat iecFormatFromPartitionType(uint8_t cmdType);

// Classify a drive from its ROM bytes, as C64 OS does: M-R $FEA4 (CMD "HD",
// "FD", "RL", "RD"), M-R $A6E8 ("58" = 1581), M-R $E5C5 ("57" = 1571, "54" =
// 1541). The UI status text is the fallback. Any argument may be all zeros /
// nullptr when that probe got no answer.
IECDriveType   iecClassifyDrive(const uint8_t fea4[2], const uint8_t a6e8[2],
                                const uint8_t e5c5[2], const char* uiStatus);
const char*    iecDriveName(IECDriveType t);

// The image format a whole-drive dump produces. requested is the format the
// file name asks for (UNKNOWN = the drive's own). Returns UNKNOWN and sets
// *why when the drive cannot produce it.
IECImageFormat iecChooseDumpFormat(IECDriveType drive, IECImageFormat requested,
                                   const char** why);
// Whether an image may be written to a drive. partitionFmt is the format of
// the selected CMD partition (UNKNOWN when no partition is used).
bool           iecCanWrite(IECDriveType drive, IECImageFormat partitionFmt,
                           IECImageFormat image, const char** why);

// D64/D71/D81 error byte for a DOS status: 0/1 -> 0x01 (no error), 20..29 ->
// code - 18, anything else 0 (not a read error a disk can carry).
uint8_t        iecErrorByte(uint8_t dosCode);

// Error bookkeeping of a dump: one D64-style error byte per block (0x01 = OK).
// errorBytes points at caller storage of `blocks` bytes.
struct IECDumpTally {
    uint32_t blocks;
    uint32_t errors;
    uint8_t* errorBytes;
    void reset();                                  // all 0x01, errors 0
    void record(uint32_t idx, uint8_t dosCode);    // a drive error marks the byte
    bool any() const { return errors != 0; }
};

// Abort policy: a FATAL block result already includes the mover's retries,
// so the first one ends the dump.
bool iecDumpShouldAbort(uint8_t consecutiveFatal);

// The N0 command that formats a 1571 disk double-sided before a D71 is written
// to it: "N0:D71,<id>" with the image's own disk id, so the sector headers
// match its BAM. An id the command would misparse (a comma, colon, wildcard,
// '=' or a byte outside $20-$7E) becomes "71". The name does not matter: the
// image's 18/0 is written over it.
void iecFormatCommand(char* out, size_t size, uint8_t id0, uint8_t id1);

// The sectors on the same track that a cut-short "U2 2 0 <t> <s>" can write
// instead of s: the drive runs the prefix it received when the host gives up
// on the command, and every cut that leaves at least one sector digit is a
// complete command (s/10, and s/100 for a three-digit DNP sector). Returns how
// many were stored in out (0-2).
uint8_t iecU2StrayTargets(uint8_t s, uint8_t out[2]);

// The block of t/s counted from 1/0 in the image's order (track by track).
uint32_t iecBlockIndex(IECImageFormat fmt, uint16_t t, uint8_t s);

#endif // IEC_DISK_IMAGE_H
