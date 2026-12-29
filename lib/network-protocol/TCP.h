/**
 * Network Protocol implementation for TCP sockets
 */

#ifndef NETWORKPROTOCOL_TCP
#define NETWORKPROTOCOL_TCP

#include "Protocol.h"

#include "fnTcpClient.h"
#include "fnTcpServer.h"

class NetworkProtocolTCP : public NetworkProtocol
{
public:
    /**
     * ctor
     */
    NetworkProtocolTCP(std::string *rx_buf, std::string *tx_buf, std::string *sp_buf);

    /**
     * dtor
     */
    virtual ~NetworkProtocolTCP();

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

protected:
    /**
     * a fnTcpServer object representing a listening TCP server socket.
     */
    fnTcpServer *server;

    /**
     * a fnTcpClient object representing a client TCP socket.
     */
    fnTcpClient client;


    /**
     * Open a server (listening) connection.
     * @param port bind to port #
     * @return error flag. FUJI_ERROR::UNSPECIFIED on error, FUJI_ERROR::NONE on success.
     */
    fujiError_t open_server(unsigned short port);

    /**
     * Open a client connection to host and port.
     * @param hostname The hostname to connect to.
     * @param port the port number to connect to.
     * @return error flag. FUJI_ERROR::UNSPECIFIED on error, FUJI_ERROR::NONE on success.
     */
    fujiError_t open_client(std::string hostname, unsigned short port);

    /**
     * Special: Accept a server connection, transfer to client socket.
     */
    fujiError_t special_accept_connection();

    /**
     * Special: Close client connection.
     */
    fujiError_t special_close_client_connection();

    /**
     * Return status of client connection
     * @param status pointer to destination NetworkStatus object
     */
    void status_server(NetworkStatus* status);

    /**
     * Return status of server connection
     * @param status pointer to destination NetworkStatus object
     */
    void status_client(NetworkStatus* status);

    // The connected client. TLS overrides these to use its own; none may wait for the peer.
    virtual bool client_connected();
    virtual size_t client_available();
    virtual int client_read(uint8_t *buf, size_t size);
    virtual size_t client_write(const uint8_t *buf, size_t size);
};

#endif /* NETWORKPROTOCOL_TCP */