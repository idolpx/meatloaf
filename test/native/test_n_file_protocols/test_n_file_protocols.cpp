// Meatloaf - A Commodore 64/128 multi-device emulator
// https://github.com/idolpx/meatloaf
// Copyright(C) 2026 James Johnston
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

// The N: file protocols: SMB, FTP and TNFS, and the N: device commands that act
// on a file (rename, del, mkdir, rmdir, lock).
//
// libsmb2, fnFTP and tnfslib are replaced by the fakes below. All three act on
// one small in-memory server and log what they were asked to do, so a test can
// check both the answer and that nothing else was touched.
//
// The cases for a mount or an open that fails follow FujiNet's
// tests/ProtocolFSTests.cpp and tests/SMBProtocolTests.cpp (GPL v3).

#include <unity.h>

#include <fcntl.h>

#include <algorithm>
#include <cstring>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include <smb2/smb2.h>
#include <smb2/libsmb2.h>
#include <smb2/smb2-errors.h>

#include "fnSystem.h"
#include "n_device.h"
#include "utils.h"

#include "../../../lib/FileSystem/fnFsSMB.h"
#include "../../../lib/network-protocol/FTP.h"
#include "../../../lib/network-protocol/SMB.h"
#include "../../../lib/network-protocol/TNFS.h"
#include "../../../lib/network-protocol/status_error_codes.h"

MlStubSystem fnSystem;
MlStubBus SYSTEM_BUS;

// ---------------------------------------------------------------- the server

enum Refusal { NONE, NOT_FOUND, EXISTS, DENIED, FULL, REFUSED, BROKEN };

static std::map<std::string, std::string> files;
static std::set<std::string> dirs;
static std::vector<std::string> calls;
static Refusal connect_refusal; // what connecting answers
static Refusal refusal;         // what every operation answers, when set
static Refusal last;            // what the last operation answered
static int sessions;            // connected and not disconnected
static int handles;             // opened and not closed

static Refusal done(Refusal r)
{
    return last = (refusal != NONE) ? refusal : r;
}

static bool exists(const std::string &p) { return files.count(p) || dirs.count(p); }

static Refusal srv_open(const std::string &p, bool create, bool truncate)
{
    if (done(!files.count(p) && !create ? NOT_FOUND : NONE) != NONE)
        return last;
    if (truncate || !files.count(p))
        files[p] = "";
    handles++;
    return NONE;
}

static Refusal srv_remove(const std::string &p)
{
    calls.push_back("remove " + p);
    if (done(files.count(p) ? NONE : NOT_FOUND) == NONE)
        files.erase(p);
    return last;
}

static Refusal srv_rename(const std::string &from, const std::string &to)
{
    calls.push_back("rename " + from + " " + to);
    if (done(!files.count(from) ? NOT_FOUND : exists(to) ? EXISTS : NONE) == NONE)
    {
        files[to] = files[from];
        files.erase(from);
    }
    return last;
}

static Refusal srv_mkdir(const std::string &p)
{
    calls.push_back("mkdir " + p);
    if (done(exists(p) ? EXISTS : NONE) == NONE)
        dirs.insert(p);
    return last;
}

static Refusal srv_rmdir(const std::string &p)
{
    calls.push_back("rmdir " + p);
    if (done(dirs.count(p) ? NONE : NOT_FOUND) == NONE)
        dirs.erase(p);
    return last;
}

static Refusal srv_connect(const std::string &how)
{
    calls.push_back("connect " + how);
    if (connect_refusal == NONE)
        sessions++;
    return last = connect_refusal;
}

static Refusal srv_write(const std::string &p, size_t pos, const uint8_t *buf, size_t len)
{
    TEST_ASSERT_LESS_THAN_MESSAGE(1000, calls.size(), "keeps writing to a server that refuses");
    calls.push_back("write " + p);
    if (done(NONE) == NONE)
    {
        std::string &f = files[p];
        if (f.size() < pos + len)
            f.resize(pos + len);
        f.replace(pos, len, (const char *)buf, len);
    }
    return last;
}

static bool called(const std::string &c) { return std::count(calls.begin(), calls.end(), c) == 1; }

// ---------------------------------------------------------------- libsmb2

static std::string smb_path;
static int smb_dummy;

static int smb_status()
{
    switch (last)
    {
    case NONE: return 0;
    case NOT_FOUND: return SMB2_STATUS_OBJECT_NAME_NOT_FOUND;
    case EXISTS: return SMB2_STATUS_OBJECT_NAME_COLLISION;
    case DENIED: return SMB2_STATUS_ACCESS_DENIED;
    case FULL: return SMB2_STATUS_DISK_FULL;
    default: return SMB2_STATUS_UNSUCCESSFUL;
    }
}

