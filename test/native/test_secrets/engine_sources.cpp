// The secrets store, the move to it and the Wi-Fi passwords, built from the real source files.
#include "../../../lib/utils/secrets.cpp"

// secrets_move.cpp sees a readdir() that can fail and a power cut: once movesLeft
// changes were made, no file is moved or removed any more.
#include <cerrno>
#include <cstdio>
#include <dirent.h>
#include <sys/stat.h>
bool readdirFails = false;
int movesLeft = -1; // no cut
static struct dirent *testReaddir(DIR *d)
{
    if (!readdirFails) return readdir(d);
    errno = EIO;
    return nullptr;
}
static bool cut()
{
    errno = EIO;
    if (movesLeft == 0) return true;
    if (movesLeft > 0) movesLeft--;
    return false;
}
static int testRename(const char *from, const char *to) { return cut() ? -1 : ::rename(from, to); }
static int testRemove(const char *path)
{
    struct stat st;
    if (lstat(path, &st) != 0) return ::remove(path); // nothing there: not a change
    return cut() ? -1 : ::remove(path);
}
#define readdir(d) testReaddir(d)
#define rename(from, to) testRename(from, to)
#define remove(path) testRemove(path)
#include "../../../lib/utils/secrets_move.cpp"
#undef readdir
#undef rename
#undef remove

#include "../../../lib/config/wifi_secrets.cpp"
#include "../../../lib/config-ml/config_secrets.cpp"
