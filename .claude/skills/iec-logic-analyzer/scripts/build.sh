#!/bin/sh
# Build iec_cap into <repo>/.captures/bin/iec_cap. Needs libusb-1.0
# (brew install libusb). Run from anywhere.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/../../../.." && pwd)
mkdir -p "$REPO/.captures/bin"
PREFIX=$(brew --prefix libusb 2>/dev/null || echo /usr/local)
clang -O2 -Wall -o "$REPO/.captures/bin/iec_cap" "$HERE/iec_cap.c" \
    -I"$PREFIX/include/libusb-1.0" -L"$PREFIX/lib" -lusb-1.0
echo "built $REPO/.captures/bin/iec_cap"
