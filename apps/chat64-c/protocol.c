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

#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>

static const char B64[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

/* Chat64 ESP32 screen-code to ASCII table (utils.ino). */
static const unsigned char SCREEN_TO_ASCII[129] = {
    64, 97, 98, 99, 100, 101, 102, 103, 104, 105,
    106, 107, 108, 109, 110, 111, 112, 113, 114, 115,
    116, 117, 118, 119, 120, 121, 122, 91, 92, 93,
    94, 95, 32, 33, 34, 125, 36, 37, 38, 39,
    40, 41, 42, 43, 44, 45, 46, 47, 48, 49,
    50, 51, 52, 53, 54, 55, 56, 57, 58, 59,
    60, 61, 62, 63, 95, 65, 66, 67, 68, 69,
    70, 71, 72, 73, 74, 75, 76, 77, 78, 79,
    80, 81, 82, 83, 84, 85, 86, 87, 88, 89,
    90, 43, 32, 124, 32, 32, 32, 32, 32, 32,
    95, 32, 32, 32, 32, 32, 32, 32, 32, 32,
    32, 95, 32, 32, 32, 32, 32, 32, 32, 32,
    32, 32, 32, 32, 32, 32, 32, 32, 32
};

unsigned char petscii_from_ascii(unsigned char c)
{
    if (c >= 'A' && c <= 'Z') {
        return (unsigned char)(0xC1 + (c - 'A'));
    }
    if (c >= 'a' && c <= 'z') {
        return (unsigned char)(0x41 + (c - 'a'));
    }
    return c;
}

unsigned char ascii_from_petscii(unsigned char c)
{
    if (c >= 0xC1 && c <= 0xDA) {
        return (unsigned char)('A' + (c - 0xC1));
    }
    if (c >= 0x41 && c <= 0x5A) {
        return (unsigned char)('a' + (c - 0x41));
    }
    if (c >= 0x61 && c <= 0x7A) {
        return (unsigned char)('A' + (c - 0x61));
    }
    return c;
}

unsigned char ascii_from_screencode(unsigned char c)
{
    if (c < 129) {
        return SCREEN_TO_ASCII[c];
    }
    return c;
}

static int b64_index(char c)
{
    const char *p = strchr(B64, c);
    if (!p) {
        return -1;
    }
    return (int)(p - B64);
}

int b64_encode(const unsigned char *in, unsigned in_len, char *out, unsigned out_max)
{
    unsigned i = 0;
    unsigned o = 0;

    while (i < in_len) {
        unsigned remain = in_len - i;
        unsigned char a = in[i++];
        unsigned char b = (remain > 1) ? in[i++] : 0;
        unsigned char c = (remain > 2) ? in[i++] : 0;

        if (o + 4 >= out_max) {
            return -1;
        }
        out[o++] = B64[(a & 0xfc) >> 2];
        out[o++] = B64[((a & 0x03) << 4) + ((b & 0xf0) >> 4)];
        out[o++] = (remain > 1) ? B64[((b & 0x0f) << 2) + ((c & 0xc0) >> 6)] : '=';
        out[o++] = (remain > 2) ? B64[c & 0x3f] : '=';
    }
    out[o] = 0;
    return (int)o;
}

int b64_decode(const char *in, unsigned char *out, unsigned out_max)
{
    unsigned o = 0;
    int val = 0;
    int bits = -8;

    while (*in && *in != '=') {
        int d = b64_index(*in++);
        if (d < 0) {
            continue;
        }
        val = (val << 6) + d;
        bits += 6;
        if (bits >= 0) {
            if (o + 1 >= out_max) {
                return -1;
            }
            out[o++] = (unsigned char)((val >> bits) & 0xff);
            bits -= 8;
        }
    }
    if (o < out_max) {
        out[o] = 0;
    }
    return (int)o;
}

void url_encode(const char *in, char *out, unsigned out_max)
{
    static const char HEX[] = "0123456789ABCDEF";
    unsigned o = 0;

    while (*in && o + 1 < out_max) {
        unsigned char c = (unsigned char)*in++;
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            out[o++] = (char)c;
        } else if (o + 3 < out_max) {
            out[o++] = '%';
            out[o++] = HEX[c >> 4];
            out[o++] = HEX[c & 15];
        } else {
            break;
        }
    }
    out[o] = 0;
}

static const char *skip_ws(const char *p)
{
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') {
        p++;
    }
    return p;
}

