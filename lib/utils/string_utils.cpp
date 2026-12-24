// Meatloaf - A Commodore 64/128 multi-device emulator
// https://github.com/idolpx/meatloaf
// Copyright(C) 2020 James Johnston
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

#include "string_utils.h"

#include <algorithm>
#include <cstdarg>
#include <cstring>
#include <cmath>
#include <sstream>
#include <iomanip>
#ifndef TEST_NATIVE
#include <mbedtls/version.h>
#include <mbedtls/sha1.h>
#include <mbedtls/base64.h>
#include <esp_rom_crc.h>
#endif

//#include "../../include/petscii.h"
#include "../../include/debug.h"
#ifndef TEST_NATIVE
#include "../meatloaf/hash/hash.h"
#endif
#include "U8Char.h"


#if defined(_WIN32) && !defined(TEST_NATIVE)
#include "asprintf.h" // use asprintf from libsmb2
#endif

// Copy string to char buffer
void copyString(const std::string& input, char *dst, size_t dst_size)
{
    strncpy(dst, input.c_str(), dst_size - 1);
    dst[dst_size - 1] = '\0';
}

constexpr unsigned int hash(const char *s, int off = 0) {
    return !s[off] ? 5381 : (::hash(s, off+1)*33) ^ s[off];
}

namespace mstr {

    // trim from start (in place)
    void ltrim(std::string &s)
    {
        s.erase(
            s.begin(),
            std::find_if(s.begin(), s.end(), [](int ch) { return !std::isspace(ch); }));
    }

    // trim from end (in place)
    void rtrim(std::string &s)
    {
        // CR
        s.erase(
            std::find_if(s.rbegin(), s.rend(), [](int ch) { return (ch != 0x0D); }).base(), s.end());
        
        // SPACE
        s.erase(
            std::find_if(s.rbegin(), s.rend(), [](int ch) { return !std::isspace(ch); }).base(), s.end());
    }
    void rtrimA0(std::string &s)
    {
        s.erase(
            std::find_if(s.rbegin(), s.rend(), [](int ch) { return !isA0Space(ch); }).base(), s.end());
    }

    // Strip the trailing padding of a fixed-width name field: PETSCII $A0,
    // spaces, or a mix. rtrimA0() removes ONLY $A0, because in a CBM
    // directory a trailing space can be part of the name (an LNX archive can
    // hold "CLOUD KING" and "CLOUD KING      " as two different files). Use
    // this one where the field is known to be space-padded instead - CBM tape
    // headers, for example.
    void rtrimPad(std::string &s)
    {
        while (!s.empty())
        {
            // isspace() is only defined for unsigned char values; $A0 in a
            // signed char would be negative.
            unsigned char ch = (unsigned char)s.back();
            if (ch != 0xA0 && !std::isspace(ch))
                break;

            s.pop_back();
        }
    }

    // trim from both ends (in place)
    void trim(std::string &s)
    {
        ltrim(s);
        rtrim(s);
    }

    // is space or petscii shifted space
    bool isA0Space(int ch)
    {
        return ch == '\xA0';
    }

    // is OSX/Windows junk system file
    static const char *const s_junk_prefixes[] = {
        // OSX
        "._", ".DS_Store", ".fseventsd", ".Spotlight-V", ".TemporaryItems",
        ".Trashes", ".VolumeIcon.icns",
        // Windows
        "Desktop.ini", "Thumbs.db", "System Volume Information", "$Recycle.bin", "FOUND.000",
        nullptr
    };

    bool isJunk(const char *name)
    {
        if (!name) return false;
        for (int i = 0; s_junk_prefixes[i]; i++)
            if (strncmp(name, s_junk_prefixes[i], strlen(s_junk_prefixes[i])) == 0)
                return true;
        return false;
    }

    bool isJunk(std::string &s)
    {
        return isJunk(s.c_str());
    }


    std::string drop(const std::string &str, size_t count) {
        if(count>str.length())
            return "";
        else
            return str.substr(count);
    }

    std::string dropLast(const std::string &str, size_t count) {
        if(count>str.length())
            return "";
        else
            return str.substr(0, str.length()-count);
    }

    bool compare_char(const char &c1, const char &c2);
    bool compare_char_insensitive(const char &c1, const char &c2);

