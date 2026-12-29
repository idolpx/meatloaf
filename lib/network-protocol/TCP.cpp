/**
 * NetworkProtocolTCP
 * 
 * TCP Protocol Adapter Implementation
 */

#include "TCP.h"

#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <string.h>
#include "compat_inet.h"

#include "../../include/debug.h"

#include "status_error_codes.h"

#include <vector>

/**
 * @brief ctor
 * @param rx_buf pointer to receive buffer
 * @param tx_buf pointer to transmit buffer
 * @param sp_buf pointer to special buffer
 * @return a NetworkProtocolTCP object
 */
NetworkProtocolTCP::NetworkProtocolTCP(std::string *rx_buf, std::string *tx_buf, std::string *sp_buf)
    : NetworkProtocol(rx_buf, tx_buf, sp_buf)
{
    Debug_printf("NetworkProtocolTCP::ctor\r\n");
    server = nullptr;
}

/**
 * dtor
 */
NetworkProtocolTCP::~NetworkProtocolTCP()
{
    Debug_printf("NetworkProtocolTCP::dtor\r\n");

    if (server != nullptr)
    {
        delete server;
        server = nullptr;
    }
}

/**
 * @brief Open connection to the protocol using URL
 * @param urlParser The URL object passed in to open.
 * @param access The access mode (aux1).
 * @param translation The translation mode (aux2).
 */
fujiError_t NetworkProtocolTCP::open(PeoplesUrlParser *urlParser, fileAccessMode_t access, netProtoTranslation_t translation)
{
    fujiError_t ret = FUJI_ERROR::UNSPECIFIED; // assume error until proven ok

    Debug_printf("NetworkProtocolTCP::open(%s:%s)\r\n", urlParser->host.c_str(), urlParser->port.c_str());

    if (urlParser->host.empty())
    {
        // Open server on port, otherwise, treat as empty socket.
        if (!urlParser->port.empty())
            ret = open_server(urlParser->getPort());
        else
        {
            Debug_printf("Empty socket enabled.\r\n");
            ret = FUJI_ERROR::NONE; // No error.
        }
    }
    else
    {
        if (urlParser->port.empty())
            urlParser->port = "23";

        // open client connection
        ret = open_client(urlParser->host, urlParser->getPort());
    }

    // call base class
    NetworkProtocol::open(urlParser, access, translation);

    return ret;
}

/**
 * @brief Close connection to the protocol.
 */
fujiError_t NetworkProtocolTCP::close()
{
    Debug_printf("NetworkProtocolTCP::close()\r\n");

    NetworkProtocol::close();

    if (client.connected())
    {
        Debug_printf("Closing client socket.\r\n");
        client.stop();
    }

    if (server != nullptr)
    {
        Debug_printf("Closing server socket.\r\n");
        server->stop();
    }

    return FUJI_ERROR::NONE;
}

/**
 * @brief Read len bytes into rx_buf, If protocol times out, the buffer should be null padded to length.
 * @param len number of bytes to read.
 * @return error flag. FUJI_ERROR::NONE if successful, FUJI_ERROR::UNSPECIFIED if error.
 */
fujiError_t NetworkProtocolTCP::read(unsigned short len)
{
    int actual_len = 0;
    std::vector<uint8_t> newData = std::vector<uint8_t>(len);

    Debug_printf("NetworkProtocolTCP::read(%u)\r\n", len);

    if (receiveBuffer->length() == 0)
    {
        // Check for client connection. Bytes that available() already took
        // from the socket are still readable after the peer has closed.
        if (!client_connected() && client_available() == 0)
        {
            error = NDEV_STATUS::NOT_CONNECTED;
            return FUJI_ERROR::UNSPECIFIED; // error
        }

        // Do the read from client socket.
        actual_len = client_read(newData.data(), len);

        if (actual_len <= 0) // Nothing arrived.
        {
            error = client_connected() ? NDEV_STATUS::SOCKET_TIMEOUT : NDEV_STATUS::NOT_CONNECTED;
            return FUJI_ERROR::UNSPECIFIED;
        }

        // Add new data to buffer. A short read is whatever has arrived so far.
        receiveBuffer->insert(receiveBuffer->end(), newData.begin(), newData.begin() + actual_len);

        // Translate the new data, once.
        return NetworkProtocol::read(actual_len);
    }

    // What is already in the buffer has been translated.
    error = NDEV_STATUS::SUCCESS;
    return FUJI_ERROR::NONE;
}

/**
 * @brief Write len bytes from tx_buf to protocol.
 * @param len The # of bytes to transmit, len should not be larger than buffer.
 * @return Number of bytes written.
 */
