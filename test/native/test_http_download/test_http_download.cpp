// Downloads through the HTTP file system (lib/meatloaf/network/http.cpp) from a
// web server that can break off. A download that ends too early must end with an
// error: without one a LOAD of half a program looks finished.

#include "http_download.h"

#include <unity.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>

struct WebServer
{
    std::string file;
    bool knows_ranges = true;
    bool is_chunked = false;                  // and says no length
    size_t breaks_off_at = std::string::npos; // position in the file
    bool goes_quiet = false;                  // breaks off without closing: no error event
    bool stays_away = true;                   // no answer once it broke off
    bool broke_off = false;
    size_t sent_with_headers = 0;             // the first part of the file
    std::string last_range;                   // that was asked for
};

static WebServer server;

struct esp_http_client
{
    esp_http_client_config_t config;
    std::string range;
    int status = -1;
    int64_t content_length = -1;
    size_t position = 0; // in the file
    size_t end = 0;      // of this answer
    size_t received = 0; // position in the file, not read by the caller yet

    void header(std::string key, std::string value)
    {
        esp_http_client_event_t event = {};
        event.event_id = HTTP_EVENT_ON_HEADER;
        event.client = this;
        event.user_data = config.user_data;
        event.header_key = &key[0];
        event.header_value = &value[0];
        config.event_handler(&event);
    }

    void data(size_t count)
    {
        esp_http_client_event_t event = {};
        event.event_id = HTTP_EVENT_ON_DATA;
        event.client = this;
        event.user_data = config.user_data;
        event.data = &server.file[received];
        event.data_len = static_cast<int>(count);
        received += count;
        config.event_handler(&event);
    }

    void failure()
    {
        esp_http_client_event_t event = {};
        event.event_id = HTTP_EVENT_ERROR;
        event.client = this;
        event.user_data = config.user_data;
        config.event_handler(&event);
    }
};

esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *config)
{
    auto *client = new esp_http_client;
    client->config = *config;
    return client;
}

esp_err_t esp_http_client_cleanup(esp_http_client_handle_t client) { delete client; return ESP_OK; }
esp_err_t esp_http_client_close(esp_http_client_handle_t) { return ESP_OK; }
esp_err_t esp_http_client_perform(esp_http_client_handle_t) { return ESP_FAIL; }
esp_err_t esp_http_client_prepare(esp_http_client_handle_t) { return ESP_OK; }
esp_err_t esp_http_client_reset_redirect_counter(esp_http_client_handle_t) { return ESP_OK; }
esp_err_t esp_http_client_set_url(esp_http_client_handle_t, const char *) { return ESP_OK; }
esp_err_t esp_http_client_set_post_field(esp_http_client_handle_t, const char *, int) { return ESP_OK; }

esp_err_t esp_http_client_set_method(esp_http_client_handle_t client, esp_http_client_method_t method)
{
    client->config.method = method;
    return ESP_OK;
}

esp_err_t esp_http_client_set_header(esp_http_client_handle_t client, const char *key, const char *value)
{
    if (strcmp(key, "Range") == 0)
        client->range = value;
    return ESP_OK;
}

esp_err_t esp_http_client_delete_header(esp_http_client_handle_t client, const char *key)
{
    if (strcmp(key, "Range") == 0)
        client->range.clear();
    return ESP_OK;
}

esp_err_t esp_http_client_open(esp_http_client_handle_t client, int)
{
    client->status = -1;
    if (server.broke_off && server.stays_away && !server.goes_quiet)
    {
        client->failure();
        return ESP_FAIL;
    }
    return ESP_OK;
}

int64_t esp_http_client_fetch_headers(esp_http_client_handle_t client)
{
    if (server.broke_off && server.stays_away)
        return -ESP_ERR_HTTP_EAGAIN;

    unsigned long first = 0;
    unsigned long last = server.file.size() - 1;
    client->status = 200;
    if (server.knows_ranges && sscanf(client->range.c_str(), "bytes=%lu-%lu", &first, &last) >= 1)
    {
        last = std::min<unsigned long>(last, server.file.size() - 1);
        client->status = 206;
        client->header("Content-Range", "bytes " + std::to_string(first) + "-" + std::to_string(last) +
                                            "/" + std::to_string(server.file.size()));
    }
    server.last_range = client->range;
    client->position = first;
    client->received = first;
    client->end = last + 1;
    client->content_length = server.is_chunked ? -1 : client->end - client->position;
    if (server.sent_with_headers > 0)
        client->data(server.sent_with_headers);
    return std::max<int64_t>(client->content_length, 0);
}

int esp_http_client_read(esp_http_client_handle_t client, char *buffer, int len)
{
    size_t end = client->end;
    if (!server.broke_off)
        end = std::min(end, server.breaks_off_at);

    size_t count = std::min<size_t>(len, end - client->position);
    memcpy(buffer, server.file.data() + client->position, count);
    client->position += count;
    if (client->position > client->received)
        client->data(client->position - client->received);
    if (count == 0 && len > 0 && client->position < client->end)
    {
        server.broke_off = true;
        if (server.goes_quiet)
            return -ESP_ERR_HTTP_EAGAIN;
        client->failure();
        return ESP_FAIL;
    }
    return static_cast<int>(count);
}

int esp_http_client_get_status_code(esp_http_client_handle_t client) { return client->status; }
int64_t esp_http_client_get_content_length(esp_http_client_handle_t client) { return client->content_length; }
bool esp_http_client_is_chunked_response(esp_http_client_handle_t) { return server.is_chunked; }

