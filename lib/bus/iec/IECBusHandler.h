// -----------------------------------------------------------------------------
// Copyright (C) 2023 David Hansel
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 3 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with this program; if not, write to the Free Software Foundation,
// Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301  USA
// -----------------------------------------------------------------------------

#ifndef IECBUSHANDLER_H
#define IECBUSHANDLER_H

#include "IECConfig.h"
#include "iec_region.h"
#include <stdint.h>

#if defined(__AVR__)
#define IOREG_TYPE uint8_t
#elif defined(ARDUINO_UNOR4_MINIMA) || defined(ARDUINO_UNOR4_WIFI)
#define IOREG_TYPE uint16_t
#elif defined(__SAM3X8E__) || defined(ESP_PLATFORM)
#define IOREG_TYPE uint32_t
#endif

#if defined(ESP_PLATFORM) && !defined(ARDUINO)
#define INTERRUPT_FCN_ARG void *
#else
#define INTERRUPT_FCN_ARG
#endif

// fastload sub-protocols (used in IECFileDevice)
#define IEC_FL_PROT_NONE    0
#define IEC_FL_PROT_LOAD    1
#define IEC_FL_PROT_SAVE    2
#define IEC_FL_PROT_HEADER  3
#define IEC_FL_PROT_SECTOR  4
#define IEC_FL_PROT_LOADIMG 5

class IECDevice;

