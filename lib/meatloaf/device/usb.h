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

// USB: - USB Mass Storage Device
// https://github.com/espressif/esp-usb/tree/master
// https://github.com/espressif/esp-usb/blob/master/device/esp_tinyusb/README.md
// https://github.com/chegewara/esp32-usb-v2
// https://github.com/volca/wireless_usb_disk/tree/main
//

#ifndef MEATLOAF_DEVICE_USB
#define MEATLOAF_DEVICE_USB

#include "meatloaf.h"
#include "volume_factory.h"
#include "string_utils.h"

/********************************************************
 * MFileSystem
 ********************************************************/

class USBFileSystem: public MFileSystem 
{
public:
    USBFileSystem(): MFileSystem("usb") {};

    bool handles(std::string name) override {
        return mstr::startsWith(name, (char*)"usb:", false);
    }

    MFile* getFile(std::string path) override {
        VolumeFactory factory = usb_volume_factory();
        if (factory == nullptr)
            return nullptr;
        return factory(path);
    }
};

#endif // MEATLOAF_DEVICE_USB