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

#ifndef IEC_DOS_CMD_DOS_H
#define IEC_DOS_CMD_DOS_H

// The command channel for CMD HD / FD images (DHD, D1M, D2M, D4M): CBM DOS plus
// working CP / C<shift-P>, the partition-table commands G-P, R-P and D-P, and
// the Meatloaf partition:create / partition:delete / partition:default.

#include "cbm_dos.h"

class CmdHdDos : public CbmDos {
public:
  using CbmDos::CbmDos;
  hdpart::Kind kind() const override { return hdpart::Kind::CMD; }
protected:
  bool cmdChangePartition(const std::string& command) override;
  void cmdGetPartitionInfo() override;
  void cmdGeos() override;
  void cmdRenamePartition(const std::string& arg) override;
  void cmdDeletePartition() override;
  void cmdPartitionAdmin(const std::string& args) override;
  // C64 OS 1.08: M-R $FEA4 "HD" on a CMD HD image, "FD" on a D1M/D2M/D4M.
  MemoryIdentity memoryIdentity() const override;
private:
  std::string container();
};

#endif
