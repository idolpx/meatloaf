// Roku ECP XML parsing (pure).
#pragma once
#include "cast_driver.h"
#include <string>

bool rokuParseMediaPlayer(const std::string &xml, CastStatus &out);
std::string rokuParseDeviceName(const std::string &xml);
