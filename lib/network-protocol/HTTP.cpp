/**
 * HTTP implementation
 */

#define VERBOSE_HTTP 1
#define VERBOSE_PROTOCOL 1

#include <cstring>

#include "HTTP.h"

#include "../../include/debug.h"

#include "status_error_codes.h"
#include "utils.h"
#include "string_utils.h"
#include "compat_string.h"

#include <vector>

/**
 Modes and the N: HTTP Adapter:

Aux1 values
===========

4 = GET, with filename translation, URL encoding.
5 = DELETE, no headers
6 = PROPFIND, WebDAV directory
8 = PUT, write data to server, XIO used to toggle headers to get versus data write
9 = DELETE, with headers
12 = GET, pure and unmolested
13 = POST, write sends post data to server, read grabs response, XIO used to change write behavior, toggle headers to get or headers to set.
14 = PUT, write sends post data to server, read grabs response, XIO used to change write behavior, toggle headers to get or headers to set.
DELETE, MKCOL, RMCOL, COPY, MOVE, are all handled via idempotent XIO commands.
DELETE can be done via special/XIO if you do not want to handle the response, otherwise use aux1=5/9 with normal open/read.
*/

NetworkProtocolHTTP::NetworkProtocolHTTP(std::string *rx_buf, std::string *tx_buf, std::string *sp_buf)
    : NetworkProtocolFS(rx_buf, tx_buf, sp_buf)
{
    rename_implemented = true;
    delete_implemented = true;
    mkdir_implemented = true;
    rmdir_implemented = true;
    fileSize = 0;
    resultCode = 0;
    // collect_headers_count = 0;
    returned_header_cursor = 0;
    httpChannelMode = DATA;
}

NetworkProtocolHTTP::~NetworkProtocolHTTP()
{
    end_dir_response(false);
    if (client)
        delete(client);
}

uint8_t NetworkProtocolHTTP::special_inquiry(uint8_t cmd)
{

    switch (cmd)
    {
    case 'M':
        return (streamMode != ACCESS_MODE::INVALID && streamMode > ACCESS_MODE::WRITE ? 0x00 : 0xFF);
    default:
        return 0xFF;
    }
}

fujiError_t NetworkProtocolHTTP::special_00(cmdFrame_t *cmdFrame)
{
    switch (cmdFrame->comnd)
    {
    case 'M':
        return special_set_channel_mode(cmdFrame);
    default:
        return FUJI_ERROR::UNSPECIFIED;
    }
}

fujiError_t NetworkProtocolHTTP::special_set_channel_mode(cmdFrame_t *cmdFrame)
{
    fujiError_t err = FUJI_ERROR::NONE;

#ifdef VERBOSE_PROTOCOL
    Debug_printf("NetworkProtocolHTTP::special_set_channel_mode(%u)\r\n", httpChannelMode);
#endif

    receiveBuffer->clear();
    transmitBuffer->clear();

    switch (cmdFrame->aux2)
    {
    case 0:
        httpChannelMode = DATA;
        fileSize = bodySize;
        break;
    case 1:
        httpChannelMode = COLLECT_HEADERS;
        break;
    case 2:
        returned_header_cursor = 0;
        httpChannelMode = GET_HEADERS;
        break;
    case 3:
        httpChannelMode = SET_HEADERS;
        break;
    case 4:
        httpChannelMode = SEND_POST_DATA;
        break;
    default:
        error = NDEV_STATUS::INVALID_COMMAND;
        err = FUJI_ERROR::UNSPECIFIED;
    }

    return err;
}

