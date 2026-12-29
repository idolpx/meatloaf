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

#include <conio.h>
#include <cbm.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <6502.h>

#include "protocol.h"
#include "mlhttp.h"

#define VERSION "1.00"
#define POLL_IDLE 40
#define HEARTBEAT_TICKS 600

static char server[40] = "www.chat64.nl";
static char regid[20] = "";
static char nickname[16] = "";
static char macaddr[16] = "";
static char timeoffset[6] = "+0";
static char last_public[12] = "0";
static char last_private[12] = "0";
static char prev_private[12] = "0";
static char users[512];
static char pm_count_text[16];

static unsigned char configured = 0;
static unsigned char private_mode = 0;
static unsigned char current_color = 145;
static unsigned char have_meatloaf = 0;
static unsigned int idle_ticks = 0;
static unsigned int beat_ticks = 0;
static unsigned char pm_waiting = 0;

static char input[121];
static unsigned char input_len = 0;
static char resp[4096];
static char url[80];
static char post[700];
static char field[360];
static char json_obj[C64_JSON_MAX];
static Chat64Message parsed_msg;
static char poll_body[280];
static char recipient[16];
static char send_text[140];
static char encoded_src[C64_MSG_MAX];
static char b64[C64_B64_MAX];
static char nick_e[40], reg_e[40], rec_e[40], msg_e[400];

static void chrout(unsigned char c)
{
    cbm_k_bsout(c);
}

static void print_ascii(const char *s)
{
    while (*s) {
        unsigned char c = (unsigned char)*s++;
        if (c >= 32 && c <= 127) {
            chrout(petscii_from_ascii(c));
        } else {
            chrout(c);
        }
    }
}

static void print_chat_bytes(const unsigned char *s, unsigned char len)
{
    unsigned char i;
    for (i = 0; i < len; i++) {
        unsigned char c = s[i];
        if (c == 0) {
            break;
        }
        if (c >= 144 && c <= 159) {
            chrout(c);
        } else if (c >= 32 && c <= 127) {
            chrout(petscii_from_ascii(c));
        } else if (c == 13 || c == 10) {
            chrout(13);
        } else {
            chrout(c);
        }
    }
}

static void newline(void)
{
    chrout(13);
}

static void set_color(unsigned char c)
{
    current_color = c;
    chrout(c);
}

static void clear_screen(void)
{
    chrout(147);
    chrout(14); /* lowercase charset */
    *(unsigned char *)0xD020 = 0;
    *(unsigned char *)0xD021 = 0;
    set_color(145);
}

static void wait_key(void)
{
    while (!kbhit()) {
    }
    cgetc();
}

static void wait_frame(void)
{
    while (*(volatile unsigned char *)0xD012 != 250) {
    }
    while (*(volatile unsigned char *)0xD012 == 250) {
    }
}

static void make_url(const char *page)
{
    sprintf(url, "http://%s/%s", server, page);
}

static unsigned char http_post_page(const char *page, const char *body)
{
    make_url(page);
    return ml_http_post(url, body, resp, sizeof resp);
}

static void save_config(void)
{
    static char cfg[220];
    int n = sprintf(cfg,
                    "server=%s\nregid=%s\nnick=%s\nmac=%s\ntz=%s\npub=%s\npriv=%s\ndev=%u\n",
                    server, regid, nickname, macaddr, timeoffset,
                    last_public, last_private, (unsigned)ml_device);
    ml_save_config(cfg, (unsigned)n);
}

static void load_line_value(const char *cfg, const char *key, char *out, unsigned out_max)
{
    char pattern[16];
    const char *p;
    unsigned n = 0;

    sprintf(pattern, "%s=", key);
    p = strstr(cfg, pattern);
    if (!p) {
        return;
    }
    p += strlen(pattern);
    while (*p && *p != '\n' && *p != '\r' && n + 1 < out_max) {
        out[n++] = *p++;
    }
    out[n] = 0;
}

