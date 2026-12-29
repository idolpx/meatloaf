# Copyright (c) 2026 Gennaro Tortone
# SPDX-License-Identifier: MIT

# Needs cc65 (https://cc65.github.io) and python3

CL65   ?= cl65
PYTHON ?= python3

all: iffltest.d64

iffltest.prg: iffltest.s n0sdos_drive.bin
	$(CL65) -t c64 -C c64-asm.cfg -o $@ iffltest.s

iffltest.d64: iffltest.prg mkd64.py
	$(PYTHON) mkd64.py iffltest.prg $@

# key 3: make skyshark SKYSHARK=<the d64 of Sky Shark>
iffltest_skyshark.d64: iffltest.prg skyshark.py $(SKYSHARK)
	$(PYTHON) skyshark.py $(SKYSHARK) iffltest.prg $@

skyshark:
	@test -n "$(SKYSHARK)" || { echo "usage: make skyshark SKYSHARK=<d64 of Sky Shark>"; exit 1; }
	$(MAKE) iffltest_skyshark.d64

clean:
	rm -f iffltest.prg iffltest.d64 iffltest_skyshark.d64 *.o

.PHONY: all clean skyshark
