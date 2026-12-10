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

// cast:// driver: Sonos (UPnP AVTransport). Protocol notes are in cast_drivers.h.
// MEATLOAF-GATE
#if !defined(DISABLE_CAST) && !defined(MIN_CONFIG)

#include "cast_sonos.h"
#include "cast_drivers.h"
#include "cast_sonos_xml.h"
#if !defined(DISABLE_WS) // MEATLOAF-GATE
#include "cast_sonos_ws.h"
#include "../../network/ws.h"
#endif

#include <esp_http_client.h>
#include <esp_timer.h>

#define SONOS_REQUEST_MS 3000 // one SOAP request
#define SONOS_COMMAND_MS 5000 // a command made of two requests (play, seek by, status)
#define SONOS_HTTP_MAX_BYTES 8192
#define SONOS_CLIP_MS 6000    // a whole clip: connect, household, groups, load

static int64_t nowMs() { return esp_timer_get_time() / 1000; }

CastResult SonosDriver::action(const char *name, const std::string &args, std::string *out, int64_t deadline_ms,
                              bool rendering)
{
    int64_t left = deadline_ms - nowMs();
    if (left < 100) return CastResult::Fail("no response");
    if (left > SONOS_REQUEST_MS) left = SONOS_REQUEST_MS;
    const int64_t until = nowMs() + left;

    const std::string url = "http://" + dev_.ip + ":" + std::to_string(dev_.port ? dev_.port : 1400) +
                            (rendering ? "/MediaRenderer/RenderingControl/Control" : "/MediaRenderer/AVTransport/Control");
    const char *urn = rendering ? SONOS_RC_URN : SONOS_AVT_URN;
    const std::string body = sonosSoapEnvelope(name, args, urn);
    const std::string soap_action = std::string("\"") + urn + "#" + name + "\"";

    esp_http_client_config_t cfg = {};
    cfg.url = url.c_str();
    cfg.method = HTTP_METHOD_POST;
    cfg.timeout_ms = (int)left;
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) return CastResult::Fail("no response");
    esp_http_client_set_header(c, "Content-Type", "text/xml; charset=\"utf-8\"");
    esp_http_client_set_header(c, "SOAPACTION", soap_action.c_str());

    CastResult r = CastResult::Fail("no response");
    if (esp_http_client_open(c, (int)body.size()) == ESP_OK &&
        esp_http_client_write(c, body.data(), (int)body.size()) == (int)body.size() &&
        esp_http_client_fetch_headers(c) >= 0)
    {
        // A fault comes back as 500 with a body; read it either way.
        const int code = esp_http_client_get_status_code(c);
        std::string resp;
        char buf[512];
        while (resp.size() < SONOS_HTTP_MAX_BYTES && nowMs() < until)
        {
            int n = esp_http_client_read(c, buf, sizeof(buf));
            if (n <= 0) break;
            resp.append(buf, (size_t)n);
        }
        if (code >= 200 && code < 300)
        {
            r = CastResult::Ok();
            if (out) *out = resp;
        }
        else
        {
            int fault = sonosFaultCode(resp);
            r = CastResult::Fail(fault >= 0 ? sonosFaultText(fault) : "sonos http " + std::to_string(code));
        }
    }
    esp_http_client_close(c);
    esp_http_client_cleanup(c);
    return r;
}

CastResult SonosDriver::play(const CastMedia &m)
{
    std::string uri, err;
    if (!sonosPlayUri(m, uri, err)) return CastResult::Fail(err);
    const int64_t deadline = nowMs() + SONOS_COMMAND_MS;
    CastResult r = action("SetAVTransportURI",
                          "<CurrentURI>" + sonosXmlEscape(uri) + "</CurrentURI><CurrentURIMetaData></CurrentURIMetaData>",
                          nullptr, deadline);
    if (!r.ok) return r;
    return action("Play", "<Speed>1</Speed>", nullptr, deadline);
}

