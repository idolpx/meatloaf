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
//
// -----------------------------------------------------------------------------
// Detection of software fast loaders.
//
// A software fast loader uploads 6502 code into drive RAM with a run of M-W
// commands and then starts it with M-E. Neither command says which loader it
// is, so it is identified the way sd2iec identifies it: by a CRC-16 running
// over every uploaded data byte, looked up in a table of known values, and
// then confirmed by the address the following M-E jumps to.
//
// Two id spaces meet here and they are not the same thing:
//
//   family  - IEC_FP_* in IECConfig.h. This is the bit index in the
//             enable/disable mask, so it names a loader the user can turn on.
//   variant - IEC_FLV_* below. This names one concrete uploaded routine.
//             Several variants share a family: FC3 has load, save and freezed
//             variants, GEOS has one per drive type and version.
//
// The variant numbering mirrors sd2iec's FL_* so its tables transcribe
// directly and stay comparable with upstream.
// -----------------------------------------------------------------------------

#ifndef IEC_FASTLOAD_H
#define IEC_FASTLOAD_H

#include "IECConfig.h"
#include "iec_protocol.h"
#include <stdint.h>
#include <stddef.h>

#define IEC_FLV_NONE                 0
#define IEC_FLV_DREAMLOAD            1
#define IEC_FLV_DREAMLOAD_OLD        2
#define IEC_FLV_TURBODISK            3
#define IEC_FLV_FC3_LOAD             4
#define IEC_FLV_FC3_SAVE             5
#define IEC_FLV_FC3_FREEZED          6
#define IEC_FLV_ULOAD3               7
#define IEC_FLV_GI_JOE               8
#define IEC_FLV_EPYXCART             9
#define IEC_FLV_GEOS_S1_64          10
#define IEC_FLV_GEOS_S1_128         11
#define IEC_FLV_GEOS_S23_1541       12
#define IEC_FLV_GEOS_S23_1571       13
#define IEC_FLV_GEOS_S23_1581       14
#define IEC_FLV_WHEELS_S1_64        15
#define IEC_FLV_WHEELS_S1_128       16
#define IEC_FLV_WHEELS_S2           17
#define IEC_FLV_WHEELS44_S2         18
#define IEC_FLV_WHEELS44_S2_1581    19
#define IEC_FLV_NIPPON              20
#define IEC_FLV_AR6_1581_LOAD       21
#define IEC_FLV_AR6_1581_SAVE       22
#define IEC_FLV_ELOAD1              23
#define IEC_FLV_FC3_OLDFREEZED      24
#define IEC_FLV_MMZAK               25
#define IEC_FLV_N0SD0S_FILEREAD     26
#define IEC_FLV_SAMSJOURNEY         27
#define IEC_FLV_ULTRABOOT           28
#define IEC_FLV_HYPRALOAD           29
#define IEC_FLV_KRILL_SLEEP         30
#define IEC_FLV_KRILL_R58PRE        31
#define IEC_FLV_KRILL_R58           32
#define IEC_FLV_KRILL_R146          33
#define IEC_FLV_KRILL_R159          34
#define IEC_FLV_KRILL_R164          35
#define IEC_FLV_KRILL_R184          36
#define IEC_FLV_KRILL_R186          37
#define IEC_FLV_KRILL_R192          38
#define IEC_FLV_BOOZE               39
#define IEC_FLV_SPINDLE_SLEEP       40
#define IEC_FLV_SPINDLE_21          41
#define IEC_FLV_SPINDLE_22          42
#define IEC_FLV_SPINDLE_23          43
#define IEC_FLV_SPINDLE_3           44
#define IEC_FLV_BITFIRE_SLEEP       45
#define IEC_FLV_BITFIRE_01          46
#define IEC_FLV_BITFIRE_03          47
#define IEC_FLV_BITFIRE_04          48
#define IEC_FLV_BITFIRE_06          49
#define IEC_FLV_BITFIRE_07PRE       50
#define IEC_FLV_BITFIRE_07DBG       51
#define IEC_FLV_BITFIRE_07          52
#define IEC_FLV_BITFIRE_10          53
#define IEC_FLV_BITFIRE_11          54
#define IEC_FLV_BITFIRE_12PR1       55
#define IEC_FLV_BITFIRE_12PR2       56
#define IEC_FLV_BITFIRE_12          57
#define IEC_FLV_BITFIRE_13          58
#define IEC_FLV_SPARKLE_10          59
#define IEC_FLV_SPARKLE_15          60
#define IEC_FLV_SPARKLE_20          61
#define IEC_FLV_SPARKLE_21          62
#define IEC_FLV_SPARKLE_32          63
#define IEC_FLV_TRANSWARP_SLEEP     64
#define IEC_FLV_BKSLOAD             65
#define IEC_FLV_N0SD0S_IFFL         66
#define IEC_FLV_NEC_IFFL            67
#define IEC_FLV_N0SD0S_SNAPLOAD     68
#define IEC_FLV_NOSTALGIA           69

