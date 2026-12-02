// cast:// driver factory: Fire TV. Not implemented.
// Protocol notes are in cast_drivers.h.
// MEATLOAF-GATE
#ifndef DISABLE_CAST

#include "cast_drivers.h"

std::shared_ptr<CastDriver> makeFireTvDriver(const CastDevice &)
{
    return std::make_shared<UnsupportedCastDriver>();
}

#endif // DISABLE_CAST
