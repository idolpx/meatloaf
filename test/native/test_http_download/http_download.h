#pragma once

#include "../../../lib/meatloaf/meatloaf.h"
#include "../../../lib/meatloaf/meat_session.h"
#include "../../../lib/meatloaf/media/disk/d64.h"

#define DISABLE_HTML_QUERY // needs the gumbo library

// http.h turns an address without a name into a search over mDNS, which needs
// the ESP32's network.
#define MEATLOAF_SERVICE_MDNS
class MDNSMFile : public MFile
{
public:
    MDNSMFile(std::string path) : MFile(path) {}
    std::shared_ptr<MStream> getDecodedStream(std::shared_ptr<MStream> src) override { return src; }
    bool isDirectory() override { return false; }
    bool rewindDirectory() override { return false; }
    MFile *getNextFileInDir() override { return nullptr; }
};

#include "../../../lib/meatloaf/network/http.h"
