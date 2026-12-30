#ifndef READV_FAKE_H
#define READV_FAKE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// The data that waits on the socket, and the largest block malloc() can give
void readv_fake_socket(const uint8_t *data, size_t size, size_t memory);

// readv() into two buffers
int readv_two(uint8_t *first, size_t first_size, uint8_t *second, size_t second_size);

#ifdef __cplusplus
}
#endif

#endif