extern "C" {
// The part of the real one (lib/errors.c) that smb_status() needs.
int nterror_to_errno(uint32_t status)
{
    switch (status)
    {
    case SMB2_STATUS_SUCCESS: return 0;
    case SMB2_STATUS_OBJECT_NAME_NOT_FOUND: return ENOENT;
    case SMB2_STATUS_OBJECT_NAME_COLLISION: return EEXIST;
    case SMB2_STATUS_ACCESS_DENIED: return EACCES;
    case SMB2_STATUS_DISK_FULL: return ENOSPC;
    default: return EIO;
    }
}
static int smb_errno() { return -nterror_to_errno(smb_status()); }

struct smb2_context *smb2_init_context(void) { return (struct smb2_context *)&smb_dummy; }
void smb2_destroy_context(struct smb2_context *) {}
void smb2_set_security_mode(struct smb2_context *, uint16_t) {}
static std::string smb_password;
void smb2_set_user(struct smb2_context *, const char *) {}
void smb2_set_password(struct smb2_context *, const char *password) { smb_password = password; }
const char *smb2_get_error(struct smb2_context *) { return ""; }
int smb2_get_nterror(struct smb2_context *) { return smb_status(); }

// As the real one: a url with no share is refused, one with no path has a null
// path, and everything before the @ is the user.
struct smb2_url *smb2_parse_url(struct smb2_context *, const char *url)
{
    std::string s = std::string(url).substr(6);
    size_t a = s.find('/');
    if (a == std::string::npos)
        return nullptr;
    size_t b = s.find('/', a + 1);
    auto u = (struct smb2_url *)calloc(1, sizeof(struct smb2_url));
    size_t at = s.substr(0, a).find('@');
    if (at != std::string::npos)
        u->user = strdup(s.substr(0, at++).c_str());
    else
        at = 0;
    u->server = strdup(s.substr(at, a - at).c_str());
    u->share = strdup(s.substr(a + 1, b == std::string::npos ? b : b - a - 1).c_str());
    if (b != std::string::npos)
        u->path = strdup(s.substr(b + 1).c_str());
    return u;
}
void smb2_destroy_url(struct smb2_url *u)
{
    free((void *)u->user);
    free((void *)u->server);
    free((void *)u->share);
    free((void *)u->path);
    free(u);
}
int smb2_connect_share(struct smb2_context *, const char *server, const char *share, const char *user)
{
    srv_connect(std::string(server) + " " + share + (user ? std::string(" ") + user : ""));
    return smb_errno();
}
int smb2_disconnect_share(struct smb2_context *) { sessions--; return 0; }

struct smb2fh *smb2_open(struct smb2_context *, const char *path, int flags)
{
    smb_path = path;
    return srv_open(path, flags & O_CREAT, flags & O_TRUNC) == NONE ? (struct smb2fh *)&smb_dummy : nullptr;
}
int smb2_close(struct smb2_context *, struct smb2fh *) { handles--; return 0; }
int smb2_pread(struct smb2_context *, struct smb2fh *, uint8_t *buf, uint32_t count, uint64_t offset)
{
    if (done(NONE) != NONE)
        return smb_errno();
    return files[smb_path].copy((char *)buf, count, offset);
}
int smb2_pwrite(struct smb2_context *, struct smb2fh *, const uint8_t *buf, uint32_t count, uint64_t offset)
{
    return srv_write(smb_path, offset, buf, count) == NONE ? (int)count : smb_errno();
}
// Only fnFileSMB.cpp uses these, and nothing here opens a file through it
int64_t smb2_lseek(struct smb2_context *, struct smb2fh *, int64_t, int, uint64_t *) { return -ENOSYS; }
int smb2_read(struct smb2_context *, struct smb2fh *, uint8_t *, uint32_t) { return -ENOSYS; }
int smb2_write(struct smb2_context *, struct smb2fh *, const uint8_t *, uint32_t) { return -ENOSYS; }
int smb2_fsync(struct smb2_context *, struct smb2fh *) { return -ENOSYS; }
struct smb2dir *smb2_opendir(struct smb2_context *, const char *path)
{
    return done(dirs.count(path) ? NONE : NOT_FOUND) == NONE ? (struct smb2dir *)&smb_dummy : nullptr;
}
struct smb2dirent *smb2_readdir(struct smb2_context *, struct smb2dir *) { return nullptr; }
void smb2_closedir(struct smb2_context *, struct smb2dir *) {}
int smb2_stat(struct smb2_context *, const char *path, struct smb2_stat_64 *st)
{
    if (done(exists(path) ? NONE : NOT_FOUND) == NONE)
    {
        st->smb2_type = dirs.count(path) ? SMB2_TYPE_DIRECTORY : SMB2_TYPE_FILE;
        st->smb2_size = dirs.count(path) ? 0 : files[path].size();
    }
    return smb_errno();
}
int smb2_unlink(struct smb2_context *, const char *path) { srv_remove(path); return smb_errno(); }
// As Samba: success for a folder that is not empty, which stays
int smb2_rmdir(struct smb2_context *, const char *path)
{
    auto in = files.lower_bound(std::string(path) + "/");
    if (in != files.end() && in->first.rfind(std::string(path) + "/", 0) == 0)
        return 0;
    srv_rmdir(path);
    return smb_errno();
}
int smb2_mkdir(struct smb2_context *, const char *path) { srv_mkdir(path); return smb_errno(); }
int smb2_rename(struct smb2_context *, const char *from, const char *to) { srv_rename(from, to); return smb_errno(); }
}

// ---------------------------------------------------------------- tnfslib

static std::string tnfs_path;

static int tnfs_code()
{
    switch (last)
    {
    case NONE: return TNFS_RESULT_SUCCESS;
    case NOT_FOUND: return TNFS_RESULT_FILE_NOT_FOUND;
    case EXISTS: return TNFS_RESULT_FILE_EXISTS;
    case DENIED: return TNFS_RESULT_ACCESS_DENIED;
    case FULL: return TNFS_RESULT_NO_SPACE_ON_DEVICE;
    default: return -1;
    }
}

