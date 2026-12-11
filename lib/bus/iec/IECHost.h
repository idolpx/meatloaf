// -----------------------------------------------------------------------------
// IECHost - Commodore IEC serial bus master implementation for Meatloaf
//
// Allows the ESP32 to act as a bus master (like a Commodore 64/128) and
// communicate with IEC peripheral devices (disk drives, printers, etc.).
//
// Supported transfer protocols (auto-detected per device):
//   Standard IEC, JiffyDOS
//   SpeedDOS / DolphinDOS — detected; parallel-cable transfer not implemented
//   Epyx / FC3 / AR6       — detected; fallback to standard IEC
//
// Usage:
//   IECHost host(IEC);          // IEC is the systemBus (IECBusHandler)
//   host.scanBus(8, 15);        // detect drives, negotiates protocol
//   host.sendCommand(8, "I0");  // initialize drive 8
//   host.readStatus(8, buf, sizeof(buf));
// -----------------------------------------------------------------------------

#ifndef IECHOST_H
#define IECHOST_H

#include "IECBusHandler.h"
#include "IECConfig.h"
#include "iec_device_identity.h"

#include <stdint.h>
#include <string>
#include <map>

// IEC bus command bytes (sent under ATN by host)
#define IEC_CMD_LISTEN      0x20  // 0x20|devnr  — tell device to listen
#define IEC_CMD_UNLISTEN    0x3F  // broadcast   — release all listeners
#define IEC_CMD_TALK        0x40  // 0x40|devnr  — tell device to talk
#define IEC_CMD_UNTALK      0x5F  // broadcast   — release all talkers
#define IEC_CMD_OPEN        0xF0  // 0xF0|ch     — open channel (secondary address, after LISTEN)
#define IEC_CMD_CLOSE       0xE0  // 0xE0|ch     — close channel (secondary address, after LISTEN)
#define IEC_CMD_REOPEN      0x60  // 0x60|ch     — reopen/data channel (secondary address)

// IEC device address ranges
#define IEC_DEV_PRINTER_MIN  4
#define IEC_DEV_DISK_MIN     8
#define IEC_DEV_DISK_MAX    15
#define IEC_DEV_MAX         30

// IEC status / command channel
#define IEC_CHANNEL_CMD     15   // command / status channel
#define IEC_CHANNEL_LOAD     0   // default load channel
#define IEC_CHANNEL_SAVE     1   // default save channel

// Negotiated fast-transfer protocol for a device.
// Values mirror IEC_FP_* so they can be compared directly.
#define IEC_HOST_PROT_NONE      0xFF  // no fast protocol; use standard IEC
#define IEC_HOST_PROT_JIFFY     IEC_FP_JIFFY      // 0 — JiffyDOS
#define IEC_HOST_PROT_EPYX      IEC_FP_EPYX       // 1 — Epyx FastLoad
#define IEC_HOST_PROT_FC3       IEC_FP_FC3        // 2 — Final Cartridge 3
#define IEC_HOST_PROT_AR6       IEC_FP_AR6        // 3 — Action Replay 6
#define IEC_HOST_PROT_DOLPHIN   IEC_FP_DOLPHIN    // 4 — DolphinDOS (parallel)
#define IEC_HOST_PROT_SPEEDDOS  IEC_FP_SPEEDDOS   // 5 — SpeedDOS (parallel)


// Line levels read back from the bus. true means the line is LOW, which is the
// asserted state for all three.
struct IECLineLevels {
    bool idle;        // bus was free (ATN and CLK high) when the test started
    bool atn;
    bool clk;
    bool data;
    uint32_t ackUs;   // ATN assert to DATA LOW; 0xFFFFFFFF if nothing answered
};


// Information about a detected IEC device
struct IECDeviceInfo {
    bool     present;           // device responded to probe
    bool     initialized;       // initialization command was sent
    uint8_t  protocol;          // negotiated transfer protocol (IEC_HOST_PROT_*)
    uint8_t  kind;              // what it is (IEC_KIND_*, see iec_device_identity.h)
    char     status[256];       // last status string from channel 15
    uint8_t  statusCode;        // numeric part of status (e.g. 00, 73, ...)
};


class IECHost
{
public:
    // bus: reference to the IECBusHandler (typically the global IEC / systemBus)
    explicit IECHost(IECBusHandler& bus);

    // -------------------------------------------------------------------------
    // Bus scanning & device management
    // -------------------------------------------------------------------------

    // On boards with a wired RESET line, returns false if RESET currently
    // reads asserted (LOW) -- on an idle bus that means nothing is attached
    // to pull it HIGH, so any device probe would just be reading floating
    // lines. Boards without a RESET line always return true (connection
    // state can't be detected there).
    bool isBusConnected();

    // Probe a range of device IDs.  Detected devices are added to m_devices and
    // identified.  Returns the number of devices found, or -1 if
    // isBusConnected() is false (scan is aborted without touching the bus).
    // Defaults to the full disk-drive range (8-15).
    // *truncated is set when the scan stopped early because another master
    // started using the bus (a C64 mid-transfer).
    int scanBus(uint8_t fromDevnr = IEC_DEV_DISK_MIN,
                uint8_t toDevnr  = IEC_DEV_DISK_MAX,
                bool* truncated  = nullptr);

    // Probe a single device and negotiate its transfer protocol.
    // Returns true if the device is present.
    bool probeDevice(uint8_t devnr);

    // Ask a device what it is ("UI" on channel 15) and record it in the
    // m_devices entry: the status line, its numeric part, and its kind.
    // Returns true when a status line was read.
    bool identify(uint8_t devnr);

