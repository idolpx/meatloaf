#ifndef NETWORKPROTOCOLHTTP_H
#define NETWORKPROTOCOLHTTP_H

#ifndef DISABLE_WEBDAV_CLIENT   // MEATLOAF-GATE
#include <expat.h>
#endif

#include "WebDAV.h"
#include "FS.h"

#ifdef ESP_PLATFORM
#include "fnHttpClient.h"
#define HTTP_CLIENT_CLASS fnHttpClient
#else
#include "mgHttpClient.h"
#define HTTP_CLIENT_CLASS mgHttpClient
#endif

// on Windows/MinGW DELETE is defined already ...
#if defined(_WIN32) && defined(DELETE)
#undef DELETE
#endif


// The access modes when they are used as HTTP methods
typedef enum class HTTP_METHOD : uint8_t {
    GET      = 4,
    DELETE   = 5,
    PUT      = 8,
    DELETE_H = 9,
    GET_H    = 12,
    POST     = 13,
    PUT_H    = 14,
} httpMethod_t;

class NetworkProtocolHTTP : public NetworkProtocolFS
{
public:
    /**
     * @brief ctor
     * @param rx_buf pointer to receive buffer
     * @param tx_buf pointer to transmit buffer
     * @param sp_buf pointer to special buffer
     * @return a NetworkProtocolFS object
     */
    NetworkProtocolHTTP(std::string *rx_buf, std::string *tx_buf, std::string *sp_buf);

    /**
     * dTOR
     */
    virtual ~NetworkProtocolHTTP();

    /**
     * @brief Return a DSTATS byte for a requested COMMAND byte.
     * @param cmd The Command (0x00-0xFF) for which DSTATS is requested.
     * @return a 0x00 = No payload, 0x40 = Payload to Atari, 0x80 = Payload to FujiNet, 0xFF = Command not supported.
     */
    virtual uint8_t special_inquiry(uint8_t cmd);

    /**
     * @brief execute a command that returns no payload
     * @param cmdFrame a pointer to the passed in command frame for aux1/aux2/etc
     * @return error flag. FUJI_ERROR::UNSPECIFIED on error, FUJI_ERROR::NONE on success.
     */
    virtual fujiError_t special_00(cmdFrame_t *cmdFrame);

    /**
     * @brief Read len bytes into rx_buf. Headers are not translated.
     * @param len Number of bytes to read.
     * @return error flag. FUJI_ERROR::NONE if successful, FUJI_ERROR::UNSPECIFIED if error.
     */
    virtual fujiError_t read(unsigned short len);

protected:
    /**
     * @brief open a file handle to fd
     * @return FUJI_ERROR::NONE on success, FUJI_ERROR::UNSPECIFIED on error.
     */
    virtual fujiError_t open_file_handle();

    /**
     * @brief Open directory handle
     * @return FUJI_ERROR::NONE on success, FUJI_ERROR::UNSPECIFIED on error.
     */
    virtual fujiError_t open_dir_handle();

    /**
     * @brief Do mount
     * @param url the url to mount
     * @return FUJI_ERROR::NONE on success, FUJI_ERROR::UNSPECIFIED on error.
     */
    virtual fujiError_t mount(PeoplesUrlParser *url);

    /**
     * @brief Unmount TNFS server specified in mountInfo.
     * @return  FUJI_ERROR::NONE on success, FUJI_ERROR::UNSPECIFIED on error.
     */
    virtual fujiError_t umount();

    /**
     * @brief Translate filesystem error codes to Atari error codes. Sets error in Protocol.
     */
    virtual void fserror_to_error();

    /**
     * @brief Read from file handle
     * @param buf destination buffer
     * @param len the number of bytes requested
     * @return FUJI_ERROR::NONE on success, FUJI_ERROR::UNSPECIFIED on error
     */
    virtual fujiError_t read_file_handle(uint8_t *buf, unsigned short len);

    /**
     * @brief read next directory entry.
     * @param buf the target buffer
     * @param len length of target buffer
     */
    virtual fujiError_t read_dir_entry(char *buf, unsigned short len);

    /**
     * @brief The entries are parsed while the server sends them
     */
    virtual bool is_dir_streamed() { return true; }

