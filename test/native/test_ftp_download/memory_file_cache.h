// A FileCache that keeps the last file in memory, instead of lib/FileSystem/fnFileCache.cpp.
#pragma once

#include <string>

#include "../../../lib/FileSystem/fnFileCache.h"

class MemoryFile : public FileHandler
{
    std::string _data;
    size_t _pos = 0;

public:
    explicit MemoryFile(const std::string &data) : _data(data) {}
    int close(bool destroy) override
    {
        if (destroy)
            delete this;
        return 0;
    }
    int seek(long int, int) override { return -1; }
    long int tell() override { return _pos; }
    size_t read(void *ptr, size_t size, size_t n) override
    {
        size_t len = _data.copy((char *)ptr, size * n, _pos);
        _pos += len;
        return len / size;
    }
    size_t write(const void *, size_t, size_t) override { return 0; }
    int flush() override { return 0; }
};

static std::string cached;

FileHandler *FileCache::open(const char *, const char *, const char *) { return nullptr; }
fc_handle *FileCache::create(const char *, const char *, int, int)
{
    cached.clear();
    return new fc_handle();
}
size_t FileCache::write(fc_handle *, const void *data, size_t len)
{
    cached.append((const char *)data, len);
    return len;
}
FileHandler *FileCache::reopen(fc_handle *fc, const char *)
{
    delete fc;
    return new MemoryFile(cached);
}
void FileCache::remove(fc_handle *fc) { delete fc; }
void FileCache::discard(const char *, const char *) {}
