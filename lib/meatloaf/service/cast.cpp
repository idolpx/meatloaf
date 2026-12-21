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

// MEATLOAF-GATE
#if !defined(DISABLE_CAST) && !defined(MIN_CONFIG)

#include "cast.h"

#include "cast/cast_command.h"
#include "cast/cast_drivers.h"
#include "cast/cast_roku_xml.h"
#include "cast/cast_sonos_xml.h"
#include "cast/cast_ssdp.h"
#include "cast/cast_stream.h"
#include "service/mdns.h"

#include "fnSystem.h"
#include "mlConfig.h"
#include "../../../include/debug.h"
#include "../../../include/global_defines.h"

#include <esp_http_client.h>
#include <esp_timer.h>

#include <algorithm>
#include <cstring>

#define CAST_CACHE_MS 60000
#define CAST_MDNS_WINDOW_MS 2500
#define CAST_MDNS_RESOLVE_MS 300
#define CAST_HTTP_TIMEOUT_MS 3000
#define CAST_NAME_LOOKUP_MS 800
#define CAST_HTTP_MAX_BYTES 8192

static int64_t nowMs() { return esp_timer_get_time() / 1000; }

// One bounded GET: a fresh handle per call; the socket timeout and the overall read deadline
// are both min(budget_ms, CAST_HTTP_TIMEOUT_MS), and a budget under 100 ms is refused.
static bool castHttpGet(const std::string &url, std::string &out, int budget_ms)
{
    if (budget_ms < 100) return false;
    esp_http_client_config_t cfg = {};
    cfg.url = url.c_str();
    cfg.method = HTTP_METHOD_GET;
    cfg.timeout_ms = budget_ms < CAST_HTTP_TIMEOUT_MS ? budget_ms : CAST_HTTP_TIMEOUT_MS;
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) return false;

    bool ok = false;
    const int64_t deadline = nowMs() + cfg.timeout_ms;
    if (esp_http_client_open(c, 0) == ESP_OK && esp_http_client_fetch_headers(c) >= 0 &&
        esp_http_client_get_status_code(c) == 200)
    {
        char buf[512];
        while (out.size() < CAST_HTTP_MAX_BYTES && nowMs() < deadline)
        {
            int n = esp_http_client_read(c, buf, sizeof(buf));
            if (n <= 0) break;
            out.append(buf, (size_t)n);
        }
        ok = !out.empty();
    }
    esp_http_client_close(c);
    esp_http_client_cleanup(c);
    return ok;
}

static std::string mdnsIPv4(const mdns_result_t *r)
{
    for (const mdns_ip_addr_t *a = r->addr; a; a = a->next)
        if (a->addr.type == ESP_IPADDR_TYPE_V4 && a->addr.u_addr.ip4.addr != 0)
        {
            char buf[16];
            snprintf(buf, sizeof(buf), IPSTR, IP2STR(&a->addr.u_addr.ip4));
            return buf;
        }
    return "";
}

static std::string mdnsTxt(const mdns_result_t *r, const char *key)
{
    for (size_t i = 0; i < r->txt_count; i++)
        if (r->txt[i].key && strcmp(r->txt[i].key, key) == 0 && r->txt[i].value)
            return std::string(r->txt[i].value, r->txt_value_len ? r->txt_value_len[i] : strlen(r->txt[i].value));
    return "";
}

// IPv4 of an mDNS hostname ("name" or "name.local"); "" when it does not answer in time.
static std::string castResolveHost(std::string host)
{
    const std::string local = ".local";
    if (host.size() > local.size() && host.compare(host.size() - local.size(), local.size(), local) == 0)
        host.erase(host.size() - local.size());
    esp_ip4_addr_t addr = {};
    if (mdns_query_a(host.c_str(), CAST_MDNS_RESOLVE_MS, &addr) != ESP_OK || addr.addr == 0) return "";
    char buf[16];
    snprintf(buf, sizeof(buf), IPSTR, IP2STR(&addr));
    return buf;
}

