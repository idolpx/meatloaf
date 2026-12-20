// Meatloaf - A Commodore 64/128 multi-device emulator
// https://github.com/idolpx/meatloaf
// Copyright(C) 2020 James Johnston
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

// CAST:// - media players on the LAN (Roku, Chromecast, Apple TV, Fire TV, Samsung Tizen, Sonos)
//
// cast://           lists the discovered players, type tag in the extension column
// cast://<name>     opens the player's command/status channel (CASTMStream)
// cast://[<name>]#<link>                  opens it and plays <link>
// cast://[<name>]#c=<command>             opens it and sends <command>
// cast://[<name>]#u=<link>&c=<command>    both, play first
//                   (no <name> = the last player opened, kept in config)
//
// Google Cast references:
// https://developers.google.com/cast/docs/reference/web_sender/chrome.cast.SenderApplication
// https://oakbits.com/google-cast-protocol-discovery-and-connection.html
// https://github.com/Nadahar/CR-Cast/wiki/Chromecast-Implementation-Documentation-WIP
// https://github.com/nopnop2002/esp-idf-mdns/blob/main/query-host1/main/main.c
// https://github.com/rundgong/castr/tree/master
// https://github.com/eriklax/c8tsender/tree/master
// https://github.com/cast-web/protocol
// https://github.com/thibauts/node-castv2-client
// https://github.com/Aymkdn/assistant-freebox-cloud/wiki/Google-TV-(aka-Android-TV)-Remote-Control-(v2)

#ifndef MEATLOAF_SERVICE_CAST
#define MEATLOAF_SERVICE_CAST

#include "meatloaf.h"
#include "meat_session.h"
#include "string_utils.h"

#include "cast/cast_driver.h"
#include "cast/cast_command.h"

#include <memory>
#include <mutex>
#include <string>
#include <vector>

/********************************************************
 * MSession - discovered players, cached for 60 s
 ********************************************************/

class CASTMSession : public MSession
{
public:
    CASTMSession(std::string host = "cast", uint16_t port = 0);

    static std::string getScheme() { return "cast"; }

    bool connect() override;
    void disconnect() override;
    bool keep_alive() override { return true; }

    // Runs mDNS + SSDP discovery (~3 s) unless the cache is younger than 60 s.
    bool discover(bool force = false);
    std::vector<CastDevice> devices();
    // Matches a listed name (castNameMatches); a miss forces one fresh discovery.
    bool find(const std::string &pattern, CastDevice &out);

private:
    int64_t discovered_ms() { std::lock_guard<std::mutex> l(mutex_); return discovered_ms_; }
    std::mutex mutex_;
    std::vector<CastDevice> devices_;
    int64_t discovered_ms_ = -1;
};

/********************************************************
 * MFile - cast:// root listing, or one player
 ********************************************************/

class CASTMFile : public MFile
{
public:
    CASTMFile(std::string path);

    std::shared_ptr<MStream> getSourceStream(std::ios_base::openmode mode = std::ios_base::in) override;
    std::shared_ptr<MStream> getDecodedStream(std::shared_ptr<MStream> src) override { return src; }

    std::string listNote() override { return model_; }

    bool isDirectory() override { return device_.empty() && !action_.hasAction(); }
    bool exists() override;
    bool remove() override { return false; }
    bool rename(std::string) override { return false; }

    bool rewindDirectory() override;
    MFile *getNextFileInDir() override;

private:
    std::shared_ptr<CASTMSession> session_;
    std::string device_;  // empty = root, or the last player when action_ has one
    CastOpenTarget action_;
    std::string model_;   // a listing entry's receiver model (AirPlay TXT), shown by console ls
    std::vector<CastDevice> list_;
    size_t dir_index_ = 0;
    bool dir_open_ = false;
};

/********************************************************
 * MFileSystem
 ********************************************************/

class CASTMFileSystem : public MFileSystem
{
public:
    CASTMFileSystem() : MFileSystem("cast") { isRootFS = true; }

    bool handles(std::string name) { return mstr::startsWith(name, "cast:", false); }

    MFile *getFile(std::string path) override { return new CASTMFile(path); }
};

#endif // MEATLOAF_SERVICE_CAST