// Byte transfer timing. Which pair applies is a property of the uploaded code,
// so it comes out of the CRC table rather than being decided by the handler.
#define IEC_FLRX_NONE                0
#define IEC_FLRX_GEOS_1MHZ           1
#define IEC_FLRX_GEOS_2MHZ           2
#define IEC_FLRX_GEOS_1581_21        3
#define IEC_FLRX_WHEELS_1MHZ         4
#define IEC_FLRX_WHEELS_2MHZ         5
#define IEC_FLRX_WHEELS44_1541       6
#define IEC_FLRX_WHEELS44_1581       7
#define IEC_FLRX_FC3OF_PAL           8
#define IEC_FLRX_FC3OF_NTSC          9
#define IEC_FLRX_HYPRALOAD_10       10
#define IEC_FLRX_HYPRALOAD_21       11
#define IEC_FLRX_KRILL_58PRE        12
#define IEC_FLRX_KRILL_DATA         13
#define IEC_FLRX_KRILL_RESEND       14
#define IEC_FLRX_KRILL_CLOCK        15
#define IEC_FLRX_BITFIRE_DATA       16
#define IEC_FLRX_BITFIRE_IDATA      17
#define IEC_FLRX_BITFIRE_CLOCK      18
#define IEC_FLRX_BITFIRE_ICLK       19
// CMD HD/FD resident GEOS turbo (gateWay HardDrive/HD1581 drivers): the 1581-2.1
// bit layout, with sample and write points re-derived from the driver's own C64
// routines -- see protocol/geos.cpp. Not from sd2iec; no CRC entry uses it.
#define IEC_FLRX_GEOS_CMDHD         20
// Wheels 64 on a CMD HD (native and emulation drivers): commands arrive with
// the GEOS_CMDHD receive points (Wheels' C64 send writes at the same cycles as
// gateWay's), blocks go out at points derived from Wheels' C64 receive. Not
// from sd2iec, which uses WHEELS_2MHZ for these.
#define IEC_FLRX_WHEELS_CMDHD       21

// CRC-16 with the reflected polynomial 0xA001, initial value 0xFFFF -- the
// routine AVR libc calls _crc16_update and sd2iec calls crc16_update. Its
// published table constants only reproduce with this polynomial; none of the
// esp_rom_crc16_* variants (0x1021 based) will do.
uint16_t iecCrc16Update(uint16_t crc, uint8_t data);
uint16_t iecCrc16Block(uint16_t crc, const uint8_t *data, size_t len);

// The family (IEC_FP_*) a variant belongs to, or 0xFF if the variant is not
// compiled in.
uint8_t iecFastLoadFamily(uint8_t variant);

// The address a U3..U8 / UC..UH command jumps to ($0500 + 3*n), or 0 if "cmd"
// is not one of those commands. Both letter cases are accepted.
uint16_t iecFastLoadUserAddress(const uint8_t *cmd, size_t len);

// Human-readable name of a variant, for logging. Never NULL.
const char *iecFastLoadName(uint8_t variant);

