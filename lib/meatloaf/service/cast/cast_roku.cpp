// Meatloaf - A Commodore 64/128 multi-device emulator
// https://github.com/idolpx/meatloaf
// Copyright(C) 2020 James Johnston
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

// cast:// driver: Roku (ECP). Protocol notes are in cast_drivers.h.
// MEATLOAF-GATE
#if !defined(DISABLE_CAST) && !defined(MIN_CONFIG)

#include "cast_roku.h"
#include "cast_drivers.h"
#include "cast_roku_player_zip.h"
#include "cast_roku_xml.h"

#include "../../../../include/debug.h"
#include "mlConfig.h"

#include <esp_http_client.h>
#include <esp_random.h>
#include <esp_timer.h>
#include <mbedtls/md5.h>

#include <strings.h>

#include <algorithm>
#include <mutex>

#define ROKU_HTTP_TIMEOUT_MS 3000
#define ROKU_HTTP_MAX_BYTES 4096
#define ROKU_VOLUME_MS 5000
#define ROKU_VOLUME_MAX_STEPS 25
// Challenge, upload and the Roku's own install: 4.2 s measured on a Roku Ultra (2026-12-09).
#define ROKU_INSTALL_MS 12000
// A play that has to check developer mode, the installed player and install it.
#define ROKU_PLAY_MS (ROKU_HTTP_TIMEOUT_MS * 3 + ROKU_INSTALL_MS)
#define ROKU_DEV_USER "rokudev"
#define ROKU_DEFAULT_PASSWORD "meatloaf"
#define ROKU_DEVMODE_MSG "roku: turn on developer mode, password meatloaf"

static int64_t nowMs() { return esp_timer_get_time() / 1000; }

int64_t RokuDriver::budget() { return nowMs() + ROKU_HTTP_TIMEOUT_MS; }

// One request's deadline inside a longer one.
static int64_t step(int64_t deadline_ms) { return std::min(deadline_ms, nowMs() + ROKU_HTTP_TIMEOUT_MS); }

CastResult RokuDriver::request(bool post, const std::string &path, std::string *out, int64_t deadline_ms)
{
    const int64_t left = deadline_ms - nowMs();
    if (left < 100) return CastResult::Fail("no response");
    const std::string url = "http://" + dev_.ip + ":" + std::to_string(dev_.port ? dev_.port : 8060) + path;
    esp_http_client_config_t cfg = {};
    cfg.url = url.c_str();
    cfg.method = post ? HTTP_METHOD_POST : HTTP_METHOD_GET;
    cfg.timeout_ms = (int)left;
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) return CastResult::Fail("no response");

    CastResult r = CastResult::Fail("no response");
    if (esp_http_client_open(c, 0) == ESP_OK && esp_http_client_fetch_headers(c) >= 0)
    {
        int code = esp_http_client_get_status_code(c);
        if (code >= 200 && code < 300)
        {
            r = CastResult::Ok();
            if (out)
            {
                char buf[512];
                while (out->size() < ROKU_HTTP_MAX_BYTES && nowMs() < deadline_ms)
                {
                    int n = esp_http_client_read(c, buf, sizeof(buf));
                    if (n <= 0) break;
                    out->append(buf, (size_t)n);
                }
            }
        }
        else if (code == 403)
            // ECP answers 403 when Settings > System > Advanced system settings >
            // Control by mobile apps is not set to "Permissive" (seen on hardware).
            r = CastResult::Fail("roku control by mobile apps is off");
        else
            r = CastResult::Fail("roku http " + std::to_string(code));
    }
    esp_http_client_close(c);
    esp_http_client_cleanup(c);
    return r;
}

CastResult RokuDriver::key(const char *k, int64_t deadline_ms)
{
    return request(true, std::string("/keypress/") + k, nullptr, deadline_ms);
}