    bool startsWith(const std::string &s, const char *pattern, bool case_sensitive)
    {
        if (s.empty() && pattern == nullptr)
            return true;
        if (s.empty() || pattern == nullptr)
            return false;
        size_t length = strlen(pattern);
        if(s.length()<length)
            return false;

        for(size_t i = 0; i < length; i++)
        {
            bool match = case_sensitive
                ? compare_char(s[i], pattern[i])
                : compare_char_insensitive(s[i], pattern[i]);
            if(!match)
                return false;
        }
        return true;
    }

    bool endsWith(const std::string &s, const char *pattern, bool case_sensitive)
    {
        if (s.empty() && pattern == nullptr)
            return true;
        if (s.empty() || pattern == nullptr)
            return false;
        size_t length = strlen(pattern);
        if(s.length()<length)
            return false;

        size_t offset = s.length() - length;
        for(size_t i = 0; i < length; i++)
        {
            bool match = case_sensitive
                ? compare_char(s[offset + i], pattern[i])
                : compare_char_insensitive(s[offset + i], pattern[i]);
            if(!match)
                return false;
        }
        return true;
    }


    /*
    * String Comparision
    */
    bool compare_char(const char &c1, const char &c2)
    {
        if (c1 == c2)
            return true;

        return false;
    }

    bool compare_char_insensitive(const char &c1, const char &c2)
    {
        if (c1 == c2)
            return true;
        else if (std::toupper(c1) == std::toupper(c2))
            return true;
        return false;
    }

    bool equals(const char* a, const char *b, bool case_sensitive)
    {
        int la = strlen(a);
        int lb = strlen(b);
        if(la != lb) return false;
        for(lb = 0; lb < la; lb++)
        {
            char aa = a[lb];
            char bb = b[lb];

            if(case_sensitive && !compare_char(aa, bb))
                return false;
            else if(!case_sensitive && !compare_char_insensitive(aa, bb))
                return false;
        }
        return true;
    }


    bool equals(std::string &s1, std::string &s2, bool case_sensitive)
    {
        if(case_sensitive)
            return ( (s1.size() == s2.size() ) &&
                std::equal(s1.begin(), s1.end(), s2.begin(), &compare_char) );
        else
            return ( (s1.size() == s2.size() ) &&
                std::equal(s1.begin(), s1.end(), s2.begin(), &compare_char_insensitive) );
    }


    bool equals(std::string &s1, const char *s2, bool case_sensitive)
    {
        if(case_sensitive)
            return ( (s1.size() == strlen(s2) ) &&
                std::equal(s1.begin(), s1.end(), s2, &compare_char) );
        else
            return ( (s1.size() == strlen(s2) ) &&
                std::equal(s1.begin(), s1.end(), s2, &compare_char_insensitive) );
    }
    
    static bool containsChars(const char *content, size_t content_length,
                              const char *match, size_t match_length,
                              bool case_sensitive)
    {
        if (match_length == 0)
            return content_length > 0;
        if (content_length < match_length)
            return false;

        size_t last = content_length - match_length;
        for(size_t i = 0; i <= last; i++)
        {
            size_t j = 0;
            for(; j < match_length; j++)
            {
                bool same = case_sensitive
                    ? compare_char(content[i + j], match[j])
                    : compare_char_insensitive(content[i + j], match[j]);
                if(!same)
                    break;
            }
            if(j == match_length)
                return true;
        }
        return false;
    }

    bool contains(const std::string &content, const char *match, bool case_sensitive)
    {
        return containsChars(content.data(), content.size(), match, strlen(match), case_sensitive);
    }

    bool contains(const char *content, const char *match, bool case_sensitive)
    {
        return containsChars(content, strlen(content), match, strlen(match), case_sensitive);
    }


