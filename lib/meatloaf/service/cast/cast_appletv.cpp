// cast:// driver factory: Apple TV (AirPlay). Not implemented.
// Protocol notes are in cast_drivers.h.
// MEATLOAF-GATE
#ifndef DISABLE_CAST

#include "cast_drivers.h"

std::shared_ptr<CastDriver> makeAppleTvDriver(const CastDevice &)
{
    return std::make_shared<UnsupportedCastDriver>();
}

#endif // DISABLE_CAST