static uint16_t tnfs_port;
int tnfs_mount(tnfsMountInfo *m) { tnfs_port = m->port; srv_connect(m->hostname); return tnfs_code(); }
int tnfs_umount(tnfsMountInfo *) { sessions--; return 0; }
int tnfs_open(tnfsMountInfo *, const char *path, uint16_t mode, uint16_t, int16_t *fd)
{
    tnfs_path = path;
    *fd = 1;
    srv_open(path, mode & TNFS_OPENMODE_WRITE_CREATE, mode & TNFS_OPENMODE_WRITE_TRUNCATE);
    return tnfs_code();
}
int tnfs_close(tnfsMountInfo *, int16_t) { handles--; return 0; }
int tnfs_read(tnfsMountInfo *, int16_t, uint8_t *, uint16_t, uint16_t *) { return TNFS_RESULT_END_OF_FILE; }
int tnfs_write(tnfsMountInfo *, int16_t, uint8_t *buf, uint16_t len, uint16_t *written)
{
    *written = len;
    srv_write(tnfs_path, files[tnfs_path].size(), buf, len);
    return tnfs_code();
}
static std::vector<std::string> tnfs_dir; // paths left to list
int tnfs_opendirx(tnfsMountInfo *, const char *path, uint8_t, uint8_t, const char *pattern, uint16_t)
{
    calls.push_back(std::string("list ") + path + " " + pattern);
    tnfs_dir.clear();
    for (auto &d : dirs)
        tnfs_dir.push_back(d);
    for (auto &f : files)
        if (std::string(pattern) == "*" || f.first == std::string(path) + pattern)
            tnfs_dir.push_back(f.first);
    done(NONE);
    return tnfs_code();
}
int tnfs_readdirx(tnfsMountInfo *, tnfsStat *st, char *entry, int len)
{
    if (tnfs_dir.empty())
        return TNFS_RESULT_END_OF_FILE;
    std::string p = tnfs_dir.front();
    tnfs_dir.erase(tnfs_dir.begin());
    st->isDir = dirs.count(p);
    st->filesize = st->isDir ? 0 : files[p].size();
    st->mode = 0;
    strlcpy(entry, p.substr(p.rfind('/') + 1).c_str(), len);
    return TNFS_RESULT_SUCCESS;
}
int tnfs_closedir(tnfsMountInfo *) { return 0; }
int tnfs_lseek(tnfsMountInfo *, int16_t, int32_t, uint8_t, uint32_t *, bool) { return 0; }
int tnfs_stat(tnfsMountInfo *, tnfsStat *st, const char *path)
{
    if (done(exists(path) ? NONE : NOT_FOUND) == NONE)
        st->filesize = files[path].size();
    return tnfs_code();
}
int tnfs_unlink(tnfsMountInfo *, const char *path) { srv_remove(path); return tnfs_code(); }
int tnfs_rmdir(tnfsMountInfo *, const char *path) { srv_rmdir(path); return tnfs_code(); }
int tnfs_mkdir(tnfsMountInfo *, const char *path) { srv_mkdir(path); return tnfs_code(); }
int tnfs_rename(tnfsMountInfo *, const char *from, const char *to) { srv_rename(from, to); return tnfs_code(); }
int tnfs_chmod(tnfsMountInfo *, const char *path, uint16_t mode)
{
    calls.push_back(std::string(mode & 0200 ? "unlock " : "lock ") + path);
    done(sessions == 0 ? REFUSED : exists(path) ? NONE : NOT_FOUND);
    return tnfs_code();
}

// ---------------------------------------------------------------- fnFTP

static int ftp_reply; // the last reply code

static bool ftp_answer(int ok)
{
    ftp_reply = last == NONE ? ok : last == NOT_FOUND || last == EXISTS ? 550 : last == DENIED ? 530 : last == FULL ? 452 : 421;
    return last != NONE;
}

fnFTP::fnFTP() {}
fnFTP::~fnFTP() {}
int fnFTP::status() { return ftp_reply; }
bool fnFTP::login(const string &user, const string &pass, const string &host, unsigned short port)
{
    srv_connect(host + ":" + std::to_string(port) + " " + user + " " + pass);
    return ftp_answer(230);
}
bool fnFTP::logout() { sessions--; return false; }
bool fnFTP::open_file(string path, bool stor, unsigned long) { srv_open(path, stor, stor); return ftp_answer(150); }
bool fnFTP::open_directory(string, string) { last = NOT_FOUND; return ftp_answer(150); }
bool fnFTP::read_directory(string &, long &, bool &) { return true; }
bool fnFTP::read_file(uint8_t *, unsigned short, unsigned long, unsigned long) { return true; }
bool fnFTP::write_file(uint8_t *, unsigned short) { return false; }
bool fnFTP::close() { handles--; last = NONE; return ftp_answer(226); }
int fnFTP::data_available() { return 0; }
bool fnFTP::data_connected() { return false; }
bool fnFTP::delete_file(string path) { srv_remove(path); return ftp_answer(250); }
bool fnFTP::remove_directory(string path) { srv_rmdir(path); return ftp_answer(250); }
bool fnFTP::make_directory(string path) { srv_mkdir(path); return ftp_answer(257); }
bool fnFTP::rename_file(string from, string to) { srv_rename(from, to); return ftp_answer(250); }

// ---------------------------------------------------------------- helpers

void setUp(void)
{
    files.clear();
    dirs.clear();
    calls.clear();
    connect_refusal = refusal = last = NONE;
    sessions = handles = 0;
}

void tearDown(void) {}

// The protocols answer with an error, the checks below with a bool
static bool failed(fujiError_t err) { return err != FUJI_ERROR::NONE; }

// One channel of the N: device: a protocol with its buffers and its URL.
template <class P>
struct Channel
{
    std::string rx, tx, sp, user, pass;
    std::unique_ptr<PeoplesUrlParser> url;
    cmdFrame_t frame = {};
    P protocol{&rx, &tx, &sp};

    Channel(const std::string &u) : url(PeoplesUrlParser::parseURL(u)) {}

    bool open(uint8_t mode, uint8_t translation = 0)
    {
        return failed(protocol.open(url.get(), (fileAccessMode_t)mode, (netProtoTranslation_t)translation));
    }
    void set_params(int access, int translation) { protocol.set_open_params((fileAccessMode_t)access, (netProtoTranslation_t)translation); }
    bool read(unsigned short len) { return failed(protocol.read(len)); }
    bool command(uint8_t c)
    {
        frame.comnd = c;
        return failed(protocol.perform_idempotent_80(url.get(), &frame));
    }
    bool write(const std::string &s)
    {
        tx = s;
        return failed(protocol.write(tx.length()));
    }
    uint8_t status_error()
    {
        NetworkStatus ns;
        protocol.status(&ns);
        return (uint8_t)ns.error;
    }
    int error() { return (int)protocol.error; }
    int waiting()
    {
        NetworkStatus ns;
        protocol.status(&ns);
        return ns.rxBytesWaiting;
    }
};

static const uint8_t RENAME = 0x20, DEL = 0x21, LOCK = 0x23, UNLOCK = 0x24, MKDIR = 0x2A, RMDIR = 0x2B;
static const uint8_t READ = 4, WRITE = 8;

