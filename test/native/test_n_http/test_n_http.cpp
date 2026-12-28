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

// The N: device's HTTP: the adapter (lib/network-protocol/HTTP.cpp) on the
// ESP32's client (lib/http/fnHttpClient.cpp), which reads the response in a
// task of its own. esp_http_client is replaced by the server below, and the
// FreeRTOS calls by fake_tasks.h, so a pause of the C64 is a vTaskDelay().

#include "n_http.h"

#include <unity.h>

#include <algorithm>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "../../../lib/network-protocol/status_error_codes.h"

MlStubSystem fnSystem;
MlStubBus SYSTEM_BUS;

// ---------------------------------------------------------------- the server

struct Response
{
    int status = 200;
    std::vector<std::string> body; // each is sent on its own, in a chunk if chunked
    bool chunked = false;
    int content_length = -1; // the header, when it is not the size of the body
    std::vector<std::pair<std::string, std::string>> headers;
    uint32_t delay = 0; // ms before it answers
};

struct Request
{
    esp_http_client_method_t method;
    std::string body;
    std::map<std::string, std::string> headers;
};

static Response response;             // what every request is answered
static std::vector<Request> requests; // what the server got
static int clients;                   // initialised and not cleaned up

struct FakeClient : esp_http_client
{
    esp_http_data_t answer = {};
    esp_http_client_method_t method = HTTP_METHOD_GET;
    std::string body;
    std::map<std::string, std::string> headers;

    void event(esp_http_client_event_id_t id, const char *key, const char *value, const char *data, int len)
    {
        esp_http_client_event_t e = {};
        e.event_id = id;
        e.client = this;
        e.user_data = user_data;
        e.header_key = (char *)key;
        e.header_value = (char *)value;
        e.data = (void *)data;
        e.data_len = len;
        event_handler(&e);
    }
};
static FakeClient *fake(esp_http_client_handle_t h) { return static_cast<FakeClient *>(h); }

namespace fujinet
{
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *config)
{
    clients++;
    FakeClient *c = new FakeClient();
    c->response = &c->answer;
    c->user_data = config->user_data;
    c->event_handler = config->event_handler;
    return c;
}
esp_err_t esp_http_client_cleanup(esp_http_client_handle_t h) { clients--; delete fake(h); return ESP_OK; }
esp_err_t esp_http_client_close(esp_http_client_handle_t) { return ESP_OK; }

esp_err_t esp_http_client_perform(esp_http_client_handle_t h)
{
    FakeClient *c = fake(h);
    Response r = response;
    requests.push_back({c->method, c->body, c->headers});
    c->answer.status_code = -1;
    c->event(HTTP_EVENT_ON_CONNECTED, 0, 0, 0, 0);
    if (r.delay)
        vTaskDelay(r.delay);
    for (auto &p : r.headers)
        c->event(HTTP_EVENT_ON_HEADER, p.first.c_str(), p.second.c_str(), 0, 0);
    int size = 0;
    for (auto &s : r.body)
        size += s.size();
    c->answer.status_code = r.status;
    c->answer.is_chunked = r.chunked;
    c->answer.total_chunk_length = 0;
    c->answer.content_length = r.content_length >= 0 ? r.content_length : r.chunked ? -1 : size;
    for (auto &s : r.body)
    {
        c->answer.total_chunk_length += s.size();
        for (size_t i = 0; i < s.size(); i += DEFAULT_HTTP_BUF_SIZE)
            c->event(HTTP_EVENT_ON_DATA, 0, 0, s.data() + i, std::min(s.size() - i, (size_t)DEFAULT_HTTP_BUF_SIZE));
    }
    c->event(HTTP_EVENT_ON_FINISH, 0, 0, 0, 0);
    return ESP_OK;
}

esp_err_t esp_http_client_set_url(esp_http_client_handle_t, const char *) { return ESP_OK; }
esp_err_t esp_http_client_set_method(esp_http_client_handle_t h, esp_http_client_method_t m) { fake(h)->method = m; return ESP_OK; }
esp_err_t esp_http_client_set_post_field(esp_http_client_handle_t h, const char *data, int len) { fake(h)->body.assign(data ? data : "", len); return ESP_OK; }
esp_err_t esp_http_client_set_header(esp_http_client_handle_t h, const char *key, const char *value) { fake(h)->headers[key] = value; return ESP_OK; }
esp_err_t esp_http_client_get_header(esp_http_client_handle_t h, const char *key, char **value)
{
    auto it = fake(h)->headers.find(key);
    *value = it == fake(h)->headers.end() ? nullptr : &it->second[0];
    return ESP_OK;
}
int esp_http_client_get_status_code(esp_http_client_handle_t h) { return h->response->status_code; }
int esp_http_client_get_content_length(esp_http_client_handle_t h) { return h->response->content_length; }
bool esp_http_client_is_chunked_response(esp_http_client_handle_t h) { return h->response->is_chunked; }
int esp_http_client_get_total_chunk_length(esp_http_client_handle_t h) { return h->response->total_chunk_length; }