    bool compare(const std::string& content,
                const std::string& pattern,   // may contain ? and *
                bool case_sensitive)
    {
        // Helper: compare two chars (case-sensitive or not)
        auto eq = [&](char a, char b) -> bool {
            if (case_sensitive) return a == b;
            return std::tolower(static_cast<unsigned char>(a)) ==
                std::tolower(static_cast<unsigned char>(b));
        };

        const size_t n = pattern.size();
        const size_t m = content.size();

        // dp[i][j] == true  means  pattern[0..i) matches content[0..j)
        // We use two 1-D arrays to save space (prev / curr)
        bool* prev = new bool[m + 1]{};
        bool* curr = new bool[m + 1]{};

        prev[0] = true;                     // empty pattern matches empty text

        // Initialise first row: empty pattern doesn't match any non-empty text
        for (size_t j = 1; j <= m; ++j) {
            prev[j] = false;
        }

        for (size_t i = 1; i <= n; ++i) {
            curr[0] = (pattern[i - 1] == '*') ? prev[0] : false;

            for (size_t j = 1; j <= m; ++j) {
                if (pattern[i - 1] == '*') {
                    // * matches zero chars  OR  one or more chars
                    bool zero = prev[j];                 // skip '*'
                    bool one  = curr[j - 1];             // consume one char
                    curr[j] = zero || one;
                }
                else if (pattern[i - 1] == '?') {
                    // '?' matches exactly one char
                    curr[j] = prev[j - 1];
                }
                else {
                    // ordinary char – must match (case-insensitive if requested)
                    curr[j] = eq(pattern[i - 1], content[j - 1]) && prev[j - 1];
                }
            }
            std::swap(prev, curr);          // prev becomes the just-filled row
        }

        bool result = prev[m];
        delete[] prev;
        delete[] curr;
        return result;
    }

    bool compareFilename(std::string &entry, std::string &filename, bool wildcard, bool case_sensitive)
    {
        if ( filename == entry ) // Match exact
        {
            return true;
        }
        else if ( wildcard ) // Wildcard Match
        {
            if (filename == "*") // Match first entry
            {
                filename = entry;
                return true;
            }
            else if ( mstr::compare(entry, filename, case_sensitive) ) // X?XX?X* Wildcard match
            {
                // Set filename to this filename
                Debug_printv( "Found! file[%s] -> entry[%s]", filename.c_str(), entry.c_str() );
                filename = entry;
                return true;
            }
        }
        return false;
    }

    // convert to lowercase (in place)
    void toLower(std::string &s)
    {
        std::transform(s.begin(), s.end(), s.begin(),
                    [](unsigned char c) { return std::tolower(c); });
    }

    std::string toLowerCopy(const std::string &s)
    {
        std::string out = s;
        toLower(out);
        return out;
    }

    // convert to uppercase (in place)
    void toUpper(std::string &s)
    {
        std::transform(s.begin(), s.end(), s.begin(),
                    [](unsigned char c) { return std::toupper(c); });
    }

    // // convert to ascii (in place) - DO NOT USE, use toUtf8 instead!
    // void toASCII(std::string &s)
    // {
    //     std::transform(s.begin(), s.end(), s.begin(),
    //                 [](unsigned char c) { return petscii2ascii(c); });
    // }

    // // convert to petscii (in place) - DO NOT USE, utf8 can't be converted in place!
    // void toPETSCII(std::string &s)
    // {
    //     std::transform(s.begin(), s.end(), s.begin(),
    //                 [](unsigned char c) { return ascii2petscii(c); });
    // }

    // convert PETSCII to UTF8, using methods from U8Char
    std::string toUTF8(const std::string &petsciiInput)
    {
        std::string utf8string;
        // iterate by index and use unsigned values so bytes >= 0x80 are handled correctly
        for (size_t i = 0; i < petsciiInput.size(); ++i) {
            uint8_t petscii = static_cast<uint8_t>(petsciiInput[i]);
            if (petscii != 0) {
                U8Char u8char(static_cast<char>(petscii));
                utf8string += u8char.toUtf8();
            }
        }
        return utf8string;
    }

    // convert UTF8 to PETSCII, using methods from U8Char
    std::string toPETSCII2(const std::string &utfInputString)
    {
        std::string petsciiString;
        char* utfInput = (char*)utfInputString.c_str();
        auto end = utfInput + utfInputString.length();

        while(utfInput<end) {
            U8Char u8char(' ');
            size_t skip = u8char.fromCharArray(utfInput);
            petsciiString+=u8char.toPetscii();
            utfInput+=skip;
        }
        return petsciiString;
    }

    // convert bytes to hex
    std::string toHex(const uint8_t *input, size_t size)
    {
        static const char HEX[] = "0123456789ABCDEF";
        std::string out;
        out.reserve(size * 2);
        for (size_t i = 0; i < size; ++i)
        {
            uint8_t b = input[i];
            out.push_back(HEX[b >> 4]);
            out.push_back(HEX[b & 0x0F]);
        }
        return out;
    }
    // convert string to hex
    std::string toHex(const std::string &input)
    {
        return toHex((const uint8_t *)input.c_str(), input.size());
    }

