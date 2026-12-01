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

#ifndef IEC_DOS_IDE64_DOS_H
#define IEC_DOS_IDE64_DOS_H

// The command channel for IDE64 CFS images (.hdd): CBM DOS plus working CP / C<shift-P>.

#include "cbm_dos.h"

class Ide64Dos : public CbmDos {
public:
  using CbmDos::CbmDos;
  hdpart::Kind kind() const override { return hdpart::Kind::CFS; }
protected:
  bool cmdChangePartition(const std::string& command) override;
  // A CFS image HAS a partition table: G-P answers from it (CMD layout).
  void cmdGetPartitionInfo() override;
  // partition:create,<name>[,cfs|geos][,<MB>] / delete,<n>... / pack / default,<n>
  void cmdPartitionAdmin(const std::string& args) override;
  // A real IDE64 holds "IDE64" at $0000; C64 OS 1.08 identifies it by M-R
  // $0002 = "E6" and only then uses paths and partitions with the drive.
  MemoryIdentity memoryIdentity() const override { return { 0x0000, "IDE64" }; }
};

#endif