// fnHttpClient::_perform_stream(), which nothing calls
esp_err_t esp_http_client_open(esp_http_client_handle_t, int) { return ESP_FAIL; }
int esp_http_client_write(esp_http_client_handle_t, const char *, int) { return ESP_FAIL; }
int esp_http_client_fetch_headers(esp_http_client_handle_t) { return ESP_FAIL; }
int esp_http_client_read(esp_http_client_handle_t, char *, int) { return ESP_FAIL; }
}

// ---------------------------------------------------------------- helpers

void setUp(void)
{
    response = Response();
    requests.clear();
}

void tearDown(void)
{
    int left = tasks::running(), clients_left = clients;
    tasks::reset();
    clients = 0;
    TEST_ASSERT_EQUAL_MESSAGE(0, left, "a task was left running");
    TEST_ASSERT_EQUAL(0, clients_left);
}

static const uint8_t RENAME = 0x20, DEL = 0x21, MKDIR = 0x2A, RMDIR = 0x2B;
static const uint8_t GET = 12, POST = 13, PUT = 14, PUT_FILE = 8;
enum { DATA, COLLECT_HEADERS, GET_HEADERS, SET_HEADERS, SEND_POST_DATA };

// The protocols answer with an error, the checks below with a bool
static bool failed(fujiError_t err) { return err != FUJI_ERROR::NONE; }

// One channel of the N: device: the protocol with its buffers and its URL.
struct Channel
{
    std::string rx, tx, sp;
    std::unique_ptr<PeoplesUrlParser> url;
    cmdFrame_t frame = {};
    NetworkProtocolHTTP protocol{&rx, &tx, &sp};

    Channel(const std::string &u = "http://srv/a") : url(PeoplesUrlParser::parseURL(u)) {}

    void open(uint8_t mode, uint8_t translation = 0)
    {
        TEST_ASSERT_FALSE(failed(protocol.open(url.get(), (fileAccessMode_t)mode, (netProtoTranslation_t)translation)));
    }
    bool command(uint8_t c)
    {
        frame.comnd = c;
        return failed(protocol.perform_idempotent_80(url.get(), &frame));
    }
    void channel_mode(uint8_t mode)
    {
        frame.comnd = 'M';
        frame.aux2 = mode;
        TEST_ASSERT_FALSE(failed(protocol.special_00(&frame)));
    }
    bool write(const std::string &s)
    {
        tx = s;
        return failed(protocol.write(tx.length()));
    }
    NetworkStatus status()
    {
        NetworkStatus ns = {};
        protocol.status(&ns);
        return ns;
    }
    // Everything that is there, as the N: device reads it.
    std::string read_all()
    {
        std::string all;
        for (int i = 0; i < 1000; i++)
        {
            NetworkStatus ns = status();
            if (!ns.rxBytesWaiting || failed(protocol.read(std::min(ns.rxBytesWaiting, (unsigned short)2048))))
                break;
            all += rx;
            rx.clear();
        }
        return all;
    }
    int error() { return (int)protocol.error; }
};

// The device as the C64 drives it
class Device : public iecNetwork
{
public:
    Device() : iecNetwork(16) {}
    using iecNetwork::close;
    using iecNetwork::execute;
    void open(uint8_t channel, const std::string &url) { iecNetwork::open(channel, url.c_str(), url.size()); }
    // The bus asks for this many bytes at a time
    std::string read_all(uint8_t channel, uint8_t size)
    {
        std::string all;
        uint8_t buf[256];
        bool eoi = false;
        while (uint8_t n = read(channel, buf, size, &eoi))
            all.append((char *)buf, n);
        return all;
    }
};

static std::string text(size_t size)
{
    std::string s;
    for (size_t i = 0; s.size() < size; i++)
        s += std::to_string(i) + ",";
    return s.substr(0, size);
}

// ---------------------------------------------------------------- what works

