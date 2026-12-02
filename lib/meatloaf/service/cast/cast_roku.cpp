// cast:// driver factory: Roku (ECP). Replaced by the real driver in a later task.
// Protocol notes are in cast_drivers.h.
// MEATLOAF-GATE
#ifndef DISABLE_CAST

#include "cast_drivers.h"

std::shared_ptr<CastDriver> makeRokuDriver(const CastDevice &)
{
    return std::make_shared<UnsupportedCastDriver>();
}

#endif // DISABLE_CAST
