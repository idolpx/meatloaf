// Meatloaf - A Commodore 64/128 multi-device emulator
// https://github.com/idolpx/meatloaf
// Copyright(C) 2027 James Johnston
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

// The N: device's AFP scheme, against servers held in memory. The protocol, the
// device and lib/afp are the real ones; AFPFakeBridge.h replaces the C calls into
// afpfs-ng. The protocol's cases follow FujiNet's tests/AFPProtocolTests.cpp (GPL v3).
#include <unity.h>

#include "fnSystem.h"
#include "../test_n_file_protocols/n_device.h"
#include "utils.h"

#include "../../../lib/network-protocol/AFP.h"
#include "../../../lib/network-protocol/status_error_codes.h"

#include "../test_afp/AFPFakeBridge.h"

#include <algorithm>
#include <memory>
#include <string>
#include <utility>
#include <vector>

MlStubSystem fnSystem;
MlStubBus SYSTEM_BUS;

static std::unique_ptr<AFPClient> client; // a new one for each test
AFPClient &the_client() { return *client; }

static const std::string SERVER = "afp://server";

static std::map<std::string, FakeNode> &nodes()
{
    return fake.servers.at("user").volumes[0].nodes;
}

// One channel of the N: device: a protocol with its buffers and its URL.
struct Channel
{
    std::string rx, tx, sp, user = "user", pass = "secret";
    std::unique_ptr<PeoplesUrlParser> url;
    NetworkProtocolAFP protocol{&rx, &tx, &sp, *client};

    Channel()
    {
        protocol.login = &user;
        protocol.password = &pass;
    }

    PeoplesUrlParser *parse(const std::string &address)
    {
        url = PeoplesUrlParser::parseURL(address);
        return url.get();
    }

    bool open(const std::string &address, fileAccessMode_t mode)
    {
        return protocol.open(parse(address), mode, (netProtoTranslation_t)DIR_FORMAT::LONG) ==
               FUJI_ERROR::NONE;
    }

    bool write(const std::string &data)
    {
        tx = data;
        return protocol.write(data.size()) == FUJI_ERROR::NONE;
    }

    int waiting()
    {
        NetworkStatus status;
        protocol.status(&status);
        return status.rxBytesWaiting;
    }

    std::string read_all(int chunk = 256)
    {
        std::string all;
        for (int want; (want = std::min(chunk, waiting())) > 0;)
        {
            if (protocol.read(want) != FUJI_ERROR::NONE)
                break;
            all += rx;
            rx.clear();
        }
        return all;
    }

    // "<error>" when the file does not open.
    std::string contents(const std::string &address)
    {
        if (!open(address, ACCESS_MODE::READ))
            return "<error>";
        std::string all = read_all();
        protocol.close();
        return all;
    }

    // The names, each with a '|' after it.
    std::string list(const std::string &address)
    {
        if (!open(address, ACCESS_MODE::DIRECTORY))
            return "<error>";
        const std::string lines = read_all();
        protocol.close();

        std::string names;
        for (size_t at = 0, end; (end = lines.find("\r\n", at)) != std::string::npos; at = end + 2)
        {
            names += lines.substr(at, lines.find("  ", at) - at) + "|";
        }
        return names;
    }
};

// The device as the C64 drives it.
class Device : public iecNetwork
{
public:
    Device() : iecNetwork(16) {}
    using iecNetwork::close;

    void open(uint8_t channel, const std::string &petscii)
    {
        iecNetwork::open(channel, petscii.c_str(), petscii.size());
    }

    std::string read_all(uint8_t channel)
    {
        std::string all;
        uint8_t byte;
        bool eoi;
        while (read(channel, &byte, 1, &eoi) == 1)
        {
            all += (char)byte;
        }
        return all;
    }

    void write_all(uint8_t channel, std::string data)
    {
        write(channel, (uint8_t *)&data[0], data.size(), true);
    }

    std::string command(const std::string &petscii)
    {
        execute(petscii.c_str());
        char line[128];
        bool eoi;
        getStatusData(line, sizeof(line), &eoi);
        return line;
    }
};

static void assert_text(const std::string &want, const std::string &got)
{
    TEST_ASSERT_EQUAL_STRING(want.c_str(), got.c_str());
}

