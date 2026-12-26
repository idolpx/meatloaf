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

#if defined(ENABLE_CONSOLE) && defined(ENABLE_CONSOLE_TCP)
#include "tcpsvr.h"

#include <stdio.h>
#include <string.h>
#include <sys/fcntl.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "freertos/stream_buffer.h"
#include "freertos/idf_additions.h"
#include "esp_heap_caps.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "freertos/event_groups.h"
#include "esp_system.h"
#include "esp_log.h"
#include "lwip/err.h"
#include "lwip/sockets.h"
#include "lwip/sys.h"
#include "lwip/netdb.h"
#include "lwip/dns.h"

#include "../../include/debug.h"
#include "string_utils.h"

#include "../console/ESP32Console.h"

#define MESSAGE "Welcome to Meatloaf!\r\n\r\nmeatloaf[/]# "
#define LISTENQ 2

TCPServer tcp_server;
int TCPServer::_server_socket = -1;
int TCPServer::_client_socket = -1;
bool TCPServer::_shutdown = false;
TaskHandle_t TCPServer::_htask = NULL;
TaskHandle_t TCPServer::_session_htask = NULL;

#ifdef ENABLE_MODEM
// A console in modem mode reads the client socket HERE rather than having
// session_task() hand bytes over, because session_task() cannot hand anything
// over: console.execute() runs ON session_task, so while the modem pump loop
// is running that task is parked inside it and never reaches its own recv().
// Anything that fed the pump from there could therefore never run, and the
// session would wedge with no way to type AT+SHELL and no way for the listener
// to accept another client.
//
// Reading the socket from the pump is safe for precisely the reason pollCancel()
// documents: the owning task is blocked in console.execute(), so there is no
// second reader. MSG_DONTWAIT rather than a socket flag change, so the blocking
// recv session_task() returns to afterwards is left exactly as it was.
size_t TCPServer::modemRecv(uint8_t *buf, size_t n)
{
    if (_client_socket <= 0 || buf == nullptr || n == 0)
        return 0;

    int got = recv(_client_socket, buf, n, MSG_DONTWAIT);
    return got > 0 ? (size_t)got : 0;
}
#endif // ENABLE_MODEM

// Console output goes through a queue that tx_task writes to the socket.
//
// The stdout tee calls send() from whichever task prints, while that task holds
// the stream's lock. A socket write needs the lwIP task ("tiT") to finish, and
// the lwIP task prints too. Writing directly therefore deadlocked the whole
// firmware: tiT waited for itself, or for a lock whose owner waited for tiT.
// send() must never wait for the network; output that doesn't fit is dropped.
static StreamBufferHandle_t s_tx_buf = NULL;
static SemaphoreHandle_t s_tx_lock = NULL;
static TaskHandle_t s_tx_htask = NULL;
static volatile bool s_tx_busy = false;

void TCPServer::tx_task(void *pvParameters)
{
    static char buf[512];
    while (true)
    {
        size_t n = xStreamBufferReceive(s_tx_buf, buf, sizeof(buf), portMAX_DELAY);
        s_tx_busy = true;
        for (size_t done = 0; done < n && _client_socket > 0; )
        {
            int w = write(_client_socket, buf + done, n - done);
            if (w <= 0)
                break;
            done += w;
        }
        s_tx_busy = false;
    }
}

