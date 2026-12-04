// Roku ECP XML parsing (pure).
#pragma once
#include "cast_driver.h"
#include <string>

bool rokuParseMediaPlayer(const std::string &xml, CastStatus &out);
std::string rokuParseDeviceName(const std::string &xml);

// Roku ECP request construction (pure).
std::string rokuPercentEncode(const std::string &s);
// Path+query for a play request; false (err set) when the media is empty.
bool rokuPlayPath(const CastMedia &m, std::string &path, std::string &err);
// Whether the Play key (a toggle) must be sent to reach the wanted state.
bool rokuPlayKeyNeeded(bool want_playing, CastState cur);
