// Translation units for test_cast, included by relative path (see
// test/native/test_console_dos/engine_sources.cpp for why).
#include "../../../lib/utils/punycode.cpp"
#undef min
#include "../../../lib/utils/U8Char.cpp"
#include "../../../lib/utils/string_utils.cpp"
#include "../../../lib/meatloaf/service/cast/cast_command.cpp"

#include <cstdarg>
#include <cstdio>
void util_debug_printf(const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    vfprintf(stderr, fmt, args);
    va_end(args);
}
