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

#if !defined(DISABLE_AI) && !defined(MIN_CONFIG) // MEATLOAF-GATE

#include "ai.h"

#include <esp_crt_bundle.h>
#include <esp_timer.h>

#include <algorithm>
#include <atomic>
#include <strings.h>

#include "secrets.h"
#include "string_utils.h"

static constexpr uint32_t CONNECT_MS = 10000;

static std::string sessionKey(const std::string &provider)
{
    static std::atomic<uint32_t> serial{0};
    return "ai://" + provider + "#" + std::to_string(++serial);
}

AIMSession::AIMSession(const AIProvider &provider) : MSession(sessionKey(provider.name)), _url(provider.url)
{
    keep_alive_interval = 0;
}

bool AIMSession::connect()
{
    if (!connected)
    {
        connected = true;
        hold();
    }
    return true;
}

void AIMSession::disconnect()
{
    // The broker calls this under its own lock: do not wait for a running request.
    std::unique_lock<std::mutex> lock(_mutex, std::try_to_lock);
    if (lock.owns_lock())
        drop();
}

void AIMSession::close()
{
    stop();
    if (connected)
    {
        connected = false;
        unhold();
    }
}

void AIMSession::stop()
{
    std::lock_guard<std::mutex> lock(_mutex);
    drop();
}

void AIMSession::drop()
{
    if (_http)
        esp_http_client_cleanup(_http);
    _http = nullptr;
}

uint32_t AIMSession::nowMs() { return esp_timer_get_time() / 1000; }

esp_err_t AIMSession::onEvent(esp_http_client_event_t *event)
{
    if (event->event_id != HTTP_EVENT_ON_HEADER)
        return ESP_OK;
    AIMSession *self = static_cast<AIMSession *>(event->user_data);
    self->_replied = true;
    static const char TYPE[] = "text/event-stream";
    if (strcasecmp(event->header_key, "Content-Type") == 0)
        self->_events = strncasecmp(event->header_value, TYPE, sizeof(TYPE) - 1) == 0;
    return ESP_OK;
}

int AIMSession::start(const std::string &body, uint32_t timeout_ms)
{
    std::lock_guard<std::mutex> lock(_mutex);
    const uint32_t begin = nowMs();

    // A key belongs to a server, so it is looked up by the address the request goes to.
    const std::string origin = aiOrigin(_url);
    if (origin.empty())
        return NO_CONNECTION;
    std::string key;
    if (secrets().get("ai", origin, key) != SecretRead::Ok)
        key.clear();
    if (key.empty() && origin == "https://api.openai.com")
        return NO_KEY;

    const bool kept = _http != nullptr;
    int status = request(body, key, begin, timeout_ms);
    // The server may have closed a kept connection in the meantime.
    if (status == NO_CONNECTION && kept && !_replied)
        status = request(body, key, begin, timeout_ms);
    return status;
}

int AIMSession::request(const std::string &body, const std::string &key, uint32_t begin, uint32_t timeout_ms)
{
    auto left = [&] { return timeout_ms - std::min(timeout_ms, nowMs() - begin); };
    _replied = false;
    _events = false;

    if (!_http)
    {
        esp_http_client_config_t cfg = {};
        cfg.url = _url.c_str();
        cfg.method = HTTP_METHOD_POST;
        cfg.crt_bundle_attach = esp_crt_bundle_attach;
        cfg.disable_auto_redirect = true;
        cfg.buffer_size_tx = 1024; // a header with a long key has to fit
        cfg.keep_alive_enable = true; // notices a server that vanished between two questions
        cfg.event_handler = onEvent;
        cfg.user_data = this;
        _http = esp_http_client_init(&cfg);
        if (!_http)
            return NO_CONNECTION;
        esp_http_client_set_header(_http, "Content-Type", "application/json");
        esp_http_client_set_header(_http, "Accept", "text/event-stream");
    }
    if (key.empty())
        esp_http_client_delete_header(_http, "Authorization");
    else
        esp_http_client_set_header(_http, "Authorization", ("Bearer " + key).c_str());

    // Not esp_http_client_perform(): that one follows redirects and answers 401 challenges.
    int status = NO_CONNECTION;
    esp_http_client_set_timeout_ms(_http, std::min(left(), CONNECT_MS));
    if (left() && esp_http_client_open(_http, body.size()) == ESP_OK)
    {
        esp_http_client_set_timeout_ms(_http, left());
        if (esp_http_client_write(_http, body.data(), body.size()) == (int)body.size())
        {
            esp_http_client_set_timeout_ms(_http, left());
            const int64_t length = esp_http_client_fetch_headers(_http);
            if (length >= 0 && esp_http_client_get_status_code(_http) > 0)
                return esp_http_client_get_status_code(_http);
            if (length == -ESP_ERR_HTTP_EAGAIN)
                status = TOO_LATE;
        }
    }
    if (!left())
        status = TOO_LATE;
    drop();
    return status;
}

AITransport::Rx AIMSession::read(std::string &bytes, uint32_t timeout_ms)
{
    std::lock_guard<std::mutex> lock(_mutex);
    if (!_http)
        return Rx::Lost;

    // esp_http_client_read() waits until the buffer is full. So wait for one byte, then take
    // what has come with it.
    char buf[512];
    esp_http_client_set_timeout_ms(_http, timeout_ms);
    const int n = esp_http_client_read(_http, buf, 1);
    if (n > 0)
    {
        esp_http_client_set_timeout_ms(_http, 0);
        const int more = esp_http_client_read(_http, buf + 1, sizeof(buf) - 1);
        bytes.assign(buf, 1 + std::max(more, 0));
        return Rx::Data;
    }
    if (n == -ESP_ERR_HTTP_EAGAIN)
        return Rx::Timeout;
    if (n < 0 || !esp_http_client_is_persistent_connection(_http))
        drop();
    return n < 0 ? Rx::Lost : Rx::End;
}

bool AIMFileSystem::handles(std::string name)
{
    // MFSOwner offers one path component at a time: the scheme arrives as "ai:".
    return mstr::equals(name, (char *)"ai:", false);
}

std::shared_ptr<MStream> AIMFile::getSourceStream(std::ios_base::openmode mode)
{
    AIProvider provider;
    if (!(mode & std::ios_base::in) || !(mode & std::ios_base::out) ||
        !aiFindProvider(mlConfig.data(), aiNameFromUrl(url), provider))
        return nullptr;

    auto session = std::make_shared<AIMSession>(provider);
    session->connect();
    SessionBroker::add(session->getKey(), session);
    auto stream = std::make_shared<AIMStream>(url, session, provider);
    stream->open(mode);
    return stream;
}

#endif
