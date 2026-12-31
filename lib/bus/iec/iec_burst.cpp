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

#include "iec_burst.h"

#include <string.h>

static size_t sectorCommand(uint8_t *cmd, uint8_t action, bool logical, uint8_t track, uint8_t sector, uint8_t count)
{
  cmd[0] = 'U';
  cmd[1] = '0';
  cmd[2] = action | (logical ? 0x80 : 0);
  cmd[3] = track;
  cmd[4] = sector;
  cmd[5] = count;
  return 6;
}

size_t iecBurstRead(uint8_t *cmd, bool logical, uint8_t track, uint8_t sector, uint8_t count)
{
  return sectorCommand(cmd, 0x00, logical, track, sector, count);
}

size_t iecBurstWrite(uint8_t *cmd, bool logical, uint8_t track, uint8_t sector, uint8_t count)
{
  return sectorCommand(cmd, 0x02, logical, track, sector, count);
}

size_t iecBurstInterleave(uint8_t *cmd, uint8_t sectors)
{
  cmd[0] = 'U';
  cmd[1] = '0';
  cmd[2] = 0x08;
  cmd[3] = sectors;
  return 4;
}

size_t iecBurstLoad(uint8_t *cmd, size_t size, const char *name)
{
  size_t length = strlen(name);
  if( length == 0 || length + 3 > size ) return 0;
  cmd[0] = 'U';
  cmd[1] = '0';
  cmd[2] = 0x9F;
  memcpy(cmd + 3, name, length);
  return length + 3;
}

bool iecBurstFailed(uint8_t status)
{
  return (status & 0x0F) >= 2;
}

const char *iecBurstErrorText(uint8_t status)
{
  switch( status & 0x0F )
  {
    case 0:
    case 1:  return "ok";
    case 2:  return "sector not found";
    case 3:  return "no sync";
    case 4:  return "data block not found";
    case 5:  return "data checksum error";
    case 7:  return "verify error";
    case 8:  return "write protect";
    case 9:  return "header checksum error";
    case 11: return "disk id mismatch";
    case 15: return "drive not ready";
    default: return "disk error";
  }
}

uint8_t iecBurstNextSector(uint8_t sector, uint8_t interleave, uint8_t sectors)
{
  return (sector + interleave) % sectors;
}