fujiError_t NetworkProtocolHTTP::open_file_handle()
{
#ifdef VERBOSE_PROTOCOL
    Debug_printv("NetworkProtocolHTTP::open_file_handle() aux1[%d]\r\n", (int)streamMode);
#endif
    error = NDEV_STATUS::SUCCESS;

    switch ((httpMethod_t)streamMode)
    {
    case HTTP_METHOD::GET:          // GET with no headers, filename resolve
    case HTTP_METHOD::GET_H:        // GET with ability to set headers, no filename resolve.
        httpOpenMode = GET;
        break;
    case HTTP_METHOD::PUT:          // WRITE, filename resolve, ignored if not found.
        httpOpenMode = PUT;
        break;
    case HTTP_METHOD::DELETE:       // DELETE with no headers
    case HTTP_METHOD::DELETE_H:     // DELETE with ability to set headers
        httpOpenMode = DELETE;
        break;
    case HTTP_METHOD::POST:         // POST can set headers, also no filename resolve
    case HTTP_METHOD::PUT_H:        // PUT with ability to set headers, no filename resolve
        httpOpenMode = POST;
        break;
    default:
        error = NDEV_STATUS::NOT_IMPLEMENTED;
        return FUJI_ERROR::UNSPECIFIED;
    }

    // This is set IF we came back through here via resolve().
    if (resultCode > 399)
    {
        fserror_to_error();
        return FUJI_ERROR::UNSPECIFIED;
    }

    return FUJI_ERROR::NONE;
}

// Bytes of a PROPFIND response to parse at a time
#define DAV_READ_SIZE 2048

fujiError_t NetworkProtocolHTTP::open_dir_handle()
{
    end_dir_response();
    webDAV.clear();
    dirEntryCursor = 0;

#ifdef VERBOSE_PROTOCOL
    Debug_printf("NetworkProtocolHTTP::open_dir_handle()\r\n");
#endif

    if (client != nullptr)
    {
        delete client;
        client = new HTTP_CLIENT_CLASS();
        client->begin(opened_url->url);
    }

    // client->begin already called in mount()
    resultCode = client->PROPFIND(HTTP_CLIENT_CLASS::webdav_depth::DEPTH_1, 
    "<?xml version=\"1.0\"?>\r\n"
    "<D:propfind xmlns:D=\"DAV:\">\r\n"
    "<D:prop>\r\n<D:displayname />\r\n<D:getcontentlength /><D:resourcetype /></D:prop>\r\n"
    "</D:propfind>\r\n");

    // If Method not allowed, try GET.
    if (resultCode == 405 || resultCode == 408)
    {
        httpOpenMode = GET;
        http_transaction();
        return FUJI_ERROR::NONE;
    }

    if (resultCode > 399)
    {
#ifdef VERBOSE_PROTOCOL
        Debug_printf("Could not do PROPFIND. Result code %u\r\n", resultCode);
#endif
        fserror_to_error();
        return FUJI_ERROR::UNSPECIFIED;
    }

    // Setup XML WebDAV parser
    if (webDAV.begin_parser())
    {
#ifdef VERBOSE_PROTOCOL
        Debug_printf("Failed to setup parser.\r\n");
#endif
        error = NDEV_STATUS::GENERAL;
        return FUJI_ERROR::UNSPECIFIED;
    }

    // The C64 can stop to read for as long as it wants
#ifdef ESP_PLATFORM
    client->wait_for_consumer();
#endif
    dirEntryCursor = 0;
    dirReading = true;

    // Get the first entries, to tell now if this is not a directory listing. The
    // others are read by read_dir_entry(), while the first ones are being sent
    while (dirReading && webDAV.entries.empty())
    {
        if (read_dir_response() != FUJI_ERROR::NONE)
            return FUJI_ERROR::UNSPECIFIED;
    }
    return FUJI_ERROR::NONE;
}

fujiError_t NetworkProtocolHTTP::read_dir_response()
{
    // read() sleeps until there is data and returns less than what was asked only
    // at the end. Do not poll available(): at the end of each chunk (2 KB with
    // many servers) it is 0 until the header of the next one, and waiting for
    // that made large directories very slow.
    std::vector<uint8_t> buf(DAV_READ_SIZE + 1); // +1 for '\0'
    int len = client->read(buf.data(), DAV_READ_SIZE);

    if (len < 0)
    {
#ifdef VERBOSE_PROTOCOL
        Debug_println("ERROR: could not read the PROPFIND response\r\n");
#endif
        error = NDEV_STATUS::GENERAL;
        end_dir_response();
        return FUJI_ERROR::UNSPECIFIED;
    }
    buf[len] = '\0'; // make buffer C string compatible for Debug_printf()

    // Parse the buffer
    if (len > 0 && webDAV.parse((char *)buf.data(), len, false))
    {
#ifdef VERBOSE_PROTOCOL
        Debug_printf("Could not parse buffer, returning 144\r\n");
#endif
        error = NDEV_STATUS::GENERAL;
        end_dir_response();
        return FUJI_ERROR::UNSPECIFIED;
    }

    if (len < DAV_READ_SIZE)
    {
        // finish parsing (not sure if this is necessary)
        webDAV.parse(nullptr, 0, true);
        end_dir_response();
    }
    return FUJI_ERROR::NONE;
}

