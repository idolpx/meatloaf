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

// One partition surface over both CMD (DHD/D1M/D2M/D4M) and IDE64 CFS (.hdd)
// images, so the drive's CP<n> and the console's `partition` command share a
// single implementation. The two formats have DIFFERENT valid ranges - CMD is
// 1..254, CFS is 1..16 (1-based over the valid entries of a 16-entry table) -
// and they must not be merged into one bound. select() owns the authoritative
// bound for each format; resolve() applies the same limit as a pre-filter on
// numeric input, so a change to either bound must update both.
#ifndef MEATLOAF_MEDIA_PARTITION_SELECT
#define MEATLOAF_MEDIA_PARTITION_SELECT

#include <string>
#include <vector>
#include <stdint.h>

namespace hdpart {

enum class Kind { None, CMD, CFS };

struct Target {
    Kind kind = Kind::None;
    std::string container;
    explicit operator bool() const { return kind != Kind::None; }
};

struct View {
    uint8_t number;
    std::string type_label;
    std::string name;       // UTF-8
    bool selected;
    bool selectable;
};

// Which partitioned image, if any, the path is inside.
Target targetFor(const std::string& path);

// Fills 'out' with every table entry and 'disk_label' with the image label.
// False when the image has no readable partition table.
bool list(const Target& t, std::vector<View>& out, std::string& disk_label);

// A partition number for 'arg', which may be a number or a name/wildcard.
// -1 when nothing matches. Does not select.
int resolve(const Target& t, const std::string& arg);

// Range-checked per format, then delegated to the format's registry, which
// refuses a partition that is not mountable (CMD entry 0; a non-CFS slot).
bool select(const Target& t, int number);

} // namespace hdpart

#endif /* MEATLOAF_MEDIA_PARTITION_SELECT */
