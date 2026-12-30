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

#include "AFPStatus.h"

#include <cerrno>

nDevStatus_t afp_errno_to_status(int error)
{
    switch (-error)
    {
    case 0:
        return NDEV_STATUS::SUCCESS;
    case ENOENT:
        return NDEV_STATUS::FILE_NOT_FOUND;
    case EEXIST:
        return NDEV_STATUS::FILE_EXISTS;
    case EACCES:
    case EPERM:
    case EROFS:
        return NDEV_STATUS::ACCESS_DENIED;
    case ENOSPC:
        return NDEV_STATUS::NO_SPACE_ON_DEVICE;
    case EISDIR:
    case ENOTDIR:
    case EINVAL:
    case ENAMETOOLONG:
        return NDEV_STATUS::INVALID_DEVICESPEC;
    case EHOSTUNREACH:
    case ENETUNREACH:
        return NDEV_STATUS::NETWORK_UNREACHABLE;
    case ECONNREFUSED:
        return NDEV_STATUS::CONNECTION_REFUSED;
    case ETIMEDOUT:
        return NDEV_STATUS::SOCKET_TIMEOUT;
    case ENOTCONN:
        return NDEV_STATUS::NOT_CONNECTED;
    default:
        return NDEV_STATUS::GENERAL;
    }
}