CastResult RokuDriver::play(const CastMedia &m)
{
    const int64_t deadline = nowMs() + ROKU_PLAY_MS;
    std::string path = rokuLaunchPath(m);
    if (path.empty()) return CastResult::Fail("no media");
    if (m.kind != CastMedia::YouTube && !player_ready_)
    {
        CastResult r = ensurePlayer(deadline);
        if (!r.ok) return r;
    }
    CastResult r = request(true, path, nullptr, step(deadline));
    if (!r.ok)
    {
        player_ready_ = false; // check again next time: the player may have gone
        return r;
    }
    last_source_ = (m.kind == CastMedia::YouTube ? "youtube:" : "") + m.value;
    last_plugin_ = m.kind == CastMedia::YouTube ? "837" : "dev";
    last_image_ = m.kind == CastMedia::Url && m.media == CastKind::Image;
    showing_image_ = false;
    return r;
}

CastResult RokuDriver::ensurePlayer(int64_t deadline_ms)
{
    std::string xml;
    CastResult r = request(false, "/query/device-info", &xml, step(deadline_ms));
    if (!r.ok) return r;
    if (!rokuDeveloperEnabled(xml)) return CastResult::Fail(ROKU_DEVMODE_MSG);
    serial_ = rokuSerialNumber(xml);
    xml.clear();
    r = request(false, "/query/apps", &xml, step(deadline_ms));
    if (!r.ok) return r;
    if (rokuPlayerVersion(xml) != ROKU_PLAYER_VERSION)
    {
        std::string pw = savedPassword(serial_);
        r = install(pw.empty() ? ROKU_DEFAULT_PASSWORD : pw, deadline_ms);
        if (!r.ok) return r;
    }
    player_ready_ = true;
    return CastResult::Ok();
}

// A response body (capped) and its WWW-Authenticate challenge; the handler collects the header.
struct RokuHttpOut
{
    std::string body;
    std::string challenge;
};

static esp_err_t rokuCollect(esp_http_client_event_t *e)
{
    auto *o = static_cast<RokuHttpOut *>(e->user_data);
    if (!o) return ESP_OK;
    if (e->event_id == HTTP_EVENT_ON_HEADER && e->header_key && e->header_value &&
             strcasecmp(e->header_key, "WWW-Authenticate") == 0)
        o->challenge = e->header_value;
    return ESP_OK;
}

static std::string md5hex(const std::string &in)
{
    unsigned char d[16];
    mbedtls_md5((const unsigned char *)in.data(), in.size(), d);
    static const char *hex = "0123456789abcdef";
    std::string o;
    for (unsigned char c : d)
    {
        o += hex[c >> 4];
        o += hex[c & 15];
    }
    return o;
}

// One POST to the developer installer (port 80) on a new connection; true when it was answered.
// open/write/fetch_headers/read, not esp_http_client_perform(): on a 401 with a challenge,
// perform() turns on digest auth itself and resends on the same connection, which the Roku has
// already closed.
static bool rokuInstallerPost(const std::string &url, const std::string *content_type, const std::string *body,
                              const std::string *authorization, int64_t deadline_ms, int &code, RokuHttpOut &out)
{
    const int64_t left = deadline_ms - nowMs();
    if (left < 100) return false;
    esp_http_client_config_t cfg = {};
    cfg.url = url.c_str();
    cfg.method = HTTP_METHOD_POST;
    cfg.timeout_ms = (int)left;
    cfg.event_handler = rokuCollect;
    cfg.user_data = &out;
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) return false;
    if (content_type) esp_http_client_set_header(c, "Content-Type", content_type->c_str());
    if (authorization) esp_http_client_set_header(c, "Authorization", authorization->c_str());
    const int len = body ? (int)body->size() : 0;
    bool ok = false;
    esp_err_t e = esp_http_client_open(c, len);
    if (e == ESP_OK)
    {
        int sent = 0;
        while (sent < len)
        {
            int n = esp_http_client_write(c, body->data() + sent, len - sent);
            if (n <= 0) break;
            sent += n;
        }
        if (sent == len && esp_http_client_fetch_headers(c) >= 0)
        {
            code = esp_http_client_get_status_code(c);
            char buf[512];
            while (out.body.size() < ROKU_HTTP_MAX_BYTES && nowMs() < deadline_ms)
            {
                int n = esp_http_client_read(c, buf, sizeof(buf));
                if (n <= 0) break;
                out.body.append(buf, (size_t)n);
            }
            ok = true;
        }
        else
            Debug_printv("roku: installer post failed after %d of %d bytes", sent, len);
    }
    else
        Debug_printv("roku: installer post failed: %s", esp_err_to_name(e));
    esp_http_client_close(c);
    esp_http_client_cleanup(c);
    return ok;
}

