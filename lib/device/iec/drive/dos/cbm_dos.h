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

#ifndef IEC_DOS_CBM_DOS_H
#define IEC_DOS_CBM_DOS_H

// The command channel. execute() tries four groups in order, the first that
// consumes the command wins:
//
//   cmdMeatloafPrefix()    meatloaf_dos.cpp  Meatloaf commands that must win
//                                            over a CBM one with the same letters
//   cmdCbm()               cbm_dos.cpp       CBM DOS 2.6 / 1581
//   cmdSd2iec()            sd2iec_dos.cpp    SD2IEC and CMD extensions
//   cmdMeatloafExtended()  meatloaf_dos.cpp  auth:, else 31
//
// Each cmdXxx() dispatcher only decides which command it is; every command has
// its own function. A DOS for particular media (CMD HD, IDE64) derives from
// this and overrides the partition commands.

#include <cstdint>
#include <memory>
#include <string>

#include "dos_host.h"
#include "../../../../meatloaf/media/hd/partition_select.h"

class MFile;
class MStream;

class CbmDos {
public:
  explicit CbmDos(DosHost& host) : m_host(host) {}
  virtual ~CbmDos() = default;
  virtual hdpart::Kind kind() const { return hdpart::Kind::None; }
  void execute(std::string command, const uint8_t* raw, uint8_t rawLen);  // command is CR-stripped and non-empty
protected:
  DosHost& m_host;
  const uint8_t* m_raw = nullptr;   // the command as received (binary arguments); valid only inside execute()
  uint8_t m_rawLen = 0;
  int  m_extMode = 0;     // sd2iec XE mode (0-4), reported only
  bool m_extHide = false; // sd2iec XE+/XE-

  // The dispatchers. Each returns true if it consumed the command, false to
  // let the next group try it.
  virtual bool cmdMeatloafPrefix(std::string& command);
  virtual bool cmdCbm(std::string& command, uint8_t media, size_t colon);
  virtual bool cmdSd2iec(std::string& command, size_t colon);
  virtual void cmdMeatloafExtended(std::string& command);

  // --- cbm_dos.cpp: CBM DOS 2.6 / 1581 ---------------------------------------
  bool cmdBlock(const std::string& command);                                  // B-x: false when not a block command
  void cmdBlockPointer(const std::string& command);                           // B-P
  void cmdBlockReadWrite(const std::string& command, bool for_write);         // B-R / B-W
  void cmdBlockAllocate(const std::string& command, bool allocate);           // B-A / B-F
  void cmdBlockExecute(const std::string& command);                           // B-E
  void cmdInitialize();                                                       // I
  void cmdPosition();                                                         // P (REL record)
  bool cmdMemory(const std::string& command);                                 // M-R / M-W / M-E
  void cmdMemoryRead(uint16_t address);
  // Identifying bytes the real drive holds in its memory, which M-R reports
  // over drive memory (overlayMemoryIdentity). C64 OS 1.08 identifies drives
  // this way: $FEA4 "HD"/"FD" = CMD, $0000 "IDE64" = IDE64. bytes nullptr =
  // none. Here: a plain .dnp is a CMD native partition, so "HD".
  struct MemoryIdentity { uint16_t address; const char* bytes; };
  virtual MemoryIdentity memoryIdentity() const;
  void cmdMemoryWrite(uint16_t address);
  void cmdNew(const std::string& command, size_t colon);                      // N
  void cmdLock(const std::string& arg);                                       // L
  void cmdScratch(const std::string& command, size_t colon);                  // S
  void cmdValidate();                                                         // V
  bool cmdUser(const std::string& command);                                   // U-x
  void cmdBurst();                                                            // U0 + a command byte
  void cmdUserBlock(const std::string& command, bool for_write);              // U1/UA, U2/UB
  void cmdRename(const std::string& arg);                                     // R:new=old
  void cmdRenameHeader(const std::string& arg);                               // R-H:name
  void cmdCopy(const std::string& arg);                                       // C:new=old[,old2...]
  void cmdSelectSubPartition(const std::string& command, size_t colon);       // /[d:]name (1581)

  // --- sd2iec_dos.cpp: SD2IEC and CMD extensions ------------------------------
  virtual bool cmdChangePartition(const std::string& command);                // CP / C<shift-P>: sd2iec single partition 1 here, media DOSes override
  bool partitionFromCommand(const std::string& command);                      // parses the partition number, asks the host to select it
  virtual void cmdGetPartitionInfo();                                         // G-P: sd2iec single-partition record here, CmdHdDos/Ide64Dos override
  virtual void cmdGeos();                                                     // GEOS: 31 here, CmdHdDos starts its resident turbo
  virtual void cmdRenamePartition(const std::string& arg);                    // R-P: 31 here, CmdHdDos overrides
  virtual void cmdDeletePartition();                                          // D-P: 31 here, CmdHdDos overrides
  void cmdMakeDirectory(const std::string& arg);                              // MD
  void cmdRemoveDirectory(const std::string& arg);                            // RD
  void cmdPrintWorkingDirectory();                                            // PWD
  void cmdSetRom(const std::string& arg);                                     // XR:name
  void cmdReadTime(const std::string& command);                               // T-RA/T-RI/T-RD/T-RB/T-RZ
  void cmdSetTime(const std::string& command, size_t colon);                  // T-WA/T-WI/T-WD/T-WB
  void cmdSetTimezone(const std::string& command, size_t colon);              // T-WZ

  // --- meatloaf_dos.cpp: Meatloaf's own commands ------------------------------
  bool cmdFastLoaderSwitch(const std::string& command);                       // EJ/EE/EA/EF/ED +/-
  bool cmdUtf8Mode(const std::string& command);                               // UTF8
  bool cmdFilePosition(std::string command);                                  // F-P
  void cmdHardReset(const std::string& command);                              // U{Shift-J}[+]
  virtual void cmdPartitionAdmin(const std::string& args);                    // partition:...: 31 here, CmdHdDos has the commands
  std::string mediaPath(const std::string& name);                             // a file named in a partition command

  // --- Helpers (cbm_dos.cpp). Each that can fail sets the status itself. ------
  std::string fromWire(const std::string& s) const;                           // UTF-8 unless restricted
  std::string toWire(const std::string& s) const;                             // UTF-8 unless restricted
  bool isBarePwd(const std::string& command) const;                           // PWD, not a binary P
  bool blockParams(const std::string& command, int p[4], int needed);         // 30 on a malformed or short list
  bool trackSectorInRange(int track, int sector);                             // 66 when either exceeds a byte
  std::shared_ptr<MStream> openImageForUpdate(std::unique_ptr<MFile>& image); // in|out on the cwd's container; 26/74
  void invalidateListings();                                                  // after writing the image behind ImageBroker
  static std::string stripDrivePrefix(const std::string& name);              // "0:NAME" -> "NAME"
  static bool hasWildcard(const std::string& name);
};

#endif