uint16_t castFindServicePort(const char *service, const std::string &ip, uint32_t wait_ms)
{
    auto mdns = SessionBroker::obtain<MDNSMSession>("mdns", 0); // initializes the mDNS stack
    if (!mdns) return 0;
    const int64_t start = nowMs();
    mdns_search_once_t *search = mdns_query_async_new(nullptr, service, "_tcp", MDNS_TYPE_PTR, wait_ms, 20, nullptr);
    if (!search)
    {
        Debug_printv("cast: mdns search %s not started", service);
        return 0;
    }
    mdns_result_t *results = nullptr;
    uint8_t nres = 0;
    if (!mdns_query_async_get_results(search, wait_ms + 1200, &results, &nres))
    {
        Debug_printv("cast: mdns search %s did not finish, leaked", service); // cannot delete it running
        return 0;
    }
    uint16_t port = 0;
    for (mdns_result_t *r = results; r && !port; r = r->next)
    {
        if (!r->instance_name || r->port == 0) continue; // the bare service-type answer
        std::string a = mdnsIPv4(r);
        if (a.empty() && r->hostname && nowMs() < start + wait_ms + CAST_NAME_LOOKUP_MS)
            a = castResolveHost(r->hostname);
        if (a == ip) port = r->port;
    }
    if (results) mdns_query_results_free(results);
    mdns_query_async_delete(search);
    Debug_printv("cast: %s of %s is port %u (%u answers, %lld ms)", service, ip.c_str(), port, nres,
                 (long long)(nowMs() - start));
    // A play opens two encrypted connections next: give them mDNS's internal RAM (about 6 KB) now,
    // not when the broker gets to it.
    SessionBroker::disposeIfUnused(mdns);
    return port;
}

/********************************************************
 * CASTMSession
 ********************************************************/

CASTMSession::CASTMSession(std::string host, uint16_t port)
    : MSession("cast://" + host + ":" + std::to_string(port), host, port)
{
    // Discovery is stateless: nothing to keep alive. Keep the cache as long as it is valid.
    setKeepAliveInterval(0);
    setIdleGracePeriod(CAST_CACHE_MS);
}

bool CASTMSession::connect()
{
    connected = true;
    return true;
}

void CASTMSession::disconnect()
{
    connected = false;
}