void NetworkProtocolHTTP::end_dir_response(bool renew)
{
    if (!dirReading)
        return;
    dirReading = false;

    // Release parser resources (keep directory entries)
    webDAV.end_parser();

    if (client != nullptr)
    {
#ifdef ESP_PLATFORM
        if (!client->is_transaction_done())
            client->cancel();
#endif
        if (renew)
        {
            delete client;
            client = new HTTP_CLIENT_CLASS();
            client->begin(opened_url->url);
        }
    }
}

fujiError_t NetworkProtocolHTTP::mount(PeoplesUrlParser *url)
{
#ifdef VERBOSE_PROTOCOL
    Debug_printf("NetworkProtocolHTTP::mount(%s)\r\n", url->url.c_str());
#endif

    // fix scheme because esp-idf hates uppercase for some #()$@ reason.
    if (url->scheme == "HTTP")
    {
        url->scheme = "http";
        url->rebuildUrl();
    }
    else if (url->scheme == "HTTPS")
    {
        url->scheme = "https";
        url->rebuildUrl();
    }

    if (client)
        delete client;

    client = new HTTP_CLIENT_CLASS();

    // fileSize = 65535;

    if (streamMode == ACCESS_MODE::DIRECTORY)
    {
        util_replaceAll(url->path, "*.*", "");
        url->rebuildUrl();
    }

    if (streamMode == ACCESS_MODE::READ || streamMode == ACCESS_MODE::WRITE)
    {
        // We are opening a file, URL encode the path.
        std::string encoded = mstr::urlEncode(url->path);
        url->path = encoded;
        url->rebuildUrl();
    }

    return client->begin(url->url) ? FUJI_ERROR::NONE : FUJI_ERROR::UNSPECIFIED;
}

fujiError_t NetworkProtocolHTTP::umount()
{
#ifdef VERBOSE_PROTOCOL
    Debug_printf("NetworkProtocolHTTP::umount()\r\n");
#endif

    if (client == nullptr)
        return FUJI_ERROR::NONE;

    delete client;
    client = nullptr;

    return FUJI_ERROR::NONE;
}

void NetworkProtocolHTTP::fserror_to_error()
{
    switch (resultCode)
    {
    case 901: // Fake HTTP status code indicating connection error
        error = NDEV_STATUS::NOT_CONNECTED;
        break;
    case 200:
    case 201:
    case 202:
    case 203:
    case 204:
    case 205:
    case 206:
    case 207:
    case 208:
    case 226:
        error = NDEV_STATUS::SUCCESS;
        break;
    case 401: // Unauthorized
    case 402:
    case 403: // Forbidden
    case 407:
        error = NDEV_STATUS::INVALID_USERNAME_OR_PASSWORD;
        break;
    case 404:
    case 410:
        error = NDEV_STATUS::FILE_NOT_FOUND;
        break;
    case 405:
        error = NDEV_STATUS::NOT_IMPLEMENTED;
        break;
    case 408:
        error = NDEV_STATUS::GENERAL_TIMEOUT;
        break;
    case 423:
    case 451:
        error = NDEV_STATUS::ACCESS_DENIED;
        break;
    case 400: // Bad request
    case 406: // not acceptible
    case 409:
    case 411:
    case 412:
    case 413:
    case 414:
    case 415:
    case 416:
    case 417:
    case 418:
    case 421:
    case 422:
    case 424:
    case 425:
    case 426:
    case 428:
    case 429:
    case 431:
        error = NDEV_STATUS::CLIENT_GENERAL;
        break;
    case 500:
    case 501:
    case 502:
    case 503:
    case 504:
    case 505:
    case 506:
    case 507:
    case 508:
    case 510:
    case 511:
        error = NDEV_STATUS::SERVER_GENERAL;
        break;
    default:
        error = NDEV_STATUS::GENERAL;
        break;
    }
}