static void load_config(void)
{
    static char cfg[256];
    char dev[6];

    if (!ml_load_config(cfg, sizeof cfg)) {
        return;
    }
    load_line_value(cfg, "server", server, sizeof server);
    load_line_value(cfg, "regid", regid, sizeof regid);
    load_line_value(cfg, "nick", nickname, sizeof nickname);
    load_line_value(cfg, "mac", macaddr, sizeof macaddr);
    load_line_value(cfg, "tz", timeoffset, sizeof timeoffset);
    load_line_value(cfg, "pub", last_public, sizeof last_public);
    load_line_value(cfg, "priv", last_private, sizeof last_private);
    load_line_value(cfg, "dev", dev, sizeof dev);
    if (dev[0]) {
        ml_device = (unsigned char)atoi(dev);
    }
    strncpy(prev_private, last_private, sizeof prev_private - 1);
    if (strlen(regid) == 16 && nickname[0] && macaddr[0]) {
        configured = 1;
    }
}

static void read_line(char *out, unsigned max, unsigned char hide)
{
    unsigned n = 0;
    out[0] = 0;
    cursor(1);
    for (;;) {
        unsigned char c = cgetc();
        if (c == 13) {
            break;
        }
        if (c == 20 || c == 8) {
            if (n) {
                n--;
                chrout(20);
            }
            continue;
        }
        if (n + 1 >= max) {
            continue;
        }
        if (c >= 32) {
            unsigned char a = ascii_from_petscii(c);
            out[n++] = (char)a;
            chrout(hide ? '*' : c);
        }
    }
    out[n] = 0;
    cursor(0);
    newline();
}

static void show_status(const char *msg, unsigned char color)
{
    gotoxy(0, 24);
    set_color(color);
    cclear(40);
    gotoxy(0, 24);
    print_ascii(msg);
    set_color(current_color);
}

static void draw_chat_chrome(void)
{
    unsigned char y;
    clear_screen();
    set_color(151);
    print_ascii(private_mode ? "chat64 private  f5=public  f7=menu" :
                               "chat64 public   f5=private f7=menu");
    newline();
    set_color(12);
    for (y = 0; y < 40; y++) {
        chrout(64);
    }
    gotoxy(0, 21);
    set_color(12);
    for (y = 0; y < 40; y++) {
        chrout(64);
    }
    gotoxy(0, 22);
    set_color(current_color);
}

static void refresh_users(void)
{
    char body[80];
    sprintf(body, "regid=%s&call=list", regid[0] ? regid : "0");
    if (http_post_page("listUsers.php", body)) {
        strncpy(users, resp, sizeof users - 1);
        users[sizeof users - 1] = 0;
    }
}

static unsigned char check_registration(void)
{
    static char body[160];
    static char mac_e[40], reg_e[40], nick_e[40];

    url_encode(macaddr, mac_e, sizeof mac_e);
    url_encode(regid, reg_e, sizeof reg_e);
    url_encode(nickname, nick_e, sizeof nick_e);
    sprintf(body, "macaddress=%s&regid=%s&nickname=%s&version=%s",
            mac_e, reg_e, nick_e, VERSION);
    if (!http_post_page("getRegistration.php", body)) {
        return 0;
    }
    if (strncmp(resp, "r200", 4) == 0) {
        return 1;
    }
    return 0;
}

static void heartbeat(void)
{
    char body[48];
    if (!configured) {
        return;
    }
    sprintf(body, "regid=%s&call=heartbeat", regid);
    http_post_page("insertMessage.php", body);
}

static void show_message(const Chat64Message *msg)
{
    print_chat_bytes(msg->body, msg->body_len);
    newline();
    pm_waiting = msg->pm;
    if (msg->rowid[0]) {
        if (private_mode || strcmp(msg->channel, "private") == 0) {
            strncpy(last_private, msg->rowid, sizeof last_private - 1);
        } else {
            strncpy(last_public, msg->rowid, sizeof last_public - 1);
        }
    }
}

