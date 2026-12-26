// Meatloaf - A Commodore 64/128 multi-device emulator
// https://github.com/idolpx/meatloaf
// Copyright(C) 2020 James Johnston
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

#ifndef TCP_SERVER_H
#define TCP_SERVER_H

#include <string>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define TCP_SERVER_PORT 23 // 3000

class TCPServer 
{
private:
    static int _server_socket;
    static int _client_socket;
    static bool _shutdown;
    static void task(void *pvParameters);
    static void session_task(void *pvParameters);
    static void tx_task(void *pvParameters);
    static void txDrain();

    static TaskHandle_t _htask;
    static TaskHandle_t _session_htask;


public:
    void start();
    void stop();

    static void send(std::string data);
    static void disconnect();

    // Non-blocking check for ESC (0x1B) from the connected client, so a long
    // console command can be cancelled over TCP the way it can over serial.
    //
    // Safe to call from the console executor task, and ONLY from there: while a
    // command runs, session_task() is blocked inside console.execute() and is
    // not reading the socket, so there is no second reader to race. Bytes that
    // are not ESC are discarded -- see console_cancel.h.
    static bool pollCancel();

#ifdef ENABLE_MODEM
    // Non-blocking read of whatever the client has sent, for a console sitting
    // in modem mode. Safe from the task blocked inside console.execute() and
    // ONLY from there -- exactly the same reasoning as pollCancel() above:
    // session_task() is parked in that call and is not reading the socket, so
    // there is no second reader to race.
    static size_t modemRecv(uint8_t *buf, size_t n);
#endif
};

extern TCPServer tcp_server;

#endif