// The device as the C64 drives it: a command on channel 15, then its status.
class Device : public iecNetwork
{
public:
    Device() : iecNetwork(16) {}
    using iecNetwork::open;
    using iecNetwork::close;
    std::string read_all(uint8_t channel)
    {
        std::string all;
        uint8_t byte;
        bool eoi;
        while (read(channel, &byte, 1, &eoi) == 1)
            all += (char)byte;
        return all;
    }
    std::string command(const std::string &petscii)
    {
        execute(petscii.c_str());
        return status();
    }
    std::string status()
    {
        char line[128];
        bool eoi;
        getStatusData(line, sizeof(line), &eoi);
        return line;
    }
};

// The status line the C64 reads.
static std::string status_line(nDevStatus_t error, std::string msg)
{
    return std::to_string((uint8_t)error) + "," + mstr::toPETSCII2(msg) + ",00,00\r\n";
}
static const std::string STATUS_OK = status_line((nDevStatus_t)0, "ok");

// ---------------------------------------------------------------- SMB

void test_smb_rename()
{
    files["dir/old.prg"] = "x";
    Channel<NetworkProtocolSMB> ch("smb://srv/share/dir/old.prg,new.prg");
    TEST_ASSERT_FALSE(ch.command(RENAME));
    TEST_ASSERT_TRUE(called("rename dir/old.prg dir/new.prg"));
    TEST_ASSERT_EQUAL(1, files.count("dir/new.prg"));
    TEST_ASSERT_EQUAL(0, sessions);
}

void test_smb_del()
{
    files["dir/a.prg"] = "x";
    Channel<NetworkProtocolSMB> ch("smb://srv/share/dir/a.prg");
    TEST_ASSERT_FALSE(ch.command(DEL));
    TEST_ASSERT_TRUE(called("remove dir/a.prg"));
    TEST_ASSERT_EQUAL(0, files.size());
    TEST_ASSERT_EQUAL(0, sessions);
}

void test_smb_rmdir_of_a_folder_that_is_not_empty()
{
    dirs = {"empty", "full"};
    files["full/a.prg"] = "x";

    Channel<NetworkProtocolSMB> empty("smb://srv/share/empty");
    TEST_ASSERT_FALSE(empty.command(RMDIR));

    Channel<NetworkProtocolSMB> full("smb://srv/share/full");
    TEST_ASSERT_TRUE(full.command(RMDIR));
    TEST_ASSERT_EQUAL(NDEV_STATUS::GENERAL, full.error());
    TEST_ASSERT_EQUAL(0, sessions);
}

void test_smb_filesystem_remove_of_a_folder_that_is_not_empty()
{
    dirs = {"empty", "full"};
    files["full/a.prg"] = "x";
    FileSystemSMB fs;
    TEST_ASSERT_TRUE(fs.start("smb://srv/share"));

    TEST_ASSERT_TRUE(fs.remove("empty"));
    TEST_ASSERT_FALSE(fs.remove("full"));
    TEST_ASSERT_TRUE(fs.remove("full/a.prg"));
    TEST_ASSERT_TRUE(fs.remove("full"));
}

void test_smb_command_errors()
{
    static const struct { Refusal why; nDevStatus_t error; } want[] = {
        {NOT_FOUND, NDEV_STATUS::FILE_NOT_FOUND}, {EXISTS, NDEV_STATUS::FILE_EXISTS},
        {DENIED, NDEV_STATUS::ACCESS_DENIED}, {FULL, NDEV_STATUS::NO_SPACE_ON_DEVICE},
        {BROKEN, NDEV_STATUS::GENERAL}};
    for (auto &w : want)
        for (uint8_t c : {RENAME, DEL, MKDIR, RMDIR})
        {
            refusal = w.why;
            Channel<NetworkProtocolSMB> ch("smb://srv/share/a,b");
            TEST_ASSERT_TRUE(ch.command(c));
            TEST_ASSERT_EQUAL(w.error, ch.error());
            TEST_ASSERT_EQUAL(0, sessions);
        }
}

void test_smb_command_on_the_share_itself()
{
    for (uint8_t c : {RENAME, DEL, MKDIR, RMDIR})
    {
        Channel<NetworkProtocolSMB> ch("smb://srv/share");
        TEST_ASSERT_TRUE(ch.command(c));
        TEST_ASSERT_EQUAL(NDEV_STATUS::INVALID_DEVICESPEC, ch.error());
    }
    TEST_ASSERT_FALSE(called("remove "));
    TEST_ASSERT_EQUAL(0, sessions);
}

void test_smb_command_when_the_mount_fails()
{
    connect_refusal = DENIED;
    for (uint8_t c : {RENAME, DEL, MKDIR, RMDIR})
    {
        calls.clear();
        Channel<NetworkProtocolSMB> ch("smb://srv/share/a,b");
        TEST_ASSERT_TRUE(ch.command(c));
        TEST_ASSERT_EQUAL(NDEV_STATUS::ACCESS_DENIED, ch.error());
        TEST_ASSERT_EQUAL_MESSAGE(1, calls.size(), "went on without a connection");
    }
}

void test_smb_open_errors()
{
    Channel<NetworkProtocolSMB> missing("smb://srv/share/none.prg");
    TEST_ASSERT_TRUE(missing.open(READ));
    TEST_ASSERT_EQUAL(NDEV_STATUS::FILE_NOT_FOUND, missing.error());
    TEST_ASSERT_EQUAL(0, sessions);

    refusal = DENIED;
    Channel<NetworkProtocolSMB> denied("smb://srv/share/new.prg");
    TEST_ASSERT_TRUE(denied.open(WRITE));
    TEST_ASSERT_EQUAL(NDEV_STATUS::ACCESS_DENIED, denied.error());
    TEST_ASSERT_EQUAL(0, sessions);
}