bool CASTMSession::discover(bool force)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (!force && discovered_ms_ >= 0 && nowMs() - discovered_ms_ < CAST_CACHE_MS)
        return true;

    const int64_t start = nowMs();
    std::vector<CastDevice> found;

    // mDNS (Chromecast, Apple TV, Fire TV, Sonos) and SSDP (Roku, Samsung, Sonos) run at the same time:
    // the three PTR searches are started asynchronously and keep (re)sending their query - the
    // mDNS task repeats it every second - while SSDP collects. One sequential 650 ms query per
    // type missed a device whose single reply was lost (seen with a Google Home).
    struct MdnsQuery { const char *type; CastType ct; mdns_search_once_t *search; };
    MdnsQuery queries[] = {
        { "_googlecast", CastType::Chromecast, nullptr },
        { "_airplay", CastType::AppleTV, nullptr },
        { "_amzn-wplay", CastType::FireTV, nullptr },
        // A Sonos answers SSDP too, but one reply in a search can be lost: ask both ways.
        { "_sonos", CastType::Sonos, nullptr },
    };
    auto mdns = SessionBroker::obtain<MDNSMSession>("mdns", 0); // initializes the mDNS stack
    if (mdns)
        for (auto &q : queries)
        {
            q.search = mdns_query_async_new(nullptr, q.type, "_tcp", MDNS_TYPE_PTR, CAST_MDNS_WINDOW_MS, 20, nullptr);
            if (!q.search) Debug_printv("cast: mdns search %s not started", q.type);
        }

    // One absolute deadline for SSDP collection and the mDNS hostname lookups.
    const int64_t name_deadline = nowMs() + CAST_MDNS_WINDOW_MS + CAST_NAME_LOOKUP_MS;
    std::vector<SsdpResponse> replies;
    ssdpSearch({ "roku:ecp", "urn:samsung.com:device:RemoteControlReceiver:1", SONOS_ST }, CAST_MDNS_WINDOW_MS, replies);

    for (auto &q : queries)
    {
        if (!q.search) continue;
        // Results are handed over only once the search has run its own timeout.
        mdns_result_t *results = nullptr;
        uint8_t nres = 0;
        int64_t wait = start + CAST_MDNS_WINDOW_MS + 200 - nowMs();
        bool done = mdns_query_async_get_results(q.search, wait > 0 ? (uint32_t)wait : 0, &results, &nres);
        if (!done) done = mdns_query_async_get_results(q.search, 1000, &results, &nres);
        Debug_printv("cast: mdns %s done[%d] results[%u] at %lld ms", q.type, done, nres, (long long)(nowMs() - start));
        if (!done)
        {
            Debug_printv("cast: mdns search %s did not finish, leaked", q.type); // cannot delete it running
            continue;
        }
        for (mdns_result_t *r = results; r; r = r->next)
        {
            if (!r->instance_name || r->port == 0) continue; // the bare service-type answer
            CastDevice d;
            d.type = q.ct;
            d.ip = mdnsIPv4(r);
            // A PTR answer may carry the hostname without its A record (a Fire TV does):
            // ask for it, while the name-lookup budget lasts.
            if (d.ip.empty() && r->hostname && nowMs() < name_deadline)
                d.ip = castResolveHost(r->hostname);
            if (d.ip.empty())
            {
                Debug_printv("cast: %s '%s' has no IPv4 address, skipped", q.type, r->instance_name);
                continue;
            }
            d.port = r->port;
            d.name = r->instance_name;
            if (q.ct == CastType::Chromecast)
            {
                std::string fn = mdnsTxt(r, "fn");
                if (!fn.empty()) d.name = fn;
                d.id = mdnsTxt(r, "id");
            }
            else if (q.ct == CastType::FireTV)
            {
                // The instance name is "amzn.dmgr:<id>:..."; TXT n is the user's name.
                std::string n = mdnsTxt(r, "n");
                if (!n.empty()) d.name = n;
                d.id = mdnsTxt(r, "u");
            }
            else if (q.ct == CastType::Sonos)
            {
                // The mDNS port is the WebSocket API's; the driver speaks UPnP on 1400.
                d.port = 1400;
                d.name = sonosMdnsName(r->instance_name);
                d.id = mdnsTxt(r, "uuid");
            }
            else if (q.ct == CastType::AppleTV)
            {
                d.model = mdnsTxt(r, "model");
                d.id = mdnsTxt(r, "deviceid"); // keys the AirPlay 2 pairing store
            }
            found.push_back(d);
        }
        if (results) mdns_query_results_free(results);
        mdns_query_async_delete(q.search);
    }

    // The SSDP players (Roku, Sonos, Tizen) are named by a description GET each. Collecting
    // the mDNS results can run past name_deadline, which left these GETs no time at all and
    // the players listed by IP: give them their own budget from here.
    const int64_t ssdp_name_deadline = std::max(name_deadline, nowMs() + CAST_NAME_LOOKUP_MS);
    for (const auto &r : replies)
    {
        CastDevice d;
        d.ip = r.ip;
        d.id = r.usn;
        if (r.st == "roku:ecp")
        {
            d.type = CastType::Roku;
            d.port = 8060;
            std::string xml;
            if (castHttpGet("http://" + r.ip + ":8060/query/device-info", xml, (int)(ssdp_name_deadline - nowMs())))
                d.name = rokuParseDeviceName(xml);
        }
        else if (r.st == SONOS_ST)
        {
            d.type = CastType::Sonos;
            d.port = r.port ? r.port : 1400;
            std::string xml;
            if (castHttpGet(r.location, xml, (int)(ssdp_name_deadline - nowMs())))
                d.name = sonosRoomName(xml);
        }
        else
        {
            d.type = CastType::Tizen;
            d.port = r.port;
            std::string xml;
            if (castHttpGet(r.location, xml, (int)(ssdp_name_deadline - nowMs())))
                d.name = ssdpFriendlyName(xml);
        }
        if (d.name.empty()) Debug_printv("cast: no name from %s, listed by its address", r.ip.c_str());
        found.push_back(d);
    }

    castDedupeByIp(found);
    castAssignNames(found);
    devices_ = found;
    discovered_ms_ = nowMs();
    Debug_printv("cast: %u device(s) in %lld ms", (unsigned)devices_.size(), (long long)(discovered_ms_ - start));
    return true;
}

std::vector<CastDevice> CASTMSession::devices()
{
    std::lock_guard<std::mutex> lock(mutex_);
    return devices_;
}

bool CASTMSession::find(const std::string &pattern, CastDevice &out)
{
    for (int attempt = 0; attempt < 2; attempt++)
    {
        const int64_t before = discovered_ms();
        discover(attempt == 1);
        // A miss right after this call rediscovered gains nothing from a forced retry.
        const bool fresh = discovered_ms() != before;
        for (const auto &d : devices())
            if (castNameMatches(d.name, pattern))
            {
                out = d;
                return true;
            }
        if (fresh) break;
    }
    return false;
}

/********************************************************
 * Driver factory
 ********************************************************/