    /**
     * @brief close file handle
     * @return FUJI_ERROR::NONE on success, FUJI_ERROR::UNSPECIFIED on error
     */
    virtual fujiError_t close_file_handle();

    /**
     * @brief Close directory handle
     * @return FUJI_ERROR::NONE on success, FUJI_ERROR::UNSPECIFIED on error.
     */
    virtual fujiError_t close_dir_handle();

    /**
     * @brief for len requested, break up into number of required
     *        tnfs_write() blocks.
     * @param len Requested # of bytes.
     * @return FUJI_ERROR::UNSPECIFIED on error, FUJI_ERROR::NONE on success.
     */
    virtual fujiError_t write_file_handle(uint8_t *buf, unsigned short len);

    /**
     * @brief return status from channel
     * @param Pointer to NetworkStatus object to inject new data.
     * @return FUJI_ERROR::NONE on success, FUJI_ERROR::UNSPECIFIED on error.
     */
    virtual fujiError_t status_file(NetworkStatus *status);

    /**
     * @brief get status of file, filling in filesize. mount() must have already been called.
     */
    virtual fujiError_t stat();

    /**
     * @brief Rename file specified by incoming devicespec.
     * @param url pointer to PeoplesUrlParser pointing to file/dest to rename
     * @return FUJI_ERROR::UNSPECIFIED on error, FUJI_ERROR::NONE on success
     */
    virtual fujiError_t rename(PeoplesUrlParser *url);

    /**
     * @brief Delete file specified by incoming devicespec.
     * @param url pointer to PeoplesUrlParser pointing to file to delete
     * @return FUJI_ERROR::UNSPECIFIED on error, FUJI_ERROR::NONE on success
     */
    virtual fujiError_t del(PeoplesUrlParser *url);

    /**
     * @brief Make directory specified by incoming devicespec.
     * @param url pointer to PeoplesUrlParser pointing to file to delete
     * @return FUJI_ERROR::UNSPECIFIED on error, FUJI_ERROR::NONE on success
     */
    virtual fujiError_t mkdir(PeoplesUrlParser *url);

    /**
     * @brief Remove directory specified by incoming devicespec.
     * @param url pointer to PeoplesUrlParser pointing to file to delete
     * @return FUJI_ERROR::UNSPECIFIED on error, FUJI_ERROR::NONE on success
     */
    virtual fujiError_t rmdir(PeoplesUrlParser *url);

private:
    /**
     * The HTTP Open Mode, ultimately used in http_transaction()
     */
    typedef enum _httpOpenMode
    {
        GET,
        POST,
        PUT,
        DELETE
    } HTTPOpenMode;

    HTTPOpenMode httpOpenMode = HTTPOpenMode::GET;

    /**
     * The HTTP channel mode, used to distinguish between headers and data
     */
    typedef enum _httpChannelMode
    {
        DATA,
        COLLECT_HEADERS,
        GET_HEADERS,
        SET_HEADERS,
        SEND_POST_DATA
    } HTTPChannelMode;

    HTTPChannelMode httpChannelMode;

    /**
     * The fnHTTPClient object used by the adaptor for HTTP calls
     */
    HTTP_CLIENT_CLASS *client = nullptr;

    /**
     * result code returned by an HTTP verb
     */
    int resultCode = 0;

    /**
     * Headers the client wants us to collect information on if they are seen.
     * The contract is to only collect headers the client is interested in, which they register for before making the request.
     */
    // char *collect_headers[32];
    std::vector<std::string> collect_headers;

    /**
     * Collected headers count
     */
    // size_t collect_headers_count = 0;

    /**
     * Returned headers
     */
    std::vector<std::string> returned_headers;

    /**
     * Returned header cursor
     */
    size_t returned_header_cursor = 0;

    /**
     * Body size (fileSize is reset with this when DATA is engaged)
     */
    int bodySize = 0;

    /**
     * POST or PUT Data to send.
     */
    std::string postData;

    /**
     * Was the PUT data written in DATA mode?
     */
    bool putBodyInDataMode = false;

    /**
     * @brief Can there be more data for the PUT to send?
     */
    bool is_put_unfinished();

    /**
     * WebDAV handler
     */
    WebDAV webDAV;

