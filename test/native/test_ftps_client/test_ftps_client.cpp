// FTPS logins and transfers. The FTP client is the real one with its ESP32
// half switched on, talking to a small server on loopback. fake_esp_tls.cpp
// stands in for TLS.

#include <unity.h>

#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <chrono>
#include <cstring>
#include <string>
#include <thread>

#include "fnSystem.h"

#include "../../../lib/ftp/fnFTP.h"
#include "fake_esp_tls.h"

MlStubSystem fnSystem;

struct Server
{
    // What it does
    bool takes_prot = true;
    bool answers_data_handshake = true;

    // What it saw
    std::string commands;
    std::string upload;

    int control_listener = -1;
    int data_listener = -1;
    unsigned short control_port = 0;
    unsigned short data_port = 0;
    std::thread thread;

    Server()
    {
        control_listener = listen_on_loopback(control_port);
        data_listener = listen_on_loopback(data_port);
    }
    ~Server()
    {
        stop();
        close(control_listener);
        close(data_listener);
    }

    void start() { thread = std::thread(&Server::serve, this); }
    void stop()
    {
        shutdown(control_listener, SHUT_RDWR);
        if (thread.joinable())
            thread.join();
    }

private:
    static int listen_on_loopback(unsigned short &port)
    {
        int listener = socket(AF_INET, SOCK_STREAM, 0);
        struct sockaddr_in addr = {};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        socklen_t len = sizeof(addr);
        TEST_ASSERT_EQUAL(0, bind(listener, reinterpret_cast<sockaddr *>(&addr), len));
        TEST_ASSERT_EQUAL(0, listen(listener, 1));
        getsockname(listener, reinterpret_cast<sockaddr *>(&addr), &len);
        port = ntohs(addr.sin_port);
        return listener;
    }

    static void send_all(int sock, const std::string &text)
    {
        send(sock, text.data(), text.size(), MSG_NOSIGNAL);
    }

    // Empty when the client is gone
    static std::string read_line(int sock)
    {
        std::string line;
        for (char letter; recv(sock, &letter, 1, 0) == 1;)
        {
            line += letter;
            if (letter == '\n')
                break;
        }
        return line;
    }

    void serve()
    {
        for (int control; (control = accept(control_listener, nullptr, nullptr)) >= 0;)
        {
            serve_login(control);
            close(control);
        }
    }

    void serve_login(int control)
    {
        bool secure = false;
        send_all(control, "220 ready\r\n");
        for (std::string line; !(line = read_line(control)).empty();)
        {
            commands += line;
            std::string command = line.substr(0, line.find_first_of(" \r"));
            if (command == "AUTH")
            {
                send_all(control, "234 go on\r\n");
                read_line(control);
                send_all(control, FAKE_TLS_HELLO);
                secure = true;
            }
            else if (command == "PBSZ")
                send_all(control, "200 ok\r\n");
            else if (command == "PROT")
                send_all(control, takes_prot ? "200 ok\r\n" : "534 not here\r\n");
            else if (command == "USER")
                send_all(control, secure ? "331 password\r\n" : "550 TLS required\r\n");
            else if (command == "PASS")
                send_all(control, "230 logged in\r\n");
            else if (command == "TYPE")
                send_all(control, "200 ok\r\n");
            else if (command == "SIZE")
                send_all(control, "213 1234\r\n");
            else if (command == "EPSV")
                send_all(control, "229 ok (|||" + std::to_string(data_port) + "|)\r\n");
            else if (command == "STOR")
                receive_upload(control);
            else
                send_all(control, "502 not implemented\r\n");
        }
    }

    void receive_upload(int control)
    {
        send_all(control, "150 send it\r\n");
        int data = accept(data_listener, nullptr, nullptr);
        read_line(data);
        if (answers_data_handshake)
        {
            send_all(data, FAKE_TLS_HELLO);
            for (std::string line; !(line = read_line(data)).empty();)
                upload += line;
        }
        close(data);
        send_all(control, answers_data_handshake ? "226 done\r\n" : "522 no TLS session\r\n");
    }
};

static bool login(fnFTP &ftp, const Server &server)
{
    return ftp.login("user", "password", "127.0.0.1", server.control_port);
}

void setUp() { alarm(20); } // ends a run that waits forever
void tearDown() { alarm(0); }

void test_upload_ends_with_a_tls_close()
{
    Server server;
    server.start();
    uint8_t line[] = "ten bytes\n";
    fnFTP ftp;
    ftp.require_tls(true);
    TEST_ASSERT_FALSE(login(ftp, server));
    TEST_ASSERT_FALSE(ftp.open_file("/file.prg", true));
    TEST_ASSERT_FALSE(ftp.write_file(line, 10));
    ftp.close();
    ftp.logout();
    server.stop();

    TEST_ASSERT_EQUAL_STRING("ten bytes\n" FAKE_TLS_CLOSE, server.upload.c_str());
}

void test_ftps_login_fails_when_data_would_go_in_the_clear()
{
    Server server;
    server.takes_prot = false;
    server.start();
    fnFTP ftp;
    ftp.require_tls(true);
    TEST_ASSERT_TRUE(login(ftp, server));
    TEST_ASSERT_FALSE(ftp.control_connected());
    server.stop();

    TEST_ASSERT_TRUE(server.commands.find("USER") == std::string::npos);
}

// The server, not the URL, asked for TLS here.
void test_ftp_login_keeps_data_in_the_clear_when_the_server_wants_that()
{
    Server server;
    server.takes_prot = false;
    server.start();
    fnFTP ftp;
    TEST_ASSERT_FALSE(login(ftp, server));
    ftp.logout();
}

void test_failed_data_handshake_keeps_replies_in_step()
{
    Server server;
    server.answers_data_handshake = false;
    server.start();
    fnFTP ftp;
    ftp.require_tls(true);
    TEST_ASSERT_FALSE(login(ftp, server));
    TEST_ASSERT_TRUE(ftp.open_file("/file.prg", true));
    TEST_ASSERT_EQUAL(522, ftp.status());
    TEST_ASSERT_EQUAL(1234, ftp.get_file_size("/file.prg"));
    ftp.logout();
}

// Takes the connection and says nothing in the handshake
void test_handshake_with_a_silent_server_ends()
{
    Server server;
    std::thread silent([&server] {
        int control = accept(server.control_listener, nullptr, nullptr);
        send(control, "220 ready\r\n", 11, MSG_NOSIGNAL);
        char buf[64];
        recv(control, buf, sizeof(buf), 0); // AUTH TLS
        send(control, "234 go on\r\n", 11, MSG_NOSIGNAL);
        while (recv(control, buf, sizeof(buf), 0) > 0)
            ;
        close(control);
    });
    auto start = std::chrono::steady_clock::now();
    fnFTP ftp;
    ftp.require_tls(true);
    TEST_ASSERT_TRUE(login(ftp, server));
    auto took = std::chrono::steady_clock::now() - start;
    silent.join();

    TEST_ASSERT_TRUE(took < std::chrono::seconds(6)); // engine_sources.cpp sets 2
}

int main(int, char **)
{
    UNITY_BEGIN();
    RUN_TEST(test_upload_ends_with_a_tls_close);
    RUN_TEST(test_ftps_login_fails_when_data_would_go_in_the_clear);
    RUN_TEST(test_ftp_login_keeps_data_in_the_clear_when_the_server_wants_that);
    RUN_TEST(test_failed_data_handshake_keeps_replies_in_step);
    RUN_TEST(test_handshake_with_a_silent_server_ends);
    return UNITY_END();
}