int json_get(const char *json, const char *key, char *out, unsigned out_max)
{
    char pattern[40];
    const char *p;
    unsigned n = 0;

    if (!json || !key || out_max == 0) {
        return 0;
    }
    sprintf(pattern, "\"%s\"", key);
    p = strstr(json, pattern);
    if (!p) {
        out[0] = 0;
        return 0;
    }
    p += strlen(pattern);
    p = skip_ws(p);
    if (*p != ':') {
        out[0] = 0;
        return 0;
    }
    p = skip_ws(p + 1);
    if (*p == '"') {
        p++;
        while (*p && *p != '"' && n + 1 < out_max) {
            if (*p == '\\' && p[1]) {
                p++;
            }
            out[n++] = *p++;
        }
        out[n] = 0;
        return 1;
    }
    while (*p && *p != ',' && *p != '}' && *p != ']' && n + 1 < out_max) {
        if (*p != ' ' && *p != '\r' && *p != '\n') {
            out[n++] = *p;
        }
        p++;
    }
    out[n] = 0;
    return n > 0;
}

const char *json_next_object(const char *p, char *obj, unsigned obj_max)
{
    unsigned n = 0;
    int depth = 0;

    if (!p) {
        return 0;
    }
    while (*p && *p != '{') {
        p++;
    }
    if (*p != '{') {
        return 0;
    }
    while (*p) {
        if (*p == '{') {
            depth++;
        } else if (*p == '}') {
            depth--;
        }
        if (n + 1 < obj_max) {
            obj[n++] = *p;
        }
        p++;
        if (depth == 0) {
            obj[n] = 0;
            return p;
        }
    }
    obj[n] = 0;
    return 0;
}

int parse_chat_message(const char *json_obj, Chat64Message *msg)
{
    static char tmp[C64_B64_MAX];
    char num[8];
    int decoded;

    memset(msg, 0, sizeof(*msg));
    if (!json_get(json_obj, "message", tmp, sizeof tmp)) {
        return 0;
    }
    if (strcmp(tmp, "0") == 0) {
        json_get(json_obj, "rowid", msg->rowid, sizeof msg->rowid);
        json_get(json_obj, "pm", num, sizeof num);
        msg->pm = (unsigned char)atoi(num);
        return 0;
    }
    json_get(json_obj, "rowid", msg->rowid, sizeof msg->rowid);
    json_get(json_obj, "timestamp", msg->timestamp, sizeof msg->timestamp);
    json_get(json_obj, "nickname", msg->nickname, sizeof msg->nickname);
    json_get(json_obj, "channel", msg->channel, sizeof msg->channel);
    json_get(json_obj, "lines", num, sizeof num);
    msg->lines = (unsigned char)atoi(num);
    json_get(json_obj, "pm", num, sizeof num);
    msg->pm = (unsigned char)atoi(num);

    decoded = b64_decode(tmp, msg->body, sizeof msg->body);
    if (decoded < 0) {
        return 0;
    }
    msg->body_len = (unsigned char)decoded;
    if (msg->lines == 0) {
        msg->lines = 1;
    }
    return 1;
}

static void append_color(char *out, unsigned *n, unsigned out_max, unsigned char color)
{
    char tag[8];
    unsigned i;
    sprintf(tag, "[%u]", (unsigned)color);
    for (i = 0; tag[i] && *n + 1 < out_max; i++) {
        out[(*n)++] = tag[i];
    }
}

int encode_chat_text(const char *ascii, unsigned char start_color,
                     const char *recipient, char *out, unsigned out_max)
{
    unsigned n = 0;
    unsigned char color = start_color;

    if (out_max < 8) {
        return -1;
    }
    append_color(out, &n, out_max, start_color);
    if (recipient && recipient[0]) {
        if (n + 1 < out_max) {
            out[n++] = '@';
        }
        while (*recipient && n + 1 < out_max) {
            out[n++] = *recipient++;
        }
        if (n + 1 < out_max) {
            out[n++] = ' ';
        }
        append_color(out, &n, out_max, start_color);
    }
    while (*ascii && n + 6 < out_max) {
        unsigned char c = (unsigned char)*ascii++;
        if (c >= 144 && c <= 159) {
            if (c != color) {
                append_color(out, &n, out_max, c);
                color = c;
            }
            continue;
        }
        out[n++] = (char)c;
    }
    /* ESP32 base64-encoded a trailing NUL; PHP strips a non-printable tail. */
    if (n + 1 < out_max) {
        out[n++] = 0;
    }
    out[n] = 0;
    return (int)n;
}

void ascii_tolower(char *s)
{
    while (*s) {
        if (*s >= 'A' && *s <= 'Z') {
            *s = (char)(*s - 'A' + 'a');
        }
        s++;
    }
}

int nick_in_list(const char *list, const char *nick)
{
    static char needle[24];
    static char hay[512];
    unsigned i;

    if (!list || !nick || !nick[0]) {
        return 0;
    }
    strncpy(needle, nick, sizeof needle - 2);
    needle[sizeof needle - 2] = 0;
    ascii_tolower(needle);
    i = (unsigned)strlen(needle);
    needle[i++] = ';';
    needle[i] = 0;

    strncpy(hay, list, sizeof hay - 1);
    hay[sizeof hay - 1] = 0;
    ascii_tolower(hay);
    return strstr(hay, needle) != 0;
}