fujiError_t NetworkProtocolHTTP::status_file(NetworkStatus *status)
{
    // if (fromInterrupt == false)
    //     Debug_printf("Channel mode is %u\r\n", httpChannelMode);

    if (client == nullptr) {
        status->rxBytesWaiting = 0;
        status->connected = 0;
        status->error = NDEV_STATUS::GENERAL;
        return FUJI_ERROR::UNSPECIFIED;
    }

    switch (httpChannelMode)
    {
    case DATA:
    {
        if (!fromInterrupt && resultCode == 0 && !is_put_unfinished())
        {
#ifdef VERBOSE_PROTOCOL
            Debug_printf("calling http_transaction\r\n");
#endif
            http_transaction();
        }
        // with what the protocol adapter has read and the C64 has not
        auto available = client->available() + receiveBuffer->size();
        status->rxBytesWaiting = available > 65535 ? 65535 : available;
        status->connected = client->is_transaction_done() ? 0 : 1;

        if (available == 0 && client->is_transaction_done() && error == NDEV_STATUS::SUCCESS)
            status->error = NDEV_STATUS::END_OF_FILE;
        else
            status->error = error;
        // Debug_printf("NetworkProtocolHTTP::status_file DATA, available: %d, s.rxBW: %d, s.conn: %d, s.err: %d\r\n", available, status->rxBytesWaiting, status->connected, status->error);
        return FUJI_ERROR::NONE;
    }
    case SET_HEADERS:
    case COLLECT_HEADERS:
    case SEND_POST_DATA:
        status->rxBytesWaiting = status->connected = 0;
        status->error = NDEV_STATUS::SUCCESS;
        // Debug_printf("NetworkProtocolHTTP::status_file SH/CH/SPD, s.rxBW: %d, s.conn: %d, s.err: %d\r\n", status->rxBytesWaiting, status->connected, status->error);
        return FUJI_ERROR::NONE;
    case GET_HEADERS:
        if (resultCode == 0 && !is_put_unfinished())
            http_transaction();
        status->rxBytesWaiting = receiveBuffer->size() + (returned_header_cursor < returned_headers.size() ? returned_headers[returned_header_cursor].size() : 0);
        status->connected = 0; // so that we always ask in this mode.
        status->error = status->rxBytesWaiting == 0 && error == NDEV_STATUS::SUCCESS ? NDEV_STATUS::END_OF_FILE : error;
        // Debug_printf("NetworkProtocolHTTP::status_file GH, s.rxBW: %d, s.conn: %d, s.err: %d\r\n", status->rxBytesWaiting, status->connected, status->error);
        return FUJI_ERROR::NONE;
    default:
        Debug_printf("ERROR: Unknown httpChannelMode: %d\r\n", httpChannelMode);
        return FUJI_ERROR::UNSPECIFIED;
    }
}

bool NetworkProtocolHTTP::is_put_unfinished()
{
    // A body written in DATA mode ends when the channel is closed. The one written
    // in SEND_POST_DATA mode ends when the channel is set back to DATA.
    return (httpOpenMode == PUT || (httpMethod_t)streamMode == HTTP_METHOD::PUT_H) && (postData.empty() || putBodyInDataMode);
}

fujiError_t NetworkProtocolHTTP::read(unsigned short len)
{
    if (httpChannelMode != GET_HEADERS)
        return NetworkProtocolFS::read(len);

    // Only the body is translated, not the CR at the end of a header
    netProtoTranslation_t mode = translation_mode;
    translation_mode = NETPROTO_TRANS::NONE;
    fujiError_t err = NetworkProtocolFS::read(len);
    translation_mode = mode;
    return err;
}

