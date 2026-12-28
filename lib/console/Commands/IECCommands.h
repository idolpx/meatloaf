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

#pragma once

#include "../ConsoleCommand.h"

#include <string>

namespace ESP32Console::Commands
{
    const ConsoleCommand getIECCommand();

    const ConsoleCommand getEnableCommand();

    const ConsoleCommand getDisableCommand();

    const ConsoleCommand getUseCommand();

    const ConsoleCommand getExecCommand();

    // File channels on the selected device - the console's stand-in for
    // OPEN/GET#/PRINT#/CLOSE on a C64.
    const ConsoleCommand getOpenCommand();

    const ConsoleCommand getReadCommand();

    const ConsoleCommand getWriteCommand();

    const ConsoleCommand getCloseCommand();

    const ConsoleCommand getChannelsCommand();
}

namespace ESP32Console
{
    // Device id selected with the "use" command, or 0 when none is selected.
    // Shown in the console prompt via the "%dev%" token.
    int iecSelectedDeviceId();

    // Point the selected device at the console's working directory. Called by
    // setCurrentPath() so the device follows every console cd; no-op when no
    // device is selected.
    void iecSyncSelectedDeviceCwd(const std::string &url);
}
