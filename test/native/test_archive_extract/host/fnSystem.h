// Host stub for the system manager.
//
// modem.cpp reaches exactly one member of it, fnSystem.Net's IPv4 address
// string, which ATI prints. tnfslib.cpp uses the clock and the delays.
#ifndef ML_STUB_FNSYSTEM_H
#define ML_STUB_FNSYSTEM_H

#include <chrono>
#include <cstdint>
#include <string>
#include <thread>

class MlStubNet
{
public:
    std::string get_ip4_address_str() { return "0.0.0.0"; }
};

class MlStubSystem
{
public:
    MlStubNet Net;

    uint64_t millis()
    {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
                   std::chrono::steady_clock::now().time_since_epoch()).count();
    }
    void delay(uint32_t ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
    void delay_microseconds(uint32_t us) { std::this_thread::sleep_for(std::chrono::microseconds(us)); }
};

extern MlStubSystem fnSystem;

#endif