    // Deadline for one host-mode transaction, in milliseconds (default 2000).
    // Every entry into host mode restarts it.
    void setTimeout(uint32_t ms) { m_deadlineMs = ms ? ms : 1; }

    // Send the "initialize" command ("I0") to a device.
    // If devnr==0 all known devices are initialized.
    bool initDevice(uint8_t devnr);

    // Get the map of all detected devices (keyed by device number).
    const std::map<uint8_t, IECDeviceInfo>& getDevices() const { return m_devices; }

    // -------------------------------------------------------------------------
    // High-level device I/O
    // -------------------------------------------------------------------------

    // Send a CBM-DOS command string to channel 15 of the given device.
    // cmd can be anything accepted by the drive's command channel:
    //   "I0"  — initialize
    //   "S:filename" — scratch file
    //   "N:diskname,id" — format
    //   etc.
    bool sendCommand(uint8_t devnr, const char* cmd, uint8_t len = 0);

    // Read the status string from channel 15 of the given device.
    // Returns number of bytes placed in buf (NUL-terminated).
    uint8_t readStatus(uint8_t devnr, char* buf, uint8_t bufSize);

    // Open a channel on a device and write data to it.
    // channel: 2-14 for sequential files, 1 for save
    // filename: passed as the secondary OPEN payload
    bool openForWrite(uint8_t devnr, uint8_t channel, const char* filename);

    // Write data to an already-open channel.
    bool writeData(uint8_t devnr, uint8_t channel,
                   const uint8_t* data, uint8_t len);

    // Open a channel on a device for reading.
    bool openForRead(uint8_t devnr, uint8_t channel, const char* filename);

    // Read data from an already-open channel.
    // Returns number of bytes read, sets eoi=true on last byte.
    uint8_t readData(uint8_t devnr, uint8_t channel,
                     uint8_t* buf, uint8_t bufSize, bool& eoi);

    // Close a channel on a device.
    bool closeChannel(uint8_t devnr, uint8_t channel);

    // Assert or release the hardware RESET line (if wired).
    void resetBus();

    // Hold ATN LOW for holdMs, read the three lines back, then release it.
    // Tells a board that cannot drive ATN apart from a device that does not
    // answer: while ATN is held, the ATN line must read LOW.
    IECLineLevels atnTest(uint32_t holdMs = 500);

    // Why the last host-mode operation failed, and the line levels (bit 0 =
    // ATN low, bit 1 = CLK low, bit 2 = DATA low) read at that moment.
    const char* lastError() const { return m_lastError ? m_lastError : "none"; }
    uint8_t lastLevels() const { return m_lastLevels; }

private:
    // -------------------------------------------------------------------------
    // Host mode entry / exit (manages ATN interrupt and m_hostMode flag)
    // -------------------------------------------------------------------------
    void enterHostMode();
    void exitHostMode();

    // True when the current host-mode transaction has run past m_deadlineMs.
    bool deadlineExpired() const;

    // Record why the current operation failed, with the line levels.
    void fail(const char* why);

    // -------------------------------------------------------------------------
    // ATN line control
    // IECBusHandler has no writePinATN — we drive it directly and keep
    // m_bus.m_flags in sync so its waitPin* functions remain consistent.
    // -------------------------------------------------------------------------
    void hAssertATN();
    void hReleaseATN();

    // -------------------------------------------------------------------------
    // Standard IEC byte transfer (host as sender / receiver)
    // -------------------------------------------------------------------------

    // Send one byte to the listener(s).
    bool hSendByte(uint8_t data, bool eoi);

    // Wait for a DATA line level, with a timeout in microseconds.
    // IECBusHandler::waitPinDATA() counts DATA LOW as already seen while we
    // hold ATN, so it cannot see a listener acknowledge. These read the line.
    bool waitPinDataLow(uint16_t timeoutUs);
    bool waitPinDataHigh(uint16_t timeoutUs);

    // Receive one byte from a talking device.
    bool hRecvByte(uint8_t& data, bool& eoi);

    // -------------------------------------------------------------------------
    // JiffyDOS C64-side byte transfer
    // These mirror transmitJiffyByte / receiveJiffyByte in IECBusHandler but
    // implement the HOST (C64) perspective.
    // -------------------------------------------------------------------------
    bool hJiffyRecvByte(uint8_t& data, bool& eoi);   // host receives from talking device
    bool hJiffySendByte(uint8_t data, bool eoi);      // host sends to listening device

    // -------------------------------------------------------------------------
    // ATN sequence helpers
    // -------------------------------------------------------------------------

    // Assert ATN and wait for a device to acknowledge it, leaving ATN LOW.
    // The caller sends bytes with hSendByte() and calls hReleaseATN() when done.
    // Returns false if another master holds ATN or nothing answers in 1 ms.
    bool hBeginATN();

    // Full open: LISTEN|devnr, OPEN|ch, [filename], UNLISTEN
    bool cmdOpen(uint8_t devnr, uint8_t channel,
                 const char* filename, uint8_t nameLen);

    // Close: LISTEN|devnr, CLOSE|ch, UNLISTEN  (all under one ATN assertion)
    bool cmdClose(uint8_t devnr, uint8_t channel);

    // -------------------------------------------------------------------------
    // Data members
    // -------------------------------------------------------------------------
    IECBusHandler&                   m_bus;
    std::map<uint8_t, IECDeviceInfo> m_devices;
    bool                             m_wasATNEnabled;  // saved interrupt state
    uint32_t                         m_deadlineMs;     // per-transaction limit
    uint32_t                         m_startedUs;      // when host mode was entered
    const char*                      m_lastError;      // see lastError()
    uint8_t                          m_lastLevels;     // see lastLevels()
};

#endif // IECHOST_H
