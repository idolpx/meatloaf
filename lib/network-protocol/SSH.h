/**
 * SSH Protocol Adapter
 */

#ifndef NETWORKPROTOCOL_SSH
#define NETWORKPROTOCOL_SSH

#ifdef ESP_PLATFORM
#include <lwip/sockets.h>
#endif

#include <string>

#include "Protocol.h"

#include "fnTcpClient.h"
#include <libssh/libssh.h>
#ifdef ESP_PLATFORM
// apc: this is libssh private header!
#include <libssh/session.h>
#endif

// using namespace std;

class NetworkProtocolSSH : public NetworkProtocol
{

public:
    /**
     * ctor
     */
    NetworkProtocolSSH(std::string *rx_buf, std::string *tx_buf, std::string *sp_buf);

    /**
     * dtor
     */
    virtual ~NetworkProtocolSSH();

    /**
     * @brief Open connection to the protocol using URL
     * @param urlParser The URL object passed in to open.
     * @param access The access mode (aux1).
     * @param translation The translation mode (aux2).
     */
    virtual fujiError_t open(PeoplesUrlParser *urlParser, fileAccessMode_t access, netProtoTranslation_t translation);

    /**
     * @brief Close connection to the protocol.
     */
    virtual fujiError_t close();

    /**
     * @brief Read len bytes into rx_buf, If protocol times out, the buffer should be null padded to length.
     * @param len Number of bytes to read.
     * @return error flag. FUJI_ERROR::NONE if successful, FUJI_ERROR::UNSPECIFIED if error.
     */
    virtual fujiError_t read(unsigned short len);

    /**
     * @brief Write len bytes from tx_buf to protocol.
     * @param len The # of bytes to transmit, len should not be larger than buffer.
     * @return error flag. FUJI_ERROR::NONE if successful, FUJI_ERROR::UNSPECIFIED if error.
     */
    virtual fujiError_t write(unsigned short len);

    /**
     * @brief Return protocol status information in provided NetworkStatus object.
     * @param status a pointer to a NetworkStatus object to receive status information
     * @return error flag. FUJI_ERROR::NONE if successful, FUJI_ERROR::UNSPECIFIED if error.
     */
    virtual fujiError_t status(NetworkStatus *status);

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
     * @brief execute a command that returns a payload to the atari.
     * @param sp_buf a pointer to the special buffer
     * @param len Length of data to request from protocol. Should not be larger than buffer.
     * @return error flag. FUJI_ERROR::UNSPECIFIED on error, FUJI_ERROR::NONE on success.
     */
    virtual fujiError_t special_40(uint8_t *sp_buf, unsigned short len, cmdFrame_t *cmdFrame);

    /**
     * @brief execute a command that sends a payload to fujinet (most common, XIO)
     * @param sp_buf, a pointer to the special buffer, usually a EOL terminated devicespec.
     * @param len length of the special buffer, typically SPECIAL_BUFFER_SIZE
     */
    virtual fujiError_t special_80(uint8_t *sp_buf, unsigned short len, cmdFrame_t *cmdFrame);

private:
    /**
     * The libssh session structure
     */
    ssh_session session = nullptr;

    /**
     * The libssh communication channel
     */
    ssh_channel channel = nullptr;

    /**
     * The underlying TCP client
     */
    fnTcpClient client;

    /**
     * Host Key Fingerprint
     */
    unsigned char *fingerprint = nullptr;

    /**
     * User Auth list
     */
    const char *userauthlist = nullptr;

    /**
     * Intermediate RX buffer
     */
    char *rxbuf = nullptr;

    /**
     * Return if bytes available by injecting into RX buffer.
     * @return number of bytes available
     */
    unsigned short available();

    /**
     * Close and free the channel and the session, if there are any.
     */
    void disconnect();
};

#endif /* NETWORKPROTOCOL_SSH */