void test_smb_write_replaces_the_file()
{
    files["a.txt"] = "a long old text";
    Channel<NetworkProtocolSMB> ch("smb://srv/share/a.txt");
    TEST_ASSERT_FALSE(ch.open(WRITE));
    TEST_ASSERT_FALSE(ch.write("new"));
    ch.protocol.close();
    TEST_ASSERT_EQUAL_STRING("new", files["a.txt"].c_str());
}

void test_smb_write_error_reaches_the_status()
{
    Channel<NetworkProtocolSMB> ch("smb://srv/share/a.txt");
    TEST_ASSERT_FALSE(ch.open(WRITE));
    TEST_ASSERT_FALSE(ch.write("one"));
    TEST_ASSERT_EQUAL(NDEV_STATUS::SUCCESS, ch.status_error());
    refusal = FULL;
    TEST_ASSERT_TRUE(ch.write("two"));
    TEST_ASSERT_EQUAL(NDEV_STATUS::NO_SPACE_ON_DEVICE, ch.status_error());
    refusal = NONE;
    ch.tx.clear();
    TEST_ASSERT_FALSE(ch.write("three"));
    TEST_ASSERT_EQUAL(NDEV_STATUS::SUCCESS, ch.status_error());
}

void test_smb_lock_is_not_implemented()
{
    Channel<NetworkProtocolSMB> ch("smb://srv/share/a");
    TEST_ASSERT_TRUE(ch.command(LOCK));
    TEST_ASSERT_EQUAL(NDEV_STATUS::NOT_IMPLEMENTED, ch.error());
}

// ---------------------------------------------------------------- FTP

void test_ftp_login()
{
    files["/a"] = "x";
    Channel<NetworkProtocolFTP> anon("ftp://srv/a");
    TEST_ASSERT_FALSE(anon.open(READ));
    TEST_ASSERT_TRUE(called("connect srv:21 anonymous fujinet@fujinet.online"));

    Channel<NetworkProtocolFTP> url("ftp://joe:secret@srv:2121/a");
    TEST_ASSERT_FALSE(url.open(READ));
    TEST_ASSERT_TRUE(called("connect srv:2121 joe secret"));

    Channel<NetworkProtocolFTP> command("ftp://srv/a");
    command.user = "ann";
    command.pass = "pw";
    command.protocol.login = &command.user;
    command.protocol.password = &command.pass;
    TEST_ASSERT_FALSE(command.open(READ));
    TEST_ASSERT_TRUE(called("connect srv:21 ann pw"));
}

void test_ftp_commands()
{
    files["/dir/old.prg"] = files["/dir/a.prg"] = "x";
    dirs = {"/dir/gone"};
    TEST_ASSERT_FALSE(Channel<NetworkProtocolFTP>("ftp://srv/dir/old.prg,new.prg").command(RENAME));
    TEST_ASSERT_TRUE(called("rename /dir/old.prg /dir/new.prg"));
    TEST_ASSERT_FALSE(Channel<NetworkProtocolFTP>("ftp://srv/dir/a.prg").command(DEL));
    TEST_ASSERT_TRUE(called("remove /dir/a.prg"));
    TEST_ASSERT_FALSE(Channel<NetworkProtocolFTP>("ftp://srv/dir/sub").command(MKDIR));
    TEST_ASSERT_TRUE(called("mkdir /dir/sub"));
    TEST_ASSERT_FALSE(Channel<NetworkProtocolFTP>("ftp://srv/dir/gone").command(RMDIR));
    TEST_ASSERT_TRUE(called("rmdir /dir/gone"));
    TEST_ASSERT_EQUAL(0, sessions);
}

void test_ftp_command_errors()
{
    for (uint8_t c : {RENAME, DEL, MKDIR, RMDIR})
    {
        refusal = NOT_FOUND;
        Channel<NetworkProtocolFTP> ch("ftp://srv/a,b");
        TEST_ASSERT_TRUE(ch.command(c));
        TEST_ASSERT_EQUAL(NDEV_STATUS::FILE_NOT_FOUND, ch.error());
        TEST_ASSERT_EQUAL(0, sessions);

        refusal = NONE;
        connect_refusal = DENIED; // 530
        calls.clear();
        Channel<NetworkProtocolFTP> denied("ftp://srv/a,b");
        TEST_ASSERT_TRUE(denied.command(c));
        TEST_ASSERT_EQUAL(NDEV_STATUS::INVALID_USERNAME_OR_PASSWORD, denied.error());
        TEST_ASSERT_EQUAL(1, calls.size());
        connect_refusal = NONE;
    }
}

void test_ftp_failed_open_logs_out()
{
    Channel<NetworkProtocolFTP> ch("ftp://srv/none");
    TEST_ASSERT_TRUE(ch.open(READ));
    TEST_ASSERT_EQUAL(NDEV_STATUS::FILE_NOT_FOUND, ch.error());
    TEST_ASSERT_EQUAL(0, sessions);
}

// ---------------------------------------------------------------- TNFS

void test_tnfs_write_stops_at_an_error()
{
    Channel<NetworkProtocolTNFS> ch("tnfs://srv/a");
    TEST_ASSERT_FALSE(ch.open(WRITE));
    refusal = FULL;
    TEST_ASSERT_TRUE(ch.write("text"));
    TEST_ASSERT_TRUE(called("write /a"));
    TEST_ASSERT_EQUAL(NDEV_STATUS::NO_SPACE_ON_DEVICE, ch.status_error());
}

void test_tnfs_commands()
{
    files["/old"] = files["/a"] = "x";
    dirs = {"/gone"};
    TEST_ASSERT_FALSE(Channel<NetworkProtocolTNFS>("tnfs://srv/old,new").command(RENAME));
    TEST_ASSERT_TRUE(called("rename /old /new"));
    TEST_ASSERT_FALSE(Channel<NetworkProtocolTNFS>("tnfs://srv/a").command(LOCK));
    TEST_ASSERT_TRUE(called("lock /a"));
    TEST_ASSERT_FALSE(Channel<NetworkProtocolTNFS>("tnfs://srv/a").command(UNLOCK));
    TEST_ASSERT_TRUE(called("unlock /a"));
    TEST_ASSERT_FALSE(Channel<NetworkProtocolTNFS>("tnfs://srv/a").command(DEL));
    TEST_ASSERT_FALSE(Channel<NetworkProtocolTNFS>("tnfs://srv/sub").command(MKDIR));
    TEST_ASSERT_FALSE(Channel<NetworkProtocolTNFS>("tnfs://srv/gone").command(RMDIR));
    TEST_ASSERT_EQUAL_MESSAGE(0, sessions, "left mounted");
}

