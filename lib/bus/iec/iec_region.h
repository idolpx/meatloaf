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

#ifndef IEC_REGION_H
#define IEC_REGION_H

#include "iec_image.h"

struct IECRegionStats
{
  uint32_t loads = 0, lastUs = 0, worstUs = 0;
};

// The part of IRAM that the IEC protocols, the fast loaders and host mode share.
// Their timed code is linked for the same address (iec_overlay.ld) and kept in flash;
// the image that is needed is copied in. In a build without the overlay all of it is resident
// and there is nothing to copy.
//
// Nothing may run in the region, or be about to, while load() copies.
class IECRegion
{
 public:
  // Before the first load(). Loads Standard. Does not return if the region cannot
  // be used, because no bus code could run then. Does nothing when it is called
  // again (iec wake): the bus task may be using the region.
  void begin();

  void load(IECImage image);          // nothing to do for None, or if it is current
  IECImage current() const { return m_current; }
  bool verify(IECImage image) const;  // the region holds exactly this image
  static bool swaps();                // false in a build without the overlay

  // The same load from a file on flash or SD (iec_region_file.cpp). The file passes
  // through IEC_IMAGE_FILE_BYTES on the caller's stack, which must be internal RAM,
  // and is checked there: a bad file leaves the region alone. Returns what is wrong,
  // or nullptr. A file is only good for the firmware that saved it, because the code
  // calls resident functions by address.
  const char *loadFile(IECImage image, const char *path);
  static const char *saveFile(IECImage image, const char *path);

  // Code that is not one of the images. current() is None after it, so the next
  // load() copies.
  void loadCode(const uint32_t *code, uint32_t words);
  static uint32_t address();          // where the region is, 0 in a build without it

  const IECRegionStats &stats() const { return m_stats; }
  void resetStats() { m_stats = {}; }

 private:
  bool m_begun = false;
  volatile IECImage m_current = IECImage::None;
  IECRegionStats m_stats;
};

struct IECImageFileHeader
{
  uint32_t magic, address, words, crc;   // address: where the code is linked to run
};
constexpr uint32_t IEC_IMAGE_FILE_BYTES = sizeof(IECImageFileHeader) + IEC_IMAGE_MAX_WORDS * 4;

// Make the region writable, if this build has one, and set up memory protection.
// The ESP32 needs nothing; see iec_region_s3.cpp.
bool iecRegionUnlock();

#endif
