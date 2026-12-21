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
// IECSrqTx -- send bytes to the computer as pulses on the SRQ line
//
// A C64 cannot read the level of SRQ: the line reaches only CIA1's FLAG input,
// which latches a FALLING EDGE (it is also the cassette read line). So a byte
// is carried in the time between falling edges, the way tape data is:
//
//   - every pulse pulls SRQ low for IEC_SRQ_PULSE_US, then releases it
//   - a byte is 9 pulses: a start pulse, then one pulse per bit, bit 0 first
//   - the time from one pulse's falling edge to the next carries one bit:
//     IEC_SRQ_UNIT_US for a 0, 2 * IEC_SRQ_UNIT_US for a 1
//   - after the last pulse the line stays released for at least
//     IEC_SRQ_GAP_UNITS * IEC_SRQ_UNIT_US, so a receiver takes any edge more
//     than ~3.5 units after the previous one as a new start pulse
//
// The unit is sized for the receiver: a C64 IRQ handler reached through the
// KERNAL's $0314 vector needs ~160 cycles per edge, plus up to ~43 when a VIC
// bad line delays the IRQ. At 60 us FLAG merged edges (measured on an
// Ultimate 64: 4 of 60 bytes arrived, all $FF); 200 us leaves margin.
// apps/srq/srqrecv.s is a receiver.
//
// send() blocks in the caller until the byte is out (2-4 ms), with
// interrupts off only around each pulse; the core it runs on decides how
// often it is preempted. The disk commands call it from the iec_host task on
// core 1 between blocks, so pulses never overlap a transfer - which matters
// to a 1571 or 1581, whose CIA shift register is clocked by SRQ. Preemption before an edge can make it late; an
// edge more than 25 us late is not sent, the byte is abandoned (the receiver
// drops the partial byte at the next start) and sent again.
// The encoding carries no checksum, so a receiver should treat what it gets
// as advisory (a progress percentage that goes backwards can be ignored).
// -----------------------------------------------------------------------------

#ifndef IECSRQTX_H
#define IECSRQTX_H

#include <stdint.h>

#define IEC_SRQ_UNIT_US   200   // one bit time for a 0; a 1 is two
#define IEC_SRQ_PULSE_US    8   // how long each pulse holds SRQ low
#define IEC_SRQ_GAP_UNITS   5   // released time after a byte, in units

// A byte stream may carry progress: IEC_SRQ_PROGRESS followed by a
// percentage, 0-100 (iec dump/write/copy send it). Everything else is data.
#define IEC_SRQ_PROGRESS  0x01

class IECBusHandler;

class IECSrqTx
{
 public:
  // Send one byte on 'bus'; blocks until it is out. Returns false when this
  // platform cannot send, or when every try had a late edge.
  static bool send(IECBusHandler *bus, uint8_t data);

 private:
  static bool sendByte(IECBusHandler *bus, uint8_t data);  // false: an edge was late, resend
};

#endif
