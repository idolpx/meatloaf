// Meatloaf - A Commodore 64/128 multi-device emulator
// https://github.com/idolpx/meatloaf
// Copyright(C) 2026 James Johnston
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

// Native translation units for test_html_query: compiles vendored gumbo-query
// and production html_query.cpp directly on the host.
// Pure-C gumbo sources are compiled in gumbo_sources.c so they use the C compiler.

#include "../../../components/gumbo-query/Document.cpp"
#include "../../../components/gumbo-query/Node.cpp"
#include "../../../components/gumbo-query/Object.cpp"
#include "../../../components/gumbo-query/Parser.cpp"
#include "../../../components/gumbo-query/QueryUtil.cpp"
#include "../../../components/gumbo-query/Selection.cpp"
#include "../../../components/gumbo-query/Selector.cpp"

#include "../../../lib/utils/punycode.cpp"
#undef min
#include "../../../lib/utils/U8Char.cpp"
#include "../../../lib/utils/string_utils.cpp"
#include "../../../lib/meatloaf/network/http/html_query.cpp"