CastResult RokuDriver::install(const std::string &password, int64_t deadline_ms)
{
    const int64_t deadline = std::min(deadline_ms, nowMs() + ROKU_INSTALL_MS);
    const int64_t t0 = nowMs();
    const std::string url = "http://" + dev_.ip + "/plugin_install";
    // HTTP digest auth by hand: the Roku closes the connection after its 401 challenge, and
    // esp_http_client would send the authorized retry on that closed connection (measured
    // 2026-12-09: ESP_ERR_HTTP_FETCH_HEADER after 32 ms). So: an empty POST for the challenge, then
    // the upload with its Authorization on a new connection.
    int code = 0;
    RokuHttpOut ch;
    if (!rokuInstallerPost(url, nullptr, nullptr, nullptr, step(deadline), code, ch))
        return CastResult::Fail("no response");
    RokuDigest dg;
    if (code != 401 || !rokuParseDigestChallenge(ch.challenge, dg))
    {
        Debug_printv("roku: installer answered %d without a digest challenge", code);
        return CastResult::Fail("roku player install failed");
    }
    char cnonce[17];
    snprintf(cnonce, sizeof(cnonce), "%08lx%08lx", (unsigned long)esp_random(), (unsigned long)esp_random());
    const std::string auth =
        rokuDigestAuthorization(dg, ROKU_DEV_USER, password, "POST", "/plugin_install", cnonce, md5hex);
    const std::string boundary = "MeatloafPlayerBoundary7a1c";
    const std::string type = "multipart/form-data; boundary=" + boundary;
    const std::string body = rokuInstallBody(boundary, ROKU_PLAYER_ZIP, ROKU_PLAYER_ZIP_LEN);
    RokuHttpOut out;
    CastResult r = CastResult::Fail("no response");
    if (rokuInstallerPost(url, &type, &body, &auth, deadline, code, out)) r = rokuInstallResult(code, out.body);
    Debug_printv("roku: install took %d ms: %s (http %d)", (int)(nowMs() - t0), r.ok ? "ok" : r.error.c_str(), code);
    return r;
}

CastResult RokuDriver::installPlayer(const std::string &password)
{
    const int64_t deadline = nowMs() + ROKU_PLAY_MS;
    std::string xml;
    CastResult r = request(false, "/query/device-info", &xml, step(deadline));
    if (!r.ok) return r;
    if (!rokuDeveloperEnabled(xml)) return CastResult::Fail(ROKU_DEVMODE_MSG);
    serial_ = rokuSerialNumber(xml);
    r = install(password, deadline);
    if (!r.ok) return r;
    savePassword(serial_, password == ROKU_DEFAULT_PASSWORD ? "" : password);
    player_ready_ = true;
    return r;
}

// Passwords live in config.json under cast.roku.<serial>.dev_password.
static std::mutex s_pw_mutex;

std::string RokuDriver::savedPassword(const std::string &serial)
{
    if (serial.empty()) return "";
    std::lock_guard<std::mutex> l(s_pw_mutex);
    const psram_json &root = mlConfig.data();
    if (!root.is_object() || !root.contains("cast")) return "";
    const psram_json &cast = root.at("cast");
    if (!cast.is_object() || !cast.contains("roku")) return "";
    const psram_json &roku = cast.at("roku");
    if (!roku.is_object() || !roku.contains(serial)) return "";
    return json_str(roku.at(serial), "dev_password");
}

void RokuDriver::savePassword(const std::string &serial, const std::string &password)
{
    if (serial.empty()) return;
    std::lock_guard<std::mutex> l(s_pw_mutex);
    auto &roku = json_object_at(json_object_at(mlConfig.data(), "cast"), "roku");
    if (password.empty())
    {
        if (!roku.contains(serial)) return;
        roku.erase(serial);
    }
    else
    {
        auto &node = json_object_at(roku, serial.c_str());
        if (json_str(node, "dev_password") == password) return;
        node["dev_password"] = password;
    }
    mlConfig.save();
}