    /**
     * Current Directory entry cursor
     */
    size_t dirEntryCursor = 0;

    /**
     * Is there more of the PROPFIND response to read?
     */
    bool dirReading = false;

    /**
     * @brief read and parse some more of the PROPFIND response
     * @return FUJI_ERROR::NONE on success, FUJI_ERROR::UNSPECIFIED on error (in error)
     */
    fujiError_t read_dir_response();

    /**
     * @brief stop reading the PROPFIND response, at its end or before
     * @param renew get ready for another request
     */
    void end_dir_response(bool renew = true);

    /**
     * Do HTTP transaction
     */
    void http_transaction();

    /**
     * @brief Set Channel mode (DATA, HEADERS, etc.)
     * @param cmdFrame the passed in command frame.
     */
    fujiError_t special_set_channel_mode(cmdFrame_t *cmdFrame);

    /**
     * @brief header mode - retrieve requested headers previously collected.
     * @param buf The target buffer
     * @param len The target buffer length
     * @return FUJI_ERROR::UNSPECIFIED on error, FUJI_ERROR::NONE on success
     */
    fujiError_t read_file_handle_header(uint8_t *buf, unsigned short len);

    /**
     * @brief data mode - read 
     * @param buf The target buffer
     * @param len The target buffer length
     * @return FUJI_ERROR::UNSPECIFIED on error, FUJI_ERROR::NONE on success
     */
    fujiError_t read_file_handle_data(uint8_t *buf, unsigned short len);

    /**
     * @brief header mode - write requested headers to pass into collect_headers.
     * @param buf The source buffer
     * @param len The source buffer length
     * @return FUJI_ERROR::UNSPECIFIED on error, FUJI_ERROR::NONE on success
     */
    fujiError_t write_file_handle_get_header(uint8_t *buf, unsigned short len);

    /**
     * @brief header mode - write specified header to server
     * @param buf The source buffer
     * @param len The source buffer length
     * @return FUJI_ERROR::UNSPECIFIED on error, FUJI_ERROR::NONE on success
     */
    fujiError_t write_file_handle_set_header(uint8_t *buf, unsigned short len);

    /**
     * @brief post mode - write specified post data to server
     * @param buf The source buffer
     * @param len The source buffer length
     * @return FUJI_ERROR::UNSPECIFIED on error, FUJI_ERROR::NONE on success
     */
    fujiError_t write_file_handle_send_post_data(uint8_t *buf, unsigned short len);

    /**
     * @brief data mode - write requested headers to pass into PUT
     * @param buf The source buffer
     * @param len The source buffer length
     * @return FUJI_ERROR::UNSPECIFIED on error, FUJI_ERROR::NONE on success
     */
    fujiError_t write_file_handle_data(uint8_t *buf, unsigned short len);

    /**
     * @brief Parse directory retrieved from PROPFIND
     * @param buf the source buffer
     * @param len the buffer length
     * @return FUJI_ERROR::UNSPECIFIED on error, FUJI_ERROR::NONE on success.
     */
    bool parseDir(char *buf, unsigned short len);
};

// moved to WebDAV.cpp
//
// /**
//      * @brief Template to wrap Start call.
//      * @param data pointer to parent class
//      * @param El the current element being parsed
//      * @param attr the array of attributes attached to element
//      */
// template <class T>
// void Start(void *data, const XML_Char *El, const XML_Char **attr)
// {
//     T *handler = static_cast<T *>(data);
//     handler->Start(El, attr);
// }

// /**
//  * @brief Template to wrap End call
//  * @param data pointer to parent class.
//  * @param El the current element being parsed.
//  **/
// template <class T>
// void End(void *data, const XML_Char *El)
// {
//     T *handler = static_cast<T *>(data);
//     handler->End(El);
// }

// /**
//  * @brief template to wrap character data.
//  * @param data pointer to parent class
//  * @param s pointer to the character data
//  * @param len length of character data at pointer
//  **/
// template <class T>
// void Char(void *data, const XML_Char *s, int len)
// {
//     T *handler = static_cast<T *>(data);
//     handler->Char(s, len);
// }

#endif /* NETWORKPROTOCOLHTTP_H */