void test_tnfs_command_when_the_mount_fails()
{
    connect_refusal = REFUSED;
    for (uint8_t c : {RENAME, DEL, LOCK, UNLOCK, MKDIR, RMDIR})
    {
        calls.clear();
        Channel<NetworkProtocolTNFS> ch("tnfs://srv/a,b");
        TEST_ASSERT_TRUE(ch.command(c));
        TEST_ASSERT_EQUAL(NDEV_STATUS::GENERAL_TIMEOUT, ch.error());
        TEST_ASSERT_EQUAL_MESSAGE(1, calls.size(), "went on without a mount");
    }
}

void test_tnfs_failed_open_unmounts()
{
    Channel<NetworkProtocolTNFS> ch("tnfs://srv/none");
    TEST_ASSERT_TRUE(ch.open(READ));
    TEST_ASSERT_EQUAL(NDEV_STATUS::FILE_NOT_FOUND, ch.error());
    TEST_ASSERT_EQUAL(0, sessions);
}

void test_a_cut_name_is_refused()
{
    // The URL parser ends the path at # and ?
    files["/a"] = files["a"] = "x";
    TEST_ASSERT_TRUE(Channel<NetworkProtocolTNFS>("tnfs://srv/a#1").command(DEL));
    TEST_ASSERT_TRUE(Channel<NetworkProtocolFTP>("ftp://srv/a?").command(DEL));
    TEST_ASSERT_TRUE(Channel<NetworkProtocolSMB>("smb://srv/share/a#1").command(DEL));
    TEST_ASSERT_EQUAL(2, files.size());
}

// ---------------------------------------------------------------- the device

// Unshifted letters, as the C64 sends them. The paths arrive in lower case.
void test_device_rename()
{
    files["/old.prg"] = files["old.prg"] = "x";
    Device n;
    TEST_ASSERT_EQUAL_STRING(STATUS_OK.c_str(), n.command("RENAME,TNFS://SRV/OLD.PRG,NEW.PRG").c_str());
    TEST_ASSERT_TRUE(called("rename /old.prg /new.prg"));
    TEST_ASSERT_EQUAL_STRING(STATUS_OK.c_str(), n.command("REN,SMB://SRV/SHARE/OLD.PRG,NEW.PRG").c_str());
    TEST_ASSERT_TRUE(called("rename old.prg new.prg"));
}

void test_device_mkdir_and_rmdir()
{
    Device n;
    for (std::string url : {"TNFS://SRV/SUB", "FTP://SRV/SUB", "SMB://SRV/SHARE/SUB"})
    {
        TEST_ASSERT_EQUAL_STRING(STATUS_OK.c_str(), n.command("MKDIR," + url).c_str());
        TEST_ASSERT_EQUAL(1, dirs.size());
        TEST_ASSERT_EQUAL_MESSAGE(0, files.size(), "created a file as well");
        TEST_ASSERT_EQUAL_STRING(STATUS_OK.c_str(), n.command("RMDIR," + url).c_str());
        TEST_ASSERT_EQUAL(0, dirs.size());
    }
}

void test_device_del()
{
    files["/a"] = "x";
    Device n;
    TEST_ASSERT_EQUAL_STRING(STATUS_OK.c_str(), n.command("DEL,FTP://SRV/A").c_str());
    TEST_ASSERT_EQUAL(0, files.size());
    TEST_ASSERT_EQUAL(0, handles);
    TEST_ASSERT_EQUAL(0, sessions);
}

void test_device_del_does_not_create_the_file()
{
    Device n;
    TEST_ASSERT_EQUAL_STRING(status_line(NDEV_STATUS::FILE_NOT_FOUND, "file not found").c_str(),
                             n.command("DEL,TNFS://SRV/A").c_str());
    TEST_ASSERT_EQUAL(0, files.size());
}

void test_device_leaves_an_open_file_alone()
{
    files["/a"] = "x";
    Device n;
    n.open(2, "TNFS://SRV/OUT", 14);
    TEST_ASSERT_EQUAL(1, handles);
    n.command("DEL,TNFS://SRV/A");
    TEST_ASSERT_EQUAL(0, files.count("/a"));
    TEST_ASSERT_EQUAL(1, handles);
    TEST_ASSERT_EQUAL(1, sessions);
}

void test_device_keeps_capitals()
{
    files["/Read Me"] = "x";
    Device n;
    // $D2 is a shifted R, $CD a shifted M
    TEST_ASSERT_EQUAL_STRING(STATUS_OK.c_str(), n.command("DEL,TNFS://SRV/\xD2" "EAD \xCD" "E").c_str());
    TEST_ASSERT_TRUE(called("remove /Read Me"));
}

void test_device_reports_a_failure()
{
    dirs = {"/sub"};
    Device n;
    TEST_ASSERT_EQUAL_STRING(status_line(NDEV_STATUS::FILE_EXISTS, "protocol error #151").c_str(),
                             n.command("MKDIR,TNFS://SRV/SUB").c_str());
    TEST_ASSERT_EQUAL_STRING(status_line(NDEV_STATUS::NOT_IMPLEMENTED, "protocol error #146").c_str(),
                             n.command("LOCK,FTP://SRV/A").c_str());
    TEST_ASSERT_EQUAL_STRING(status_line(NDEV_STATUS::INVALID_DEVICESPEC, "protocol error #165").c_str(),
                             n.command("RENAME,TNFS://SRV/A").c_str());
    TEST_ASSERT_EQUAL_STRING(status_line(NDEV_STATUS::FILE_NOT_FOUND, "file not found").c_str(),
                             n.command("DEL,NONE://SRV/A").c_str());
}