// True when the loader needs the bus to itself: it uses ATN as a clock or
// protocol signal, or it is documented to fail with another drive present.
// The drive that detected it gives the bus to itself with setBusExclusive().
// Bus-silence uploads (the *_SLEEP variants) are not loaders and return false.
bool iecFastLoadRequiresExclusiveBus(uint8_t variant, uint8_t rxtx);

// Per-drive detection state. One instance per drive: each drive has its own
// RAM and receives its own uploads.
class IECFastLoadDetect
{
 public:
  // Feed the data bytes of one M-W. Addresses that carry no loader code are
  // skipped exactly as sd2iec skips them -- see the .cpp. Returns the variant
  // detected so far, IEC_FLV_NONE if nothing matches yet.
  //
  // The lookup runs after every M-W, not only at M-E, because a loader is
  // recognisable part way through its upload while later blocks keep adding
  // to the CRC.
  uint8_t memWrite(uint16_t address, const uint8_t *data, size_t len);

  // Resolve an M-E. Returns the variant to run and writes its handler
  // parameter to *param. Rolls the detection state either way, so call it for
  // every M-E.
  //
  // *matched says whether a table ROW matched, which is not the same question
  // as whether the variant is IEC_FLV_NONE: the catch-all rows carry
  // IEC_FLV_NONE deliberately and are matched on the address alone, for
  // loaders that identify themselves from the M-E command rather than from a
  // CRC of their upload. Dispatch on *matched, not on the variant.
  //
  // catchAll = false skips the catch-all pass, so only a row for the variant
  // this upload identified can match. A U3..U8 jump uses that: it must not
  // land on a catch-all row at $0500 merely because the address matches.
  uint8_t memExec(uint16_t address, uint8_t *param, bool *matched = 0, bool catchAll = true);

  // Called when the drive is reset or initialised.
  void reset();

  // Make `variant` the loader the next M-E falls back to, as though its upload
  // had just been recognised, and `rxtx` the transfer timing. For loaders that
  // are resident in the drive's DOS instead of uploaded: CMD HD/FD drives carry
  // a 1581-compatible GEOS turbo, so CMD's GEOS drivers send `GEOS` and then
  // M-E $040F with nothing for the CRC to see. Any later M-W clears it, as it
  // clears every previous-round detection.
  void setResident(uint8_t variant, uint8_t rxtx);

  // Loaders that come from protocol files (iec_protocol_files.h), for all drives.
  // "rows" stays the caller's.
  static void setFileRows(const IECProtocolRow *rows, uint8_t count);

  // The row of the upload so far that starts at this address, or -1. As with
  // memExec(), a second M-E with no upload in between finds it again.
  int fileRow(uint16_t address) const;

  // Some loaders need a window of the code they upload kept, not just
  // hashed: GEOS stage 1 sends its sector chains XOR-ed with a 256-byte key
  // that only exists inside the upload. sd2iec calls this its capture table.
  // Returns NULL until a full window has been collected.
  //
  // Only compiled where a loader implementation exists to consume it -- the
  // buffer is 256 bytes per drive and the window is dead weight on a board
  // that can only detect.
#ifdef IEC_IMPL_SOFTLOAD
  const uint8_t *capturedData() const { return m_captureDone ? m_capture : NULL; }
#else
  const uint8_t *capturedData() const { return 0; }
#endif

  uint16_t crc() const { return m_crc; }
  uint8_t detected() const { return m_detected; }
  uint8_t rxtx() const { return m_rxtx; }

 private:
  uint16_t m_crc = 0xFFFF;
  uint8_t m_detected = IEC_FLV_NONE;
  uint8_t m_previous = IEC_FLV_NONE;
  uint8_t m_rxtx = IEC_FLRX_NONE;

  uint16_t m_fileCrc = 0;          // the last CRC of this upload that is in a row
  bool m_fileSeen = false, m_execDone = false;

#ifdef IEC_IMPL_SOFTLOAD
  // capture window, see capturedData()
  uint8_t  m_capture[256];
  uint16_t m_captureAddress = 0;
  uint16_t m_captureRemain  = 0;
  uint16_t m_captureOffset  = 0;
  bool     m_captureActive  = false;
  bool     m_captureDone    = false;
#endif
};

#endif
