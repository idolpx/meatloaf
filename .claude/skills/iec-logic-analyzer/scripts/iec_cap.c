/* iec_cap - capture the IEC bus with an fx2lafw logic analyzer.
 *
 * The analyzer is a Saleae Logic (or clone), USB 0925:3881, running sigrok's
 * fx2lafw firmware. Output is raw: one byte per sample, bit 0 = D0 (ATN),
 * bit 1 = D1 (CLK), bit 2 = D2 (DATA), bit 3 = D3 (SRQ), bit 4 = D4 (RESET);
 * 1 = line high (released). iec_decode.py reads it.
 *
 * Usage:
 *   iec_cap <seconds> <outfile> [rate_hz]     capture (rate default 2000000)
 *   iec_cap --load-fw <fx2lafw-saleae-logic.fw>
 *                                             load firmware after a replug
 *
 * SIGINT/SIGTERM end a capture early and keep what was captured, so a
 * capture started in the background can be stopped with `kill -INT <pid>`.
 *
 * Exit codes: 0 ok, 1 error, 2 analyzer present but firmware not loaded.
 */
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>
#include <libusb.h>

#define VID 0x0925
#define PID 0x3881

#define CMD_GET_FW_VERSION 0xB0
#define CMD_START          0xB1
#define CMD_GET_REVID      0xB2
#define CLK_48MHZ          (1 << 6)

#define FX2_CPUCS   0xE600
#define FX2_RAM_REQ 0xA0

#define NUM_XFERS  64
#define XFER_SIZE  8192
#define TIMEOUT_MS 500

static FILE *out;
static uint64_t total;
static int zero_runs;
static volatile sig_atomic_t done;
static struct timeval deadline;

static void on_signal(int sig) { (void)sig; done = 1; }

static double now_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

static int after_deadline(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return tv.tv_sec > deadline.tv_sec ||
           (tv.tv_sec == deadline.tv_sec && tv.tv_usec >= deadline.tv_usec);
}

static void LIBUSB_CALL cb(struct libusb_transfer *t)
{
    if (t->status == LIBUSB_TRANSFER_COMPLETED || t->status == LIBUSB_TRANSFER_TIMED_OUT) {
        if (t->actual_length > 0) {
            fwrite(t->buffer, 1, t->actual_length, out);
            total += t->actual_length;
            zero_runs = 0;
        } else if (++zero_runs > 20) {
            done = 1;
        }
    } else {
        fprintf(stderr, "transfer status %d\n", t->status);
        done = 1;
    }
    if (after_deadline() || done) {
        done = 1;
        return;
    }
    libusb_submit_transfer(t);
}

static libusb_device_handle *open_analyzer(libusb_context *ctx, char *product, int plen)
{
    libusb_device **list;
    libusb_device_handle *dev = NULL;
    ssize_t n = libusb_get_device_list(ctx, &list);
    for (ssize_t i = 0; i < n && !dev; i++) {
        struct libusb_device_descriptor d;
        libusb_get_device_descriptor(list[i], &d);
        if (d.idVendor != VID || d.idProduct != PID)
            continue;
        if (libusb_open(list[i], &dev) < 0) {
            dev = NULL;
            continue;
        }
        product[0] = 0;
        if (d.iProduct)
            libusb_get_string_descriptor_ascii(dev, d.iProduct, (unsigned char *)product, plen);
    }
    libusb_free_device_list(list, 1);
    return dev;
}

static int cpucs(libusb_device_handle *dev, uint8_t v)
{
    return libusb_control_transfer(dev, 0x40, FX2_RAM_REQ, FX2_CPUCS, 0, &v, 1, TIMEOUT_MS);
}

/* The .fw file is a raw FX2 RAM image starting at address 0: hold the 8051 in
 * reset, write the image in 4 KB pieces, release reset. The device then
 * re-enumerates with the product string "fx2lafw". */
static int load_fw(libusb_device_handle *dev, const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); return 1; }
    unsigned char buf[4096];
    uint16_t addr = 0;
    size_t got;
    if (cpucs(dev, 1) < 0) { fprintf(stderr, "cannot halt FX2\n"); fclose(f); return 1; }
    while ((got = fread(buf, 1, sizeof buf, f)) > 0) {
        int r = libusb_control_transfer(dev, 0x40, FX2_RAM_REQ, addr, 0, buf, got, TIMEOUT_MS);
        if (r != (int)got) { fprintf(stderr, "write at 0x%04x: %d\n", addr, r); fclose(f); return 1; }
        addr += got;
    }
    fclose(f);
    if (cpucs(dev, 0) < 0) { fprintf(stderr, "cannot release FX2\n"); return 1; }
    printf("loaded %u bytes; the analyzer re-enumerates as fx2lafw in ~1 s\n", addr);
    return 0;
}