CastResult RokuDriver::setPlaying(bool want)
{
    const int64_t deadline = budget(); // status query and the command share one budget
    CastStatus st;
    bool ours = false;
    CastResult r = statusBy(st, deadline, &ours);
    if (!r.ok) return r;
    if (ours && showing_image_) return CastResult::Fail("not supported for images");
    int a = rokuPlayKeyAction(want, st.state);
    if (a < 0) return CastResult::Fail("nothing playing");
    if (a == 0) return CastResult::Ok();
    if (ours) return request(true, rokuInputCmd(want ? "resume" : "pause"), nullptr, deadline);
    return key("Play", deadline);
}

CastResult RokuDriver::seekWithin(int32_t sec, bool relative)
{
    const int64_t deadline = budget();
    CastStatus st;
    bool ours = false;
    CastResult r = statusBy(st, deadline, &ours);
    if (!r.ok) return r;
    if (!ours) return CastResult::Fail("seek not supported");
    if (showing_image_) return CastResult::Fail("not supported for images");
    int32_t target = sec;
    if (relative)
    {
        if (st.position < 0) return CastResult::Fail("position unknown");
        target = st.position + sec;
    }
    return request(true, rokuInputSeek(target), nullptr, deadline);
}

CastResult RokuDriver::seekTo(int32_t sec) { return seekWithin(sec, false); }

CastResult RokuDriver::seekBy(int32_t sec) { return seekWithin(sec, true); }

CastResult RokuDriver::fastForward(int32_t sec)
{
    CastResult r = seekWithin(sec, true);
    if (!r.ok && r.error == "seek not supported") return key("Fwd", budget()); // another channel
    return r;
}

CastResult RokuDriver::rewind(int32_t sec)
{
    CastResult r = seekWithin(-sec, true);
    if (!r.ok && r.error == "seek not supported") return key("Rev", budget());
    return r;
}

CastResult RokuDriver::stepVolume(int32_t delta)
{
    // One key press is one step of the TV's volume. All presses share one budget.
    const int64_t deadline = nowMs() + ROKU_VOLUME_MS;
    const char *k = delta < 0 ? "VolumeDown" : "VolumeUp";
    int32_t n = delta < 0 ? -delta : delta;
    if (n > ROKU_VOLUME_MAX_STEPS) n = ROKU_VOLUME_MAX_STEPS;
    for (int32_t i = 0; i < n; i++)
    {
        CastResult r = key(k, deadline);
        if (!r.ok) return r;
    }
    return CastResult::Ok();
}

CastResult RokuDriver::stop()
{
    const int64_t deadline = budget();
    CastResult r = key("Back", deadline);
    if (!r.ok) return r;
    r = key("Home", deadline);
    if (r.ok)
    {
        last_source_.clear();
        last_plugin_.clear();
        last_image_ = false;
        showing_image_ = false;
    }
    return r;
}

CastResult RokuDriver::statusBy(CastStatus &st, int64_t deadline_ms, bool *ours)
{
    std::string xml;
    CastResult r = request(false, "/query/media-player", &xml, deadline_ms);
    if (!r.ok) return r;
    CastStatus s;
    if (!rokuParseMediaPlayer(xml, s)) return CastResult::Fail("bad response");
    bool player = rokuPlayerIsCurrent(xml);
    showing_image_ = false;
    // An image is not media: media-player says "close", so ask which app is in front.
    if (s.state == CastState::Idle && last_image_)
    {
        std::string app;
        if (request(false, "/query/active-app", &app, deadline_ms).ok && rokuPlayerIsCurrent(app))
        {
            player = true;
            showing_image_ = true;
            s.state = CastState::Playing;
            s.position = -1;
            s.duration = -1;
        }
    }
    // Roku does not report the source; only claim ours while our channel is the one playing.
    if (s.state != CastState::Idle && !last_plugin_.empty() &&
        (showing_image_ || rokuPluginId(xml) == last_plugin_))
        s.source = last_source_;
    if (ours) *ours = player;
    st = s;
    return CastResult::Ok();
}

CastResult RokuDriver::status(CastStatus &st) { return statusBy(st, budget()); }

std::shared_ptr<CastDriver> makeRokuDriver(const CastDevice &dev) { return std::make_shared<RokuDriver>(dev); }

#endif // DISABLE_CAST