    // convert hex char to it's integer value
    char fromHex(char ch)
    {
        return isdigit(ch) ? ch - '0' : tolower(ch) - 'a' + 10;
    }

    bool isHex(std::string &s)
    {
        return std::all_of(s.begin(), s.end(), 
                        [](unsigned char c) { return ::isxdigit(c); });
    }

    // convert to A0 space to 20 space (in place)
    void A02Space(std::string &s)
    {
        std::transform(s.begin(), s.end(), s.begin(),
                    [](unsigned char c) { return (c == 0xa0) ? 0x20: c; });
    }

    bool isText(std::string &s) 
    {
        // extensions
        if(equals(s, (char*)"txt", false))
            return true;
        if(equals(s, (char*)"htm", false))
            return true;
        if(equals(s, (char*)"html", false))
            return true;

        // content types
        if(equals(s, (char*)"text/html", false))
            return true;
        if(equals(s, (char*)"text/plain", false))
            return true;
        if(contains(s, (char*)"text", false))
            return true;
        if(contains(s, (char*)"json", false))
            return true;
        if(contains(s, (char*)"xml", false))
            return true;

        return false;
    };

    bool isNumeric(std::string &s)
    {
        return std::all_of(s.begin(), s.end(), 
                        [](unsigned char c) { return ::isdigit(c); });
    }

    bool isNumeric(char *s)
    {
        std::string s2 = s;
        return isNumeric(s2);
    }

    void replaceAll(std::string &s, const std::string &search, const std::string &replace) 
    {
        const size_t size = search.size();
        bool size_match = ( size == replace.size() );

        //Debug_printv("replaceAll search[%s] replace[%s] size[%d] size_match[%d]", search.c_str(), replace.c_str(), size, size_match);
        if ( size == 0 )
            return;

        for( size_t pos = 0; ; pos += replace.size() ) {
            // Locate the substring to replace
            pos = s.find( search, pos );
            if( pos == std::string::npos ) break;
            if ( size_match )
            {
                // Faster using replace if they are the same size
                s.replace( pos, size, replace);
            }
            else
            {
                // Replace by erasing and inserting
                s.erase( pos, search.size() );
                s.insert( pos, replace );
            }
        }
    }


    std::vector<std::string> split(const std::string &toSplit, char ch, int limit) {
        std::vector<std::string> parts;
        size_t start = 0;

        limit--;

        while(limit > 0 && start < toSplit.size()) {
            size_t pos = start;
            while(pos < toSplit.size() && toSplit[pos] != ch)
                ++pos;
            if(pos == toSplit.size()) {
                parts.push_back(toSplit.substr(start));
                return parts;
            }
            parts.push_back(toSplit.substr(start, pos - start));

            start = pos + 1;

            limit--;
        }
        parts.push_back(toSplit.substr(start));

        return parts;
    }

    static inline __attribute__((always_inline)) std::string joinRange(
                                 std::vector<std::string>::const_iterator start,
                                 std::vector<std::string>::const_iterator end,
                                 const std::string &separator) {
        std::string res;

        if(start>=end)
        {
            //Debug_printv("start >= end");
            return std::string();
        }

        for(auto i = start; i<end; i++) 
        {
            //Debug_printv("b %d res [%s]", i, res.c_str());
            res+=(*i);
            if(i<end)
                res+=separator;

            //Debug_printv("a %d res [%s]", i, res.c_str());
        }

        //Debug_printv("res[%s] length[%d] size[%d]", res.c_str(), res.length(), res.size());
        if ( res.length() > 1)
            res.erase(res.length()-1);

        return res;
    }

    std::string joinToString(std::vector<std::string>::iterator* start, std::vector<std::string>::iterator* end, const std::string &separator) {
        return joinRange(*start, *end, separator);
    }

    std::string joinToString(const std::vector<std::string> &strings, const std::string &separator) {
        return joinRange(strings.begin(), strings.end(), separator);
    }


    std::string urlEncode(const std::string &s) {
        static const char HEX[] = "0123456789ABCDEF";
        std::string out;
        out.reserve(s.size());
        for (unsigned char c : s)
        {
            // Keep alphanumeric and other accepted characters intact
            if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~' || c == '/' || c == '+')
            {
                out.push_back((char)c);
                continue;
            }

            // Any other characters are percent-encoded
            out.push_back('%');
            out.push_back(HEX[c >> 4]);
            out.push_back(HEX[c & 0x0F]);
        }

        return out;
    }

