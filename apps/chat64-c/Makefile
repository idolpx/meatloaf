# Meatloaf - A Commodore 64/128 multi-device emulator
# https://github.com/idolpx/meatloaf
# Copyright(C) 2026 James Johnston
#
# Meatloaf is free software : you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# Meatloaf is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with Meatloaf. If not, see <http://www.gnu.org/licenses/>.

CL65 ?= cl65
CC ?= gcc
CFLAGS_HOST ?= -std=c99 -Wall -Wextra -O2 -DCHAT64_HOST

PRG = chat64.prg
C64_SRC = chat64.c mlhttp.c protocol.c
HOST_TEST = test_protocol

.PHONY: all test clean

all: $(PRG)

$(PRG): $(C64_SRC) protocol.h mlhttp.h
	$(CL65) -t c64 -O -o $@ $(C64_SRC)

$(HOST_TEST): test_protocol.c protocol.c protocol.h
	$(CC) $(CFLAGS_HOST) -o $@ test_protocol.c protocol.c

test: $(HOST_TEST)
	./$(HOST_TEST)

clean:
	rm -f $(PRG) $(HOST_TEST) *.o
