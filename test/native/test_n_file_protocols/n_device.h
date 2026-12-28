// Meatloaf - A Commodore 64/128 multi-device emulator
// https://github.com/idolpx/meatloaf
// Copyright(C) 2026 James Johnston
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

#ifndef TEST_N_DEVICE_H
#define TEST_N_DEVICE_H

#include "../../../lib/network-protocol/Protocol.h"

// Stands in for lib/fnjson, which needs cJSON.
class FNJSON
{
public:
    void setProtocol(NetworkProtocol *) {}
    bool parse() { return false; }
    void setReadQuery(const std::string &, uint8_t) {}
    int readValueLen() { return 0; }
    bool readValue(uint8_t *, unsigned short) { return true; }
    bool status(NetworkStatus *) { return false; }
};
#define JSON_H

#include "fnSystem.h"

// Stands in for lib/bus/iec/IECFileDevice.h: only what network.cpp calls.
class IECFileDevice
{
public:
    IECFileDevice(uint8_t devnr) : m_devnr(devnr) {}
    virtual ~IECFileDevice() {}
    void setDeviceNumber(uint8_t devnr) { m_devnr = devnr; }
    void clearStatus() {}
    void sendSRQ() {}

protected:
    virtual void task() {}
    virtual bool open(uint8_t channel, const char *name, uint8_t nameLen) = 0;
    virtual void close(uint8_t channel) = 0;
    virtual uint8_t write(uint8_t channel, uint8_t *buffer, uint8_t bufferSize, bool eoi) = 0;
    virtual uint8_t read(uint8_t channel, uint8_t *buffer, uint8_t bufferSize, bool *eoi) = 0;
    virtual void execute(const char *command) = 0;
    virtual uint8_t getStatusData(char *buffer, uint8_t bufferSize, bool *eoi) = 0;
    virtual void reset() {}
    uint8_t m_devnr;
};
#define IECFILEDEVICE_H

#include "../../../lib/device/iec/network.h"

#endif
