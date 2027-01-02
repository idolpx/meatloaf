// Takes the place of service/mdns.h, which needs ESP-IDF's mDNS. afp.h only
// uses it for an afp:// URL without a host.
#ifndef MEATLOAF_SERVICE_MDNS
#define MEATLOAF_SERVICE_MDNS

#include "../../../lib/meatloaf/meatloaf.h"

#include <cstdlib>

struct MDNSMFile : public MFile
{
    explicit MDNSMFile(std::string path) : MFile(path) { abort(); }
    std::shared_ptr<MStream> getDecodedStream(std::shared_ptr<MStream> src) override { return src; }
    std::shared_ptr<MStream> createStream(std::ios_base::openmode) override { return nullptr; }
    bool rename(std::string) override { return false; }
};

#endif