#if !defined(DISABLE_WS) // MEATLOAF-GATE
CastResult SonosDriver::clip(const CastMedia &m, int32_t volume)
{
    std::string ignored, err;
    if (!sonosPlayUri(m, ignored, err)) return CastResult::Fail(err); // youtube, images
    const int64_t deadline = nowMs() + SONOS_CLIP_MS;
    const std::string url = sonosWsUrl(dev_.ip);

    // A private connection, not registered with the broker: it lives for this command.
    auto ws = std::make_shared<WSMSession>(url);
    ws->setProtocol(SONOS_WS_PROTOCOL);
    ws->addHeader("X-Sonos-Api-Key", SONOS_WS_API_KEY);
    ws->connect_timeout_ms = SONOS_CLIP_MS / 2;
    if (!ws->connect()) return CastResult::Fail("no response");

    // One request, its reply, inside what is left of the budget.
    auto ask = [&](const std::string &req, std::string &reply) -> bool {
        if (!ws->sendText(req)) return false;
        int64_t left = deadline - nowMs();
        if (left <= 0) return false;
        bool binary = false;
        return ws->receive(reply, binary, (uint32_t)left) == WSTransport::Rx::Message;
    };

    CastResult r = CastResult::Ok();
    std::string reply;
    if (household_.empty())
    {
        if (!ask(sonosWsHouseholdRequest(), reply)) r = CastResult::Fail("no response");
        else if (!sonosWsHouseholdId(reply, household_)) r = CastResult::Fail("bad response");
    }
    if (r.ok && player_.empty())
    {
        if (!ask(sonosWsGroupsRequest(household_), reply)) r = CastResult::Fail("no response");
        else if (!sonosWsPlayerId(reply, url, player_, err)) r = CastResult::Fail(err);
    }
    if (r.ok)
    {
        if (!ask(sonosWsClipRequest(player_, m.value, volume), reply)) r = CastResult::Fail("no response");
        else if (!sonosWsClipResult(reply, err)) r = CastResult::Fail(err);
    }
    ws->close();
    return r;
}
#endif // DISABLE_WS

CastResult SonosDriver::pause() { return action("Pause", "", nullptr, nowMs() + SONOS_REQUEST_MS); }

CastResult SonosDriver::resume() { return action("Play", "<Speed>1</Speed>", nullptr, nowMs() + SONOS_REQUEST_MS); }

CastResult SonosDriver::stop() { return action("Stop", "", nullptr, nowMs() + SONOS_REQUEST_MS); }

CastResult SonosDriver::next() { return action("Next", "", nullptr, nowMs() + SONOS_REQUEST_MS); }

CastResult SonosDriver::previous() { return action("Previous", "", nullptr, nowMs() + SONOS_REQUEST_MS); }

CastResult SonosDriver::seekAbs(int32_t sec, int64_t deadline_ms)
{
    return action("Seek", "<Unit>REL_TIME</Unit><Target>" + sonosSecondsToHms(sec) + "</Target>", nullptr,
                  deadline_ms);
}

CastResult SonosDriver::seekTo(int32_t sec) { return seekAbs(sec, nowMs() + SONOS_REQUEST_MS); }

CastResult SonosDriver::seekBy(int32_t sec)
{
    const int64_t deadline = nowMs() + SONOS_COMMAND_MS;
    std::string xml;
    CastResult r = action("GetPositionInfo", "", &xml, deadline);
    if (!r.ok) return r;
    CastStatus pos;
    sonosParsePositionInfo(xml, pos);
    if (pos.position < 0) return CastResult::Fail("position unknown");
    int64_t t = (int64_t)pos.position + sec;
    if (t < 0) t = 0;
    if (pos.duration > 0 && t > pos.duration) t = pos.duration;
    return seekAbs((int32_t)t, deadline);
}

CastResult SonosDriver::status(CastStatus &st)
{
    const int64_t deadline = nowMs() + SONOS_COMMAND_MS;
    std::string xml;
    CastResult r = action("GetTransportInfo", "", &xml, deadline);
    if (!r.ok) return r;
    CastStatus s;
    if (!sonosParseTransportState(xml, s.state)) return CastResult::Fail("bad response");
    if (s.state != CastState::Idle)
    {
        xml.clear();
        r = action("GetPositionInfo", "", &xml, deadline);
        if (!r.ok) return r;
        CastState keep = s.state;
        sonosParsePositionInfo(xml, s);
        s.state = keep;
    }
    st = s;
    return CastResult::Ok();
}

// RenderingControl acts on this speaker alone, group member or not.
CastResult SonosDriver::setVolume(int32_t level)
{
    if (level < 0) level = 0;
    if (level > 100) level = 100;
    return action("SetVolume", "<Channel>Master</Channel><DesiredVolume>" + std::to_string(level) + "</DesiredVolume>",
                  nullptr, nowMs() + SONOS_REQUEST_MS, true);
}

CastResult SonosDriver::stepVolume(int32_t delta)
{
    return action("SetRelativeVolume", "<Channel>Master</Channel><Adjustment>" + std::to_string(delta) + "</Adjustment>",
                  nullptr, nowMs() + SONOS_REQUEST_MS, true);
}

CastResult SonosDriver::setMuted(bool muted)
{
    return action("SetMute", std::string("<Channel>Master</Channel><DesiredMute>") + (muted ? "1" : "0") + "</DesiredMute>",
                  nullptr, nowMs() + SONOS_REQUEST_MS, true);
}

std::shared_ptr<CastDriver> makeSonosDriver(const CastDevice &dev) { return std::make_shared<SonosDriver>(dev); }

#endif // DISABLE_CAST