// Volume Alpha holds two files and a folder, for a user called user.
void setUp(void)
{
    fake.reset();
    client.reset(new AFPClient);
    {
        Channel first; // makes the fake's volumes
        first.open(SERVER + "/", ACCESS_MODE::DIRECTORY);
        first.protocol.close();
    }
    nodes()["/readme.txt"].data = "hello world";
    nodes()["/A Long File Name.text"].data = "found";
    nodes()["/apps"].dir = true;
}

void tearDown(void)
{
    client.reset();
}

void test_no_volume_lists_the_volumes()
{
    for (const char *path : {"/", "/*.*", "/-"})
    {
        Channel channel;
        assert_text("Alpha/|Beta/|", channel.list(SERVER + path));
    }
}

void test_a_folder_lists_its_files_and_folders()
{
    Channel channel;
    assert_text("A Long File Name.text|apps/|readme.txt|", channel.list(SERVER + "/Alpha/"));
    assert_text("", channel.list(SERVER + "/Alpha/apps/"));
    assert_text("<error>", channel.list(SERVER + "/Alpha/gone/"));
    TEST_ASSERT_EQUAL(NDEV_STATUS::FILE_NOT_FOUND, channel.protocol.error);
}

void test_a_read_goes_on_when_the_server_sends_less()
{
    fake.max_read = 3;
    Channel channel;
    TEST_ASSERT_TRUE(channel.open(SERVER + "/Alpha/readme.txt", ACCESS_MODE::READ));
    TEST_ASSERT_EQUAL(11, channel.waiting());
    assert_text("hello world", channel.read_all(8));

    NetworkStatus status;
    channel.protocol.status(&status);
    TEST_ASSERT_EQUAL(NDEV_STATUS::END_OF_FILE, status.error);
}

void test_write_replaces_append_continues_update_writes_in_place()
{
    const std::string path = SERVER + "/Alpha/readme.txt";
    Channel channel;

    TEST_ASSERT_TRUE(channel.open(path, ACCESS_MODE::WRITE));
    TEST_ASSERT_TRUE(channel.write("short"));
    channel.protocol.close();
    assert_text("short", nodes()["/readme.txt"].data);

    TEST_ASSERT_TRUE(channel.open(path, ACCESS_MODE::APPEND));
    TEST_ASSERT_TRUE(channel.write("+more"));
    channel.protocol.close();
    assert_text("short+more", nodes()["/readme.txt"].data);

    TEST_ASSERT_TRUE(channel.open(path, ACCESS_MODE::READWRITE));
    TEST_ASSERT_EQUAL(2, channel.protocol.seek(2, SEEK_SET));
    TEST_ASSERT_TRUE(channel.write("XY"));
    channel.protocol.close();
    assert_text("shXYt+more", nodes()["/readme.txt"].data);
}

void test_a_write_goes_on_when_the_server_takes_less()
{
    Channel channel;
    TEST_ASSERT_TRUE(channel.open(SERVER + "/Alpha/readme.txt", ACCESS_MODE::WRITE));
    fake.max_write = 3;
    TEST_ASSERT_TRUE(channel.write("in three pieces"));
    assert_text("in three pieces", nodes()["/readme.txt"].data);

    fake.max_write = 0;
    TEST_ASSERT_FALSE(channel.write("lost"));
    TEST_ASSERT_EQUAL(NDEV_STATUS::GENERAL, channel.protocol.error);
}

void test_a_file_opened_for_reading_refuses_a_write()
{
    Channel channel;
    TEST_ASSERT_TRUE(channel.open(SERVER + "/Alpha/readme.txt", ACCESS_MODE::READ));
    TEST_ASSERT_FALSE(channel.write("no"));
    TEST_ASSERT_EQUAL(NDEV_STATUS::ACCESS_DENIED, channel.protocol.error);
}

void test_seek()
{
    Channel channel;
    TEST_ASSERT_TRUE(channel.open(SERVER + "/Alpha/readme.txt", ACCESS_MODE::READ));
    TEST_ASSERT_EQUAL(6, channel.protocol.seek(5, SEEK_END));
    assert_text("world", channel.read_all());

    TEST_ASSERT_EQUAL(0, channel.protocol.seek(-5, SEEK_SET));
    TEST_ASSERT_EQUAL(11, channel.waiting());
    TEST_ASSERT_EQUAL(6, channel.protocol.seek(6, SEEK_SET));
    TEST_ASSERT_EQUAL(4, channel.protocol.seek(-2, SEEK_CUR));
    assert_text("o world", channel.read_all());

    TEST_ASSERT_EQUAL(100, channel.protocol.seek(100, SEEK_SET));
    TEST_ASSERT_EQUAL(0, channel.waiting());
}

