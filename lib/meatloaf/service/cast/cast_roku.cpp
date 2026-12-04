// cast:// driver: Roku (ECP). Protocol notes are in cast_drivers.h.
// MEATLOAF-GATE
#ifndef DISABLE_CAST

#include "cast_roku.h"
#include "cast_drivers.h"
#include "cast_roku_xml.h"

#include <esp_http_client.h>
#include <esp_timer.h>

#define ROKU_HTTP_TIMEOUT_MS 3000
#define ROKU_HTTP_MAX_BYTES 4096

CastResult RokuDriver::request(bool post, const std::string &path, std::string *out)
{
    const std::string url = "http://" + dev_.ip + ":" + std::to_string(dev_.port ? dev_.port : 8060) + path;
    esp_http_client_config_t cfg = {};
    cfg.url = url.c_str();
    cfg.method = post ? HTTP_METHOD_POST : HTTP_METHOD_GET;
    cfg.timeout_ms = ROKU_HTTP_TIMEOUT_MS;
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) return CastResult::Fail("no response");

    CastResult r = CastResult::Fail("no response");
    const int64_t deadline = esp_timer_get_time() / 1000 + ROKU_HTTP_TIMEOUT_MS;
    if (esp_http_client_open(c, 0) == ESP_OK && esp_http_client_fetch_headers(c) >= 0)
    {
        int code = esp_http_client_get_status_code(c);
        if (code >= 200 && code < 300)
        {
            r = CastResult::Ok();
            if (out)
            {
                char buf[512];
                while (out->size() < ROKU_HTTP_MAX_BYTES && esp_timer_get_time() / 1000 < deadline)
                {
                    int n = esp_http_client_read(c, buf, sizeof(buf));
                    if (n <= 0) break;
                    out->append(buf, (size_t)n);
                }
            }
        }
        else
            r = CastResult::Fail("roku http " + std::to_string(code));
    }
    esp_http_client_close(c);
    esp_http_client_cleanup(c);
    return r;
}

CastResult RokuDriver::key(const char *k) { return request(true, std::string("/keypress/") + k, nullptr); }

CastResult RokuDriver::play(const CastMedia &m)
{
    std::string path, err;
    if (!rokuPlayPath(m, path, err)) return CastResult::Fail(err);
    CastResult r = request(true, path, nullptr);
    if (r.ok) last_source_ = m.value;
    return r;
}

CastResult RokuDriver::setPlaying(bool want)
{
    CastStatus st;
    CastResult r = status(st);
    if (!r.ok) return r;
    if (!rokuPlayKeyNeeded(want, st.state)) return CastResult::Ok();
    return key("Play");
}

CastResult RokuDriver::stop()
{
    CastResult r = key("Back");
    if (!r.ok) return r;
    r = key("Home");
    if (r.ok) last_source_.clear();
    return r;
}

CastResult RokuDriver::status(CastStatus &st)
{
    std::string xml;
    CastResult r = request(false, "/query/media-player", &xml);
    if (!r.ok) return r;
    CastStatus s;
    if (!rokuParseMediaPlayer(xml, s)) return CastResult::Fail("bad response");
    if (s.state != CastState::Idle) s.source = last_source_;
    st = s;
    return CastResult::Ok();
}

std::shared_ptr<CastDriver> makeRokuDriver(const CastDevice &dev) { return std::make_shared<RokuDriver>(dev); }

#endif // DISABLE_CAST
