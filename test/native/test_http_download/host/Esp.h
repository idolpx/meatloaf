// Host stub: http.cpp names the firmware version in its User-Agent.
#pragma once
#include <string>

struct EspClass
{
    std::string getFirmwareVersion() { return "test"; }
};
inline EspClass ESP;