void test_get()
{
    response.body = {text(5000)};
    Channel ch;
    ch.open(GET);
    TEST_ASSERT_TRUE(ch.read_all() == response.body[0]);
    TEST_ASSERT_EQUAL(NDEV_STATUS::END_OF_FILE, ch.status().error);
    ch.protocol.close();
    TEST_ASSERT_EQUAL(1, requests.size());
}

void test_get_chunked()
{
    response.body = {text(700), text(1), text(2048)};
    response.chunked = true;
    Channel ch;
    ch.open(GET);
    TEST_ASSERT_EQUAL(700 + 1 + 2048, ch.read_all().size());
}

void test_post()
{
    response.body = {"answer"};
    Channel ch;
    ch.open(POST);
    ch.channel_mode(SEND_POST_DATA);
    TEST_ASSERT_FALSE(ch.write("a=1"));
    ch.channel_mode(DATA);
    TEST_ASSERT_EQUAL_STRING("answer", ch.read_all().c_str());
    ch.protocol.close();
    TEST_ASSERT_EQUAL(1, requests.size());
    TEST_ASSERT_EQUAL(HTTP_METHOD_POST, requests[0].method);
    TEST_ASSERT_EQUAL_STRING("a=1", requests[0].body.c_str());
}

void test_put_is_sent_by_close()
{
    for (uint8_t mode : {PUT, PUT_FILE})
    {
        requests.clear();
        Channel ch;
        ch.open(mode);
        ch.write("one,");
        ch.write("two");
        ch.protocol.close();
        TEST_ASSERT_EQUAL(1, requests.size());
        TEST_ASSERT_EQUAL(HTTP_METHOD_PUT, requests[0].method);
        TEST_ASSERT_EQUAL_STRING("one,two", requests[0].body.c_str());
    }
}

// ---------------------------------------------------------------- headers

void test_set_header()
{
    static const struct { const char *line, *value; } want[] = {
        {"X-Test: abc", "abc"}, {"X-Test:abc", "abc"}, {"X-Test:  a b \r", "a b"}, {"X-Test:abc\x9b", "abc"},
        {"X-Test:", ""}, {"X-Test:\r", ""}};
    for (auto &w : want)
    {
        requests.clear();
        Channel ch;
        ch.open(GET);
        ch.channel_mode(SET_HEADERS);
        TEST_ASSERT_FALSE(ch.write(w.line));
        ch.channel_mode(DATA);
        ch.status();
        TEST_ASSERT_EQUAL(1, requests.size());
        TEST_ASSERT_EQUAL_STRING_MESSAGE(w.value, requests[0].headers["X-Test"].c_str(), w.line);
    }
}

static std::string read_header(Channel &ch)
{
    NetworkStatus ns = ch.status();
    TEST_ASSERT_GREATER_THAN(0, ns.rxBytesWaiting);
    TEST_ASSERT_FALSE(failed(ch.protocol.read(ns.rxBytesWaiting)));
    std::string line = ch.rx;
    ch.rx.clear();
    return line;
}

void test_headers_end_in_a_cr()
{
    response.headers = {{"Content-Type", "text/plain"}, {"X-Other", "no"}, {"X-Test", "yes"}};
    for (uint8_t translation = 0; translation < 5; translation++)
    {
        Channel ch;
        ch.open(GET, translation);
        ch.channel_mode(COLLECT_HEADERS);
        ch.write("X-TEST\r"); // the same in PETSCII, as translation 4 expects it
        ch.write("CONTENT-TYPE\r");
        ch.channel_mode(GET_HEADERS);
        TEST_ASSERT_EQUAL_STRING("text/plain\r", read_header(ch).c_str());
        TEST_ASSERT_EQUAL_STRING("yes\r", read_header(ch).c_str());
        TEST_ASSERT_EQUAL(0, ch.status().rxBytesWaiting);
        TEST_ASSERT_EQUAL(NDEV_STATUS::END_OF_FILE, ch.status().error);
    }
}

void test_body_is_translated_after_the_headers()
{
    response.headers = {{"X-Test", "yes"}};
    response.body = {"a\rb"};
    Channel ch;
    ch.open(GET, 1);
    ch.channel_mode(COLLECT_HEADERS);
    ch.write("X-Test\r");
    ch.channel_mode(GET_HEADERS);
    read_header(ch);
    ch.channel_mode(DATA);
    TEST_ASSERT_EQUAL_STRING("a\x9b" "b", ch.read_all().c_str());
}