fujiError_t NetworkProtocolTCP::write(unsigned short len)
{
    int actual_len = 0;

    Debug_printf("NetworkProtocolTCP::write(%u)\r\n", len);

    // Check for client connection
    if (!client_connected())
    {
        transmitBuffer->clear();
        error = NDEV_STATUS::NOT_CONNECTED;
        return FUJI_ERROR::UNSPECIFIED; // error
    }

    // Call base class to do translation.
    len = translate_transmit_buffer();

    // Do the write to client socket.
    actual_len = client_write((uint8_t *)transmitBuffer->data(), len);

    // Sent or not, the next write must not send it again.
    transmitBuffer->clear();

    if (actual_len != len) // write was short.
    {
        Debug_printf("Short send. We sent %u bytes, but asked to send %u bytes.\r\n", actual_len, len);
        // The client stops itself on a send error, so a dead one was reset, not stalled.
        error = client_connected() ? NDEV_STATUS::SOCKET_TIMEOUT : NDEV_STATUS::CONNECTION_RESET;
        return FUJI_ERROR::UNSPECIFIED;
    }

    // Return success
    error = NDEV_STATUS::SUCCESS;

    return FUJI_ERROR::NONE;
}

/**
 * @brief Return protocol status information in provided NetworkStatus object.
 * @param status a pointer to a NetworkStatus object to receive status information
 * @return error flag. FUJI_ERROR::NONE if successful, FUJI_ERROR::UNSPECIFIED if error.
 */
fujiError_t NetworkProtocolTCP::status(NetworkStatus *status)
{
    if (connectionIsServer == true)
        status_server(status);
    else
        status_client(status);

    NetworkProtocol::status(status);

    return FUJI_ERROR::NONE;
}

void NetworkProtocolTCP::status_client(NetworkStatus *status)
{
    status->rxBytesWaiting = (client_available() > 65535) ? 65535 : client_available();
    status->connected = client_connected();
    status->error = client_connected() ? error : NDEV_STATUS::END_OF_FILE;
}

bool NetworkProtocolTCP::client_connected()
{
    return client.connected();
}

size_t NetworkProtocolTCP::client_available()
{
    return client.available();
}

int NetworkProtocolTCP::client_read(uint8_t *buf, size_t size)
{
    return client.read(buf, size);
}

size_t NetworkProtocolTCP::client_write(const uint8_t *buf, size_t size)
{
    return client.write(buf, size);
}

void NetworkProtocolTCP::status_server(NetworkStatus *status)
{
    if (client.connected())
        status_client(status);
    else
    {
        status->connected = server->hasClient();
        status->error = error;
    }
}

/**
 * @brief Return a DSTATS byte for a requested COMMAND byte.
 * @param cmd The Command (0x00-0xFF) for which DSTATS is requested.
 * @return a 0x00 = No payload, 0x40 = Payload to Atari, 0x80 = Payload to FujiNet, 0xFF = Command not supported.
 */
uint8_t NetworkProtocolTCP::special_inquiry(uint8_t cmd)
{
    Debug_printf("NetworkProtocolTCP::special_inquiry(%02x)\r\n", cmd);

    switch (cmd)
    {
    case 'A':
        return 0x00;
    case 'c':
        return 0x00;
    }

    return 0xFF;
}

/**
 * @brief execute a command that returns no payload
 * @param cmdFrame a pointer to the passed in command frame for aux1/aux2/etc
 * @return error flag. FUJI_ERROR::UNSPECIFIED on error, FUJI_ERROR::NONE on success.
 */
fujiError_t NetworkProtocolTCP::special_00(cmdFrame_t *cmdFrame)
{
    Debug_printf("NetworkProtocolTCP::special_00(%c)\n",cmdFrame->comnd);

    switch (cmdFrame->comnd)
    {
    case 'A':
        return special_accept_connection();
        break;
    case 'c':
        Debug_printf("CLOSING CLIENT CONNECTION!!!\n");
        return special_close_client_connection();
        break;
    }
    return FUJI_ERROR::UNSPECIFIED; // error
}

/**
 * @brief execute a command that returns a payload to the atari.
 * @param sp_buf a pointer to the special buffer
 * @param len Length of data to request from protocol. Should not be larger than buffer.
 * @return error flag. FUJI_ERROR::UNSPECIFIED on error, FUJI_ERROR::NONE on success.
 */
fujiError_t NetworkProtocolTCP::special_40(uint8_t *sp_buf, unsigned short len, cmdFrame_t *cmdFrame)
{
    return FUJI_ERROR::NONE;
}

/**
 * @brief execute a command that sends a payload to fujinet (most common, XIO)
 * @param sp_buf, a pointer to the special buffer, usually a EOL terminated devicespec.
 * @param len length of the special buffer, typically SPECIAL_BUFFER_SIZE
 */