static unsigned char poll_messages(void)
{
    const char *p;
    unsigned char got = 0;

    if (!configured) {
        return 0;
    }
    sprintf(poll_body,
            "mac=%s&regid=%s&lastmessage=%s&lastprivate=%s&previousPrivate=%s"
            "&type=%s&version=%s&rom=ml%s&t=%s",
            macaddr, regid, last_public, last_private, prev_private,
            private_mode ? "private" : "public", VERSION, VERSION, timeoffset);
    if (!http_post_page("readAllMessages.php", poll_body)) {
        show_status("server read failed", 146);
        return 0;
    }
    if (!resp[0]) {
        show_status("empty server reply", 146);
        return 0;
    }
    p = resp;
    while ((p = json_next_object(p, json_obj, sizeof json_obj)) != 0) {
        if (parse_chat_message(json_obj, &parsed_msg)) {
            show_message(&parsed_msg);
            got = 1;
        } else if (parsed_msg.pm) {
            pm_waiting = parsed_msg.pm;
        }
    }
    if (got) {
        save_config();
    }
    if (pm_waiting) {
        sprintf(pm_count_text, "pm:%u f5", (unsigned)pm_waiting);
        show_status(pm_count_text, 156);
    }
    return got;
}

static unsigned char send_chat(void)
{
    const char *body_text = input;
    int src_len;
    unsigned char i = 0;

    recipient[0] = 0;
    if (input[0] == '@') {
        while (input[i + 1] && input[i + 1] != ' ' && i < sizeof recipient - 1) {
            recipient[i] = input[i + 1];
            i++;
        }
        recipient[i] = 0;
        body_text = input + i + 1;
        if (*body_text == ' ') {
            body_text++;
        }
        if (!users[0]) {
            refresh_users();
        }
        if (!nick_in_list(users, recipient)) {
            show_status("unknown user", 146);
            return 0;
        }
        private_mode = 1;
    } else if (private_mode) {
        show_status("private messages must start with @", 146);
        return 0;
    }

    strncpy(send_text, body_text, sizeof send_text - 1);
    send_text[sizeof send_text - 1] = 0;
    src_len = encode_chat_text(send_text, current_color, recipient, encoded_src, sizeof encoded_src);
    if (src_len <= 0) {
        return 0;
    }
    if (b64_encode((unsigned char *)encoded_src, (unsigned)src_len, b64, sizeof b64) < 0) {
        return 0;
    }

    url_encode(nickname, nick_e, sizeof nick_e);
    url_encode(regid, reg_e, sizeof reg_e);
    url_encode(recipient, rec_e, sizeof rec_e);
    url_encode(b64, msg_e, sizeof msg_e);
    sprintf(post, "sendername=%s&retryCount=0&regid=%s&recipientname=%s&message=%s",
            nick_e, reg_e, rec_e, msg_e);
    if (!http_post_page("insertMessage.php", post)) {
        show_status("send failed", 146);
        return 0;
    }
    if (resp[0] == '3') {
        show_status("recipient not found", 146);
        return 0;
    }
    if (resp[0] != '0') {
        show_status("server rejected message", 146);
        return 0;
    }
    poll_messages();
    return 1;
}

static void list_users_screen(void)
{
    char body[80];
    unsigned char page;

    clear_screen();
    set_color(151);
    print_ascii("who is online");
    newline();
    newline();
    for (page = 0; page < 6; page++) {
        sprintf(body, "regid=%s&page=%u", regid, (unsigned)page);
        if (!http_post_page("listUsers.php", body)) {
            break;
        }
        if (!resp[0] || (unsigned char)resp[0] < 32) {
            /* PETSCII colored names from the server. */
        }
        print_chat_bytes((unsigned char *)resp, (unsigned char)strlen(resp));
        newline();
        if (strlen(resp) < 20) {
            break;
        }
    }
    newline();
    set_color(151);
    print_ascii("press any key");
    wait_key();
}

static void account_setup(void)
{
    clear_screen();
    set_color(151);
    print_ascii("account setup");
    newline();
    newline();
    print_ascii("register at chat64.nl first.");
    newline();
    print_ascii("mac id (10 hex chars): ");
    read_line(field, 12, 0);
    if (field[0]) {
        strncpy(macaddr, field, sizeof macaddr - 1);
    }
    print_ascii("registration id: ");
    read_line(field, 18, 0);
    if (field[0]) {
        strncpy(regid, field, sizeof regid - 1);
    }
    print_ascii("nickname: ");
    read_line(field, 15, 0);
    if (field[0]) {
        strncpy(nickname, field, sizeof nickname - 1);
        /* Chat64 stores spaces as underscores. */
        {
            char *p = nickname;
            while (*p) {
                if (*p == ' ') {
                    *p = '_';
                }
                p++;
            }
        }
    }
    if (strlen(regid) != 16) {
        print_ascii("registration id must be 16 chars");
        newline();
        wait_key();
        return;
    }
    if (!check_registration()) {
        set_color(146);
        print_ascii("registration failed. check mac, id, nick.");
        newline();
        if (strncmp(resp, "r105", 4) == 0) {
            print_ascii("nickname is taken.");
            newline();
        }
        wait_key();
        configured = 0;
        return;
    }
    configured = 1;
    save_config();
    refresh_users();
    set_color(149);
    print_ascii("account ok");
    newline();
    wait_key();
}

