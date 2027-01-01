// What the small FTP servers of the FTP test suites have in common.
#pragma once

#include <unity.h>

#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <string>

inline int listen_on_loopback(unsigned short &port)
{
    int listener = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in addr = {};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t len = sizeof(addr);
    TEST_ASSERT_EQUAL(0, bind(listener, reinterpret_cast<sockaddr *>(&addr), len));
    TEST_ASSERT_EQUAL(0, listen(listener, 1));
    getsockname(listener, reinterpret_cast<sockaddr *>(&addr), &len);
    port = ntohs(addr.sin_port);
    return listener;
}

inline void send_all(int sock, const std::string &data)
{
    for (size_t sent = 0; sent < data.size();)
    {
        ssize_t written = send(sock, data.data() + sent, data.size() - sent, MSG_NOSIGNAL);
        if (written <= 0)
            return;
        sent += written;
    }
}

// Answers the commands of one login until the client hangs up. `answer` gets each
// command and its argument first, and returns false to leave the reply to this.
// To end the login it shuts `control` down.
template <typename Answer>
void serve_login(int control, unsigned short data_port, Answer answer)
{
    send_all(control, "220 ready\r\n");
    std::string line;
    for (char letter; recv(control, &letter, 1, 0) == 1;)
    {
        line += letter;
        if (letter != '\n')
            continue;
        std::string command = line.substr(0, 4);
        std::string argument = line.size() > 5 ? line.substr(5) : "";
        line.clear();

        if (answer(command, argument))
            continue;
        if (command == "USER")
            send_all(control, "331 password\r\n");
        else if (command == "PASS")
            send_all(control, "230 logged in\r\n");
        else if (command == "TYPE")
            send_all(control, "200 ok\r\n");
        else if (command == "EPSV")
            send_all(control, "229 ok (|||" + std::to_string(data_port) + "|)\r\n");
        else
            send_all(control, "502 not implemented\r\n");
    }
}
