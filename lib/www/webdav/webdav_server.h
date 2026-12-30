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

#pragma once

#include "request.h"
#include "response.h"
#include "meatloaf.h"
#include "dav_util.h"
#include "transfer_worker.h"
#include <initializer_list>
#include <mutex>

namespace WebDav {

class Server {
public:
        Server(std::string rootURI, std::string rootPath);
        // 0 when the request may change these paths, else 412 (the If header
        // does not hold) or 423 (locked). removes: they may be deleted, so
        // the locks below them count too.
        int lockStatus(Request &req, std::initializer_list<std::string> paths, bool removes);
        // Drops the locks on path and below it (after DELETE, MOVE's source).
        void dropLocks(const std::string &path);
        ~Server() {};

        std::string pathToURI(std::string path);
        std::string uriToPath(std::string uri);

        int doCopy(Request &req, Response &resp);
        int doDelete(Request &req, Response &resp);
        int doGet(Request &req, Response &resp);
        int doHead(Request &req, Response &resp);
        int doLock(Request &req, Response &resp);
        int doMkcol(Request &req, Response &resp);
        int doMove(Request &req, Response &resp);
        int doOptions(Request &req, Response &resp);
        int doPropfind(Request &req, Response &resp);
        int doProppatch(Request &req, Response &resp);
        int doPut(Request &req, Response &resp);
        int doUnlock(Request &req, Response &resp);

        // True when this request must not run while another one uses the file at inUse
        bool interferes(Request &req, int method, const std::string &inUse, bool beingWritten);

        TransferWorker transfers;

private:
        std::string rootURI, rootPath;

        std::string formatTime(time_t t);
        void setFileHeaders(Response &resp, const std::string &path, MFile *mfile);
        int sendPropResponse(Response &resp, std::string path, int recurse, MFile* hint = nullptr, bool top = false);
        void emit(Response &resp, const std::string &xml);
        void flushXML(Response &resp);
        std::string lockDiscoveryXML(const std::string &path);
        std::string activeLockXML(const Lock &l, time_t now);
        std::string etagFor(const std::string &path);
        std::string xmlBuf;
        LockTable locks;
        std::recursive_mutex lockMu;   // the httpd and the webdav_io task both use locks
        void sendMultiStatusResponse(Response &resp, MultiStatusResponse &msr);
};

} // namespace