static void server_setup(void)
{
    char body[16] = "checkcon=1";

    clear_screen();
    set_color(151);
    print_ascii("server setup");
    newline();
    newline();
    print_ascii("current: ");
    print_ascii(server);
    newline();
    print_ascii("new host (blank=keep): ");
    read_line(field, 38, 0);
    if (field[0]) {
        strncpy(server, field, sizeof server - 1);
        last_public[0] = '0';
        last_public[1] = 0;
        last_private[0] = '0';
        last_private[1] = 0;
    }
    print_ascii("time offset hours: ");
    read_line(field, 5, 0);
    if (field[0]) {
        strncpy(timeoffset, field, sizeof timeoffset - 1);
    }
    if (http_post_page("connectivity.php", body) && strstr(resp, "Connected")) {
        set_color(149);
        print_ascii("connected to chat server");
    } else {
        set_color(146);
        print_ascii("could not reach chat server");
    }
    newline();
    save_config();
    wait_key();
}

static void meatloaf_setup(void)
{
    clear_screen();
    set_color(151);
    print_ascii("meatloaf / network");
    newline();
    newline();
    print_ascii("wifi is configured on meatloaf,");
    newline();
    print_ascii("not in this client.");
    newline();
    newline();
    print_ascii("iec device: ");
    sprintf(field, "%u", (unsigned)ml_device);
    print_ascii(field);
    newline();
    print_ascii("new device (blank=keep): ");
    read_line(field, 4, 0);
    if (field[0]) {
        ml_device = (unsigned char)atoi(field);
    }
    if (have_meatloaf) {
        set_color(149);
        print_ascii("meatloaf answered on the iec bus");
    } else {
        set_color(146);
        print_ascii("meatloaf not found");
    }
    newline();
    save_config();
    wait_key();
}

static void help_screen(void)
{
    clear_screen();
    set_color(151);
    print_ascii("private messaging");
    newline();
    newline();
    set_color(147);
    print_ascii("start a message with @username.");
    newline();
    print_ascii("f5 switches public and private.");
    newline();
    print_ascii("f3 lists users. green = online.");
    newline();
    newline();
    print_ascii("try the eliza bot with @eliza");
    newline();
    newline();
    print_ascii("ctrl+1..8 change text color.");
    newline();
    newline();
    set_color(151);
    print_ascii("press any key");
    wait_key();
}

static void about_screen(void)
{
    clear_screen();
    set_color(151);
    print_ascii("about chat64");
    newline();
    newline();
    set_color(145);
    print_ascii("original chat64 by bart venneker");
    newline();
    print_ascii("and theo van den beld.");
    newline();
    newline();
    print_ascii("this client talks through meatloaf");
    newline();
    print_ascii("instead of the chat64 cartridge.");
    newline();
    newline();
    print_ascii("version ");
    print_ascii(VERSION);
    newline();
    newline();
    set_color(151);
    print_ascii("press any key");
    wait_key();
}

