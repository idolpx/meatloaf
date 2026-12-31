// Meatloaf - A Commodore 64/128 multi-device emulator
// https://github.com/idolpx/meatloaf
// Copyright(C) 2020 James Johnston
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
#include "iec_disk_image.h"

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
    bool     byTalk;            // scanBus: found by the talker turn-around
    char     error[96];         // scanBus: why identifying it failed, else ""
    uint8_t  errorLevels;       // scanBus: lines at that failure (lastLevels() bits)
};


// What came of a transfer over Fast Serial, good or not
struct IECFastReport {
    uint32_t bytes = 0;         // data bytes that came or went
    uint32_t fastBytes = 0;     // of those, sent over SRQ (readFileFast)
    uint32_t firstUs = 0;       // from the end of the command to the first byte
    uint32_t us = 0;            // from the end of the command to the last byte
    uint8_t  status = 0;        // the drive's last burst status byte
};

// The buffer of a file read, in PSRAM where there is any (IECHost.cpp)
#define IEC_READ_START_BYTES  (8u * 1024u)
#define IEC_READ_MAX_BYTES    (2u * 1024u * 1024u)
uint8_t* iecAllocReadBuffer(uint32_t bytes);
uint8_t* iecGrowReadBuffer(uint8_t *buffer, uint32_t bytes);