bool esp_http_client_is_complete_data_received(esp_http_client_handle_t client)
{
    return std::max(client->position, client->received) == client->end;
}

esp_err_t esp_http_client_flush_response(esp_http_client_handle_t client, int *len)
{
    *len = static_cast<int>(client->end - client->position);
    client->position = client->end;
    return ESP_OK;
}

static std::string make_file(size_t length)
{
    std::string file(length, '\0');
    for (size_t idx = 0; idx < length; idx++)
        file[idx] = static_cast<char>(idx * 7 + idx / 256);
    return file;
}

static std::shared_ptr<HTTPMStream> open_stream()
{
    auto stream = std::make_shared<HTTPMStream>("http://example.com/game.prg");
    MStream *opened = stream.get();
    TEST_ASSERT_TRUE(opened->open(std::ios_base::in));
    return stream;
}

// As a drive reads: until a read brings nothing
static std::string read_to_end(MStream &stream)
{
    std::string data;
    uint8_t buffer[200];
    while (uint32_t got = stream.read(buffer, sizeof(buffer)))
        data.append(reinterpret_cast<char *>(buffer), got);
    return data;
}

static void check_whole(MStream &stream)
{
    std::string data = read_to_end(stream);
    TEST_ASSERT_EQUAL_size_t(server.file.size(), data.size());
    TEST_ASSERT_TRUE(data == server.file);
    TEST_ASSERT_EQUAL_size_t(0, stream.error());
}

static void check_broken_off(MStream &stream)
{
    TEST_ASSERT_EQUAL_size_t(server.breaks_off_at, read_to_end(stream).size());
    TEST_ASSERT_NOT_EQUAL(0, stream.error());
}

static void test_whole_file()
{
    server = WebServer{make_file(20000)};
    check_whole(*open_stream());
    server = WebServer{make_file(20000), false};
    check_whole(*open_stream());
    server = WebServer{make_file(20000), false, true};
    check_whole(*open_stream());
}

static void test_server_closes_and_stays_away()
{
    for (bool is_chunked : {false, true})
    {
        for (bool knows_ranges : {true, false})
        {
            if (is_chunked && knows_ranges)
                continue;
            server = WebServer{make_file(20000), knows_ranges, is_chunked};
            server.breaks_off_at = 700;
            check_broken_off(*open_stream());
        }
    }
}

static void test_server_goes_quiet_and_stays_away()
{
    for (bool is_chunked : {false, true})
    {
        for (bool knows_ranges : {true, false})
        {
            if (is_chunked && knows_ranges)
                continue;
            server = WebServer{make_file(20000), knows_ranges, is_chunked};
            server.breaks_off_at = 700;
            server.goes_quiet = true;
            check_broken_off(*open_stream());
        }
    }
}

static void test_break_goes_on_when_server_is_back()
{
    server = WebServer{make_file(20000)};
    server.breaks_off_at = 700;
    server.stays_away = false;
    check_whole(*open_stream());
}

// Without ranges the file comes from the start again
static void test_chunked_break_goes_on_when_server_is_back()
{
    server = WebServer{make_file(20000), false, true};
    server.breaks_off_at = 700;
    server.stays_away = false;
    auto stream = open_stream();
    check_whole(*stream);
    TEST_ASSERT_TRUE(static_cast<MStream &>(*stream).isWholeFile(server.file.size()));

    unsigned long first = 0;
    unsigned long last = 0;
    TEST_ASSERT_EQUAL(2, sscanf(server.last_range.c_str(), "bytes=%lu-%lu", &first, &last));
    TEST_ASSERT_EQUAL(700, first);
    TEST_ASSERT_GREATER_OR_EQUAL(first, last);
}

// The first part of the file must not be taken for its size
static void test_chunked_data_with_the_headers()
{
    server = WebServer{make_file(20000), false, true};
    server.sent_with_headers = 300;
    auto whole = open_stream();
    check_whole(*whole);
    TEST_ASSERT_TRUE(static_cast<MStream &>(*whole).isWholeFile(server.file.size()));

    server = WebServer{make_file(20000), false, true};
    server.sent_with_headers = 300;
    server.breaks_off_at = 700;
    auto broken = open_stream();
    check_broken_off(*broken);
    TEST_ASSERT_FALSE(static_cast<MStream &>(*broken).isWholeFile(server.breaks_off_at));

    // All of it came with the headers
    server = WebServer{make_file(300), false, true};
    server.sent_with_headers = 300;
    auto small = open_stream();
    TEST_ASSERT_EQUAL(300, static_cast<MStream &>(*small).size());
}

// What reads a file inside the image asks the image's stream for the error
static void test_image_reports_the_error()
{
    server = WebServer{make_file(20000), false};
    server.breaks_off_at = 700;
    auto container = open_stream();
    D64MStream image(container);
    TEST_ASSERT_EQUAL_size_t(0, static_cast<MStream &>(image).error());
    read_to_end(*container);
    TEST_ASSERT_NOT_EQUAL(0, static_cast<MStream &>(image).error());
}

void setUp() {}
void tearDown() {}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_whole_file);
    RUN_TEST(test_server_closes_and_stays_away);
    RUN_TEST(test_server_goes_quiet_and_stays_away);
    RUN_TEST(test_break_goes_on_when_server_is_back);
    RUN_TEST(test_chunked_break_goes_on_when_server_is_back);
    RUN_TEST(test_chunked_data_with_the_headers);
    RUN_TEST(test_image_reports_the_error);
    return UNITY_END();
}