void test_same_header_asked_twice()
{
    response.headers = {{"X-Test", "yes"}};
    Channel ch;
    ch.open(GET);
    ch.channel_mode(COLLECT_HEADERS);
    ch.write("X-Test\r");
    ch.write("x-test\r");
    ch.channel_mode(GET_HEADERS);
    read_header(ch);
    TEST_ASSERT_EQUAL(0, ch.status().rxBytesWaiting);
    TEST_ASSERT_EQUAL(NDEV_STATUS::END_OF_FILE, ch.status().error);
}

void test_read_past_the_last_header()
{
    Channel ch;
    ch.open(GET);
    ch.channel_mode(GET_HEADERS);
    TEST_ASSERT_TRUE(failed(ch.protocol.read(1)));
    TEST_ASSERT_EQUAL(NDEV_STATUS::END_OF_FILE, ch.error());
    TEST_ASSERT_EQUAL(0, ch.rx.size());
}

void test_header_is_terminated()
{
    response.headers = {{"X-Test", "0123456789"}};
    fnHttpClient client;
    client.begin("http://srv/a");
    client.create_empty_stored_headers({"X-Test"});
    client.GET();
    char buf[5] = {'?', '?', '?', '?', '?'};
    client.get_header(0, buf, 4);
    TEST_ASSERT_EQUAL_MEMORY("012\0?", buf, 5);
}

// ---------------------------------------------------------------- PUT

void test_put_response_can_be_read()
{
    response.body = {"answer"};
    Channel ch;
    ch.open(PUT);
    ch.channel_mode(SEND_POST_DATA);
    ch.write("body");
    ch.channel_mode(DATA);
    TEST_ASSERT_EQUAL_STRING("answer", ch.read_all().c_str());
    ch.protocol.close();
    TEST_ASSERT_EQUAL_MESSAGE(1, requests.size(), "PUT was sent again");
    TEST_ASSERT_EQUAL_STRING("body", requests[0].body.c_str());
}

void test_status_does_not_send_an_unfinished_put()
{
    // with and without a status before the first write
    for (int i = 0; i < 4; i++)
    {
        requests.clear();
        Channel ch;
        ch.open(i & 1 ? PUT : PUT_FILE);
        if (i & 2)
            ch.status();
        ch.write("one,");
        ch.status();
        ch.write("two");
        ch.status();
        TEST_ASSERT_EQUAL(0, requests.size());
        ch.protocol.close();
        TEST_ASSERT_EQUAL(1, requests.size());
        TEST_ASSERT_EQUAL_STRING("one,two", requests[0].body.c_str());
    }
}

void test_put_that_failed_is_not_sent_again()
{
    response.status = 500;
    Channel ch;
    ch.open(PUT);
    ch.channel_mode(SEND_POST_DATA);
    ch.write("body");
    ch.channel_mode(DATA);
    TEST_ASSERT_EQUAL(NDEV_STATUS::SERVER_GENERAL, ch.status().error);
    ch.protocol.close();
    TEST_ASSERT_EQUAL(NDEV_STATUS::SERVER_GENERAL, ch.error());
    TEST_ASSERT_EQUAL(1, requests.size());
}

// ---------------------------------------------------------------- commands

void test_commands()
{
    for (uint8_t c : {RENAME, DEL, MKDIR, RMDIR})
    {
        response.status = 201;
        TEST_ASSERT_FALSE(Channel("http://srv/a,b").command(c));
        response.status = 404;
        Channel ch("http://srv/a,b");
        TEST_ASSERT_TRUE(ch.command(c));
        TEST_ASSERT_EQUAL(NDEV_STATUS::FILE_NOT_FOUND, ch.error());
    }
}

void test_command_that_gets_no_answer_fails()
{
    response.delay = 60000;
    for (uint8_t c : {RENAME, DEL, MKDIR, RMDIR})
    {
        Channel ch("http://srv/a,b");
        TEST_ASSERT_TRUE(ch.command(c));
        TEST_ASSERT_NOT_EQUAL((int)NDEV_STATUS::SUCCESS, ch.error());
    }
}

// ---------------------------------------------------------------- reading

void test_end_of_file_only_when_all_was_read()
{
    response.body = {"abc"};
    Channel ch;
    ch.open(GET);
    ch.status();
    ch.protocol.read(3);
    ch.rx.erase(0, 2); // the device gives the C64 two at a time
    TEST_ASSERT_EQUAL(1, ch.status().rxBytesWaiting);
    TEST_ASSERT_NOT_EQUAL(NDEV_STATUS::END_OF_FILE, ch.status().error);
    ch.rx.clear();
    TEST_ASSERT_EQUAL(NDEV_STATUS::END_OF_FILE, ch.status().error);
}

