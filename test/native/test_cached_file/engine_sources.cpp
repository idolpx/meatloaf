// The translation units CachedFile needs, included by relative path (see
// test/native/test_disk_write/engine_sources.cpp for why).
#include "../../../lib/utils/punycode.cpp"
#undef min // punycode.cpp leaks a bare min() macro
#include "../../../lib/utils/U8Char.cpp"
#include "../../../lib/utils/string_utils.cpp"
#include "../../../lib/meatloaf/meat_session.cpp"
#include "../test_disk_write/native_stubs.cpp"
