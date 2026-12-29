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

#ifndef __AFP_UTF8_H_
#define __AFP_UTF8_H_

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Longest result of afp_utf8_encode(). */
#define AFP_UTF8_MAX 3

/* Reads one character.  Returns its length in bytes, or 0 if src is not
 * valid UTF-8. */
int afp_utf8_decode(const char * src, uint32_t * code);

/* Writes one character up to U+FFFF, without a NUL.  Returns its length. */
int afp_utf8_encode(uint32_t code, char * dest);

#ifdef __cplusplus
}
#endif

#endif