fujiError_t NetworkProtocolHTTP::read_file_handle(uint8_t *buf, unsigned short len)
{
#ifdef VERBOSE_PROTOCOL
    Debug_printf("NetworkProtocolHTTP::read_file_handle(%p,%u)\r\n", buf, len);
#endif
    switch (httpChannelMode)
    {
    case DATA:
        return read_file_handle_data(buf, len);
    case COLLECT_HEADERS:
    case SET_HEADERS:
    case SEND_POST_DATA:
        error = NDEV_STATUS::WRITE_ONLY;
        return FUJI_ERROR::UNSPECIFIED;
    case GET_HEADERS:
        return read_file_handle_header(buf, len);
    default:
        return FUJI_ERROR::UNSPECIFIED;
    }
}

fujiError_t NetworkProtocolHTTP::read_file_handle_header(uint8_t *buf, unsigned short len)
{
    if (returned_header_cursor >= returned_headers.size())
    {
        error = NDEV_STATUS::END_OF_FILE;
        return FUJI_ERROR::UNSPECIFIED;
    }

    const std::string &header = returned_headers[returned_header_cursor++];
    if (len > header.size())
        return FUJI_ERROR::UNSPECIFIED;
    memcpy(buf, header.data(), len);
    return FUJI_ERROR::NONE;
}

fujiError_t NetworkProtocolHTTP::read_file_handle_data(uint8_t *buf, unsigned short len)
{
    int actual_len;

#ifdef VERBOSE_PROTOCOL
    Debug_printf("NetworkProtocolHTTP::read_file_handle_data()\r\n");
#endif

    if (resultCode == 0)
        http_transaction();

    actual_len = client->read(buf, len);

    return len == actual_len ? FUJI_ERROR::NONE : FUJI_ERROR::UNSPECIFIED;
}

fujiError_t NetworkProtocolHTTP::read_dir_entry(char *buf, unsigned short len)
{
    fujiError_t err = FUJI_ERROR::NONE;

#ifdef VERBOSE_WEBDAV // once per file
    Debug_printf("NetworkProtocolHTTP::read_dir_entry(%p,%u)\r\n", buf, len);
#endif

    // All were given: they are not needed anymore, get some more
    while (dirReading && dirEntryCursor >= webDAV.entries.size())
    {
        webDAV.entries.clear();
        dirEntryCursor = 0;
        if (read_dir_response() != FUJI_ERROR::NONE)
            return FUJI_ERROR::UNSPECIFIED;
    }

    if (dirEntryCursor < webDAV.entries.size())
    {
        const WebDAV::DAVEntry &entry = webDAV.entries[dirEntryCursor++];

        strlcpy(buf, entry.filename.c_str(), len);
        fileSize = atoi(entry.fileSize.c_str());
        is_directory = entry.isDir;
#ifdef VERBOSE_WEBDAV // once per file
        Debug_printf("Returning: %s, %u, %s\r\n", buf, fileSize, is_directory ? "DIR" : "FILE");
#endif
    }
    else
    {
        // EOF
        error = NDEV_STATUS::END_OF_FILE;
        err = FUJI_ERROR::UNSPECIFIED;
    }

    return err;
}

fujiError_t NetworkProtocolHTTP::close_file_handle()
{
#ifdef VERBOSE_PROTOCOL
    Debug_printf("NetworkProtocolHTTP::close_file_Handle()\r\n");
#endif

    if (client != nullptr)
    {
        if (resultCode == 0 && (httpOpenMode == PUT || (httpMethod_t)streamMode == HTTP_METHOD::PUT_H))
            http_transaction();
        client->close();
        fserror_to_error();
    }

    return error == NDEV_STATUS::SUCCESS ? FUJI_ERROR::NONE : FUJI_ERROR::UNSPECIFIED;
}

fujiError_t NetworkProtocolHTTP::close_dir_handle()
{
#ifdef VERBOSE_PROTOCOL
    Debug_printf("NetworkProtocolHTTP::close_dir_handle()\r\n");
#endif
    end_dir_response(); // it could be closed before the end
    webDAV.clear(); // release directory entries
    return FUJI_ERROR::NONE;
}

