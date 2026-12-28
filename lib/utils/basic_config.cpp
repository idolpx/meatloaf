// Meatloaf - A Commodore 64/128 multi-device emulator
// https://github.com/idolpx/meatloaf
// Copyright(C) 2022 James Johnston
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

#include "basic_config.h"

std::string BasicConfigReader::get(std::string key) {
    if(entries->find(key) == entries->end())
        return std::string();
    else
        return entries->at(key);
}

void BasicConfigReader::read(std::string name) {
    Meat::iostream istream(name);

    if(istream.is_open()) {
        // skip two bytes:
        // LH - load address

        while(!istream.eof()) {
            uint16_t word;
            std::string line;
            // parse line here:
            // LH - next line ptr, if both == 0 - stop here, no more lines
            istream >> word;
            if(word != 0) {
                // LH - line number
                istream >> word;
                // config_name:config value(s)
                // 0
                istream >> line;
                line = mstr::toUTF8(line);
                auto split = mstr::split(line, ':', 2);
                if(split.size()>1) {
                    auto setting = mstr::drop(split[0],1); // drop opening quote
                    auto value = split[1];
                    mstr::trim(setting); // drop whitespace
                    mstr::trim(value);

                    (*entries)[setting] = value;
                }
            }
        }

        istream.close();
    }
}