void test_text_is_translated_once()
{
    // PETSCII: $C1 is A, and an A translated again is an a
    response.body = {"\xC1\xC1\xC1", "\xC1\xC1\xC1"};
    response.chunked = true;
    Device n;
    n.execute("SETTRANS,2,4");
    n.open(2, "HTTP://SRV/A");
    TEST_ASSERT_EQUAL_STRING("AAAAAA", n.read_all(2, 2).c_str());
    n.close(2);
}

void test_long_pause_loses_nothing()
{
    response.body = {text(5000)};
    Channel ch;
    ch.open(GET);
    ch.status();
    ch.protocol.read(100);
    std::string got = ch.rx;
    ch.rx.clear();
    vTaskDelay(5 * 60000);
    got += ch.read_all();
    TEST_ASSERT_EQUAL(5000, got.size());
    TEST_ASSERT_TRUE(got == response.body[0]);
    ch.protocol.close();
}

void test_close_before_the_end()
{
    response.body = {text(5000)};
    Channel ch;
    ch.open(GET);
    ch.status();
    ch.protocol.read(100);
    ch.protocol.close();
    TEST_ASSERT_EQUAL(0, tasks::running());
}

void test_no_content_has_no_bytes()
{
    for (int status : {204, 304})
    {
        response.status = status;
        response.content_length = 10; // of what a GET would have given
        Channel ch;
        ch.open(GET);
        TEST_ASSERT_EQUAL(0, ch.status().rxBytesWaiting);
        ch.protocol.close();
    }
}

// ---------------------------------------------------------------- the client's task

void test_request_after_an_idle_channel()
{
    response.body = {"abc"};
    fnHttpClient first, second;
    uint8_t buf[3];
    first.begin("http://srv/a");
    TEST_ASSERT_EQUAL(200, first.GET());
    TEST_ASSERT_EQUAL(3, first.read(buf, 3));
    vTaskDelay(60000); // its task gives up waiting for the next read, and says so
    response.delay = 100;
    response.status = 201;
    second.begin("http://srv/b");
    TEST_ASSERT_EQUAL(201, second.GET());
    TEST_ASSERT_EQUAL(3, second.read(buf, 3));
}

void test_no_memory_for_the_task()
{
    tasks::no_memory = true;
    fnHttpClient client;
    client.begin("http://srv/a");
    TEST_ASSERT_EQUAL(-1, client.GET());
    TEST_ASSERT_EQUAL_MESSAGE(0, tasks::now(), "waited for a task that is not there");
    TEST_ASSERT_EQUAL(0, client.available());
}

void test_body_shorter_than_announced()
{
    response.body = {"abc"};
    response.content_length = 5;
    fnHttpClient client;
    uint8_t buf[5];
    client.begin("http://srv/a");
    client.GET();
    TEST_ASSERT_EQUAL(3, client.read(buf, 5));
    TEST_ASSERT_EQUAL(0, client.read(buf, 5));
    TEST_ASSERT_EQUAL(200, client.GET()); // throws away what is left
}

int main(int, char **)
{
    UNITY_BEGIN();
    RUN_TEST(test_get);
    RUN_TEST(test_get_chunked);
    RUN_TEST(test_post);
    RUN_TEST(test_put_is_sent_by_close);
    RUN_TEST(test_set_header);
    RUN_TEST(test_headers_end_in_a_cr);
    RUN_TEST(test_body_is_translated_after_the_headers);
    RUN_TEST(test_same_header_asked_twice);
    RUN_TEST(test_read_past_the_last_header);
    RUN_TEST(test_header_is_terminated);
    RUN_TEST(test_put_response_can_be_read);
    RUN_TEST(test_status_does_not_send_an_unfinished_put);
    RUN_TEST(test_put_that_failed_is_not_sent_again);
    RUN_TEST(test_commands);
    RUN_TEST(test_command_that_gets_no_answer_fails);
    RUN_TEST(test_end_of_file_only_when_all_was_read);
    RUN_TEST(test_text_is_translated_once);
    RUN_TEST(test_long_pause_loses_nothing);
    RUN_TEST(test_close_before_the_end);
    RUN_TEST(test_no_content_has_no_bytes);
    RUN_TEST(test_request_after_an_idle_channel);
    RUN_TEST(test_no_memory_for_the_task);
    RUN_TEST(test_body_shorter_than_announced);
    return UNITY_END();
}