fujiError_t NetworkProtocolHTTP::write_file_handle(uint8_t *buf, unsigned short len)
{
#ifdef VERBOSE_PROTOCOL
    Debug_printf("NetworkProtocolHTTP::write_file_handle(%p,%u)\r\n", buf, len);
#endif

    switch (httpChannelMode)
    {
    case DATA:
        return write_file_handle_data(buf, len);
    case COLLECT_HEADERS:
        return write_file_handle_get_header(buf, len);
    case SET_HEADERS:
        return write_file_handle_set_header(buf, len);
    case SEND_POST_DATA:
        return write_file_handle_send_post_data(buf, len);
    case GET_HEADERS:
        error = NDEV_STATUS::READ_ONLY;
        return FUJI_ERROR::UNSPECIFIED;
    default:
        return FUJI_ERROR::UNSPECIFIED;
    }
}

fujiError_t NetworkProtocolHTTP::write_file_handle_get_header(uint8_t *buf, unsigned short len)
{
    if (httpOpenMode != GET)
    {
        error = NDEV_STATUS::NOT_IMPLEMENTED;
        return FUJI_ERROR::UNSPECIFIED;
    }

    if (len > 0) {
        unsigned char lastChar = buf[len - 1];
        if (lastChar == 0x9B || lastChar == '\r' || lastChar == '\n') {
            len--;
        }
    }
    std::string requestedHeader(reinterpret_cast<const char*>(buf), len);

#ifdef VERBOSE_PROTOCOL
    Debug_printf("collect_headers[%lu,%u] = \"%s\"\r\n", (unsigned long)collect_headers.size(), len, requestedHeader.c_str());
#endif

    // Add result to header vector.
    collect_headers.push_back(std::move(requestedHeader)); // Use std::move to avoid copying the string
    return FUJI_ERROR::NONE;
}

fujiError_t NetworkProtocolHTTP::write_file_handle_set_header(uint8_t *buf, unsigned short len)
{
    std::string incomingHeader = std::string((char *)buf, len);
    size_t pos = incomingHeader.find('\x9b');

    // Erase ATASCII EOL if present
    if (pos != std::string::npos)
        incomingHeader.erase(pos);

    // Find delimiter
    pos = incomingHeader.find(":");

    if (pos == std::string::npos)
        return FUJI_ERROR::UNSPECIFIED;

    std::string key(incomingHeader.substr(0, pos));
    std::string val(incomingHeader.substr(pos + 1));
    util_string_trim(key);
    util_string_trim(val);

#ifdef VERBOSE_PROTOCOL
    Debug_printf("NetworkProtocolHTTP::write_file_set_header(%s,%s)\r\n", key.c_str(), val.c_str());
#endif

    client->set_header(key.c_str(), val.c_str());
    return FUJI_ERROR::NONE;
}

fujiError_t NetworkProtocolHTTP::write_file_handle_send_post_data(uint8_t *buf, unsigned short len)
{
    if (httpOpenMode != POST)
    {
        error = NDEV_STATUS::INVALID_COMMAND;
        return FUJI_ERROR::UNSPECIFIED;
    }

    postData += std::string((char *)buf, len);
    return FUJI_ERROR::NONE;
}

fujiError_t NetworkProtocolHTTP::write_file_handle_data(uint8_t *buf, unsigned short len)
{
    if (httpOpenMode == PUT || (httpMethod_t)streamMode == HTTP_METHOD::PUT_H)
    {
        postData += std::string((char *)buf, len);
        putBodyInDataMode = true;
        return FUJI_ERROR::NONE; // come back here later.
    }

    error = NDEV_STATUS::INVALID_COMMAND;
    return FUJI_ERROR::UNSPECIFIED;
}

fujiError_t NetworkProtocolHTTP::stat()
{
    fujiError_t ret = FUJI_ERROR::NONE;
    return ret; // short circuit it for now.

#ifdef VERBOSE_PROTOCOL
    Debug_printf("NetworkProtocolHTTP::stat(%s)\r\n", opened_url->url.c_str());
#endif

    if (streamMode != ACCESS_MODE::READ) // only for READ FILE
        return FUJI_ERROR::NONE;   // We don't care.

    // Since we know client is active, we need to destroy it.
    delete client;

    // Temporarily use client to do the HEAD request
    client = new HTTP_CLIENT_CLASS();
    client->begin(opened_url->url);
    resultCode = client->HEAD();
    fserror_to_error();

    if ((resultCode == 0) || (resultCode > 399))
        ret = FUJI_ERROR::UNSPECIFIED;
    else
    {
        // We got valid data, set filesize, then close and dispose of client.
        fileSize = client->available();

        client->close();
        delete client;

        // Recreate it for the rest of resolve()
        client = new HTTP_CLIENT_CLASS();
        ret = client->begin(opened_url->url) ? FUJI_ERROR::NONE : FUJI_ERROR::UNSPECIFIED;
        resultCode = 0; // so GET will actually happen.
    }

    return ret;
}

