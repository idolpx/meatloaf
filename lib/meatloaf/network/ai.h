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

// AI:// - a conversation with a server that speaks the OpenAI chat completions protocol.
// https://platform.openai.com/docs/api-reference/chat
//
// OPEN 2,8,2,"AI://" or "AI://<provider>": each line printed is a question, what is read is the
// answer (ai/ai_stream.h). Providers and keys are set with the console command "ai". The native
// suite test/native/test_ai covers everything but the connection, which is here.

#pragma once

#if !defined(DISABLE_AI) && !defined(MIN_CONFIG) // MEATLOAF-GATE

#include <esp_http_client.h>

#include <mutex>
#include <string>

#include "ai/ai_stream.h"
#include "meat_session.h"

/********************************************************
 * Session: the connection of one open channel
 ********************************************************/

class AIMSession : public MSession, public AITransport
{
public:
    explicit AIMSession(const AIProvider &provider);
    ~AIMSession() override { drop(); }

    // MSession. "Connected" means that a stream has it open: start() makes the connection to the
    // server, and makes it again when it is gone.
    bool connect() override;
    void disconnect() override;
    bool keep_alive() override { return true; }

    // AITransport
    int start(const std::string &body, uint32_t timeout_ms) override;
    bool eventStream() override { return _events; }
    Rx read(std::string &bytes, uint32_t timeout_ms) override;
    void stop() override;
    void close() override;
    uint32_t nowMs() override;

private:
    int request(const std::string &body, const std::string &key, uint32_t begin, uint32_t timeout_ms);
    void drop();
    static esp_err_t onEvent(esp_http_client_event_t *event);

    std::string _url;
    std::mutex _mutex;                         // guards the handle
    esp_http_client_handle_t _http = nullptr;  // between answers: a connection to use again
    bool _replied = false;                     // a header of the running reply has arrived
    bool _events = false;
};

/********************************************************
 * File and filesystem
 ********************************************************/

class AIMFile : public MFile
{
public:
    explicit AIMFile(std::string path) : MFile(path)
    {
        type = MFILE_OTHER; // not a place: opening it leaves the drive where it is
    }

    bool isDirectory() override { return false; }
    bool exists() override { return true; }
    bool rewindDirectory() override { return false; }
    MFile *getNextFileInDir() override { return nullptr; }
    std::shared_ptr<MStream> getSourceStream(std::ios_base::openmode mode = std::ios_base::in) override;
    std::shared_ptr<MStream> getDecodedStream(std::shared_ptr<MStream> src) override { return src; }
};

class AIMFileSystem : public MFileSystem
{
public:
    AIMFileSystem() : MFileSystem("ai") {}
    bool handles(std::string name) override;
    MFile *getFile(std::string path) override { return new AIMFile(path); }
};

#endif
