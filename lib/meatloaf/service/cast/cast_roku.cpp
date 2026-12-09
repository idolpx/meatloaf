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
#include "cast_roku_xml.h"

#include <esp_http_client.h>
#include <esp_timer.h>

#define ROKU_HTTP_TIMEOUT_MS 3000
#define ROKU_HTTP_MAX_BYTES 4096
#define ROKU_VOLUME_MS 5000
#define ROKU_VOLUME_MAX_STEPS 25

static int64_t nowMs() { return esp_timer_get_time() / 1000; }

int64_t RokuDriver::budget() { return nowMs() + ROKU_HTTP_TIMEOUT_MS; }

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
    std::string path = rokuLaunchPath(m);
    if (path.empty()) return CastResult::Fail("no media");
    CastResult r = request(true, path, nullptr, budget());
    if (r.ok)
    {
        last_source_ = (m.kind == CastMedia::YouTube ? "youtube:" : "") + m.value;
        last_plugin_ = m.kind == CastMedia::YouTube ? "837" : "15985";
    }
    return r;
}

CastResult RokuDriver::setPlaying(bool want)
{
    const int64_t deadline = budget(); // status query and key press share one budget
    CastStatus st;
    CastResult r = statusBy(st, deadline);
    if (!r.ok) return r;
    int a = rokuPlayKeyAction(want, st.state);
    if (a < 0) return CastResult::Fail("nothing playing");
    if (a == 0) return CastResult::Ok();
    return key("Play", deadline);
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
    }
    return r;
}

CastResult RokuDriver::statusBy(CastStatus &st, int64_t deadline_ms)
{
    std::string xml;
    CastResult r = request(false, "/query/media-player", &xml, deadline_ms);
    if (!r.ok) return r;
    CastStatus s;
    if (!rokuParseMediaPlayer(xml, s)) return CastResult::Fail("bad response");
    // Roku does not report the source; only claim ours while our channel is the one playing.
    if (s.state != CastState::Idle && !last_plugin_.empty() && rokuPluginId(xml) == last_plugin_)
        s.source = last_source_;
    st = s;
    return CastResult::Ok();
}

CastResult RokuDriver::status(CastStatus &st) { return statusBy(st, budget()); }

std::shared_ptr<CastDriver> makeRokuDriver(const CastDevice &dev) { return std::make_shared<RokuDriver>(dev); }

#endif // DISABLE_CAST