void test_a_seek_drops_what_was_read_but_not_collected()
{
    Channel channel;
    TEST_ASSERT_TRUE(channel.open(SERVER + "/Alpha/readme.txt", ACCESS_MODE::READ));
    TEST_ASSERT_TRUE(channel.protocol.read(4) == FUJI_ERROR::NONE);
    TEST_ASSERT_EQUAL(0, channel.protocol.seek(0, SEEK_SET));
    assert_text("hello world", channel.read_all());
}

void test_a_short_name_finds_the_long_one()
{
    Channel channel;
    assert_text("found", channel.contents(SERVER + "/Alpha/" + util_crunch("A Long File Name.text")));
}

void test_commands_change_the_volume_and_let_go_of_it()
{
    const std::string volume = SERVER + "/Alpha/";
    Channel channel;
    NetworkProtocolAFP &protocol = channel.protocol;

    TEST_ASSERT_TRUE(protocol.rename(channel.parse(volume + "readme.txt,new.txt")) == FUJI_ERROR::NONE);
    TEST_ASSERT_EQUAL(0, nodes().count("/readme.txt"));
    assert_text("hello world", nodes()["/new.txt"].data);

    TEST_ASSERT_TRUE(protocol.del(channel.parse(volume + "new.txt")) == FUJI_ERROR::NONE);
    TEST_ASSERT_EQUAL(0, nodes().count("/new.txt"));
    TEST_ASSERT_FALSE(protocol.del(channel.parse(volume + "new.txt")) == FUJI_ERROR::NONE);
    TEST_ASSERT_EQUAL(NDEV_STATUS::FILE_NOT_FOUND, protocol.error);

    TEST_ASSERT_TRUE(protocol.mkdir(channel.parse(volume + "apps/games")) == FUJI_ERROR::NONE);
    TEST_ASSERT_TRUE(nodes()["/apps/games"].dir);
    TEST_ASSERT_FALSE(protocol.mkdir(channel.parse(volume + "apps")) == FUJI_ERROR::NONE);
    TEST_ASSERT_EQUAL(NDEV_STATUS::FILE_EXISTS, protocol.error);

    TEST_ASSERT_TRUE(protocol.rmdir(channel.parse(volume + "apps/games/")) == FUJI_ERROR::NONE);
    TEST_ASSERT_EQUAL(0, nodes().count("/apps/games"));

    TEST_ASSERT_EQUAL(fake.attaches, fake.detaches);
}

void test_an_open_that_fails_lets_go_of_the_volume()
{
    Channel channel;
    TEST_ASSERT_FALSE(channel.open(SERVER + "/Alpha/gone.txt", ACCESS_MODE::READ));
    TEST_ASSERT_EQUAL(NDEV_STATUS::FILE_NOT_FOUND, channel.protocol.error);
    TEST_ASSERT_EQUAL(1, fake.attaches);
    TEST_ASSERT_EQUAL(1, fake.detaches);
}

void test_a_login_in_the_url_comes_before_the_channels()
{
    Channel channel;
    channel.contents("afp://other:word@server/Alpha/readme.txt");
    assert_text("other", fake.last_user);
    assert_text("word", fake.last_password);

    channel.contents(SERVER + "/Alpha/readme.txt");
    assert_text("user", fake.last_user);
    assert_text("secret", fake.last_password);
}

void test_no_login_is_an_empty_user()
{
    Channel channel;
    channel.protocol.login = nullptr;
    channel.protocol.password = nullptr;
    channel.contents(SERVER + "/Alpha/readme.txt");
    assert_text("", fake.last_user);
    assert_text("", fake.last_password);
}

void test_two_channels_share_one_attachment()
{
    const std::string path = SERVER + "/Alpha/readme.txt";
    Channel first, second;

    TEST_ASSERT_TRUE(first.open(path, ACCESS_MODE::READ));
    assert_text("hello world", second.contents(path));
    TEST_ASSERT_EQUAL(1, fake.attaches);
    TEST_ASSERT_EQUAL(0, fake.detaches);
    assert_text("hello world", first.read_all());
    first.protocol.close();
    TEST_ASSERT_EQUAL(1, fake.detaches);
}