std::shared_ptr<CastDriver> castMakeDriver(const CastDevice &dev)
{
    switch (dev.type)
    {
    case CastType::Roku: return makeRokuDriver(dev);
    case CastType::Chromecast: return makeChromecastDriver(dev);
    case CastType::AppleTV: return makeAppleTvDriver(dev);
    case CastType::FireTV: return makeFireTvDriver(dev);
    case CastType::Tizen: return makeTizenDriver(dev);
    case CastType::Sonos: return makeSonosDriver(dev);
    }
    return std::make_shared<UnsupportedCastDriver>();
}

/********************************************************
 * CASTMFile
 ********************************************************/

// The last player opened by name, so "cast://#<link>" knows where to go. Kept in config so a
// program still works after a reboot; written only when it changes.
static std::mutex s_last_mutex;

static std::string castLastDevice()
{
    std::lock_guard<std::mutex> l(s_last_mutex);
    return json_str(json_object_at(mlConfig.data(), "cast"), "last_device");
}

static void castSetLastDevice(const std::string &name)
{
    std::lock_guard<std::mutex> l(s_last_mutex);
    auto &node = json_object_at(mlConfig.data(), "cast");
    if (json_str(node, "last_device") == name) return;
    node["last_device"] = name;
    mlConfig.save();
}

CASTMFile::CASTMFile(std::string path) : MFile(path)
{
    type = MFILE_SERVICE;
    session_ = SessionBroker::obtain<CASTMSession>("cast", 0);

    // cast:, cast://, cast:/// -> root; cast://<name>[/] -> that player;
    // cast://[<name>]#<fragment> -> that (or the last) player, with something to do on open
    std::string rest = path.size() >= 5 ? path.substr(5) : "";
    while (!rest.empty() && rest.front() == '/') rest.erase(0, 1);
    castParseOpenTarget(rest, action_);
    device_ = action_.device;
    while (!device_.empty() && device_.back() == '/') device_.pop_back();
    if (device_.empty() && action_.hasAction())
        device_ = castLastDevice();
    url = "cast://" + device_;
    if (!device_.empty() || action_.hasAction())
    {
        name = device_;
        // A player is a resource acted on in place, never a location: the drive
        // must not move (or persist) its cwd onto it when it is opened.
        type = MFILE_OTHER;
    }
}

bool CASTMFile::exists()
{
    if (device_.empty()) return !action_.hasAction();
    CastDevice d;
    return session_ && session_->find(device_, d);
}

bool CASTMFile::rewindDirectory()
{
    if (!session_ || !device_.empty()) return false;
    session_->discover(false);
    list_ = session_->devices();
    dir_index_ = 0;
    dir_open_ = true;
    media_header = "cast devices";
    media_id = "{{id}} " + mstr::format("%02i", (int)list_.size());
    return true;
}

MFile *CASTMFile::getNextFileInDir()
{
    if (!dir_open_ && !rewindDirectory()) return nullptr;
    if (dir_index_ >= list_.size())
    {
        dir_open_ = false;
        return nullptr;
    }
    const CastDevice &d = list_[dir_index_++];
    CASTMFile *f = new CASTMFile("cast://" + d.name);
    f->extension = castTypeTag(d.type);
    f->model_ = d.model;
    f->size = 0;
    return f;
}

std::shared_ptr<MStream> CASTMFile::getSourceStream(std::ios_base::openmode mode)
{
    if (device_.empty() || !session_) return nullptr;
    CastDevice dev;
    if (!session_->find(device_, dev))
    {
        Debug_printv("cast: no player matches '%s'", device_.c_str());
        return nullptr;
    }

    auto local_file_ok = [](const std::string &p) {
        MFile *f = MFSOwner::File(p, true);
        bool ok = f && f->exists() && !f->isDirectory();
        delete f;
        return ok;
    };
    auto stream = std::make_shared<CASTMStream>(
        "cast://" + dev.name, castMakeDriver(dev), fnSystem.Net.get_ip4_address_str(),
        std::vector<std::string>{ WWW_ROOT "/", "/sd" WWW_ROOT "/" }, local_file_ok);
    if (!stream->open(mode)) return nullptr;
    castSetLastDevice(dev.name);
    // Act on open; a failure shows as the first status line, and a failed play skips the command.
    if (!action_.url.empty() && !stream->run("play " + action_.url))
        return stream;
    if (!action_.control.empty())
        stream->run(action_.control);
    return stream;
}

#endif // DISABLE_CAST