// Give queued output up to 500 ms to leave before the socket is closed.
void TCPServer::txDrain()
{
    for (int i = 0; i < 50 && s_tx_buf != NULL; i++)
    {
        if (xStreamBufferIsEmpty(s_tx_buf) && !s_tx_busy)
            break;
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

// Persistent per-client session worker: a thin recv loop for one connected
// client per wakeup. Created ONCE in start() — allocating a task stack on
// demand at connect time fails once internal heap fragments. Commands are
// submitted to the console executor task (console.execute → runCommand), so
// this task only needs a small stack. The listener wakes it for each
// accepted client; it handles the session, signals completion, and sleeps.
void TCPServer::session_task(void *pvParameters)
{
    while (true)
    {
        // Wait for the listener to hand over an accepted client.
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

        // Session active: bring up the shared command executor.
        console.execAcquire();

        char rx_buffer[128];    // char array to store received data
        int bytes_received;     // immediate bytes received
        std::string line;

        // Disable Nagle so small console writes (prompts, command output) are
        // sent immediately rather than being held for a full segment.
        {
            int flag = 1;
            setsockopt(_client_socket, IPPROTO_TCP, TCP_NODELAY, &flag, sizeof(flag));
        }

        // Install stdout tee for this client session.
        console.tcpBegin();

        // Send Welcome message
        {
            int n = write(_client_socket, MESSAGE, strlen(MESSAGE));
            if (n < 0)
                Debug_printv("Welcome write failed: errno %d", errno);
        }

        // Clear rx_buffer, and fill with zero's
        bzero(rx_buffer, sizeof(rx_buffer));
        vTaskDelay(500 / portTICK_PERIOD_MS);
        while (!_shutdown)
        {
            bytes_received = recv(_client_socket, rx_buffer, sizeof(rx_buffer) - 1, 0);

            // Error occured during receiving
            if (bytes_received < 0)
            {
                Debug_printv("recv failed: errno %d", errno);
                vTaskDelay(100 / portTICK_PERIOD_MS);
                break;
            }
            // Connection closed
            else if (bytes_received == 0)
            {
                Debug_printv("Connection closed");
                break;
            }
            // Data received
            else
            {
                line += std::string(rx_buffer);

                // break line on newline and send to console
                if (mstr::endsWith(line, "\r") || mstr::endsWith(line, "\n"))
                {
                    mstr::rtrim(line);
                    console.execute(line.c_str());  // replace with receive() callback
                    line.clear();
                } else if (line[0] == 0xBF || line[0] == 0xEF || line[0] == 0xFF) {
                    line.clear();
                }

                // Clear rx_buffer, and fill with zero's
                bzero(rx_buffer, sizeof(rx_buffer));
            }
        }
        // Tear down the stdout tee when the client disconnects and release
        // the shared executor (freed if no other console holds it).
        console.tcpEnd();
        console.execRelease();
        txDrain();
        close(_client_socket);
        _client_socket = -1;

        // The listener is blocked on this notification until we send it, so
        // _htask is guaranteed valid here.
        xTaskNotifyGive(_htask);
    }
}

void TCPServer::task(void *pvParameters)
{
    char addr_str[128];     // char array to store client IP
    int addr_family;        // Ipv4 address protocol variable

    int ip_protocol;
    int bind_err = 0;
    int listen_error = 0;

    while (!_shutdown)
    {
        struct sockaddr_in destAddr;
        destAddr.sin_addr.s_addr = htonl(INADDR_ANY);     //Change hostname to network byte order
        destAddr.sin_family = AF_INET;                    //Define address family as Ipv4
        destAddr.sin_port = htons(TCP_SERVER_PORT);       //Define PORT
        addr_family = AF_INET;                            //Define address family as Ipv4
        ip_protocol = IPPROTO_TCP;                        //Define protocol as TCP
        inet_ntoa_r(destAddr.sin_addr, addr_str, sizeof(addr_str) - 1);

        // Release the previous listen socket (if any) before creating a new
        // one. Rebinding after a transient accept() failure would otherwise
        // hit EADDRINUSE forever: the leaked fd keeps the port in LISTEN
        // state while nobody accepts on it.
        if (_server_socket >= 0)
        {
            close(_server_socket);
            _server_socket = -1;
        }

        /* Create TCP socket*/
        _server_socket = socket(addr_family, SOCK_STREAM, ip_protocol);
        if (_server_socket < 0)
        {
            // Transient failure (e.g. lwip socket/heap pressure): retry.
            // Exiting here would leave port 23 dead forever.
            Debug_printv("Unable to create socket: errno %d", errno);
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }
        //Debug_printv("Socket created");

        /* Bind a socket to a specific IP + port */
        bind_err = bind(_server_socket, (struct sockaddr *)&destAddr, sizeof(destAddr));
        if (bind_err != 0)
        {
            Debug_printv("Socket unable to bind: errno %d", errno);
            close(_server_socket);
            _server_socket = -1;
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }
        //Debug_printv("Socket binded");

        /* Begin listening for clients on socket */
        listen_error = listen(_server_socket, 3);
        if (listen_error != 0)
        {
            Debug_printv("Error occured during listen: errno %d", errno);
            close(_server_socket);
            _server_socket = -1;
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }
        //Debug_printv("TCP console listening on port %d", TCP_SERVER_PORT);
        Serial.printf( ANSI_GREEN_BOLD "TCP Console Started! (PORT %d)" ANSI_RESET "\r\n", TCP_SERVER_PORT);

        while (!_shutdown)
        {
            struct sockaddr_in sourceAddr; // Large enough for IPv4
            socklen_t addrLen = sizeof(sourceAddr);
            /* Accept connection to incoming client */
            _client_socket = accept(_server_socket, (struct sockaddr *)&sourceAddr, &addrLen);
            if (_client_socket < 0)
            {
                // Socket closed by stop() (WiFi drop) or transient failure:
                // fall out to the outer loop, which rebinds and keeps
                // listening. The task never exits on errors.
                //Debug_printv("Unable to accept connection: errno %d", errno);
                vTaskDelay(pdMS_TO_TICKS(1000));
                break;
            }
            Debug_printv("Socket accepted");

            // Hand the client to the persistent session worker and wait
            // until the session finishes (one client at a time).
            if (_session_htask == NULL)
            {
                Debug_printv("No tcp session task - dropping client!");
                close(_client_socket);
                _client_socket = -1;
                continue;
            }
            xTaskNotifyGive(_session_htask);
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        }
    }
    close(_server_socket);
    //Debug_printv("TCP Server task ended (task)");
    _htask = NULL;       // Clear before self-delete so stop() won't double-delete
    vTaskDelete(NULL);   // Self-delete (NULL = calling task)
}


void TCPServer::start()
{
    _shutdown = false;

    if (s_tx_lock == NULL)
        s_tx_lock = xSemaphoreCreateMutex();
    if (s_tx_buf == NULL)
        s_tx_buf = xStreamBufferCreateWithCaps(8192, 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (s_tx_buf == NULL)
        s_tx_buf = xStreamBufferCreate(2048, 1);
    if (s_tx_htask == NULL && s_tx_buf != NULL && s_tx_lock != NULL &&
        xTaskCreatePinnedToCore(&TCPServer::tx_task, "tcp_tx", 3072, NULL, 5, &s_tx_htask, 0) != pdTRUE)
    {
        Debug_printv("Could not start tcp tx task!");
        s_tx_htask = NULL;
    }

    // Create the persistent session worker now, while internal RAM is still
    // plentiful (task stacks are internal-DRAM only, no PSRAM fallback).
    //
    // 6 KB, not the 4 KB this was. A thin recv loop is no longer all it runs:
    // Console::execute() intercepts "at" before submitting to the executor, so
    // modem_shell_pump(ORIGIN_REMOTE) runs HERE, and an AT+IPR from a TCP modem
    // session therefore drives consoleBaudApplyPending() -> consoleBaudSet() ->
    // mlConfig.save() -- a full JSON serialize, MD5 and LittleFS/SD write -- on
    // this stack. Everything else a TCP command does still runs on the
    // executor's 16 KB.
    //
    // Measured 2026-09-19 on lolin-d32-pro: console_repl, which runs that exact
    // pump path for a SERIAL modem session, peaked at 2836 bytes of its 6144
    // after "at" + AT+IPR=2400 + AT+SHELL, against 1488 idle. tcp_session idles
    // at 756. 2836 against 4096 leaves ~1.2 KB, and mlConfig.save() is proven
    // at 8 KB (the modem task, AT&W) and 6 KB (console_repl) but never at 4 KB.
    // The TCP-origin path could not be measured directly -- this network puts
    // the board and the host on isolated APs -- so the margin is a projection,
    // and AGENTS.md's SessionBroker precedent is that too little here corrupts
    // the FreeRTOS heap silently and surfaces in unrelated tasks. 2 KB of
    // internal DRAM is the right price for that. Matching console_repl's proven
    // 6144 keeps the two tasks that run this path on the same budget.
    if (_session_htask == NULL &&
        xTaskCreatePinnedToCore(&TCPServer::session_task, "tcp_session", 6144, NULL, 5, &_session_htask, 0) != pdTRUE)
    {
        Debug_printv("Could not start tcp session task!");
        _session_htask = NULL;
    }

    // The listener task is persistent: it survives WiFi drops by rebinding,
    // so only create it once. Creating a second task here would race the
    // first over the shared listen socket and _htask.
    if (_htask != NULL)
        return;

    // Start tcp listener task. It only accepts connections and hands
    // clients to the session worker created above.
    if (xTaskCreatePinnedToCore(&TCPServer::task, "console_tcp", 2560, NULL, 5, &_htask, 0) != pdTRUE)
    {
        Debug_printv("Could not start tcp server task!");
    }
}

void TCPServer::stop()
{
    Debug_printf("Stopping tcp server...");

    // Called on WiFi drop: kick the client and listener off their sockets.
    // The listener task itself stays alive and rebinds — setting _shutdown
    // here raced GOT_IP's start() (old task exiting vs. new task starting)
    // and could leave port 23 permanently dead after a WiFi bounce.
    if (_client_socket > 0)
    {
        close(_client_socket);
        _client_socket = -1;
    }
    if (_server_socket > 0)
    {
        close(_server_socket);
        _server_socket = -1;
    }

    Debug_printf("done!\r\n");
}

void TCPServer::send(std::string data)
{
    if (_client_socket <= 0 || s_tx_htask == NULL)
        return;

    // Commands can print faster than the network takes it, so the tasks that
    // run them may wait a little for room. Everything else must not wait.
    const char *me = pcTaskGetName(NULL);
    bool mayWait = strncmp(me, "console", 7) == 0 || xTaskGetCurrentTaskHandle() == _session_htask;
    size_t done = 0;
    for (int tries = 0; done < data.length() && tries < (mayWait ? 50 : 1); tries++)
    {
        if (tries > 0)
            vTaskDelay(pdMS_TO_TICKS(10));
        if (xSemaphoreTake(s_tx_lock, mayWait ? pdMS_TO_TICKS(10) : 0) != pdTRUE)
            continue;
        done += xStreamBufferSend(s_tx_buf, data.data() + done, data.length() - done, 0);
        xSemaphoreGive(s_tx_lock);
    }
}

bool TCPServer::pollCancel()
{
    if (_client_socket <= 0)
        return false;

    // MSG_DONTWAIT rather than a socket flag change: this runs on a different
    // task than the one that owns the socket's normal blocking recv, and
    // leaving O_NONBLOCK behind would turn that recv into a spin loop.
    uint8_t buf[64];
    bool saw_cancel = false;

    for (;;)
    {
        int n = recv(_client_socket, buf, sizeof(buf), MSG_DONTWAIT);
        if (n <= 0)
            break;      // nothing waiting, or the client went away

        for (int i = 0; i < n; i++)
            if (buf[i] == 0x1B)
                saw_cancel = true;

        if (n < (int)sizeof(buf))
            break;      // drained
    }

    return saw_cancel;
}


void TCPServer::disconnect()
{
    if (_client_socket > 0)
    {
        close(_client_socket);
        _client_socket = -1;
    }
}

#endif // ENABLE_CONSOLE && ENABLE_CONSOLE_TCP