int main(int argc, char **argv)
{
    libusb_context *ctx = NULL;
    char product[64];

    if (libusb_init(&ctx) < 0) { fprintf(stderr, "libusb_init failed\n"); return 1; }
    libusb_device_handle *dev = open_analyzer(ctx, product, sizeof product);
    if (!dev) { fprintf(stderr, "analyzer 0925:3881 not found\n"); return 1; }

    if (argc == 3 && strcmp(argv[1], "--load-fw") == 0)
        return load_fw(dev, argv[2]);

    if (strcmp(product, "fx2lafw") != 0) {
        fprintf(stderr,
                "analyzer found but fx2lafw firmware is not loaded (product \"%s\").\n"
                "Load it: %s --load-fw <path>/fx2lafw-saleae-logic.fw\n", product, argv[0]);
        return 2;
    }

    double secs = argc > 1 ? atof(argv[1]) : 5.0;
    const char *path = argc > 2 ? argv[2] : ".captures/cap.raw";
    int rate = argc > 3 ? atoi(argv[3]) : 2000000;
    if (rate <= 0 || 48000000 % rate) { fprintf(stderr, "rate must divide 48 MHz\n"); return 1; }

    libusb_set_configuration(dev, 1);
    if (libusb_claim_interface(dev, 0) < 0) { fprintf(stderr, "claim failed (another capture running?)\n"); return 1; }

    unsigned char vi[2] = {0}, revid = 0;
    libusb_control_transfer(dev, 0xC0, CMD_GET_FW_VERSION, 0, 0, vi, 2, TIMEOUT_MS);
    libusb_control_transfer(dev, 0xC0, CMD_GET_REVID, 0, 0, &revid, 1, TIMEOUT_MS);
    if (vi[0] != 1) { fprintf(stderr, "unexpected fx2lafw version %d.%d\n", vi[0], vi[1]); return 1; }

    int delay = 48000000 / rate - 1;
    unsigned char start_cmd[3] = { CLK_48MHZ, (delay >> 8) & 0xFF, delay & 0xFF };

    out = fopen(path, "wb");
    if (!out) { perror(path); return 1; }

    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    gettimeofday(&deadline, NULL);
    deadline.tv_sec += (long)secs;
    deadline.tv_usec += (long)((secs - (long)secs) * 1e6);
    if (deadline.tv_usec >= 1000000) { deadline.tv_sec++; deadline.tv_usec -= 1000000; }

    struct libusb_transfer *xfers[NUM_XFERS];
    for (int i = 0; i < NUM_XFERS; i++) {
        xfers[i] = libusb_alloc_transfer(0);
        libusb_fill_bulk_transfer(xfers[i], dev, 0x82, malloc(XFER_SIZE), XFER_SIZE, cb, NULL, TIMEOUT_MS);
        if (libusb_submit_transfer(xfers[i]) < 0) { fprintf(stderr, "submit %d failed\n", i); return 1; }
    }
    if (libusb_control_transfer(dev, 0x40, CMD_START, 0, 0, start_cmd, 3, TIMEOUT_MS) < 0) {
        fprintf(stderr, "start failed\n");
        return 1;
    }
    printf("capturing %.1f s at %d Hz to %s (fw %d.%d)\n", secs, rate, path, vi[0], vi[1]);
    fflush(stdout);

    double t0 = now_s();
    while (!done) {
        struct timeval tv = {0, 50000};
        libusb_handle_events_timeout(ctx, &tv);
    }
    /* Let in-flight transfers finish so the device stops cleanly. */
    for (int k = 0; k < 20; k++) {
        struct timeval tv = {0, 20000};
        libusb_handle_events_timeout(ctx, &tv);
    }
    fclose(out);
    printf("wrote %llu samples (%.3f s) in %.3f s wall to %s\n",
           (unsigned long long)total, (double)total / rate, now_s() - t0, path);
    libusb_release_interface(dev, 0);
    libusb_close(dev);
    libusb_exit(ctx);
    return 0;
}