class IECBusHandler
{
 public:
  // pinATN should preferrably be a pin that can handle external interrupts
  // (e.g. 2 or 3 on the Arduino UNO), if not then make sure the task() function
  // gets called at least once evey millisecond, otherwise "device not present" 
  // errors may result
#ifdef IEC_USE_LINE_DRIVERS
  IECBusHandler(uint8_t pinATN, uint8_t pinCLKin, uint8_t pinCLKout, uint8_t pinDATAin, uint8_t pinDATAout, uint8_t pinRESET = 0xFF, uint8_t pinCTRL = 0xFF, uint8_t pinSRQ = 0xFF
#else
  IECBusHandler(uint8_t pinATN, uint8_t pinCLK, uint8_t pinDATA, uint8_t pinRESET = 0xFF, uint8_t pinCTRL = 0xFF, uint8_t pinSRQ = 0xFF
#endif
#ifdef IEC_SPLIT_SRQ
                , uint8_t pinSRQout = 0xFF
#endif
#ifdef IEC_SPLIT_ATN
                , uint8_t pinATNout = 0xFF
#endif
#ifdef IEC_SPLIT_RESET
                , uint8_t pinRESETout = 0xFF
#endif
                );

  // must be called once at startup before the first call to "task", devnr
  // is the IEC bus device number that this device should react to
  void begin();

  // releases the bus (CLK/DATA lines and ATN interrupt) and makes task()
  // a no-op until begin() is called again. Attached devices are left in
  // place; begin() re-initializes them the same way it did at startup.
  void end();

  bool attachDevice(IECDevice *dev);
  bool detachDevice(IECDevice *dev);

  // task must be called periodically to handle IEC bus communication
  // if the ATN signal is NOT on an interrupt-capable pin then task() must be
  // called at least once every millisecond, otherwise less frequent calls are
  // ok but bus communication will be slower if called less frequently.
  void task();

#if !defined(IEC_DEFAULT_FASTLOAD_BUFFER_SIZE)
  // if IEC_DEFAULT_FASTLOAD_BUFFER_SIZE is set to 0 then the buffer space used
  // by fastload protocols can be set dynamically using the setBuffer function.
  void setBuffer(uint8_t *buffer, uint8_t bufferSize);
#endif

  // bit-mask of supported fast loaders. 32 bits wide because the loader ids
  // (IEC_FP_* in IECConfig.h) go well past 8 once the software loaders are
  // included -- a uint8_t mask made every id >7 fail isFastLoaderSupported()
  // silently.
  static uint32_t getSupportedFastLoaders();
  static bool isFastLoaderSupported(uint8_t loader);
  bool enableFastLoader(IECDevice *dev, uint8_t protocol, bool enable);
  void fastLoadRequest(IECDevice *dev, uint8_t loader, uint8_t request);

#ifdef IEC_IMPL_SOFTLOAD
  // Switch in a software fast loader that has just been identified from the
  // code the computer uploaded -- called by IECFileDevice::startFastLoader.
  // "cmd"/"cmdLen" are the whole M-E command, which for some loaders carries
  // arguments after the address. Returns false for a loader that is detected
  // but has no implementation here, which leaves the computer free to fall
  // back to the standard protocol.
  bool runFastLoader(IECDevice *dev, uint8_t variant, uint8_t param, uint8_t rxtx, const uint8_t *cmd, uint8_t cmdLen, const uint8_t *captured);

#ifdef IEC_FP_N0SD0S
  // For a computer that looks at DATA soon after it has started its loader:
  // say that the drive is busy, before runFastLoader is called
  void holdDATA();
#endif

#ifdef IEC_PROTOCOL_FILES
  // The same for the lines that a protocol file wants held, IEC_PROTOCOL_HOLD_*
  void holdLines(uint32_t hold);
  void releaseLines();

  // A whole session with the code of a file, "row" is from
  // IECFastLoadDetect::fileRow(). NULL when it has run, or why it could not.
  const char *runProtocolFile(IECDevice *dev, int row, uint16_t param, const uint8_t *cmd, uint8_t cmdLen);
#endif
#endif

#ifdef IEC_FP_DOLPHIN
  void enableDolphinBurstMode(IECDevice *dev, bool enable);
#endif

#ifdef IEC_SUPPORT_PARALLEL
  // call this BEFORE begin() if you do not want to use the default pins for the parallel cable
#ifdef IEC_SUPPORT_PARALLEL_XRA1405
  void setParallelPins(uint8_t pinHT, uint8_t pinHR, uint8_t pinSCK, uint8_t pinCOPI, uint8_t pinCIPO, uint8_t pinCS);
#else
  void setParallelPins(uint8_t pinHT, uint8_t pinHR, uint8_t pinD0, uint8_t pinD1, uint8_t pinD2, uint8_t pinD3, 
                         uint8_t pinD4, uint8_t pinD5, uint8_t pinD6, uint8_t pinD7);
#endif
#endif

  // Give one device the bus to itself until the next RESET.
  //
  // Several fast loaders will not work while anything else can answer -- they
  // install an ATN responder, or time their transfer tightly enough that a
  // second device acknowledging is fatal. sd2iec handles this by putting the
  // WHOLE drive to sleep when it sees a "bus silence" request meant for
  // another drive; here one board hosts multiple devices, so the
  // equivalent is to deactivate every device except the one being addressed.
  //
  // Deliberately cleared only by a RESET, and by nothing else: a loader that
  // asked for the bus keeps it for its whole session, and the C64 resetting is
  // exactly when the other devices should come back. Passing NULL clears it
  // early. Devices are restored through their own reset(), which reloads the
  // persisted enabled flag, so a device configured as disabled stays disabled.
  void setBusExclusive(IECDevice *dev);
  // Give dev the bus exclusively when the loader detected for it needs the bus
  // alone. See iecFastLoadRequiresExclusiveBus(). rxtx is 0 (IEC_FLRX_NONE)
  // when the loader family alone decides it.
  void claimBusExclusive(IECDevice *dev, uint8_t variant, uint8_t rxtx = 0);
  // 0 rather than NULL: this header only includes <stdint.h>
  bool isBusExclusive() const { return m_exclusiveDevice!=0; }

  IECDevice *findDevice(uint8_t devnr, bool includeInactive = false);

  // Give dev another number until the next RESET. False when an active device
  // has it. An inactive one takes dev's old number, so that no two devices
  // ever share one.
  bool changeDeviceNumber(IECDevice *dev, uint8_t devnr);
  bool canServeATN();
  bool inTransaction();

  // True if the RESET pin currently reads idle (not asserted), or if this
  // board has no RESET pin wired at all. On ESP32 boards without split lines a
  // low shorter than IEC_RESET_FILTER_US (500 us) is treated as idle and the
  // check is an out-of-line RAMFUNC in IECBusHandler.cpp; other targets and
  // boards with IEC_SPLIT_LINES define it inline in
  // IECBusHandlerInternal.h, which every caller must include.
  bool isResetPinIdle();
  // True if the ATN pin reads idle (released), or has been low for less than
  // IEC_ATN_FILTER_US (25 us). The check is non-blocking. Same out-of-line /
  // inline split as isResetPinIdle(); split-line boards read the raw pin.
  bool isATNIdleFiltered();
  void sendSRQ();       // during a Fast Serial transfer: once it is over
  // Send one byte to the computer as SRQ pulses (IECSrqTx.h). Blocks for
  // 2-4 ms; false when the board has no SRQ output or the byte could not be
  // sent on time.
  bool sendSRQByte(uint8_t data);
  void setATNInterruptEnabled(bool enable);
  bool isATNInterruptEnabled() const { return m_atnInterruptEnabled; }
  bool isEnabled() const { return m_enabled; }
  IECRegion &region() { return m_region; }

  // Diagnostic for the "iec state" console command: where the TALK send path
  // is (m_dbgStage) and the live line levels, so a stuck transfer can be read
  // off the console while it is stuck. Only single stores on the hot path.
  // The stage values are named in debugStageName() (IECBusHandler.cpp); a new
  // stage needs a name there. Fast loaders other than JiffyDOS do not set a stage. m_dbgBytes counts
  // bytes sent; m_dbgTimeouts counts waitTimeout() calls that expired on a
  // condition, the last one's timeout (us) and condition kept alongside.
  volatile uint8_t m_dbgStage = 0;
  volatile uint32_t m_dbgBytes = 0;
  volatile uint32_t m_dbgTimeouts = 0;
  volatile uint16_t m_dbgLastWaitWanted = 0;
  volatile uint8_t  m_dbgLastWaitCond = 0;
  void debugState(char *buf, int len);
  void debugReset();      // zero the counters, release the lines ("iec reset")

  // Probe for endATNSequenceReceiveHost(): last and worst time in microseconds
  // from the ATN release to the CLK release, the delay part of the last one,
  // and how many hand-overs took more than 60us.
  uint32_t handLastUs()  const { return m_handLastUs; }
  uint32_t handDelayUs() const { return m_handDelayUs; }
  uint32_t handMaxUs()   const { return m_handMaxUs; }
  uint32_t handCount()   const { return m_handCount; }
  uint32_t handSlow()    const { return m_handSlow; }

  // Did the last transmitIECByteHost(detectJiffy=true) get the JiffyDOS answer?
  // This one is cleared by beginATNSequenceHost(), so it only holds inside the
  // transaction that asked. Use jiffyAnswered() to read the answer afterwards.
  bool jiffyDetected() const { return m_jiffyDetected; }

  // The answer of the last JiffyDOS detection. It survives the ATN sequences
  // that follow the TALK, so a console command can report it after a read.
  bool jiffyAnswered() const { return m_jiffyAnswered; }

  // JiffyDOS host byte counters, zeroed by debugReset() ("iec state reset").
  // rxAnchorMiss: a receive found the talker no longer "ready" at the Go, or
  // read the idle-bus pattern as the EOI flag. txNoAck: a send got no
  // acknowledge from the listener. Counted so failures are measured, not guessed.
  // rxLate/txLate: bytes during which the host itself ran late (a stall of a
  // few us with interrupts off) at a point the other side samples without a
  // handshake. Such a byte may be wrong; the block mover repeats the block.
  struct JiffyStats { uint32_t rxBytes, txBytes, rxAnchorMiss, txNoAck, rxLate, txLate, stdTxLate; };
  const JiffyStats &jiffyStats() const { return m_jiffyStats; }

  IECDevice *m_currentDevice;
  IECDevice *m_devices[IEC_MAX_DEVICES];

  uint8_t m_numDevices;
  int  m_atnInterrupt;
  uint8_t m_pinATN, m_pinCLK, m_pinDATA, m_pinRESET, m_pinSRQ, m_pinCTRL;
#ifdef IEC_USE_LINE_DRIVERS
  uint8_t m_pinCLKout, m_pinDATAout;
#endif
#ifdef IEC_SPLIT_SRQ
  uint8_t m_pinSRQout;
#endif
#ifdef IEC_SPLIT_ATN
  uint8_t m_pinATNout;
#endif
#ifdef IEC_SPLIT_RESET
  uint8_t m_pinRESETout;
#endif

  // IECHost acts as bus master and needs direct access to the low-level
  // pin control, wait, and timing methods.
  friend class IECHost;

  // The SRQ byte sender (IECSrqTx.h) drives SRQ through writePinSRQ().
  friend class IECSrqTx;
  // The pins for Fast Serial (protocol/fastserial_pins.h)
  friend struct IECFastPins;

 protected:
  virtual void currentDeviceSelected(IECDevice *) {}

 private:
  void selectCurrentDevice(IECDevice *dev);
  bool readPinATN();
  bool readPinCLK();
  bool readPinDATA();
  bool readPinSRQ();
  bool readPinRESET();
  
  void writePinATN(bool v); // ATN is an input in device mode; only the bus master drives it.
  void writePinCLK(bool v);
  void writePinDATA(bool v);
  void writePinSRQ(bool v);
  bool writePinRESET(bool v);   // false when the line is input only, so nothing was driven
  void writePinCTRL(bool v);

  bool atnHostReady();
  bool waitTimeout(uint16_t timeout, uint8_t cond = 0);

  bool waitPinATN(bool state, uint32_t timeoutMs = 0);
  bool waitPinCLK(bool state, uint16_t timeout = 1000);
  bool waitPinDATA(bool state, uint16_t timeout = 1000);
  bool waitPinSRQ(bool state, uint16_t timeout = 1000);
  bool waitPinRESET(bool state, uint16_t timeout = 1000);

  void attachATNInterrupt();
  void atnRequest();
  void markAtnStuck();
  bool waitAtnRelease();
  bool receiveIECByteATN(uint8_t &data, uint8_t bytenum);
  bool receiveIECByte(bool canWriteOk);
  bool transmitIECByte(uint8_t numData);
  void busPass();
  void loadTransferImage(uint8_t protocol);
  void handleFastLoadProtocols();
  void handleATNSequence();

  // ------------------------------------------------------------------
  // Host mode (this board is the bus master), called by IECHost.
  //
  // These are the mirror of atnRequest/handleATNSequence,
  // receiveIECByteATN, receiveIECByte, transmitIECByte pair above.
  // There the device reads what the computer drives; here we
  // drive what a device reads, so one routine cannot serve both roles.
  // ------------------------------------------------------------------
  bool beginATNSequenceHost();

  // Free a bus that a device left mid-handshake (ATN high, CLK held low) with
  // one short ATN pulse. Does nothing when another master holds ATN low.
  void clearBusHold();
  void endATNSequenceHost();
  // Release ATN with this side as listener. waitTalkerUs: also wait that long
  // (interrupts off) for the talker's CLK-low turn-around and report whether
  // it came; 0 = no wait, returns false.
  bool endATNSequenceReceiveHost(uint16_t waitTalkerUs = 0);
  // detectJiffy: add the JiffyDOS detection delay to the last bit of this byte
  // (only the first command byte of a transaction needs it) and report the
  // answer through jiffyDetected().
  bool transmitIECByteHost(uint8_t data, bool eoi, bool detectJiffy = false);
  bool receiveIECByteHost(uint8_t &data, bool &eoi);

  // Fast Serial as the host (protocol/fastserial.cpp). Host mode only, on a board with
  // SRQ, with the image Fast loaded. IECHostFast.cpp has the transactions around them.
  struct FastBlock
  {
    uint8_t *data;
    uint32_t length;
    uint32_t waitUs;        // longest wait for the first byte, and for the status
    bool     clk = true;    // where the burst handshake is; stays between the sectors of a command
    uint32_t done = 0;      // bytes that came or went
    uint8_t  result = 0;    // fastserial::Result
    uint32_t firstUs = 0;   // until the first byte
    uint32_t us = 0;
  };
  bool sendFastRequestHost();
  // How many clocks a listener answers with; false if it does not take data
  bool countFastAnswerHost(uint8_t &clocks);
  // From a talker, fast or standard as it comes
  bool receiveFastBytesHost(FastBlock &block, uint32_t &fastBytes, bool &eoi);
  bool receiveBurstHost(FastBlock &block);
  bool sendBurstHost(FastBlock &block, uint8_t &status);


  // Fast Serial as a drive (protocol/fastserial_device.cpp), for a C128
  bool startFastSerial();
  void watchFastSerial();
  void checkFastSerial();
  bool receiveFastByte(bool canWriteOk);
  bool transmitFastByte(uint8_t numData);
  bool m_hostFast = false;             // the computer announced itself, until UNTALK, UNLISTEN or an error
  bool m_fastAnswer = false;           // LISTEN: our own announcement is still to be sent
  volatile bool m_srqWaiting = false;  // sendSRQ() during a Fast Serial transfer
  // our own pulses on SRQ are not an announcement
  volatile bool m_srqSending = false, m_srqSent = false;

  // Why the last host-mode transaction failed, and the line levels at that
  // moment (bit 0 = ATN low, bit 1 = CLK low, bit 2 = DATA low).
  void fail(const char *why);
  void clearLastError() { m_lastError = 0; }
  bool hasLastError() const { return m_lastError != 0; }
  const char *lastError() const { return m_lastError ? m_lastError : "none"; }
  uint8_t lastLevels() const { return m_lastLevels; }
  uint32_t lastAtnAckUs() const { return m_atnAckUs; }

  void clearHandProbe() { m_handLastUs = m_handDelayUs = m_handMaxUs = m_handCount = m_handSlow = 0; }


  volatile uint16_t m_timeoutDuration;
  volatile uint32_t m_timeoutStart;
  volatile bool m_inTask;
  volatile bool m_atnClkLowSeen;
  // Set when ATN is left low by a host that stopped clocking (for example a
  // Krill transfer that timed out). While set, task() ignores the low level
  // and waits for ATN to be released so the board keeps serving the system.
  volatile bool m_atnStuck;
  uint32_t m_atnHighSince;
  // RESET line debounce. A computer reset holds the line low for
  // milliseconds; bus crosstalk can pull an unbuffered input low for a few
  // microseconds. isResetPinIdle() and task() require the line to stay low
  // for IEC_RESET_FILTER_US before treating it as asserted.
  uint32_t m_resetLowStart = 0;
  bool m_resetLowActive = false;
  // Shared ATN glitch filter state (IEC_ATN_FILTER_US).
  uint32_t m_atnLowStart = 0;
  bool m_atnLowActive = false;
  bool m_atnInterruptEnabled;
  volatile uint8_t m_flags;
  uint8_t m_primary, m_secondary;

  const char *m_lastError;
  uint8_t m_lastLevels;
  uint32_t m_atnAckUs;
  uint32_t m_handLastUs, m_handDelayUs, m_handMaxUs, m_handCount, m_handSlow;
  // When ATN was released by endATNSequenceReceiveHost(); the first standard
  // byte after it is not accepted before IEC_HOST_FIRST_BYTE_US (see there).
  uint32_t m_atnReleaseStamp = 0;
  bool m_atnReleaseGuard = false;
  volatile bool m_jiffyDetected;
  volatile bool m_jiffyAnswered;
  JiffyStats m_jiffyStats;

  // A JiffyDOS LOAD block already showed its "next block ready" signal, so
  // the next receiveJiffyBlockHost() must not wait for it again. Set by
  // receiveJiffyBlockHost() and cleared when that block is taken.
  volatile bool m_jiffyBlockPending;

  // Dedicated enable/disable latch for end()/begin(), checked by task() before
  // touching anything else.
  volatile bool m_enabled;

  // The device holding the bus alone, or NULL. See setBusExclusive().
  IECDevice *m_exclusiveDevice;

#ifdef IOREG_TYPE
  volatile IOREG_TYPE *m_regCLKwrite, *m_regCLKmode, *m_regDATAwrite, *m_regDATAmode;
  // ATN mode/output registers: host mode asserts ATN through these, as it
  // does CLK and DATA. pinMode() costs ~130 us there (gpio_config()).
  volatile IOREG_TYPE *m_regATNmode, *m_regATNwrite;
  // SRQ output, for the bytes of Fast Serial
  volatile IOREG_TYPE *m_regSRQmode, *m_regSRQwrite;
  volatile const IOREG_TYPE *m_regATNread, *m_regCLKread, *m_regDATAread, *m_regRESETread, *m_regSRQread;
  IOREG_TYPE m_bitATN, m_bitCLK, m_bitDATA, m_bitRESET, m_bitSRQ, m_bitSRQout;
#ifdef IEC_USE_LINE_DRIVERS
  IOREG_TYPE m_bitCLKout, m_bitDATAout;
#endif
#endif

#ifdef IEC_FP_JIFFY 
  bool receiveJiffyByte(bool canWriteOk);
  bool transmitJiffyByte(uint8_t numData);
  bool transmitJiffyBlock(uint8_t *buffer, uint8_t numBytes);

  // JiffyDOS LOAD block transfer, host side: one block from a talking device,
  // at most maxBytes (256). numBytes is the block length. eoi is set when the
  // escape sequence after the block says there is no more data.
  bool receiveJiffyBlockHost(uint8_t *buffer, uint16_t &numBytes, uint16_t maxBytes, bool &eoi);

  // JiffyDOS, host-mode functions for sending and receiving bytes.
  bool transmitJiffyByteHost(uint8_t data, bool eoi);
  bool receiveJiffyByteHost(uint8_t &data, bool &eoi);
#endif

#ifdef IEC_FP_SPEEDDOS
  bool transmitSpeedDosByte(uint8_t numData);
  bool receiveSpeedDosByte(bool canWriteOk);
  bool transmitSpeedDosFile();
  bool transmitSpeedDosParallelByte(uint8_t data);
#endif


#ifdef IEC_FP_DOLPHIN
  bool transmitDolphinByte(uint8_t numData);
  bool receiveDolphinByte(bool canWriteOk);
  bool transmitDolphinBurst();
  bool receiveDolphinBurst();
#endif

#ifdef IEC_SUPPORT_PARALLEL
  void startParallelTransaction();
  void endParallelTransaction();
  bool parallelBusHandshakeReceived();
  bool waitParallelBusHandshakeReceived();
  bool waitParallelBusHandshakeReceivedISafe(bool exitOnCLKchange = false);
  void parallelBusHandshakeTransmit();
  void setParallelBusModeInput();
  void setParallelBusModeOutput();
  uint8_t readParallelData();
  void writeParallelData(uint8_t data);
  bool checkParallelPins();
  void enableParallelPins();
  bool isParallelPin(uint8_t pin);

#ifdef IEC_SUPPORT_PARALLEL_XRA1405
  uint8_t m_pinParallelSCK, m_pinParallelCOPI, m_pinParallelCIPO, m_pinParallelCS, m_inTransaction;
  uint8_t XRA1405_ReadReg(uint8_t reg);
  void    XRA1405_WriteReg(uint8_t reg, uint8_t data);

#ifdef IOREG_TYPE
  volatile IOREG_TYPE *m_regParallelCS;
  IOREG_TYPE m_bitParallelCS;
#endif

#else // !IEC_SUPPORT_PARALLEL_XRA1405

  uint8_t m_pinParallel[8];
#ifdef IOREG_TYPE
  volatile IOREG_TYPE *m_regParallelMode[8], *m_regParallelWrite[8];
  volatile const IOREG_TYPE *m_regParallelRead[8];
  IOREG_TYPE m_bitParallel[8];
#endif

#endif // IEC_SUPPORT_PARALLEL_XRA1405

  uint8_t m_pinParallelHandshakeTransmit;
  uint8_t m_pinParallelHandshakeReceive;
  uint8_t m_bufferCtr;

#ifdef IOREG_TYPE
  volatile IOREG_TYPE *m_regParallelHandshakeTransmitMode;
  IOREG_TYPE m_bitParallelHandshakeTransmit;
#if defined(__AVR_ATmega328P__) || defined(__AVR_ATmega2560__)
  IOREG_TYPE m_bitParallelhandshakeReceived = 0;
#endif
#endif // IOREG_TYPE
#endif // IEC_SUPPORT_PARALLEL

#ifdef IEC_FP_EPYX
  bool receiveEpyxByte(uint8_t &data);
  bool transmitEpyxByte(uint8_t data);
  bool receiveEpyxHeader();
  bool transmitEpyxBlock();
#ifdef IEC_FP_EPYX_SECTOROPS
  bool startEpyxSectorCommand(uint8_t command);
  bool finishEpyxSectorCommand();
#endif
#endif

#ifdef IEC_FP_FC3
  void transmitFC3Bytes(uint8_t *data);
  bool receiveFC3Byte(uint8_t *data);
  int8_t transmitFC3Block();
  int8_t transmitFC3ImageBlock();
  int8_t receiveFC3Block();
#endif
  
#ifdef IEC_FP_AR6
  bool transmitAR6Byte(uint8_t data, bool ar6Protocol);
  bool receiveAR6Byte(uint8_t *data);
  int8_t transmitAR6Block(bool ar6Protocol);
  int8_t receiveAR6Block();
#endif

#ifdef IEC_FP_HYPRALOAD
  bool transmitHypraLoadByte(uint8_t data);
  bool transmitHypraLoadBlock();
#endif

#if (defined(IEC_FP_ULOAD3) || defined(IEC_FP_ELOAD1)) && defined(IEC_IMPL_SOFTLOAD)
  // shared bit protocol -- ELoad1 sends and receives bytes exactly as ULoad3 does
  bool uload3Handshake();
  bool receiveULoad3Byte(uint8_t &data);
  bool transmitULoad3Byte(uint8_t value);
#endif

#if defined(IEC_FP_ULOAD3) && defined(IEC_IMPL_SOFTLOAD)
  bool uload3TransferChain(uint8_t track, uint8_t sector, bool saving);
  bool runULoad3Loader();
#endif

#if defined(IEC_FP_ELOAD1) && defined(IEC_IMPL_SOFTLOAD)
  bool runELoad1Loader();
#endif

#if defined(IEC_FP_NIPPON) && defined(IEC_IMPL_SOFTLOAD)
  bool nipponAbort();
  bool nipponWait(bool clkNotAtn, bool state);
  bool nipponHandshake();
  bool receiveNipponByte(uint8_t &data);
  bool transmitNipponByte(uint8_t value);
  bool runNipponLoader();
#endif

#if defined(IEC_FP_MMZAK) && defined(IEC_IMPL_SOFTLOAD)
  bool mmzakWaitCLK(bool state);
  bool transmitMMZakByte(uint8_t value);
  bool receiveMMZakByte(uint8_t &data);
  bool transmitMMZakError();
  bool mmzakReadSector(uint8_t track, uint8_t sector);
  bool mmzakWriteSector(uint8_t track, uint8_t sector);
  bool runMMZakLoader();
#endif

#if defined(IEC_FP_BITFIRE) && defined(IEC_IMPL_SOFTLOAD)
  // Bitfire keeps its per-session state in one struct: thirteen revisions
  // differ in directory layout and block header, not in the bit protocol.
  struct BitfireSession {
    uint8_t variant, dirSector, interleave, nextFile, track, sector, offset;
    uint16_t fileCrc;
    const uint8_t *hdr;
  };

  bool receiveBitfireByte(uint8_t rxtx, uint8_t &data);
  bool bitfireLoadDrivecode(uint8_t variant);
  bool bitfireLoadDir(uint8_t *dirBuf, uint8_t sector);
  void bitfireIterateSector(BitfireSession &s);
  void bitfireIterateFile(BitfireSession &s, const uint8_t *dirBuf, uint8_t file);
  void bitfireDirEntry(BitfireSession &s, const uint8_t *dirBuf, uint8_t i,
                       uint16_t &addr, uint16_t &length);
  bool bitfireLoadFile(BitfireSession &s, uint8_t *dirBuf, uint8_t file);
  bool runBitfireLoader(uint8_t rxtx, uint8_t variant, uint8_t proto);
#endif

#if defined(IEC_FP_ULTRABOOT) && defined(IEC_IMPL_SOFTLOAD)
  void ultrabootMapSector(uint8_t &track, uint8_t &sector, uint8_t speedzone);
  bool transmitUltrabootByte(uint8_t value);
  bool ultrabootDetect(const uint8_t *cmd, uint8_t cmdLen,
                       uint8_t &track, uint8_t &sector, uint8_t &speedzone);
  bool runUltrabootLoader(const uint8_t *cmd, uint8_t cmdLen);
#endif

#if defined(IEC_FP_KRILL) && defined(IEC_IMPL_SOFTLOAD)
  bool krillReadByte(uint8_t rxtx, uint8_t &data, bool atnData = false);
  bool krillSendByte(uint8_t rxtx, uint8_t b);
  bool krillSendBlock(uint8_t rxtx, uint8_t variant, const uint8_t *hdr,
                      uint8_t hdrLen, const uint8_t *data, uint16_t dataLen,
                      uint16_t &crc);
  bool krillLoadDrivecode(uint8_t rxtx, uint8_t variant);
  int16_t krillReadFilename(uint8_t rxtx, uint8_t variant, char *name,
                            uint8_t maxLen, bool allowTS);
  void krillBlockHeader(uint8_t variant, uint8_t bi, uint8_t lastUsed,
                        bool eoi, uint8_t hd[2]);
  bool krillSendFile(uint8_t rxtx, uint8_t variant, const char *name,
                     bool byTS, uint16_t &fileCrc);
  bool runKrillLoader(uint8_t rxtx, uint8_t variant,
                      const uint8_t *cmd, uint8_t cmdLen);
#endif

#if defined(IEC_FP_SPARKLE) && defined(IEC_IMPL_SOFTLOAD)
  // Sparkle: almost nothing is fixed, so the session carries the disk's
  // parameters, the byte encoding and the four production quirks.
  enum { SPK_ENC_NONE, SPK_ENC_20, SPK_ENC_21, SPK_ENC_21FF };

  struct SparkleSession {
    uint8_t variant, enc;
    uint8_t bundleLen, track, sector;
    uint8_t currentIl, numSectors, used[3], remaining;
    uint8_t interleave[4], prodId[3], nextId;
    uint8_t currentDir;
    bool    hasSaver, saveActive;
    bool    hasSkew, hasNsreset, bundleInv, fullSubsct;
    bool    dirReversed, dirLayoutKnown;
  };

  static uint8_t sparkleDecode(uint8_t enc, uint8_t v);
  uint8_t sparkleParam(SparkleSession &s, const uint8_t *bam, uint8_t pm);
  void sparkleDecodeBlock(SparkleSession &s, uint8_t *data);
  bool sparkleLoadDir(SparkleSession &s, uint8_t *dirBuf, uint8_t dirIndex);
  void sparkleAdvanceSector(SparkleSession &s, uint8_t ds);
  uint8_t sparkleIterateSector(SparkleSession &s);
  void sparkleTrackChanged(SparkleSession &s);
  bool sparkleInitDisk(SparkleSession &s, uint8_t *dirBuf, uint16_t bootCrc);
  bool sparkleFindDirEntry(SparkleSession &s, uint8_t *dirBuf, uint8_t bundle, uint8_t &bptr);
  bool sparkleReadByte(uint8_t &data, uint32_t timeoutMs);
  bool sparkleSendBundle(SparkleSession &s, uint8_t *dirBuf, uint8_t bundle);
  bool sparkleHandleSave(SparkleSession &s);
  bool runSparkleLoader(const uint8_t *cmd, uint8_t cmdLen);
#endif

#if defined(IEC_FP_TRANSWARP) && defined(IEC_IMPL_SOFTLOAD)
  void twBootPair(uint8_t pair);
  bool twFindBootTS(uint8_t &bootT, uint8_t &bootS);
  uint16_t twSendBootBlock(const uint8_t *data, uint32_t readyTimeoutUs);
  uint8_t twWaitATNRise(uint32_t timeoutUs, uint32_t cps, uint32_t &tHigh);
  uint8_t twReceivePairs(uint8_t *out, uint16_t len, uint32_t timeoutUs, uint32_t cps, uint16_t *progress, uint32_t firstHalfUs, uint8_t errBase);
  uint8_t twReceiveStageA(uint8_t *out, uint32_t timeoutUs, uint32_t cps, uint16_t *progress);
  uint8_t twReceiveStageB(uint8_t *out, uint16_t len, uint32_t timeoutUs, uint32_t cps, uint16_t *progress);
  uint8_t twSendDirAndReceiveStageC(const uint8_t *dir, uint8_t dirLen, uint8_t *out, uint16_t len, uint32_t timeoutUs, uint32_t cps, uint16_t *progress);
#ifdef ESP_PLATFORM
  static void twSendGetByte(IECBusHandler *h, uint8_t b, uint32_t t0, uint32_t cps);
  static uint8_t twSendBaseBlock(IECBusHandler *h, const uint8_t *packed, uint8_t driveChk, uint8_t lastInTrack, uint32_t cps, uint32_t timeoutUs);
  static void twSendBufferBlock(IECBusHandler *h, const uint8_t *packed, uint32_t t0High, uint32_t cps);
  bool twRunPayload(const uint8_t *stageC, const uint8_t *dir, uint32_t cps, uint16_t *progress);
#endif
  bool runTranswarpLoader(const uint8_t *cmd, uint8_t cmdLen);
#endif

#if defined(IEC_FP_SPINDLE) && defined(IEC_IMPL_SOFTLOAD)
  bool spindleWriteByte(uint8_t b, uint32_t timeoutMs);
  uint8_t spindleDetectVersion(const uint8_t *initSector);
  bool spindleSendBlock(uint8_t variant, uint8_t *nextCmd);
  bool runSpindleLoader(const uint8_t *cmd, uint8_t cmdLen);

  // Spindle 3.x, in protocol/spindle3.cpp. It shares only the sector bitmap
  // with 2.x; a sector is cut into length-prefixed UNITS walked backwards, and
  // the computer can interrupt to request a job by number.
  struct Spindle3Session {
    uint8_t  cmd[3], nextCmd[3], nextId[3];
    uint8_t  ppUnits[0x60];
    uint8_t  track, blockDelay;
    uint16_t jobCrc;
    bool     initDone, async;
  };

  bool spindleV3WriteByte(uint8_t b, uint32_t timeoutMs);
  bool spindleV3SendUnit(const uint8_t *unit, uint8_t len, bool chain, bool more);
  uint8_t spindleReceiveJobNo();
  uint8_t spindleCopyCR(Spindle3Session &s);
  bool spindleV3WaitRequest();
  bool spindleV3WaitComputer(bool &async);
  bool spindleSendUnits(Spindle3Session &s, uint8_t pos, bool pp);
  bool runSpindleV3Loader();
#endif

#if (defined(IEC_FP_BOOZE) || defined(IEC_FP_BITFIRE) || defined(IEC_FP_SPINDLE) || defined(IEC_FP_SPARKLE) || defined(IEC_FP_KRILL)) && defined(IEC_IMPL_SOFTLOAD)
  // shared by Booze and Bitfire, which move bytes the same way
  bool fastWaitATN(bool state, uint32_t timeoutMs);
  bool clockedWriteByte(uint8_t b, uint32_t timeoutMs);
#endif

#ifdef IEC_IMPL_SOFTLOAD
  // Block until the medium behind the current device changes, which is how
  // every multi-disk loader handles "wrong side, please swap". Returns false
  // if the computer gave up (ATN) or the device is being reset instead.
  bool waitForDiskChange(bool atnWaiting = false);
#endif

#if defined(IEC_FP_BOOZE) && defined(IEC_IMPL_SOFTLOAD)
  bool receiveBoozeByte(uint8_t &data);
  bool boozeSendBlock(const uint8_t *data, uint8_t from, uint16_t *crc);
  bool boozeSendFile(uint16_t &fileCrc);
  void boozeBusLock();
  bool boozeFindDir(uint8_t &dirSector, uint8_t *dirBuf);
  bool runBoozeLoader();
#endif

#if defined(IEC_FP_DREAMLOAD) && defined(IEC_IMPL_SOFTLOAD)
  bool dreamloadWait(bool atnNotCLK, bool state);
  bool receiveDreamloadByte(uint8_t &data);
  bool receiveDreamloadByteOld(uint8_t &data);
  bool transmitDreamloadByte(uint8_t value);
  bool dreamloadSendBlock(const uint8_t *data);
  bool runDreamloadLoader();
#endif

#if defined(IEC_FP_GEOS) && defined(IEC_IMPL_SOFTLOAD)
  // GEOS/Wheels byte layer. The session loops are not ported yet -- see
  // protocol/geos.cpp.
  bool geosWaitByteStart();
  bool geosSendByteCommon();
  bool receiveGeosByte(uint8_t rxtx, uint8_t &data);
  bool transmitGeosByte(uint8_t rxtx, uint8_t value);
  // session layer, protocol/geos_session.cpp
  bool geosWaitCLK(bool state);
  bool geosTransmitByteWait(uint8_t rxtx, uint8_t byte);
  bool geosTransmitBuffer(uint8_t rxtx, const uint8_t *data, uint16_t len);
  bool geosReceiveBuffer(uint8_t rxtx, uint8_t *data, uint16_t len);
  bool geosReceiveLenBlock(uint8_t rxtx, uint8_t *data);
  bool geosTransmitStatus(uint8_t rxtx, bool ok);
  bool geosSendChain(uint8_t rxtx, uint8_t track, uint8_t sector, const uint8_t *key);
  bool runGeosLoader(uint8_t rxtx, uint8_t variant);
  bool runGeosStage1Loader(uint8_t rxtx, uint8_t variant, const uint8_t *key);
#ifdef IEC_FP_WHEELS
  bool wheelsTransmitBuffer(uint8_t rxtx, uint8_t variant, const uint8_t *data, uint16_t len);
  bool wheelsTransmitByteWait(uint8_t rxtx, uint8_t variant, uint8_t byte);
  bool wheelsReceiveBuffer(uint8_t rxtx, uint8_t variant, uint8_t *data, uint16_t len);
  bool runWheelsStage1Loader(uint8_t rxtx, uint8_t variant);
  bool runWheelsStage2Loader(uint8_t rxtx, uint8_t variant);
#endif
#endif

#if defined(IEC_FP_FC3) && defined(IEC_IMPL_SOFTLOAD)
  bool transmitFC3OldFreezeByte(uint8_t value, bool ntsc);
  bool runFC3OldFreezeLoader(uint8_t rxtx);
#endif

#if defined(IEC_FP_SAMSJOURNEY) && defined(IEC_IMPL_SOFTLOAD)
  bool samsWaitATN(bool state);
  bool receiveSamsByte(uint8_t &data);
  bool transmitSamsByte(uint8_t value);
  bool transmitSamsBlock(uint8_t marker, uint8_t length, const uint8_t *data);
  bool samsOpenByName(uint8_t channel, uint8_t name, bool replace);
  bool samsReadFile(uint8_t name);
  bool samsWriteFile(uint8_t name, bool &aborted);
  bool samsScanDirectory();
  bool runSamsJourneyLoader();
  static uint8_t samsNameFromTS(uint8_t track, uint8_t sector);
  static uint8_t samsHexPairToByte(const char *s, uint8_t len);
#endif

#if defined(IEC_FP_N0SD0S) && defined(IEC_IMPL_SOFTLOAD)
  bool receiveN0SD0SByte(uint8_t &data, bool lsbFirst = false);
  bool transmitN0SD0SByte(uint8_t value, bool detectRequest = false);
  bool transmitDefenderByte(uint8_t value);
  bool transmitDefenderPhases(uint8_t pLow, uint8_t qLow, uint8_t pHigh, uint8_t qHigh);
  uint8_t defenderBuildTables(uint8_t *page);
  bool sendN0SD0SBlock(uint8_t header, const uint8_t *payload, uint8_t count, bool *aborted, bool detectRequest = false);
  bool openN0SD0SFile(const char *name);
  bool skipN0SD0SBytes(uint32_t count);
  bool runN0SD0SLoader(uint16_t address);
  bool n0sWaitDATA(bool state);
  bool n0sWaitStart();
  bool receiveN0SIfflByte(uint8_t &data);
  bool transmitN0SIfflByte(uint8_t value, bool start = false, bool more = false);
  bool n0sScanFile(uint8_t *sectors, uint8_t *tracks);
  bool n0sSendBlocks();
  bool n0sSendBuffer(uint8_t pos);
  bool n0sTransferFile(uint8_t track, uint8_t sector, uint8_t offset, bool write);
  bool n0sSendFileBlocks(uint8_t track, uint8_t sector, uint8_t offset, uint8_t endTrack, uint8_t endSector, uint8_t endOffset);
  bool runN0SD0SIfflLoader(uint8_t param);
  uint8_t snapScanFile(uint8_t *tracks, uint8_t *sectors, uint8_t *offsets);
  bool snapSendByte(uint8_t value, bool &stopped);
  bool snapSendFile(uint8_t track, uint8_t sector, uint8_t offset, uint8_t endTrack, uint8_t endSector);
  bool runN0SD0SSnapLoader();
  bool nosWaitATNLow();
  bool transmitNostalgiaByte(uint8_t value);
  bool runNostalgiaLoader();
#ifdef IEC_PROTOCOL_FILES
  static bool protocolResetIdle(void *bus);
  static bool protocolLastFile(void *bus, uint8_t *track, uint8_t *sector);
  static bool protocolReadSector(void *bus, uint8_t track, uint8_t sector, uint8_t *data);
#endif
#endif

#if defined(IEC_FP_NECIFFL) && defined(IEC_IMPL_SOFTLOAD)
  bool necWaitATN();
  bool transmitNecIfflByte(uint8_t value);
  bool necReadTable(uint8_t sector, uint8_t file, uint8_t &first, uint8_t &next);
  bool necSendFile(uint8_t file);
  bool necHoldBusy(uint32_t us);
  bool runNecIfflLoader(uint8_t param);
#endif

#if defined(IEC_FP_BKSLOAD) && defined(IEC_IMPL_SOFTLOAD)
  bool bksWaitATN(bool state);
  bool receiveBksByte(uint8_t &data);
  bool transmitBksBlock(const uint8_t *gcr);
  bool bksSendSector();
  bool bksSendTrack(uint8_t track);
  bool runBksLoader();
#endif

#if defined(IEC_FP_GIJOE) && defined(IEC_IMPL_SOFTLOAD)
  bool gijoeAbort();
  bool gijoeWaitCLK(bool state);
  bool receiveGIJoeByte(uint8_t &data);
  bool transmitGIJoeByte(uint8_t value);
  bool transmitGIJoeData(uint8_t value);
  bool transmitGIJoeError();
  bool runGIJoeLoader();
#endif

#ifdef IEC_FP_TURBODISK
  bool waitTurbodiskHandshake();
  bool transmitTurbodiskByte(uint8_t data);
  bool transmitTurbodiskBuffer(const uint8_t *data, uint8_t len);
  bool transmitTurbodiskBlock();
  bool startTurbodiskLoad(const uint8_t *cmd, uint8_t cmdLen);
#endif

#if defined(IEC_SUPPORT_FASTLOAD)
  uint8_t m_bufferSize;
#if IEC_DEFAULT_FASTLOAD_BUFFER_SIZE>0
#if defined(IEC_FP_FC3)
  uint8_t  m_buffer[260];
#elif (defined(IEC_FP_EPYX) && defined(IEC_FP_EPYX_SECTOROPS)) || defined(IEC_FP_AR6) || defined(IEC_FP_HYPRALOAD) || defined(IEC_FP_TURBODISK)
  uint8_t  m_buffer[256];
#else
  uint8_t  m_buffer[IEC_DEFAULT_FASTLOAD_BUFFER_SIZE];
#endif
#else
  uint8_t *m_buffer;
#endif
#endif

  // Last, so that the members above keep their offsets and the timed code its bytes
  IECRegion m_region;
  IECRegionGate m_gate;     // who may use m_region: task() or IECHost

  static IECBusHandler *s_bushandler;
  static void atnInterruptFcn(INTERRUPT_FCN_ARG);
};

#endif