fujiError_t NetworkProtocolTCP::special_80(uint8_t *sp_buf, unsigned short len, cmdFrame_t *cmdFrame)
{
    return FUJI_ERROR::NONE;
}

/**
 * Open a server (listening) connection.
 * @param port bind to port #
 * @return error flag. FUJI_ERROR::UNSPECIFIED on error, FUJI_ERROR::NONE on success.
 */
fujiError_t NetworkProtocolTCP::open_server(unsigned short port)
{
    Debug_printf("Binding to port %d\r\n", port);

    if (port == 0) // not a port number
    {
        error = NDEV_STATUS::INVALID_DEVICESPEC;
        return FUJI_ERROR::UNSPECIFIED;
    }

    server = new fnTcpServer(port);
    int res = server->begin(port);
    connectionIsServer = true;      // set even if we're in error
    if (res == 0)
    {
        Debug_printf("errno = %u\r\n", errno);
        errno_to_error();
        return FUJI_ERROR::UNSPECIFIED;
    }

    return FUJI_ERROR::NONE;
}

/**
 * Open a client connection to host and port.
 * @param hostname The hostname to connect to.
 * @param port the port number to connect to.
 * @return error flag. FUJI_ERROR::UNSPECIFIED on error, FUJI_ERROR::NONE on success.
 */
fujiError_t NetworkProtocolTCP::open_client(std::string hostname, unsigned short port)
{
    int res = 0;

    connectionIsServer = false;

    Debug_printf("Connecting to host %s port %d\r\n", hostname.c_str(), port);

#ifdef ESP_PLATFORM
    res = client.connect(hostname.c_str(), port);
#else
    res = client.connect(hostname.c_str(), port, 5000); // TODO constant for connect timeout
#endif

    if (res == 0)
    {
        errno_to_error();
        return FUJI_ERROR::UNSPECIFIED; // Error.
    }

    client.setNoDelay(true); // Send small writes at once.
    return FUJI_ERROR::NONE; // We're connected.
}

/**
 * Special: Accept a server connection, transfer to client socket.
 */
fujiError_t NetworkProtocolTCP::special_accept_connection()
{
    if (server == nullptr)
    {
        Debug_printf("Attempted accept connection on NULL server socket. Aborting.\r\n");
        error = NDEV_STATUS::SERVER_NOT_RUNNING;
        return FUJI_ERROR::UNSPECIFIED; // Error
    }

    if (client.connected())
    {
        Debug_printf("Attempted accept connection with a client connected.\r\n");
        error = NDEV_STATUS::CONNECTION_ALREADY_IN_PROGRESS;
        return FUJI_ERROR::UNSPECIFIED; // Error
    }

    if (server->hasClient())
    {
        in_addr_t remoteIP;
        uint16_t remotePort;
        char *remoteIPString;

        client = server->client();

        if (client.connected())
        {
            remoteIP = client.remoteIP();
            remotePort = client.remotePort();
            remoteIPString = compat_inet_ntoa(remoteIP);
            Debug_printf("Accepted connection from %s:%u\r\n", remoteIPString, remotePort);
            error = NDEV_STATUS::SUCCESS;
            return FUJI_ERROR::NONE;
        }
        else
        {
            error = NDEV_STATUS::CONNECTION_RESET;
            Debug_printf("Client immediately disconnected.\r\n");
            return FUJI_ERROR::UNSPECIFIED;
        }
    }

    // Otherwise, we are calling accept on a connection that isn't available.
    error = NDEV_STATUS::NO_CONNECTION_WAITING;
    return FUJI_ERROR::UNSPECIFIED;
}

/**
 * Special: Accept a server connection, transfer to client socket.
 */
fujiError_t NetworkProtocolTCP::special_close_client_connection()
{
    in_addr_t remoteIP;
    uint16_t remotePort;
    char *remoteIPString;

    if (server == nullptr)
    {
        Debug_printf("Attempted close client connection on NULL server socket. Aborting.\r\n");
        error = NDEV_STATUS::SERVER_NOT_RUNNING;
        return FUJI_ERROR::UNSPECIFIED; // Error
    }

    if (!client.connected())
    {
        Debug_printf("Attempted close client with no client connected.\r\n");
        error = NDEV_STATUS::NOT_CONNECTED;
        return FUJI_ERROR::NONE;
    }

    remoteIP = client.remoteIP();
    remotePort = client.remotePort();
    remoteIPString = compat_inet_ntoa(remoteIP);

    Debug_printf("Disconnecting client %s:%u\r\n", remoteIPString, remotePort);

    // Clear all buffers.
    receiveBuffer->clear();
    transmitBuffer->clear();
    specialBuffer->clear();

    client.stop();

    return FUJI_ERROR::NONE;
}
