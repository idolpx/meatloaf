
#include "fnFile.h"

#include <cerrno>
#include <cstdio>

#include "../../include/debug.h"

// nothing to do in base class

FileHandler::~FileHandler() {};

bool FileHandler::seek_target(long off, int whence, long position, long size, long *target)
{
    long base = -1;
    switch (whence)
    {
    case SEEK_SET:
        base = 0;
        break;
    case SEEK_CUR:
        base = position;
        break;
    case SEEK_END:
        base = size;
        break;
    }

    if (base < 0 || base + off < 0)
    {
        Debug_printf("FileHandler::seek_target - invalid seek: %ld from %d\r\n", off, whence);
        errno = EINVAL;
        return false;
    }
    *target = base + off;
    return true;
}
