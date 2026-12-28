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

#ifndef ML_STUB_SYS_WAIT_H
#define ML_STUB_SYS_WAIT_H
#ifndef _WIN32
/* A POSIX host (Linux, macOS) has the real header, with waitpid(). */
#include_next <sys/wait.h>
#else
/* mingw has no sys/wait.h; libarchive's archive_windows.h supplies waitpid. */
#ifndef WIFEXITED
#define WIFEXITED(s) (1)
#define WEXITSTATUS(s) (s)
#define WIFSIGNALED(s) (0)
#define WTERMSIG(s) (0)
#endif
#endif
#endif