// Written out byte for byte: PETSCII $41-$5A are the letters a C64 shows as
// capitals, and an error over 127 is a positive number.
void test_device_status_is_petscii()
{
    Device n;
    TEST_ASSERT_EQUAL_STRING("0,OK,00,00\r\n", n.command("MKDIR,TNFS://SRV/SUB").c_str());
    TEST_ASSERT_EQUAL_STRING("151,PROTOCOL ERROR #151,00,00\r\n", n.command("MKDIR,TNFS://SRV/SUB").c_str());
    TEST_ASSERT_EQUAL_STRING("170,FILE NOT FOUND,00,00\r\n", n.command("DEL,TNFS://SRV/A").c_str());

    // A capital in a name is a shifted letter, and reading the status clears it.
    TEST_ASSERT_EQUAL_STRING("1,TNFS://SRV/\xC1/,02,00\r\n", n.command("CD,2,TNFS://SRV/\xC1/").c_str());
    TEST_ASSERT_EQUAL_STRING("0,OK,00,00\r\n", n.status().c_str());
}

void test_device_status_channel_message()
{
    Device n;
    TEST_ASSERT_EQUAL_STRING("165,CHANNEL # REQUIRED,15,00\r\n", n.command("STATUS").c_str());
    TEST_ASSERT_EQUAL_STRING("1,ACTIVE STATUS CHANNEL SET,02,00\r\n", n.command("STATUS,2").c_str());
}

void test_device_login_without_a_password()
{
    Device n;
    TEST_ASSERT_EQUAL_STRING("1,LOGIN SET FOR CHANNEL 0,00,00\r\n", n.command("LOGIN,0,ANN").c_str());
    n.command("DEL,FTP://SRV/A");
    TEST_ASSERT_TRUE(called("connect srv:21 ann "));
}

void test_device_openparams_needs_all_of_them()
{
    Device n;
    TEST_ASSERT_EQUAL_STRING("165,INVALID # OF PARAMETERS,00,00\r\n", n.command("OPENPARAMS,2,6").c_str());
    TEST_ASSERT_EQUAL_STRING("207,NO ACTIVE PROTOCOL,02,00\r\n", n.command("OPENPARAMS,2,6,0").c_str());
}

void test_device_settrans_without_a_mode()
{
    Device n;
    TEST_ASSERT_EQUAL_STRING("165,NO MODE SPECIFIED,00,00\r\n", n.command("SETTRANS,2").c_str());
}

void test_device_json_on_a_closed_channel()
{
    Device n;
    TEST_ASSERT_EQUAL_STRING("207,NO ACTIVE PROTOCOL,02,00\r\n", n.command("JSONPARSE,2").c_str());
    TEST_ASSERT_EQUAL_STRING("207,NO ACTIVE PROTOCOL,02,00\r\n", n.command("JQ,2,/A").c_str());
}

void test_device_biteparse_size()
{
    Device n;
    TEST_ASSERT_EQUAL_STRING("165,BITE SIZE TOO SMALL,02,00\r\n", n.command("BITEPARSE,2,2").c_str());
}

void test_device_cd_up()
{
    Device n;
    TEST_ASSERT_EQUAL_STRING("1,,02,00\r\n", n.command("CD,2,..").c_str());
    n.command("CD,2,TNFS://SRV/A/B/");
    TEST_ASSERT_EQUAL_STRING("1,TNFS://SRV/A/,02,00\r\n", n.command("CD,2,..").c_str());
}

void test_tnfs_port()
{
    Channel<NetworkProtocolTNFS>("tnfs://srv:16999/a").open(READ);
    TEST_ASSERT_EQUAL(16999, tnfs_port);
    Channel<NetworkProtocolTNFS>("tnfs://srv/a").open(READ);
    TEST_ASSERT_EQUAL(16384, tnfs_port);
}

void test_smb_credentials()
{
    files["share/a"] = "x";
    {
        Channel<NetworkProtocolSMB> c("smb://joe:se:cret@srv/share/a");
        c.open(READ);
        TEST_ASSERT_TRUE(called("connect srv share joe"));
        TEST_ASSERT_EQUAL_STRING("se:cret", smb_password.c_str());
    }
    {
        // the link comes before the login command
        Channel<NetworkProtocolSMB> c("smb://amy:one@srv/share/a");
        c.user = "ann";
        c.pass = "pw";
        c.protocol.login = &c.user;
        c.protocol.password = &c.pass;
        c.open(READ);
        TEST_ASSERT_TRUE(called("connect srv share amy"));
        TEST_ASSERT_EQUAL_STRING("one", smb_password.c_str());
    }
    {
        Channel<NetworkProtocolSMB> c("smb://srv/share/a");
        c.user = "ann";
        c.pass = "pw";
        c.protocol.login = &c.user;
        c.protocol.password = &c.pass;
        c.open(READ);
        TEST_ASSERT_TRUE(called("connect srv share ann"));
        TEST_ASSERT_EQUAL_STRING("pw", smb_password.c_str());
    }
    {
        // a user alone is passed on without a password
        smb_password = "none set";
        Channel<NetworkProtocolSMB>("smb://bob@srv/share/a").open(READ);
        TEST_ASSERT_TRUE(called("connect srv share bob"));
        TEST_ASSERT_EQUAL_STRING("none set", smb_password.c_str());
    }
}

// ---------------------------------------------------------------- directories
static void assert_text(const std::string &want, const std::string &got)
{
    TEST_ASSERT_EQUAL_STRING(want.c_str(), got.c_str());
}

// A listing as fujinet-lib asks for it: 1, the open mode and the translation in
// front of the URL.
static std::string listing(const std::string &how, const std::string &url = "TNFS://SRV/D/")
{
    dirs = {"/d/sub"};
    files = {{"/d/a long name.prg", std::string(3000, 'x')}, {"/d/b.txt", "x"}};
    Device n;
    std::string name = "\x01" + how + url;
    n.open(2, name.c_str(), name.size());
    std::string all = n.read_all(2);
    n.close(2);
    TEST_ASSERT_EQUAL(0, sessions);
    return all;
}

