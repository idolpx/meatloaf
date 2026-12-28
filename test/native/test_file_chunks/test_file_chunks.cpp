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

// FileHandlerSMB / FileHandlerNFS transfers that need more than one server call.
//
// smb2_read() and nfs_read() (and the writes) move at most the server's
// per-call limit, so the handlers loop. The loop used to pass the start of the
// caller's buffer every time: the data was scrambled while the returned count
// said the whole transfer had worked. The libsmb2/libnfs calls are replaced
// here by a fake server with a small limit; the handlers are the real ones.

#include <unity.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

#include "../../../lib/FileSystem/fnFileNFS.h"
#include "../../../lib/FileSystem/fnFileSMB.h"

static const size_t IO_LIMIT = 1024;
static const size_t LEN = 2 * IO_LIMIT + 100; // two full calls and a partial one

static std::vector<uint8_t> server_file;
static size_t server_pos;
static size_t server_room; // bytes the server still accepts; a write then returns 0
static int server_calls;

static int server_read(void *buf, size_t count)
{
    server_calls++;
    count = std::min({count, IO_LIMIT, server_file.size() - server_pos});
    memcpy(buf, server_file.data() + server_pos, count);
    server_pos += count;
    return (int)count;
}

static int server_write(const void *buf, size_t count)
{
    // A handler that retries a 0 forever would hang the suite
    if (++server_calls > 100)
        TEST_FAIL_MESSAGE("write loop does not end when the server accepts nothing");
    count = std::min({count, IO_LIMIT, server_room});
    const uint8_t *p = (const uint8_t *)buf;
    server_file.insert(server_file.end(), p, p + count);
    server_room -= count;
    return (int)count;
}

int smb2_read(struct smb2_context *, struct smb2fh *, uint8_t *buf, uint32_t count) { return server_read(buf, count); }
int smb2_write(struct smb2_context *, struct smb2fh *, const uint8_t *buf, uint32_t count) { return server_write(buf, count); }
int smb2_close(struct smb2_context *, struct smb2fh *) { return 0; }
int smb2_fsync(struct smb2_context *, struct smb2fh *) { return 0; }
int64_t smb2_lseek(struct smb2_context *, struct smb2fh *, int64_t, int, uint64_t *) { return 0; }
const char *smb2_get_error(struct smb2_context *) { return ""; }

int nfs_read(struct nfs_context *, struct nfsfh *, void *buf, size_t count) { return server_read(buf, count); }
int nfs_write(struct nfs_context *, struct nfsfh *, const void *buf, size_t count) { return server_write(buf, count); }
int nfs_close(struct nfs_context *, struct nfsfh *) { return 0; }
int nfs_fsync(struct nfs_context *, struct nfsfh *) { return 0; }
int nfs_lseek(struct nfs_context *, struct nfsfh *, int64_t, int, uint64_t *) { return 0; }
char *nfs_get_error(struct nfs_context *) { return (char *)""; }

// fnFile*.cpp log through this in a debug build
void util_debug_printf(const char *, ...) {}

// The handlers only pass these on to the calls above
static struct smb2_context *const SMB = (struct smb2_context *)1;
static struct smb2fh *const SMB_FH = (struct smb2fh *)1;
static struct nfs_context *const NFS = (struct nfs_context *)1;
static struct nfsfh *const NFS_FH = (struct nfsfh *)1;

static std::vector<uint8_t> pattern()
{
    std::vector<uint8_t> data(LEN);
    for (size_t i = 0; i < LEN; i++)
        data[i] = (uint8_t)(i ^ (i >> 8)); // differs from chunk to chunk
    return data;
}

void setUp()
{
    server_file.clear();
    server_pos = 0;
    server_room = SIZE_MAX;
    server_calls = 0;
}
void tearDown() {}

static void check_read(FileHandler &fh)
{
    server_file = pattern();
    std::vector<uint8_t> buf(LEN);
    TEST_ASSERT_EQUAL(LEN, fh.read(buf.data(), 1, LEN));
    TEST_ASSERT_EQUAL(3, server_calls);
    TEST_ASSERT_EQUAL_MEMORY(server_file.data(), buf.data(), LEN);
}

static void check_write(FileHandler &fh)
{
    std::vector<uint8_t> data = pattern();
    TEST_ASSERT_EQUAL(LEN, fh.write(data.data(), 1, LEN));
    TEST_ASSERT_EQUAL(3, server_calls);
    TEST_ASSERT_EQUAL(LEN, server_file.size());
    TEST_ASSERT_EQUAL_MEMORY(data.data(), server_file.data(), LEN);
}

static void check_write_stops(FileHandler &fh)
{
    std::vector<uint8_t> data = pattern();
    server_room = IO_LIMIT;
    TEST_ASSERT_EQUAL(IO_LIMIT, fh.write(data.data(), 1, LEN));
}

void test_smb_read_in_chunks() { FileHandlerSMB fh(SMB, SMB_FH); check_read(fh); }
void test_smb_write_in_chunks() { FileHandlerSMB fh(SMB, SMB_FH); check_write(fh); }
void test_smb_write_stops_when_nothing_is_accepted() { FileHandlerSMB fh(SMB, SMB_FH); check_write_stops(fh); }
void test_nfs_read_in_chunks() { FileHandlerNFS fh(NFS, NFS_FH); check_read(fh); }
void test_nfs_write_in_chunks() { FileHandlerNFS fh(NFS, NFS_FH); check_write(fh); }
void test_nfs_write_stops_when_nothing_is_accepted() { FileHandlerNFS fh(NFS, NFS_FH); check_write_stops(fh); }

int main(int, char **)
{
    UNITY_BEGIN();
    RUN_TEST(test_smb_read_in_chunks);
    RUN_TEST(test_smb_write_in_chunks);
    RUN_TEST(test_smb_write_stops_when_nothing_is_accepted);
    RUN_TEST(test_nfs_read_in_chunks);
    RUN_TEST(test_nfs_write_in_chunks);
    RUN_TEST(test_nfs_write_stops_when_nothing_is_accepted);
    return UNITY_END();
}
