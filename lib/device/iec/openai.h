// Meatloaf - A Commodore 64/128 multi-device emulator
// https://github.com/idolpx/meatloaf
// Copyright(C) 2024 James Johnston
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

// #ifndef IECOPENAI_H
// #define IECOPENAI_H

// #include "../../bus/bus.h"

// #define TC_SIZE 256 // size of returned time string.

// class iecOpenAI : public virtualDevice
// {
//     private:
    
//     std::string api_key = "";
//     std::string response_format = "json";

//     public:

//     iecOpenAI();
//     ~iecOpenAI();

// #if 0
//     device_state_t process() override;
// #else
//     virtual device_state_t openChannel(/*int chan, IECPayload &payload*/) override;
//     virtual device_state_t closeChannel(/*int chan*/) override;
//     virtual device_state_t readChannel(/*int chan*/) override;
//     virtual device_state_t writeChannel(/*int chan, IECPayload &payload*/) override;
// #endif

//     void iec_open();
//     void iec_close();
//     void iec_reopen();
//     void iec_reopen_talk();
//     void iec_reopen_listen();

//     void set_apikey(std::string s);
//     void set_response_format(std::string s);

// };

// #endif /* IECOPENAI_H */