void test_directory_short_names()
{
    assert_text("/ SUB     DIR 001\x9B\n"
                "  ALONGNB5PRG 011\x9B\n"
                "  B       TXT 001\x9B\n", listing("\x06\x01"));
}

static const char *LONG_NAMES = "sub/                               0 \r\n"
                                "a long name.prg                   2K \r\n"
                                "b.txt                              1 \r\n";

void test_directory_long_names()
{
    assert_text(LONG_NAMES, listing("\x06\x80"));
}

void test_directory_80_columns()
{
    std::string all = listing("\x06\x81");
    TEST_ASSERT_EQUAL(0, all.find("\xD8\xD9 sub   ")); // the folder icon of an Apple II
    TEST_ASSERT_EQUAL(3 * 82, all.size());
}

void test_directory_alternate_mode()
{
    assert_text(LONG_NAMES, listing("\x07\x80"));
}

void test_directory_pattern()
{
    listing("\x06\x80", "TNFS://SRV/D/B.TXT");
    TEST_ASSERT_TRUE(called("list /d/ b.txt"));
    listing("\x06\x80", "TNFS://SRV/D/*.*");
    TEST_ASSERT_TRUE(called("list /d/ *"));
}

// A directory read in parts, as the HTTP one is, takes the format set while it is open
struct InParts : NetworkProtocolTNFS
{
    using NetworkProtocolTNFS::NetworkProtocolTNFS;
    bool is_dir_streamed() override { return true; }
};

void test_directory_format_changed_while_reading()
{
    for (int i = 100; i < 160; i++)
        files["/file" + std::to_string(i) + ".prg"] = "x";
    Channel<InParts> ch("tnfs://srv/");
    TEST_ASSERT_FALSE(ch.open(6, 0x80));
    std::string all;
    while (!ch.read(100))
    {
        if (ch.rx.empty())
            break;
        all += ch.rx;
        ch.rx.clear();
        ch.set_params(6, 1);
    }
    TEST_ASSERT_TRUE(all.find("file100.prg                        1") != std::string::npos);
    TEST_ASSERT_TRUE(all.find("  FILE159 PRG 001") != std::string::npos);
}

// ---------------------------------------------------------------- short names

void test_short_name_finds_the_long_one()
{
    files["/d/a long name.prg"] = "text";
    Channel<NetworkProtocolTNFS> ch("tnfs://srv/d/" + util_crunch("a long name.prg"));
    TEST_ASSERT_FALSE(ch.open(READ));
    assert_text("/d/a long name.prg", tnfs_path);
    TEST_ASSERT_EQUAL(4, ch.waiting());
    ch.protocol.close();
    TEST_ASSERT_EQUAL(0, handles);
}

void test_short_name_in_append_is_left_alone()
{
    files["/d/a long name.prg"] = "text";
    std::string name = "/d/" + util_crunch("a long name.prg");
    Channel<NetworkProtocolTNFS> ch("tnfs://srv" + name);
    TEST_ASSERT_FALSE(ch.open(9));
    assert_text(name, tnfs_path);
    TEST_ASSERT_FALSE(called("list "));
}

int main(int, char **)
{
    UNITY_BEGIN();
    RUN_TEST(test_smb_rename);
    RUN_TEST(test_smb_del);
    RUN_TEST(test_smb_rmdir_of_a_folder_that_is_not_empty);
    RUN_TEST(test_smb_filesystem_remove_of_a_folder_that_is_not_empty);
    RUN_TEST(test_smb_command_errors);
    RUN_TEST(test_smb_command_on_the_share_itself);
    RUN_TEST(test_smb_command_when_the_mount_fails);
    RUN_TEST(test_smb_open_errors);
    RUN_TEST(test_smb_write_replaces_the_file);
    RUN_TEST(test_smb_write_error_reaches_the_status);
    RUN_TEST(test_smb_lock_is_not_implemented);
    RUN_TEST(test_ftp_login);
    RUN_TEST(test_ftp_commands);
    RUN_TEST(test_ftp_command_errors);
    RUN_TEST(test_ftp_failed_open_logs_out);
    RUN_TEST(test_tnfs_write_stops_at_an_error);
    RUN_TEST(test_tnfs_commands);
    RUN_TEST(test_tnfs_command_when_the_mount_fails);
    RUN_TEST(test_tnfs_failed_open_unmounts);
    RUN_TEST(test_a_cut_name_is_refused);
    RUN_TEST(test_device_rename);
    RUN_TEST(test_device_mkdir_and_rmdir);
    RUN_TEST(test_device_del);
    RUN_TEST(test_device_del_does_not_create_the_file);
    RUN_TEST(test_device_leaves_an_open_file_alone);
    RUN_TEST(test_device_keeps_capitals);
    RUN_TEST(test_device_reports_a_failure);
    RUN_TEST(test_device_status_is_petscii);
    RUN_TEST(test_device_status_channel_message);
    RUN_TEST(test_device_login_without_a_password);
    RUN_TEST(test_device_openparams_needs_all_of_them);
    RUN_TEST(test_device_settrans_without_a_mode);
    RUN_TEST(test_device_json_on_a_closed_channel);
    RUN_TEST(test_device_biteparse_size);
    RUN_TEST(test_device_cd_up);
    RUN_TEST(test_tnfs_port);
    RUN_TEST(test_smb_credentials);
    RUN_TEST(test_directory_short_names);
    RUN_TEST(test_directory_long_names);
    RUN_TEST(test_directory_80_columns);
    RUN_TEST(test_directory_alternate_mode);
    RUN_TEST(test_directory_pattern);
    RUN_TEST(test_directory_format_changed_while_reading);
    RUN_TEST(test_short_name_finds_the_long_one);
    RUN_TEST(test_short_name_in_append_is_left_alone);
    return UNITY_END();
}
