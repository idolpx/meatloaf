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

#include "mlhttp.h"
#include "protocol.h"

#include <cbm.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

unsigned char ml_device = 8;

static unsigned char write_petscii(unsigned char lfn, const char *ascii)
{
    unsigned char buf[81];
    unsigned n = 0;

    while (*ascii) {
        buf[n++] = petscii_from_ascii((unsigned char)*ascii++);
        if (n == sizeof buf) {
            if (cbm_write(lfn, buf, n) != n) {
                return 0;
            }
            n = 0;
        }
    }
    if (n && cbm_write(lfn, buf, n) != n) {
        return 0;
    }
    return 1;
}

static unsigned char ml_cmd(const char *cmd)
{
    if (!write_petscii(ML_LFN, cmd)) {
        return 0;
    }
    return cbm_write(ML_LFN, "\r", 1) == 1;
}

static unsigned char ml_body_cmd(const char *prefix, const char *text)
{
    if (!write_petscii(ML_LFN, prefix)) {
        return 0;
    }
    if (!write_petscii(ML_LFN, text)) {
        return 0;
    }
    return cbm_write(ML_LFN, "\r", 1) == 1;
}

static int read_status(void)
{
    char val[8];
    unsigned char i = 0;
    unsigned char b;

    if (!ml_cmd("status")) {
        return -99;
    }
    while (i < sizeof val - 1) {
        if (cbm_read(ML_LFN, &b, 1) == 0) {
            break;
        }
        b = ascii_from_petscii(b);
        if (b == '\r' || b == '\n') {
            break;
        }
        val[i++] = (char)b;
    }
    val[i] = 0;
    if (i == 0) {
        return -99;
    }
    if (val[0] == '-') {
        return -1 * (int)(val[1] - '0');
    }
    return atoi(val);
}

static unsigned read_body(char *resp, unsigned resp_max)
{
    unsigned n = 0;
    unsigned char b;

    if (!ml_cmd("r-b")) {
        return 0;
    }
    while (n + 1 < resp_max) {
        if (cbm_read(ML_LFN, &b, 1) == 0) {
            break;
        }
        /* r-b is raw server bytes, not PETSCII-converted. */
        resp[n++] = (char)b;
    }
    resp[n] = 0;
    return n;
}

static unsigned char open_url(const char *url)
{
    char petscii[80];
    unsigned i = 0;

    while (url[i] && i < sizeof petscii - 1) {
        petscii[i] = (char)petscii_from_ascii((unsigned char)url[i]);
        i++;
    }
    petscii[i] = 0;
    return cbm_open(ML_LFN, ml_device, ML_SA, petscii) == 0;
}

unsigned char ml_detect(void)
{
    unsigned char d;
    static const char probe[] = "http://www.chat64.nl/connectivity.php";

    for (d = 8; d <= 11; d++) {
        ml_device = d;
        if (open_url(probe)) {
            cbm_close(ML_LFN);
            return 1;
        }
    }
    ml_device = 8;
    return 0;
}

unsigned char ml_http_post(const char *url, const char *body, char *resp, unsigned resp_max)
{
    int status;
    unsigned char ok = 0;
    unsigned body_len;
    unsigned offset = 0;
    char chunk[70];

    resp[0] = 0;
    if (!open_url(url)) {
        return 0;
    }
    if (!ml_cmd("c") || !ml_cmd("m post") ||
        !ml_cmd("h content-type: application/x-www-form-urlencoded")) {
        cbm_close(ML_LFN);
        return 0;
    }

    body_len = (unsigned)strlen(body);
    if (body_len == 0) {
        if (!ml_cmd("b ")) {
            cbm_close(ML_LFN);
            return 0;
        }
    } else {
        while (offset < body_len) {
            unsigned n = body_len - offset;
            if (n > sizeof chunk - 1) {
                n = sizeof chunk - 1;
            }
            memcpy(chunk, body + offset, n);
            chunk[n] = 0;
            if (!ml_body_cmd(offset == 0 ? "b " : "b+ ", chunk)) {
                cbm_close(ML_LFN);
                return 0;
            }
            offset += n;
        }
    }

    if (!ml_cmd("s")) {
        cbm_close(ML_LFN);
        return 0;
    }

    /* First read runs the queued HTTP request. */
    status = read_status();
    if (status == 200) {
        read_body(resp, resp_max);
        ok = 1;
    }
    cbm_close(ML_LFN);
    return ok;
}

unsigned char ml_load_config(char *buf, unsigned buf_max)
{
    int n;
    if (cbm_open(3, ml_device, 3, "chat64cfg,s,r") != 0) {
        return 0;
    }
    n = cbm_read(3, buf, buf_max - 1);
    cbm_close(3);
    if (n <= 0) {
        return 0;
    }
    buf[n] = 0;
    return 1;
}

unsigned char ml_save_config(const char *buf, unsigned len)
{
    cbm_open(ML_CMD_LFN, ml_device, 15, "s:chat64cfg");
    cbm_close(ML_CMD_LFN);
    if (cbm_open(3, ml_device, 3, "chat64cfg,s,w") != 0) {
        return 0;
    }
    if (cbm_write(3, buf, len) != (int)len) {
        cbm_close(3);
        return 0;
    }
    cbm_close(3);
    return 1;
}
