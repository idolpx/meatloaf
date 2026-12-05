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
#include "../../../include/debug.h"
#include "../../../include/global_defines.h"

#include <esp_http_client.h>
#include <esp_timer.h>

#define CAST_CACHE_MS 60000
#define CAST_DISCOVERY_MS 3000
#define CAST_MDNS_QUERY_MS 650
#define CAST_MDNS_RESOLVE_MS 300
#define CAST_SSDP_MIN_MS 1000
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

static std::string firstIPv4(const DiscoveredService &s)
{
    for (const auto &a : s.addresses)
        if (a.find(':') == std::string::npos) return a;
    return "";
}

static std::string txtValue(const DiscoveredService &s, const char *key)
{
    auto it = s.txt_records.find(key);
    return it == s.txt_records.end() ? "" : it->second;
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

    // mDNS: Chromecast, Apple TV, Fire TV
    auto mdns = SessionBroker::obtain<MDNSMSession>("mdns", 0);
    if (mdns)
    {
        struct { const char *type; CastType ct; } queries[] = {
            { "_googlecast", CastType::Chromecast },
            { "_airplay", CastType::AppleTV },
            { "_amzn-wplay", CastType::FireTV },
        };
        for (const auto &q : queries)
        {
            if (!mdns->discoverServices(q.type, "_tcp", CAST_MDNS_QUERY_MS)) continue;
            for (const auto &s : mdns->getDiscoveredServices())
            {
                CastDevice d;
                d.type = q.ct;
                d.ip = firstIPv4(s);
                // A PTR answer may carry the hostname without its A record (a Fire TV does):
                // ask for it, while the discovery window lasts.
                if (d.ip.empty() && !s.hostname.empty() && nowMs() - start < CAST_DISCOVERY_MS)
                    d.ip = castResolveHost(s.hostname);
                if (d.ip.empty())
                {
                    Debug_printv("cast: %s '%s' has no IPv4 address, skipped", q.type, s.instance_name.c_str());
                    continue;
                }
                d.port = s.port;
                d.name = s.instance_name;
                if (q.ct == CastType::Chromecast)
                {
                    std::string fn = txtValue(s, "fn");
                    if (!fn.empty()) d.name = fn;
                    d.id = txtValue(s, "id");
                }
                else if (q.ct == CastType::FireTV)
                {
                    // The instance name is "amzn.dmgr:<id>:..."; TXT n is the user's name.
                    std::string n = txtValue(s, "n");
                    if (!n.empty()) d.name = n;
                    d.id = txtValue(s, "u");
                }
                found.push_back(d);
            }
        }
    }

    // SSDP: Roku, Samsung, Sonos, with what is left of the window
    int64_t left = CAST_DISCOVERY_MS - (nowMs() - start);
    if (left < CAST_SSDP_MIN_MS) left = CAST_SSDP_MIN_MS;
    // One absolute deadline for SSDP collection plus all name lookups.
    const int64_t name_deadline = nowMs() + left + CAST_NAME_LOOKUP_MS;
    std::vector<SsdpResponse> replies;
    ssdpSearch({ "roku:ecp", "urn:samsung.com:device:RemoteControlReceiver:1", SONOS_ST }, (uint32_t)left, replies);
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
            if (castHttpGet("http://" + r.ip + ":8060/query/device-info", xml, (int)(name_deadline - nowMs())))
                d.name = rokuParseDeviceName(xml);
        }
        else if (r.st == SONOS_ST)
        {
            d.type = CastType::Sonos;
            d.port = r.port ? r.port : 1400;
            std::string xml;
            if (castHttpGet(r.location, xml, (int)(name_deadline - nowMs())))
                d.name = sonosRoomName(xml);
        }
        else
        {
            d.type = CastType::Tizen;
            d.port = r.port;
            std::string xml;
            if (castHttpGet(r.location, xml, (int)(name_deadline - nowMs())))
                d.name = ssdpFriendlyName(xml);
        }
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

CASTMFile::CASTMFile(std::string path) : MFile(path)
{
    type = MFILE_SERVICE;
    session_ = SessionBroker::obtain<CASTMSession>("cast", 0);

    // cast:, cast://, cast:/// -> root; cast://<name>[/] -> that player
    std::string rest = path.size() >= 5 ? path.substr(5) : "";
    while (!rest.empty() && rest.front() == '/') rest.erase(0, 1);
    while (!rest.empty() && rest.back() == '/') rest.pop_back();
    device_ = rest;
    url = "cast://" + device_;
    if (!device_.empty())
    {
        name = device_;
        // A player is a resource acted on in place, never a location: the drive
        // must not move (or persist) its cwd onto it when it is opened.
        type = MFILE_OTHER;
    }
}

bool CASTMFile::exists()
{
    if (device_.empty()) return true;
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
    return stream;
}

#endif // DISABLE_CAST
