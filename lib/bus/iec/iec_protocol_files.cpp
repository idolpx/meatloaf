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

#include "IECConfig.h"

#ifdef IEC_PROTOCOL_FILES

#include "fastload.h"
#include "iec_protocol_files.h"
#include "iec_region.h"

#include <esp_attr.h>
#include <esp_rom_crc.h>
#include <esp_heap_caps.h>
#include <esp_system.h>
#include <fcntl.h>
#include <mbedtls/sha256.h>
#include <memory>
#include <nvs.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static const char NVS_SPACE[] = "iecprotocol";
static const char NVS_KEY[] = "files";

struct Files
{
  IECProtocolFiles::Entry entries[IECProtocolFiles::MAX];
  IECProtocolRow rows[IECProtocolFiles::MAX * IEC_PROTOCOL_ROWS];
};
static Files *s_files = nullptr;        // made when it is needed, never freed

struct FileData
{
  IECProtocolHeader header;
  uint32_t code[IEC_IMAGE_MAX_WORDS];
};

// Not cleared by a restart. Anything can be in it after power-on.
static constexpr uint32_t RUNNING_MAGIC = 0x4D4C5000;      // the entry is in the low byte
static RTC_NOINIT_ATTR uint32_t s_running;


static bool needFiles()
{
  if( !s_files ) s_files = (Files *) calloc(1, sizeof(Files));
  return s_files != nullptr;
}

// Give the detection the files that may run
static void publishRows()
{
  for(uint8_t i = 0; i < IECProtocolFiles::MAX; i++)
  {
    const IECProtocolFiles::Entry &e = s_files->entries[i];
    const bool usable = e.path[0] && !e.crashed
                        && !iecProtocolProblem(e.header, IECRegion::address(), IEC_IMAGE_MAX_WORDS);
    for(uint8_t r = 0; r < IEC_PROTOCOL_ROWS; r++)
    {
      IECProtocolRow row = e.header.rows[r];
      if( !usable || row.used != 1 ) row = {};
      s_files->rows[i * IEC_PROTOCOL_ROWS + r] = row;
    }
  }
  IECFastLoadDetect::setFileRows(s_files->rows, IECProtocolFiles::MAX * IEC_PROTOCOL_ROWS);
}

static bool save()
{
  nvs_handle_t nvs;
  if( nvs_open(NVS_SPACE, NVS_READWRITE, &nvs) != ESP_OK ) return false;
  const bool ok = nvs_set_blob(nvs, NVS_KEY, s_files->entries, sizeof(s_files->entries)) == ESP_OK
                  && nvs_commit(nvs) == ESP_OK;
  nvs_close(nvs);
  return ok;
}

// Read and check the whole file
static const char *readFile(const char *path, FileData &data, uint8_t sha[32])
{
  int file = open(path, O_RDONLY);
  if( file < 0 ) return "cannot open the file";
  uint32_t size = 0;
  ssize_t got;
  while( size < sizeof(data) && (got = read(file, (uint8_t *) &data + size, sizeof(data) - size)) > 0 )
    size += got;
  uint8_t more;
  const bool tooLong = size == sizeof(data) && read(file, &more, 1) != 0;
  close(file);

  if( size < sizeof(data.header) ) return "not a protocol file";
  const char *problem = iecProtocolProblem(data.header, IECRegion::address(), IEC_IMAGE_MAX_WORDS);
  if( problem ) return problem;
  if( tooLong || size != sizeof(data.header) + data.header.words * 4 ) return "wrong size";
  if( esp_rom_crc32_le(0, (const uint8_t *) data.code, data.header.words * 4) != data.header.crc )
    return "damaged";
  return mbedtls_sha256((const uint8_t *) &data, size, sha, 0) == 0 ? nullptr : "cannot check the file";
}


void IECProtocolFiles::begin()
{
  static bool begun = false;
  if( begun ) return;
  begun = true;

  const uint32_t running = s_running;
  s_running = 0;

  nvs_handle_t nvs;
  if( nvs_open(NVS_SPACE, NVS_READONLY, &nvs) != ESP_OK ) return;      // none was ever added
  size_t size = 0;
  bool ok = nvs_get_blob(nvs, NVS_KEY, nullptr, &size) == ESP_OK
            && size == sizeof(s_files->entries) && needFiles()
            && nvs_get_blob(nvs, NVS_KEY, s_files->entries, &size) == ESP_OK;
  nvs_close(nvs);
  if( !ok )
  {
    if( s_files ) memset(s_files, 0, sizeof(*s_files));
    return;
  }

  const esp_reset_reason_t reason = esp_reset_reason();
  const uint32_t index = running ^ RUNNING_MAGIC;
  if( index < MAX && s_files->entries[index].path[0]
      && (reason == ESP_RST_PANIC || reason == ESP_RST_INT_WDT
          || reason == ESP_RST_TASK_WDT || reason == ESP_RST_WDT) )
  {
    s_files->entries[index].crashed = 1;
    save();
    printf("IEC protocol file %s: the firmware crashed while it ran, not used any more\n",
           s_files->entries[index].header.name);
  }
  publishRows();
}


const IECProtocolFiles::Entry *IECProtocolFiles::entry(uint8_t index)
{
  return s_files && index < MAX && s_files->entries[index].path[0] ? &s_files->entries[index] : nullptr;
}


const char *IECProtocolFiles::add(const char *path)
{
  if( !IECRegion::swaps() ) return "this board keeps all protocols resident";
  if( path[0] != '/' ) return "the path must start with /";
  if( strlen(path) >= sizeof(Entry::path) ) return "the path is too long";

  // Internal RAM, as in load(): the emulated S3 hashes data in PSRAM wrongly
  std::unique_ptr<FileData, decltype(&heap_caps_free)> data(
    (FileData *) heap_caps_malloc(sizeof(FileData), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT), heap_caps_free);
  if( !data || !needFiles() ) return "not enough memory";
  Entry added = {};
  const char *problem = readFile(path, *data, added.sha);
  if( problem ) return problem;
  strcpy(added.path, path);
  added.header = data->header;

  Entry *to = nullptr;
  for(Entry &e : s_files->entries)
    if( e.path[0] && strcmp(e.header.name, added.header.name) == 0 ) { to = &e; break; }
    else if( !e.path[0] && !to ) to = &e;
  if( !to ) return "no room, remove one first";

  const Entry before = *to;
  *to = added;
  const bool saved = save();
  if( !saved ) *to = before;
  publishRows();
  return saved ? nullptr : "cannot save it";
}


const char *IECProtocolFiles::remove(const char *name)
{
  for(uint8_t i = 0; i < MAX; i++)
    if( const Entry *e = entry(i); e && strcmp(e->header.name, name) == 0 )
    {
      s_files->entries[i] = {};
      publishRows();
      return save() ? nullptr : "cannot save it";
    }
  return "no such protocol file";
}


// noinline: the 4 KB are on the stack only while this runs
const char * __attribute__((noinline)) IECProtocolFiles::load(const Entry *entry, IECRegion &region)
{
  FileData data;
  uint8_t sha[32];
  const char *problem = readFile(entry->path, data, sha);
  if( problem ) return problem;
  if( memcmp(sha, entry->sha, sizeof(sha)) != 0 ) return "changed since it was added";
  region.loadCode(data.code, data.header.words);
  return nullptr;
}


void IECProtocolFiles::running(const Entry *entry)
{
  s_running = entry ? RUNNING_MAGIC ^ (uint32_t) (entry - s_files->entries) : 0;
}

#endif
