/**
 * Network Protocol implementation for TELNET sockets
 */

#ifndef NETWORKPROTOCOL_TELNET
#define NETWORKPROTOCOL_TELNET

#include "TCP.h"
#include "libtelnet.h"


class NetworkProtocolTELNET : public NetworkProtocolTCP
{
public:
    /**
     * ctor
     */
    NetworkProtocolTELNET(std::string *rx_buf, std::string *tx_buf, std::string *sp_buf);

    /**
     * dtor
     */
    virtual ~NetworkProtocolTELNET();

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
     * Get Receive Buffer
     */
    std::string *getReceiveBuffer() { return receiveBuffer; }

    /**
     * Get Transmit buffer
     */
    std::string *getTransmitBuffer() { return transmitBuffer; }

    /**
     * Flush output transmitBuffer
     */
    void flush(const char* buf, unsigned short size);

    /**
     * Length after RX processing
     */
    int newRxLen;

    char ttype[32]="dumb";
    
private:
    /**
     * libtelnet's state for this connection
     */
    telnet_t *_telnet = nullptr;

    /**
     * Set by flush() when the socket did not take everything
     */
    bool _sendFailed = false;
};

#endif /* NETWORKPROTOCOL_TELNET */