// How long the ATN release waits for a talker to pull CLK low
#define IEC_TURN_STD_US   1000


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

    // The JiffyDOS byte protocol is used automatically when the drive answers
    // the detection on TALK, unless it is turned off here. One switch for the
    // whole host side: every data read follows it ("iec jiffy disable").
    static bool jiffyEnabled() { return s_jiffyEnabled; }
    static void setJiffyEnabled(bool on) { s_jiffyEnabled = on; }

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
    // This control read stays on standard IEC unless forceJiffy is set: a
    // Jiffy status read needs CLOSE 15 first, and CLOSE 15 closes every open
    // file on a 1541, so doing it by default would close an open block
    // channel. Every DATA read follows the Jiffy switch; this is the one
    // documented exception, and forceJiffy is how "iec jiffy" asks for it.
    // forceJiffy sends the JiffyDOS detection delay with the TALK byte and
    // reads the data phase with the Jiffy byte protocol ("iec jiffy").
    uint8_t readStatus(uint8_t devnr, char* buf, uint8_t bufSize, bool forceJiffy = false);

    // True when the last readStatus() reached the drive's end-of-stream flag,
    // so the whole line arrived. A read that stopped early leaves it false.
    bool lastStatusComplete() const { return m_statusEoi; }

    // Read one JiffyDOS LOAD block from the channel the device has open. SA
    // 0x61 is the block request, so a channel must be open first; without one
    // the drive has nothing to send. Fills numBytes and returns false when the
    // device does not start a block.
    bool readJiffyBlock(uint8_t devnr, uint8_t* buffer, uint16_t& numBytes);

    // Reset the command channel the way the C64 does before a status read:
    // OPEN 15, CLOSE 15, then a 20 ms wait. Without it a status read after the
    // line was already read comes back empty. Used by readStatus(forceJiffy)
    // and by the console's reference read in "iec jiffy".
    void resetStatusChannel(uint8_t devnr);

    // OPEN the command channel (15) with no file name, once per session.
    // A C64 does this at the start and then sends every command with
    // sendCommandReopen(), i.e. PRINT#15, which takes no new buffer.
    bool openCommandChannel(uint8_t devnr);

    // Send a command with LISTEN + REOPEN 15, the way PRINT#15 does. Use it
    // only after openCommandChannel(): a repeated OPEN 15 takes another 1541
    // buffer, and CLOSE 15 closes EVERY open file, so neither belongs in a
    // loop.
    // jiffy = false sends the command with the standard protocol even while
    // JiffyDOS is on: every bit is handshaked, so a stall of the host cannot
    // change a byte (the block mover's U1/U2/B-P carry track and sector).
    bool sendCommandReopen(uint8_t devnr, const char* cmd, bool jiffy = true);

    // The same with an explicit length, for binary commands such as M-R whose
    // address bytes may be 0x00.
    bool sendCommandReopen(uint8_t devnr, const uint8_t* cmd, uint8_t len);

    // M-R: read len bytes (1-255) of drive memory at addr into buf. Needs the
    // command channel open (openCommandChannel()). Returns the bytes read, 0 on
    // failure.
    uint8_t memoryRead(uint8_t devnr, uint16_t addr, uint8_t len, uint8_t* buf);

    // Identify the drive model: M-R $FEA4, $A6E8 and $E5C5 (see
    // iecClassifyDrive()), then the UI status text if the ROM bytes do not
    // tell. Opens channel 15 and resets it at the end, which closes every
    // file the drive has open.
    IECDriveType detectDrive(uint8_t devnr);

    // Open a channel on a device and write data to it.
    // channel: 2-14 for sequential files, 1 for save
    // filename: passed as the secondary OPEN payload
    bool openForWrite(uint8_t devnr, uint8_t channel, const char* filename);

    // Write data to an already-open channel.
    bool writeData(uint8_t devnr, uint8_t channel,
                   const uint8_t* data, uint8_t len);

    // Write `len` bytes to an already-open channel in one listen session, with
    // EOI on the last byte when eoi is true. 16-bit so a whole 256-byte
    // direct-access block goes out in one session.
    // The LISTEN byte asks for the JiffyDOS answer while the switch is on. A
    // drive that answers gets the data bytes with the Jiffy byte protocol; any
    // other drive gets the standard protocol.
    // jiffy = false: standard protocol for this session (no JiffyDOS answer
    // is asked for).
    bool writeChannel(uint8_t devnr, uint8_t channel,
                      const uint8_t* data, uint16_t len, bool eoi = true,
                      bool jiffy = true);

    // True when the last write session (writeChannel, sendCommand or cmdOpen)
    // used the Jiffy byte protocol. Follows the answer the drive gave on the
    // ATN bytes of the session.
    bool lastWriteUsedJiffy() const { return m_lastWriteJiffy; }

    // Open a channel on a device for reading.
    bool openForRead(uint8_t devnr, uint8_t channel, const char* filename);

    // Read data from an already-open channel.
    // Returns number of bytes read, sets eoi=true on last byte.
    // Follows IECHost::jiffyEnabled(), like every other read.
    uint8_t readData(uint8_t devnr, uint8_t channel,
                     uint8_t* buf, uint8_t bufSize, bool& eoi);

    // Read up to `want` bytes from an already-open channel, in one talk
    // session. Returns the byte count; eoi is set when the drive flagged its
    // last byte (the flag rides on that byte, so it is data too).
    // detectJiffy asks for the JiffyDOS detection answer on the TALK byte and
    // reads with the Jiffy byte protocol when the drive answers it. It is on
    // by default and follows IECHost::jiffyEnabled().
    uint16_t readChannel(uint8_t devnr, uint8_t channel, uint8_t* buf, uint16_t want,
                         bool& eoi, bool detectJiffy = true);

    // Read one whole file in ONE talk session, so no byte is lost where two
    // blocks of a staged read would meet. The buffer grows in PSRAM (default
    // heap where there is no PSRAM) and the caller frees it with
    // heap_caps_free(). Returns nullptr when the stream did not end with EOI;
    // length holds the bytes that did arrive in either case.
    // detectJiffy asks for the JiffyDOS detection answer on the TALK byte and
    // reads with the Jiffy byte protocol when the drive answers it. A drive
    // without JiffyDOS ignores the detection and the standard protocol runs.
    uint8_t* readFileToPsram(uint8_t devnr, uint8_t channel, uint32_t& length,
                             bool detectJiffy = true);

    // True when the last readFileToPsram() used the Jiffy byte protocol.
    bool lastReadUsedJiffy() const { return m_lastReadJiffy; }
    const IECBusHandler::JiffyStats &jiffyStats() const { return m_bus.jiffyStats(); }

    // Close a channel on a device.
    bool closeChannel(uint8_t devnr, uint8_t channel);

    // Pulse the hardware RESET line. Returns false when the line is wired
    // input only: then only a held bus is freed (clearBusHold), and the drives
    // are not reset.
    bool resetBus();

    // Hold ATN LOW for holdMs, read the three lines back, then release it.
    // Tells a board that cannot drive ATN apart from a device that does not
    // answer: while ATN is held, the ATN line must read LOW.
    IECLineLevels atnTest(uint32_t holdMs = 500);

    // -------------------------------------------------------------------------
    // Fast Serial, for a 1571, 1581 or CMD drive (IECHostFast.cpp)
    //
    // Each is one transaction. When one fails, lastError() says why and
    // lastLevels() how the lines were.
    // -------------------------------------------------------------------------

    // True if this board can drive and read SRQ.
    bool hasSrq() const;

    // Ask a drive for fast bytes. `clocks` is how many times it pulsed SRQ to
    // answer: 8 or more from a fast drive, 0 from any other.
    bool fastProbe(uint8_t devnr, uint8_t &clocks);

    // Read an open file to its end, as readFileToPsram() does. The drive sends
    // each byte over SRQ if it is fast.
    uint8_t* readFileFast(uint8_t devnr, uint8_t channel, uint32_t &length, IECFastReport &report);

    // Read a file with the burst command "fast load". It needs no OPEN.
    uint8_t* burstLoad(uint8_t devnr, const char* name, uint32_t &length, IECFastReport &report);

    // Run a burst command (iec_burst.h) that reads or writes `count` sectors of 256 bytes.
    bool burstRead(uint8_t devnr, const uint8_t* cmd, uint8_t len, uint8_t* data,
                   uint8_t count, IECFastReport &report);
    bool burstWrite(uint8_t devnr, const uint8_t* cmd, uint8_t len, const uint8_t* data,
                    uint8_t count, IECFastReport &report);

    // Send a burst write command and end it with ATN before any data.
    bool burstWriteAbandon(uint8_t devnr, const uint8_t* cmd, uint8_t len);

    // Send a burst command that has no data phase.
    bool burstCommand(uint8_t devnr, const uint8_t* cmd, uint8_t len);

    // The last transaction did not start: a transfer with the computer kept the bus.
    bool refused() const { return m_refused; }

    // Load the standard, JiffyDOS and host code into the shared region in turn,
    // count times in all, and compare each copy with the one in flash. bad counts
    // the copies that differ. Returns false when the bus stayed busy.
    bool regionTest(uint32_t count, uint32_t &bad);

    // Load one image into the shared region from a file, compare it with the copy in
    // the firmware, and go back to standard. us is the time from open to usable code.
    // Returns what went wrong, or nullptr.
    const char *regionFileTest(IECImage image, const char *path, uint32_t &us);

    // Why the last host-mode operation failed, and the line levels (bit 0 =
    // ATN low, bit 1 = CLK low, bit 2 = DATA low) read at that moment.
    // Both come from IECBusHandler, which records them where the byte
    // transfers are.
    const char* lastError() const { return m_bus.lastError(); }
    uint8_t lastLevels() const { return m_bus.lastLevels(); }
    // The lines as they are now, same bits as lastLevels() (bit set = LOW).
    uint8_t currentLevels();

    // Time from ATN low to the first DATA low from a device, in microseconds.
    uint32_t lastAtnAckUs() const { return m_bus.lastAtnAckUs(); }

    // DATA levels sampled after the command byte: bit 0 is the first sample
    // (300 µs after ATN was released), each later bit is 150 µs after that.
    // A set bit means DATA was LOW.
    uint8_t lastDataTrace() const { return m_dataTrace; }

    // How long the talker took to pull CLK for the role reversal in the last
    // readStatus() or probeDevice(). Near zero means CLK was already low, so
    // the turn-around was not seen at all.
    uint32_t lastTurnaroundUs() const { return m_turnUs; }