    void urlDecode(char *s, size_t size, bool alter_pluses)
    {
        char ch;
        int i = 0, ii = 0;

        while (s[i] != '\0' && i < size) {
            if (alter_pluses && s[i] == '+')
            {
                s[ii++] = ' ';
                i++;
            } 
            else if ((s[i] == '%') && 
                    isxdigit(s[i + 1]) && 
                    isxdigit(s[i + 2]) &&
                    (i + 2 < size))
            {
                ch = fromHex(s[i + 1]) << 4 | fromHex(s[i + 2]);
                s[ii++] = ch;
                i += 3; // Skip past the percent encoding.
            }
            else
            {
                s[ii++] = s[i++];
            }
        }
        s[ii] = '\0'; // Null-terminate the decoded string.
    }

    void urlDecode(char *s, size_t size)
    {
        urlDecode(s, size, true);
    }

    std::string urlDecode(const std::string& s, bool alter_pluses)
    {
        std::string out;
        out.reserve(s.size());
        size_t i = 0;
        while (i < s.size() && s[i] != '\0')
        {
            if (alter_pluses && s[i] == '+')
            {
                out.push_back(' ');
                i++;
            }
            else if (s[i] == '%' && i + 2 < s.size() &&
                     isxdigit((unsigned char)s[i + 1]) &&
                     isxdigit((unsigned char)s[i + 2]))
            {
                char ch = (char)((fromHex(s[i + 1]) << 4) | fromHex(s[i + 2]));
                i += 3;
                if (ch == '\0')
                    break;
                out.push_back(ch);
            }
            else
            {
                out.push_back(s[i++]);
            }
        }
        return out;
    }

#ifndef TEST_NATIVE
    std::string crc32(const std::string &s) {
        uint32_t crc = 0;
        crc = esp_rom_crc32_le(0, reinterpret_cast<const unsigned char*>(s.c_str()), s.size());
        std::stringstream ss;
        ss << std::hex << crc;
        return ss.str();
    }

    std::string sha256(const std::string& s) {
        hasher.clear();
        hasher.add_data(s);
        hasher.compute(Hash::Algorithm::SHA256, true);
        return hasher.output_hex();
    }

    std::string sha1(const std::string &s)
    {
        unsigned char hash[21] = { 0x00 };

#if MBEDTLS_VERSION_NUMBER >= 0x02070000 && MBEDTLS_VERSION_NUMBER < 0x03000000
        // Use the newer mbedtls API
        int ret = mbedtls_sha1_ret((const unsigned char *)s.c_str(), s.length(), hash);
        if (ret != 0) {
            Debug_printf("mbedtls_sha1 failed with error code %d\n", ret);
            return "";
        }
#else
        // Use the legacy mbedtls API
        int ret = mbedtls_sha1((const unsigned char *)s.c_str(), s.length(), hash);
        if (ret != 0) {
            Debug_printf("mbedtls_sha1 failed with error code %d\n", ret);
            return "";
        }
#endif
        // These lines were commented in the original code
        // unsigned char output[64];
        // size_t outlen;
        // mbedtls_base64_encode(output, 64, &outlen, hash, 20);

        // All 20 bytes: the digest can contain 0x00, and constructing from a
        // C string stopped at the first one (truncated or empty ETags).
        std::string o(reinterpret_cast< char const* >(hash), 20);
        return toHex(o);
    }
#endif // TEST_NATIVE

    std::string urlDecode(const std::string& s)
    {
        return urlDecode(s, true);
    }

    std::string format(const char *format, ...)
    {
        // Format our string
        va_list args;
        va_start(args, format);
        char text[vsnprintf(NULL, 0, format, args) + 1];
        vsnprintf(text, sizeof text, format, args);
        va_end(args);

        return text;
    }

    std::string formatBytes(uint64_t size)
    {
        std::string byteSuffixes[9] = { "", "K", "M", "G", "T"}; //, "P", "E", "Z", "Y" };
        uint8_t i = 0;
        double n = 0;

        //Debug_printv("bytes[%llu]", size);
        do
        {          
            n = size / std::pow(1024, ++i);
            //Debug_printv("i[%d] n[%llu]", i, n);
        }
        while ( n >= 1 );

        n = size / std::pow(1024, --i);
        if (i == 0)
            return "0 ";
        else
            return format("%.2f %s", n, byteSuffixes[i].c_str());
    }


