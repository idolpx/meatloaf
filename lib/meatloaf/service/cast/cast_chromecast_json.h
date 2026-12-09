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

// Chromecast JSON message parsing and building (pure).
#pragma once
#include "cast_driver.h"
#include "cast_v2.h"
#include <string>

#define CC_NS_CONNECTION "urn:x-cast:com.google.cast.tp.connection"
#define CC_NS_HEARTBEAT "urn:x-cast:com.google.cast.tp.heartbeat"
#define CC_NS_RECEIVER "urn:x-cast:com.google.cast.receiver"
#define CC_NS_MEDIA "urn:x-cast:com.google.cast.media"
#define CC_APP_DEFAULT_MEDIA "CC1AD845"

struct CcReceiver
{
    std::string app_id, transport_id, session_id;
    bool idle = true;
    // The chosen application speaks the media namespace (and is not the idle
    // screen). Only then can media status be asked for; asking anything else
    // would just wait out the reply timeout.
    bool media = false;
    int32_t volume = -1; // receiver volume 0-100; -1 when the status carries none
    bool muted = false;
};

bool ccParseReceiverStatus(const std::string &json, CcReceiver &out);
bool ccParseMediaStatus(const std::string &json, CastStatus &out, int32_t &media_session_id);
std::string ccMessageType(const std::string &json);

// requestId of a message, -1 when absent or not an integer.
int32_t ccRequestId(const std::string &json);
// "" for a status reply (RECEIVER_STATUS / MEDIA_STATUS); otherwise a short
// lowercase reason for an error reply (LOAD_FAILED, INVALID_REQUEST ...).
std::string ccReplyError(const std::string &json);
// ccParseMediaStatus, plus the session-id rule the driver needs: a status that
// reports no live media (empty, or IDLE - finished, stopped, errored) clears
// media_session_id to -1, so a dead session is never reused for a command.
bool ccUpdateMedia(const std::string &json, CastStatus &out, int32_t &media_session_id);
// Progress of a LOAD, read from its reply or a later frame: 1 = media started (PLAYING, PAUSED or
// BUFFERING), -1 = it failed (LOAD_FAILED for this request, or IDLE with idleReason ERROR; err set),
// 0 = still loading, or a frame that says nothing about this LOAD. A status counts when its
// requestId is this request's or 0 (an unsolicited update); anything else is another request's.
int ccLoadProgress(const std::string &json, int32_t request_id, std::string &err);
// Absolute target of a relative seek: never below 0, never past a known duration.
int32_t ccSeekTarget(int32_t position, int32_t delta, int32_t duration);

std::string ccTypePayload(const char *type); // {"type":...} (CONNECT, CLOSE, PING, PONG)
std::string ccGetStatusPayload(int32_t request_id);
std::string ccLaunchPayload(int32_t request_id, const std::string &app_id);
// Receiver namespace: stop a running app (by its sessionId) - ends a shown picture.
std::string ccStopAppPayload(int32_t request_id, const std::string &session_id);
std::string ccLoadPayload(int32_t request_id, const std::string &session_id, const std::string &content_id,
                          const std::string &content_type);
// PAUSE / PLAY / STOP / GET_STATUS on the media namespace.
std::string ccMediaPayload(const char *type, int32_t request_id, int32_t media_session_id);
// Receiver-namespace SET_VOLUME: a level 0-100 (clamped), or the muted flag.
std::string ccVolumePayload(int32_t request_id, int32_t level);
std::string ccMutePayload(int32_t request_id, bool muted);
std::string ccSeekPayload(int32_t request_id, int32_t media_session_id, int32_t seconds);

// QUEUE_UPDATE moving `jump` items (+1 next, -1 previous) in the media session's queue.
std::string ccQueueJumpPayload(int32_t request_id, int32_t media_session_id, int32_t jump);

// Classify a frame read while waiting for the reply to `sent`: 1 = the reply (same namespace,
// same requestId), -1 = the peer `sent` was addressed to closed its virtual connection (the wait
// can end now), 0 = anything else.
int ccMatchReply(const CastV2Message &sent, int32_t request_id, const CastV2Message &got);