static unsigned char main_menu(void)
{
    for (;;) {
        unsigned char k;
        clear_screen();
        set_color(151);
        print_ascii("chat64 main menu");
        newline();
        newline();
        set_color(145);
        print_ascii("f1  meatloaf / device");
        newline();
        print_ascii("f2  account setup");
        newline();
        print_ascii("f3  list users");
        newline();
        print_ascii("f4  server setup");
        newline();
        print_ascii("f5  help");
        newline();
        print_ascii("f6  about");
        newline();
        print_ascii("f7  back to chat");
        newline();
        print_ascii("f8  quit");
        newline();
        newline();
        print_ascii("server: ");
        print_ascii(server);
        newline();
        if (nickname[0]) {
            print_ascii("user: ");
            print_ascii(nickname);
            newline();
        }
        k = cgetc();
        if (k == 133) {
            meatloaf_setup();
        } else if (k == 137) {
            account_setup();
        } else if (k == 134) {
            if (configured) {
                list_users_screen();
            }
        } else if (k == 138) {
            server_setup();
        } else if (k == 135) {
            help_screen();
        } else if (k == 139) {
            about_screen();
        } else if (k == 136) {
            if (configured) {
                return 1;
            }
        } else if (k == 140) {
            return 0;
        }
    }
}

static void redraw_input(void)
{
    unsigned char i;
    gotoxy(0, 22);
    set_color(current_color);
    cclear(80);
    gotoxy(0, 22);
    for (i = 0; i < input_len; i++) {
        unsigned char c = (unsigned char)input[i];
        if (c >= 144 && c <= 159) {
            chrout(c);
        } else {
            chrout(petscii_from_ascii(c));
        }
    }
}

static void chat_loop(void)
{
    draw_chat_chrome();
    poll_messages();
    redraw_input();
    cursor(1);

    for (;;) {
        if (kbhit()) {
            unsigned char c = cgetc();
            idle_ticks = 0;
            if (c == 136) { /* F7 */
                cursor(0);
                if (!main_menu()) {
                    return;
                }
                draw_chat_chrome();
                poll_messages();
                redraw_input();
                cursor(1);
                continue;
            }
            if (c == 135) { /* F5 */
                private_mode = !private_mode;
                input_len = 0;
                input[0] = 0;
                draw_chat_chrome();
                poll_messages();
                redraw_input();
                continue;
            }
            if (c == 134) { /* F3 */
                cursor(0);
                list_users_screen();
                draw_chat_chrome();
                redraw_input();
                cursor(1);
                continue;
            }
            if (c == 13) {
                cursor(0);
                input[input_len] = 0;
                if (input_len) {
                    send_chat();
                }
                input_len = 0;
                input[0] = 0;
                draw_chat_chrome();
                poll_messages();
                redraw_input();
                cursor(1);
                continue;
            }
            if (c == 20 || c == 8) {
                if (input_len) {
                    input_len--;
                    input[input_len] = 0;
                    redraw_input();
                }
                continue;
            }
            if (c >= 144 && c <= 159) {
                if (input_len < sizeof input - 1) {
                    input[input_len++] = (char)c;
                    input[input_len] = 0;
                    current_color = c;
                    redraw_input();
                }
                continue;
            }
            if (c >= 32 && input_len < 120) {
                input[input_len++] = (char)ascii_from_petscii(c);
                input[input_len] = 0;
                redraw_input();
            }
        } else {
            wait_frame();
            idle_ticks++;
            beat_ticks++;
            if (idle_ticks >= POLL_IDLE) {
                idle_ticks = 0;
                cursor(0);
                poll_messages();
                redraw_input();
                cursor(1);
            }
            if (beat_ticks >= HEARTBEAT_TICKS) {
                beat_ticks = 0;
                heartbeat();
            }
        }
    }
}

int main(void)
{
    clear_screen();
    set_color(151);
    print_ascii("chat64 for meatloaf");
    newline();
    print_ascii("looking for meatloaf...");
    newline();

    have_meatloaf = ml_detect();
    if (!have_meatloaf) {
        set_color(146);
        print_ascii("meatloaf not found on devices 8-11.");
        newline();
        print_ascii("set the iec device from the menu.");
        newline();
        wait_key();
    } else {
        load_config();
        set_color(149);
        print_ascii("meatloaf found on device ");
        sprintf(field, "%u", (unsigned)ml_device);
        print_ascii(field);
        newline();
    }

    if (!configured) {
        if (!main_menu()) {
            clear_screen();
            return 0;
        }
    } else if (!check_registration()) {
        configured = 0;
        if (!main_menu()) {
            clear_screen();
            return 0;
        }
    }

    chat_loop();
    clear_screen();
    print_ascii("bye");
    newline();
    return 0;
}
