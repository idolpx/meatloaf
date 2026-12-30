// The readv() that libsmb2 brings along for the ESP32, on a fake socket.
#include "readv_fake.h"

#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>

struct iovec { void *iov_base; size_t iov_len; };

static const uint8_t *incoming;
static size_t incoming_left;
static size_t memory_left;

static void *fake_malloc(size_t size)
{
    return size > memory_left ? NULL : malloc(size);
}

static ssize_t fake_read(int fd, void *buf, size_t size)
{
    if (size > incoming_left)
        size = incoming_left;
    memcpy(buf, incoming, size);
    incoming += size;
    incoming_left -= size;
    return size;
}

#define _COMPAT_H_ // only readv() is wanted here
#define NEED_READV
#define readv shim_readv
#define malloc fake_malloc
#define read fake_read
#include "../../../components/libsmb2/lib/compat.c"

void readv_fake_socket(const uint8_t *data, size_t size, size_t memory)
{
    incoming = data;
    incoming_left = size;
    memory_left = memory;
    errno = 0;
}

int readv_two(uint8_t *first, size_t first_size, uint8_t *second, size_t second_size)
{
    struct iovec parts[2] = {{first, first_size}, {second, second_size}};
    return shim_readv(3, parts, 2);
}
