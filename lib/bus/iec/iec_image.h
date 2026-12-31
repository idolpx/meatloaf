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

#ifndef IEC_IMAGE_H
#define IEC_IMAGE_H

#include <stdint.h>

// The timed IEC code that is loaded into the shared IRAM region (iec_region.h):
// value, linker section .iec_img.<name>, name for people. iec_overlay.ld lists the
// sections in the same order. A loader is one image with everything its byte
// routines call; loaders that share a byte routine share an image.
#define IEC_IMAGES(X) \
  X(Standard,     std,       "standard")        \
  X(JiffyDOS,     jiffy,     "jiffydos")        \
  X(Host,         host,      "host")            \
  X(Fast,         fast,      "fast")            \
  X(FastDevice,   fastdev,   "fast serial")     \
  X(DolphinDOS,   dolphin,   "dolphindos")      \
  X(Epyx,         epyx,      "epyx")            \
  X(FC3,          fc3,       "fc3")             \
  X(FC3OldFreeze, fc3old,    "fc3 old freezer") \
  X(AR6,          ar6,       "ar6")             \
  X(HypraLoad,    hypraload, "hypra-load")      \
  X(Turbodisk,    turbodisk, "turbodisk")       \
  X(GEOS,         geos,      "geos/wheels")     \
  X(ULoad3,       uload3,    "uload3/eload1")   \
  X(Clocked,      clocked,   "atn-clocked")     \
  X(N0SD0S,       n0sd0s,    "n0sd0s")          \
  X(DreamLoad,    dreamload, "dreamload")       \
  X(GIJoe,        gijoe,     "gi joe")          \
  X(Nippon,       nippon,    "nippon")          \
  X(MMZak,        mmzak,     "mmzak")           \
  X(Nostalgia,    nostalgia, "nostalgia")       \
  X(NecIffl,      neciffl,   "nec iffl")        \
  X(BKSLoad,      bksload,   "bksload")         \
  X(SamsJourney,  sams,      "sam's journey")   \
  X(Transwarp,    transwarp, "transwarp")       \
  X(Ultraboot,    ultraboot, "ultraboot")

#define IEC_IMAGE_VALUE(value, section, name) value,
#define IEC_IMAGE_NAME(value, section, name) name,
#define IEC_IMAGE_ONE(value, section, name) +1

enum class IECImage : uint8_t { None, IEC_IMAGES(IEC_IMAGE_VALUE) };

constexpr uint8_t IEC_IMAGE_COUNT = 0 IEC_IMAGES(IEC_IMAGE_ONE);   // without None

inline const char *iecImageName(IECImage image)
{
  static const char *const names[] = { "none", IEC_IMAGES(IEC_IMAGE_NAME) };
  return names[(uint8_t) image];
}

// Which image a transfer with the computer needs. SpeedDOS code is resident:
// None means leave the region as it is.
constexpr IECImage iecTransferImage(bool jiffy, bool fast, bool dolphin, bool speeddos)
{
  return jiffy    ? IECImage::JiffyDOS
       : fast     ? IECImage::FastDevice
       : dolphin  ? IECImage::DolphinDOS
       : speeddos ? IECImage::None
                  : IECImage::Standard;
}

// The images that only a fast loader's session or transfer uses
constexpr bool iecIsLoaderImage(IECImage image)
{
  return image > IECImage::DolphinDOS;
}

// The flash table starts with one word for each image: where it starts in the table
// (high half) and its length (low half), both in words. tools/iec_image_store.py
// fills it. 0 words: the build has no code for this image. In a table that was not
// filled the first word is a marker, which reads as an impossible length.
constexpr uint32_t IEC_IMAGE_MAX_WORDS = 1024;
constexpr uint32_t iecImageStart(uint32_t entry) { return entry >> 16; }
constexpr uint32_t iecImageWords(uint32_t entry) { return entry & 0xFFFF; }
constexpr bool iecImageStored(uint32_t entry)
{
  return iecImageWords(entry) > 0 && iecImageWords(entry) <= IEC_IMAGE_MAX_WORDS;
}

// Keeps the bus task and host mode from using the region at the same time. Each side
// says that it wants in before it looks at the other one, and the order of the two is
// kept (sequentially consistent), so at least one of them sees the other. The bus task
// never waits: while the host waits or runs, it stays out.
//
// The compiler's atomics and not std::atomic: debug builds call the member functions
// of std::atomic, in flash, and timed code asks hostIsIn().
class IECRegionGate
{
 public:
  // Bus task: false means stay out for this pass
  inline __attribute__((always_inline)) bool enterBus()
  {
    __atomic_store_n(&m_bus, true, __ATOMIC_SEQ_CST);
    if( !__atomic_load_n(&m_host, __ATOMIC_SEQ_CST) ) return true;
    leaveBus();
    return false;
  }
  inline __attribute__((always_inline)) void leaveBus() { __atomic_store_n(&m_bus, false, __ATOMIC_SEQ_CST); }

  // Host: ask, then call enterHost() until it is true before using the region
  void requestHost() { __atomic_store_n(&m_host, true, __ATOMIC_SEQ_CST); }
  bool enterHost()
  {
    if( __atomic_load_n(&m_bus, __ATOMIC_SEQ_CST) ) return false;
    __atomic_store_n(&m_hostIn, true, __ATOMIC_SEQ_CST);
    return true;
  }
  void releaseHost()
  {
    __atomic_store_n(&m_hostIn, false, __ATOMIC_SEQ_CST);
    __atomic_store_n(&m_host, false, __ATOMIC_SEQ_CST);
  }

  // Host mode drives the lines, not only asked for them
  inline __attribute__((always_inline)) bool hostIsIn() const { return __atomic_load_n(&m_hostIn, __ATOMIC_SEQ_CST); }

 private:
  bool m_bus = true;     // until the first pass ends: before that nothing is set up
  bool m_host = false, m_hostIn = false;
};

#endif
