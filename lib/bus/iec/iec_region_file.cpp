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

#include "iec_region.h"

#include <esp_rom_crc.h>
#include <algorithm>
#include <fcntl.h>
#include <string.h>
#include <unistd.h>

extern "C" {
extern uint32_t _iec_region_start[] __attribute__((weak));
extern const uint32_t iec_image_store[];
}

static constexpr uint32_t FILE_MAGIC = 0x31504C4D;   // "MLP1"

static uint32_t codeCrc(const void *code, uint32_t words)
{
  return esp_rom_crc32_le(0, (const uint8_t *) code, words * 4);
}

const char *IECRegion::saveFile(IECImage image, const char *path)
{
  const uint32_t entry = iec_image_store[(uint8_t) image - 1];
  if( !swaps() || !iecImageStored(entry) ) return "not in this build";

  const uint32_t *code = iec_image_store + iecImageStart(entry);
  const uint32_t words = iecImageWords(entry);
  const IECImageFileHeader header = { FILE_MAGIC, (uint32_t) (uintptr_t) _iec_region_start,
                                      words, codeCrc(code, words) };

  int file = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
  if( file < 0 ) return "cannot create the file";
  bool ok = write(file, &header, sizeof(header)) == (ssize_t) sizeof(header);
  // Through RAM: the SDMMC driver of ESP-IDF 5.5 sends whole sectors straight from the
  // address it is given, which reads as zeros when that is in flash.
  uint32_t part[64];
  for(uint32_t done = 0; ok && done < words; )
  {
    const uint32_t count = std::min<uint32_t>(words - done, 64);
    memcpy(part, code + done, count * 4);
    ok = write(file, part, count * 4) == (ssize_t) (count * 4);
    done += count;
  }
  if( close(file) != 0 ) ok = false;
  return ok ? nullptr : "cannot write the file";
}

uint32_t IECRegion::address()
{
  return (uint32_t) (uintptr_t) _iec_region_start;
}

void IECRegion::loadCode(const uint32_t *code, uint32_t words)
{
  // As in load()
  m_current = IECImage::None;
  volatile uint32_t *to = _iec_region_start;
  for(uint32_t i = 0; i < words; i++) to[i] = code[i];
  __asm__ __volatile__("memw\nisync");
  m_stats.loads++;
}

// noinline: the buffer is on the stack only while this runs
const char * __attribute__((noinline)) IECRegion::loadFile(IECImage image, const char *path)
{
  if( !swaps() ) return "this board keeps all protocols resident";

  int file = open(path, O_RDONLY);
  if( file < 0 ) return "cannot open the file";

  struct { IECImageFileHeader header; uint32_t code[IEC_IMAGE_MAX_WORDS]; } data;
  static_assert(sizeof(data) == IEC_IMAGE_FILE_BYTES);
  uint32_t size = 0;
  ssize_t got;
  while( size < sizeof(data) && (got = read(file, (uint8_t *) &data + size, sizeof(data) - size)) > 0 )
    size += got;
  close(file);

  const IECImageFileHeader &header = data.header;
  if( size < sizeof(header) || header.magic != FILE_MAGIC ) return "not a protocol file";
  if( header.address != (uint32_t) (uintptr_t) _iec_region_start ) return "for another chip or build";
  if( header.words == 0 || header.words > IEC_IMAGE_MAX_WORDS ) return "too large";
  if( size != sizeof(header) + header.words * 4 ) return "wrong size";
  if( codeCrc(data.code, header.words) != header.crc ) return "damaged";

  loadCode(data.code, header.words);
  m_current = image;
  return nullptr;
}
