// Chromecast JSON message parsing (pure).
#pragma once
#include "cast_driver.h"
#include <string>

struct CcReceiver
{
    std::string app_id, transport_id, session_id;
    bool idle = true;
};

bool ccParseReceiverStatus(const std::string &json, CcReceiver &out);
bool ccParseMediaStatus(const std::string &json, CastStatus &out, int32_t &media_session_id);
std::string ccMessageType(const std::string &json);