    std::string formatDuration(uint64_t seconds)
    {
        uint64_t h = seconds / 3600;
        uint64_t m = (seconds % 3600) / 60;
        uint64_t s = seconds % 60;
        if (h > 0)
            return format("%lluh %llum %llus", h, m, s);
        if (m > 0)
            return format("%llum %llus", m, s);
        return format("%llus", s);
    }

    void cd( std::string &path, std::string newDir)
    {
        //Debug_printv("cd requested: [%s]", newDir.c_str());

        // OK to clarify - coming here there should be ONLY path or magicSymbol-path combo!
        // NO "cd:xxxxx", no "/cd:xxxxx" ALLOWED here! ******************
        //
        // if you want to support LOAD"CDxxxxxx" just parse/drop the CD BEFORE calling this function
        // and call it ONLY with the path you want to change into!

        if(newDir[0]=='/' && newDir[1]=='/') {
            if(newDir.size()==2) {
                // user entered: CD:// or CD//
                // means: change to the root of roots
                path = "/"; // chedked, works ad flash root!
                return;
            }
            else {
                // user entered: CD://DIR or CD//DIR
                // means: change to a dir in root of roots
                path = mstr::drop(newDir,2);
                return;
            }
        }
        // else if(newDir[0]=='/' || newDir[0]=='^') {
        //     if(newDir.size()==1) {
        //         // user entered: CD:/ or CD/
        //         // means: change to container root
        //         // *** might require a fix for flash fs!
        //         //return MFSOwner::File(streamPath);
        //         return MFSOwner::File("/");
        //     }
        //     else {
        //         // user entered: CD:/DIR or CD/DIR
        //         // means: change to a dir in container root
        //         return localRoot(mstr::drop(newDir,1));
        //     }
        // }
        else if(newDir[0]=='_') {
            if(newDir.size()==1) {
                // user entered: CD:_ or CD_
                // means: go up one directory
                path = parent(path);
                return;
            }
            else {
                // user entered: CD:_DIR or CD_DIR
                // means: go to a directory in the same directory as this one
                path = parent(path, mstr::drop(newDir,1));
                return;
            }
        }

        if(newDir[0]=='.' && newDir[1]=='.') {
            if(newDir.size()==2) {
                // user entered: CD:.. or CD..
                // means: go up one directory
                path = parent(path);
                return;
            }
            else {
                // user entered: CD:..DIR or CD..DIR
                // meaning: Go back one directory
                path = localParent(path, mstr::drop(newDir,2));
                return;
            }
        }

        //Debug_printv("> url[%s] newDir[%s]", url.c_str(), newDir.c_str());
                // Add new directory to path
        if ( !mstr::endsWith(path, "/") && newDir.size() )
            path.push_back('/');

        path += newDir;
        return;
    }


    std::string parent(const std::string &path, const std::string &plus) 
    {
        //Debug_printv("url[%s] path[%s]", url.c_str(), path.c_str());

        // drop last dir
        // add plus
        if(path.empty()) {
            // from here we can go only to flash root!
            return "/";
        }
        else {
            int lastSlash = path.find_last_of('/');
            if ( lastSlash == path.size() - 1 ) {
                lastSlash = path.find_last_of('/', path.size() - 2);
            }
            std::string newDir = mstr::dropLast(path, path.size() - lastSlash);
            if(!plus.empty())
                newDir+= ("/" + plus);
            return newDir;
        }
    }

    std::string localParent(const std::string &path, const std::string &plus) 
    {
        //Debug_printv("url[%s] path[%s]", url.c_str(), path.c_str());
        // drop last dir
        // check if it isn't shorter than sourceFile
        // add plus
        int lastSlash = path.find_last_of('/');
        if ( lastSlash == path.size() - 1 ) {
            lastSlash = path.find_last_of('/', path.size() - 2);
        }
        std::string parent = mstr::dropLast(path, path.size() - lastSlash);
        // if(parent.length()-sourceFile->url.length()>1)
        //     parent = sourceFile->url;
        return parent + "/" + plus;
    }

}
