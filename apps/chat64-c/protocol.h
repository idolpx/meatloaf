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

#ifndef CHAT64_PROTOCOL_H
#define CHAT64_PROTOCOL_H

/* Host-testable Chat64 wire helpers. No C64 or Meatloaf I/O here. */

#define C64_MSG_MAX 240
#define C64_B64_MAX 360
#define C64_JSON_MAX 800

typedef struct {
    char rowid[12];
    char timestamp[24];
    char nickname[20];
    char channel[10];
    unsigned char lines;
    unsigned char pm;
    unsigned char body[C64_MSG_MAX];
    unsigned char body_len;
} Chat64Message;

unsigned char petscii_from_ascii(unsigned char c);
unsigned char ascii_from_petscii(unsigned char c);
unsigned char ascii_from_screencode(unsigned char c);

int b64_encode(const unsigned char *in, unsigned in_len, char *out, unsigned out_max);
int b64_decode(const char *in, unsigned char *out, unsigned out_max);

void url_encode(const char *in, char *out, unsigned out_max);

int json_get(const char *json, const char *key, char *out, unsigned out_max);
const char *json_next_object(const char *p, char *obj, unsigned obj_max);

int parse_chat_message(const char *json_obj, Chat64Message *msg);

/* Build the Chat64 message text the ESP32 used to send: optional @nick,
 * color tags as [nnn], then a trailing NUL that insertMessage.php strips. */
int encode_chat_text(const char *ascii, unsigned char start_color,
                     const char *recipient, char *out, unsigned out_max);

int nick_in_list(const char *list, const char *nick);

void ascii_tolower(char *s);

#endif
