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

// The burst commands of the 1571 and 1581 that the host sends, and what their
// status bytes mean. Only bytes here: the transfer is in protocol/fastserial.h.

#ifndef IEC_BURST_H
#define IEC_BURST_H

#include <stddef.h>
#include <stdint.h>

// U0 $00/$80 or $02/$82, track, sector, count: 6 bytes. `logical` asks a 1581 for the
// sectors of 256 bytes that U1 uses; a 1571 has only those and wants the bit clear.
size_t iecBurstRead(uint8_t *cmd, bool logical, uint8_t track, uint8_t sector, uint8_t count);
size_t iecBurstWrite(uint8_t *cmd, bool logical, uint8_t track, uint8_t sector, uint8_t count);

// U0 $08 sectors: 4 bytes. The step between the sectors of one command on a 1571, until it is reset.
size_t iecBurstInterleave(uint8_t *cmd, uint8_t sectors);

// U0 $9F name: any file type, as a C128 asks. 0 if the command does not fit in `size`.
size_t iecBurstLoad(uint8_t *cmd, size_t size, const char *name);

// The status byte before (read) or after (write) each sector
bool iecBurstFailed(uint8_t status);
const char *iecBurstErrorText(uint8_t status);

// Status of a fast load block: 254 bytes and more to come, or the last one, whose length follows
#define IEC_BURST_LOAD_LAST 0x1F
#define IEC_BURST_LOAD_BYTES 254

uint8_t iecBurstNextSector(uint8_t sector, uint8_t interleave, uint8_t sectors);

#endif
