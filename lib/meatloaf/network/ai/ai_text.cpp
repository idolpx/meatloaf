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

#if !defined(DISABLE_AI) && !defined(MIN_CONFIG) // MEATLOAF-GATE

#include "ai_text.h"

#include <cstdint>

#include "string_utils.h"

// What the C64 shows for a character, or nullptr to keep it as it is.
static const char *replacement(uint32_t c)
{
    if (c == '\n') return "\r";
    if (c == '\t' || c == 0xA0 || (c >= 0x2000 && c <= 0x200A) || c == 0x202F) return " ";
    if (c < ' ' || c == 0x7F) return ""; // would act on the C64's screen
    if (c == 0x201C || c == 0x201D || c == 0x201E || c == 0xAB || c == 0xBB) return "\"";
    if (c == 0x2018 || c == 0x2019 || c == 0x201A) return "'";
    if ((c >= 0x2010 && c <= 0x2015) || c == 0x2212) return "-";
    if (c == 0x2026) return "...";
    if (c == 0x2022) return "*";
    // not visible: soft hyphen, zero width space, joiners, variation selectors, byte order mark
    if (c == 0xAD || (c >= 0x200B && c <= 0x200F) || c == 0x2060 || (c >= 0xFE00 && c <= 0xFE0F) ||
        c == 0xFEFF || (c >= 0xE0000 && c <= 0xE01EF))
        return "";
    // toPETSCII2() reads 3 bytes at most, and takes U+E0xx for PETSCII control codes.
    if (c > 0xFFFF || (c >= 0xE000 && c <= 0xF8FF)) return "?";
    return nullptr;
}

std::string AITextOut::feed(const std::string &utf8)
{
    _pending += utf8;
    std::string text;
    size_t pos = 0;
    while (pos < _pending.size())
    {
        uint8_t lead = _pending[pos];
        size_t size = lead < 0x80 ? 1 : lead < 0xC2 ? 0 : lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : lead < 0xF5 ? 4 : 0;
        uint32_t c = size > 1 ? lead & (0x7F >> size) : lead;
        size_t have = 1;
        for (; have < size && pos + have < _pending.size() && (_pending[pos + have] & 0xC0) == 0x80; have++)
            c = c << 6 | (_pending[pos + have] & 0x3F);
        if (have < size && pos + have == _pending.size())
            break; // the rest is still to come

        const char *instead = have == size ? replacement(c) : "?";
        if (_cr)
        {
            _cr = false;
            text += '\r';
            if (c == '\n' && size == 1)
                instead = "";
        }
        if (c == '\r' && size == 1)
            _cr = true;
        else if (instead)
            text += instead;
        else
            text.append(_pending, pos, size);
        pos += have;
    }
    _pending.erase(0, pos);
    return mstr::toPETSCII2(text);
}

std::string AITextOut::finish()
{
    std::string text = _cr ? "\r" : "";
    if (!_pending.empty())
        text += '?';
    _cr = false;
    _pending.clear();
    return mstr::toPETSCII2(text);
}

#endif
