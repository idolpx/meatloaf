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
// Play key (a toggle) decision for pause/resume: 1 = send, 0 = already there or in flux (do
// not send), -1 = nothing is playing (Idle/Error).
int rokuPlayKeyAction(bool want_playing, CastState cur);
// Channel id of the <plugin> element in /query/media-player; "" when absent.
std::string rokuPluginId(const std::string &xml);