void test_why_an_open_failed()
{
    const std::vector<std::pair<int, nDevStatus_t>> causes = {
        {-ENOENT, NDEV_STATUS::FILE_NOT_FOUND},
        {-EEXIST, NDEV_STATUS::FILE_EXISTS},
        {-EACCES, NDEV_STATUS::ACCESS_DENIED},
        {-EPERM, NDEV_STATUS::ACCESS_DENIED},
        {-EROFS, NDEV_STATUS::ACCESS_DENIED},
        {-ENOSPC, NDEV_STATUS::NO_SPACE_ON_DEVICE},
        {-EISDIR, NDEV_STATUS::INVALID_DEVICESPEC},
        {-ENOTDIR, NDEV_STATUS::INVALID_DEVICESPEC},
        {-EINVAL, NDEV_STATUS::INVALID_DEVICESPEC},
        {-ENAMETOOLONG, NDEV_STATUS::INVALID_DEVICESPEC},
        {-EHOSTUNREACH, NDEV_STATUS::NETWORK_UNREACHABLE},
        {-ENETUNREACH, NDEV_STATUS::NETWORK_UNREACHABLE},
        {-ECONNREFUSED, NDEV_STATUS::CONNECTION_REFUSED},
        {-ETIMEDOUT, NDEV_STATUS::SOCKET_TIMEOUT},
        {-ENOTCONN, NDEV_STATUS::NOT_CONNECTED},
        {-EIO, NDEV_STATUS::GENERAL},
    };
    for (const auto &cause : causes)
    {
        fake.login_error = cause.first;
        Channel channel;
        TEST_ASSERT_FALSE(channel.open(SERVER + "/Alpha/readme.txt", ACCESS_MODE::READ));
        TEST_ASSERT_EQUAL(cause.second, channel.protocol.error);
    }
}

// ---------------------------------------------------------------- the device
//
// A capital typed on a C64 with SHIFT is sent as $C1-$DA, so \xC1LPHA is Alpha.

void test_device_loads_and_saves()
{
    Device device;
    device.open(0, "AFP://USER:SECRET@SERVER/\xC1LPHA/README.TXT");
    assert_text("hello world", device.read_all(0));
    device.close(0);

    device.open(1, "AFP://USER:SECRET@SERVER/\xC1LPHA/NEW.PRG");
    device.write_all(1, "saved");
    device.close(1);
    assert_text("saved", nodes()["/new.prg"].data);
    TEST_ASSERT_EQUAL(fake.attaches, fake.detaches);
}

void test_device_file_commands()
{
    Device device;
    device.command("LOGIN,0,USER,SECRET");
    device.command("CD,0,AFP://SERVER/\xC1LPHA/");

    device.command("MKDIR,GAMES");
    TEST_ASSERT_TRUE(nodes()["/games"].dir);
    device.command("RENAME,README.TXT,NEW.TXT");
    TEST_ASSERT_EQUAL(0, nodes().count("/readme.txt"));
    TEST_ASSERT_EQUAL(1, nodes().count("/new.txt"));
    device.command("DEL,NEW.TXT");
    TEST_ASSERT_EQUAL(0, nodes().count("/new.txt"));
    device.command("RMDIR,GAMES");
    TEST_ASSERT_EQUAL(0, nodes().count("/games"));
    TEST_ASSERT_EQUAL(fake.attaches, fake.detaches);
}

int main(int, char **)
{
    UNITY_BEGIN();
    RUN_TEST(test_no_volume_lists_the_volumes);
    RUN_TEST(test_a_folder_lists_its_files_and_folders);
    RUN_TEST(test_a_read_goes_on_when_the_server_sends_less);
    RUN_TEST(test_write_replaces_append_continues_update_writes_in_place);
    RUN_TEST(test_a_write_goes_on_when_the_server_takes_less);
    RUN_TEST(test_a_file_opened_for_reading_refuses_a_write);
    RUN_TEST(test_seek);
    RUN_TEST(test_a_seek_drops_what_was_read_but_not_collected);
    RUN_TEST(test_a_short_name_finds_the_long_one);
    RUN_TEST(test_commands_change_the_volume_and_let_go_of_it);
    RUN_TEST(test_an_open_that_fails_lets_go_of_the_volume);
    RUN_TEST(test_a_login_in_the_url_comes_before_the_channels);
    RUN_TEST(test_no_login_is_an_empty_user);
    RUN_TEST(test_two_channels_share_one_attachment);
    RUN_TEST(test_why_an_open_failed);
    RUN_TEST(test_device_loads_and_saves);
    RUN_TEST(test_device_file_commands);
    return UNITY_END();
}
