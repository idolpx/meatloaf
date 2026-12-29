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

#include "protocol.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static int failures = 0;

static void expect(int cond, const char *msg)
{
    if (!cond) {
        fprintf(stderr, "FAIL: %s\n", msg);
        failures++;
    } else {
        printf("ok: %s\n", msg);
    }
}

int main(void)
{
    char b64[C64_B64_MAX];
    unsigned char raw[C64_MSG_MAX];
    char encoded[C64_MSG_MAX];
    char url[80];
    char val[80];
    char obj[C64_JSON_MAX];
    Chat64Message msg;
    const char *p;
    int n;

    /* Live Chat64 payload captured from readAllMessages.php. */
    const char *sample =
        "lzIwMjYtMTItMjkgMTQ6MDM6MzMga2JzOiAgICAgICAgICAgICAgICCVbSBmb3IgbWFwL2NhcmQgc2NyZWVuIHN3aXRjaGluZw==";
    const char *json =
        "[{\"rowid\":\"96720\",\"timestamp\":\"2026-12-29 14:03:33\","
        "\"message\":\"lzIwMjYtMTItMjkgMTQ6MDM6MzMga2JzOiAgICAgICAgICAgICAgICCVbSBmb3IgbWFwL2NhcmQgc2NyZWVuIHN3aXRjaGluZw==\","
        "\"regid\":\"0000000000000000\",\"nickname\":\"kbs\",\"lines\":2,\"pm\":0,\"channel\":\"public\",\"see\":0}]";
    const char *empty =
        "{\"rowid\":\"96720\",\"timestamp\":\"0\",\"message\":\"0\",\"nickname\":\"0\",\"len\":0,\"pm\":3}";

    n = b64_decode(sample, raw, sizeof raw);
    expect(n > 10, "decode live chat64 base64");
    expect(raw[0] == 151, "decoded message starts with colour 151");
    expect(strstr((char *)raw, "kbs:") != 0, "decoded message contains sender");
    expect(raw[n - 12] == 149 || memchr(raw, 149, (unsigned)n) != 0,
           "decoded message keeps colour byte 149");

    n = b64_encode(raw, (unsigned)n, b64, sizeof b64);
    expect(n > 0 && strcmp(b64, sample) == 0, "base64 round trip matches server payload");

    expect(json_get(json, "nickname", val, sizeof val) && strcmp(val, "kbs") == 0,
           "json_get nickname");
    expect(json_get(json, "rowid", val, sizeof val) && strcmp(val, "96720") == 0,
           "json_get rowid");
    expect(json_get(json, "lines", val, sizeof val) && strcmp(val, "2") == 0,
           "json_get numeric lines");

    p = json_next_object(json, obj, sizeof obj);
    expect(p != 0, "json_next_object finds first object");
    expect(parse_chat_message(obj, &msg) == 1, "parse live public message");
    expect(strcmp(msg.rowid, "96720") == 0, "parsed rowid");
    expect(msg.lines == 2, "parsed line count");
    expect(msg.body[0] == 151, "parsed body colour");

    expect(parse_chat_message(empty, &msg) == 0, "empty poll is not a message");
    expect(msg.pm == 3, "empty poll still reports unread private count");

    n = encode_chat_text("hello", 145, 0, encoded, sizeof encoded);
    expect(n > 5, "encode public text");
    expect(encoded[n - 1] == 0, "encoded text keeps trailing NUL like the ESP32");
    expect(strncmp(encoded, "[145]hello", 10) == 0, "encoded text starts with colour tag");

    n = encode_chat_text("hi", 145, "Eliza", encoded, sizeof encoded);
    expect(strstr(encoded, "@Eliza ") != 0, "private encode includes @recipient");

    url_encode("ab+c/d=", url, sizeof url);
    expect(strcmp(url, "ab%2Bc%2Fd%3D") == 0, "url_encode base64 alphabet");

    expect(nick_in_list("eliza;bart;theo;", "Eliza") == 1, "nick_in_list is case insensitive");
    expect(nick_in_list("eliza;bart;", "nobody") == 0, "nick_in_list rejects unknown");

    expect(petscii_from_ascii('a') == 0x41, "ascii a -> unshifted petscii");
    expect(petscii_from_ascii('A') == 0xC1, "ascii A -> shifted petscii");
    expect(ascii_from_petscii(0x41) == 'a', "unshifted petscii -> ascii a");
    expect(ascii_from_petscii(0xC1) == 'A', "shifted petscii -> ascii A");

    if (failures) {
        fprintf(stderr, "%d test(s) failed\n", failures);
        return 1;
    }
    printf("all tests passed\n");
    return 0;
}
