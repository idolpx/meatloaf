// The translation units the CFS write tests need, #include-d by relative path
// (see test/native/test_disk_write/engine_sources.cpp for why).
#include "../../../lib/utils/punycode.cpp"
#undef min
#include "../../../lib/utils/U8Char.cpp"
#include "../../../lib/utils/string_utils.cpp"
#include "../../../lib/meatloaf/meat_media.cpp"
#include "../../../lib/meatloaf/media/hd/hdd.cpp"
#include "../../../lib/meatloaf/media/hd/hdd_write.cpp"
#include "../test_disk_write/native_stubs.cpp"
