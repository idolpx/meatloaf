// cast:// driver factory: Samsung Tizen. Not implemented.
// Protocol notes are in cast_drivers.h.
// MEATLOAF-GATE
#if !defined(DISABLE_CAST) && !defined(MIN_CONFIG)

#include "cast_drivers.h"

std::shared_ptr<CastDriver> makeTizenDriver(const CastDevice &)
{
    return std::make_shared<UnsupportedCastDriver>();
}

#endif // DISABLE_CAST