void NetworkProtocolHTTP::http_transaction()
{
    if ((streamMode != ACCESS_MODE::READ) && (streamMode != ACCESS_MODE::WRITE) && !collect_headers.empty())
    {
        client->create_empty_stored_headers(collect_headers);
    }

    // The C64 can stop to read for as long as it wants
#ifdef ESP_PLATFORM
    client->wait_for_consumer();
#endif

    switch (httpOpenMode)
    {
    case GET:
        resultCode = client->GET();
        break;
    case POST:
        if ((httpMethod_t)streamMode == HTTP_METHOD::PUT_H)
            resultCode = client->PUT(postData.c_str(), postData.size());
        else
            resultCode = client->POST(postData.c_str(), postData.size());
        break;
    case PUT:
        resultCode = client->PUT(postData.c_str(), postData.size());
        break;
    case DELETE:
        resultCode = client->DELETE();
        break;
    }

    // the appropriate headers to be collected should have now been done, so let's put their values into returned_headers
    if ((streamMode != ACCESS_MODE::READ) && (streamMode != ACCESS_MODE::WRITE) && (!collect_headers.empty()))
    {
#ifdef VERBOSE_PROTOCOL
        Debug_printf("setting returned_headers (count =%u)\r\n", client->get_header_count());
#endif

        for (const auto& header_pair : client->get_stored_headers()) {
            std::string header = header_pair.second + "\r"; // where INPUT# ends
            returned_headers.push_back(header);
        }
    }

    fserror_to_error();
    fileSize = bodySize = client->available();
#ifdef VERBOSE_PROTOCOL
    Debug_printf("NetworkProtocolHTTP::http_transaction() done, resultCode=%d, fileSize=%u\r\n", resultCode, fileSize);
#endif
}

fujiError_t NetworkProtocolHTTP::rename(PeoplesUrlParser *url)
{
    if (NetworkProtocolFS::rename(url) != FUJI_ERROR::NONE)
        return FUJI_ERROR::UNSPECIFIED;

    url->path = url->path.substr(0, url->path.find(","));
    url->rebuildUrl();

    mount(url);

    resultCode = client->MOVE(destFilename.c_str(), true);
    fserror_to_error();

    umount();

    return (resultCode <= 0 || resultCode > 399) ? FUJI_ERROR::UNSPECIFIED : FUJI_ERROR::NONE; // -1: no answer
}

fujiError_t NetworkProtocolHTTP::del(PeoplesUrlParser *url)
{
#ifdef VERBOSE_PROTOCOL
    Debug_printf("NetworkProtocolHTTP::del(%s,%s)", url->host.c_str(), url->path.c_str());
#endif
    mount(url);

    resultCode = client->DELETE();
    fserror_to_error();

    umount();

    return (resultCode <= 0 || resultCode > 399) ? FUJI_ERROR::UNSPECIFIED : FUJI_ERROR::NONE; // -1: no answer
}

fujiError_t NetworkProtocolHTTP::mkdir(PeoplesUrlParser *url)
{
#ifdef VERBOSE_PROTOCOL
    Debug_printf("NetworkProtocolHTTP::mkdir(%s,%s)", url->host.c_str(), url->path.c_str());
#endif

    mount(url);

    resultCode = client->MKCOL();
    fserror_to_error();

    umount();

    return (resultCode <= 0 || resultCode > 399) ? FUJI_ERROR::UNSPECIFIED : FUJI_ERROR::NONE; // -1: no answer
}

fujiError_t NetworkProtocolHTTP::rmdir(PeoplesUrlParser *url)
{
    return del(url);
}