private:
    // -------------------------------------------------------------------------
    // Host mode entry / exit: keeps the bus task and the ATN interrupt off the
    // bus and has the host's timed code in the shared region meanwhile.
    // false: a transfer kept the bus for 2 s (lastError() says so), nothing was
    // changed and exitHostMode() must not be called.
    // -------------------------------------------------------------------------
    [[nodiscard]] bool enterHostMode();
    void exitHostMode();

    // True when the current host-mode transaction has run past m_deadlineMs.
    bool deadlineExpired() const;

    // Fast Serial (IECHostFast.cpp)
    void fastRequest();
    bool burstBegin(uint8_t devnr, const uint8_t* cmd, uint8_t len);
    void burstEnd(bool ok);
    bool fastResult(const char* what, uint8_t result, uint32_t bytes);

    // The ATN sequence and the byte transfers live in IECBusHandler, next to
    // the device-side ones: beginATNSequenceHost, endATNSequenceHost,
    // transmitIECByteHost, receiveIECByteHost, transmitJiffyByteHost,
    // receiveJiffyByteHost.

    // Address devnr as a talker and wait for its turn-around (CLK LOW).
    // Releases the talker with UNTALK before it returns.
    bool talkTurnaround(uint8_t devnr);

    // Send one byte under ATN. An address byte (LISTEN/TALK) asks for the
    // JiffyDOS answer while the switch is on; when the drive answers, every
    // later byte of that transaction carries the marker too, because a Jiffy
    // drive checks each one. The answer is remembered in m_atnJiffy for the
    // data phase.
    bool atnByte(uint8_t b, bool eoi = false, bool detect = true, bool address = false);

    // Release CLK and DATA. After a Jiffy send, also wait for the drive to let
    // go of CLK: a drive that is still writing the buffer it just got holds
    // the line, and the ATN handshake that follows needs it high.
    void waitListenerIdle(bool jiffy);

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
    static bool                      s_jiffyEnabled;   // "iec jiffy enable/disable"

    // The JiffyDOS byte protocol runs only when the caller asks for it and the
    // switch is on. One gate for every read path.
    static bool wantJiffy(bool asked) { return asked && s_jiffyEnabled; }
    bool                             m_wasATNEnabled;  // saved interrupt state
    bool    m_refused = false;
    uint32_t                         m_deadlineMs;     // per-transaction limit
    uint32_t                         m_startedUs;      // when host mode was entered
    bool                             m_busHeld = false; // the last idle wait expired with a line low
    uint8_t                          m_dataTrace;      // see lastDataTrace()
    bool                             m_probeByTalk;    // the last probeDevice() found its device by the talker turn-around
    uint32_t                         m_turnUs;         // see lastTurnaroundUs()
    bool                             m_statusEoi;      // see lastStatusComplete()
    bool                             m_lastReadJiffy;  // see lastReadUsedJiffy()
    bool                             m_lastWriteJiffy; // see lastWriteUsedJiffy()
    bool                             m_atnJiffy = false; // see atnByte()
};

#endif // IECHOST_H
