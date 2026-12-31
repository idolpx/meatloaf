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


#include "peoples_url_parser.h"

#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "../../include/debug.h"
#include "utils.h"

#include "string_utils.h"

namespace {
std::string get_value_from_pairs(const std::string& data, const std::string& key, bool caseInsensitive) {
    if (data.empty() || key.empty()) {
        return "";
    }

    size_t pos = 0;
    while (pos < data.size()) {
        size_t amp = data.find('&', pos);
        size_t pairEnd = (amp == std::string::npos) ? data.size() : amp;
        size_t eq = data.find('=', pos);

        // One key part, one non-empty value part. A pair ending at '=' has
        // only one token, so it is skipped as before.
        if (eq != std::string::npos && eq < pairEnd && eq + 1 < pairEnd) {
            bool match;
            if (caseInsensitive) {
                size_t keyLength = eq - pos;
                match = (keyLength == key.size());
                for (size_t i = 0; match && i < keyLength; i++) {
                    match = std::tolower(static_cast<unsigned char>(data[pos + i])) ==
                            std::tolower(static_cast<unsigned char>(key[i]));
                }
            } else {
                match = (eq - pos == key.size()) && data.compare(pos, key.size(), key) == 0;
            }

            if (match) {
                size_t valueStart = eq + 1;
                size_t valueEnd = data.find('=', valueStart);
                if (valueEnd == std::string::npos || valueEnd > pairEnd) {
                    valueEnd = pairEnd;
                }
                return data.substr(valueStart, valueEnd - valueStart);
            }
        }

        if (amp == std::string::npos) {
            break;
        }
        pos = amp + 1;
    }

    return "";
}
}

void PeoplesUrlParser::processHostPort(const std::string &hostPort) {
    auto byColon = mstr::split(hostPort,':',2);
    host = byColon[0];
    if(byColon.size()>1) {
        port = byColon[1];
    }
}

void PeoplesUrlParser::processAuthorityPath(const std::string &authorityPath) {
    //             /path
    // authority:80/path
    // authority:100
    // authority
    auto pos = authorityPath.find('/');
    if (pos == std::string::npos) {
        pos = authorityPath.find('?');
        if (pos == std::string::npos) {
            pos = authorityPath.find('#');
        }
    }

    processHostPort(authorityPath.substr(0, pos));
    if(pos != std::string::npos) {
        // keep the rest (incl. query) in path, it will be processed by processPath()
        path = authorityPath.substr(pos);
    }
}

void PeoplesUrlParser::processUserPass(const std::string &userPass) {
    // user:pass
    auto byColon = mstr::split(userPass,':',2);
    if(byColon.size()==1) {
        user = byColon[0];
    }
    else {
        user = byColon[0];
        password = byColon[1];
    }
}

void PeoplesUrlParser::processAuthority(const std::string &pastTheColon) {
    // //user:password@/path
    // //user:password@host:80/path
    // //          host:100
    // //          host:30/path            
    auto byAtSign = mstr::split(pastTheColon,'@', 2);

    if(byAtSign.size()==1) {
        // just address, port, path
        processAuthorityPath(mstr::drop(byAtSign[0],2));
    }
    else {
        // user:password
        processUserPass(mstr::drop(byAtSign[0],2));
        // address, port, path
        processAuthorityPath(byAtSign[1]);
    }
}

void PeoplesUrlParser::cleanPath() {
    if(path.size() == 0)
        return;

    // apc: keep trailing '/'
    // it's needed to list a directory on N:
    // while(mstr::endsWith(path,"/")) {
    //     path=mstr::dropLast(path, 1);
    // }
    path = util_get_canonical_path(path);
}

void PeoplesUrlParser::processPath(bool isFilePath)
{
    if(path.size() == 0)
        return;

    // find path end
    auto pos = path.find('?');
    if (pos == std::string::npos && !(isFilePath && scheme.empty() && host.empty())) {
        pos = path.find('#');
    }

    if (pos != std::string::npos)
    {
        // ?query#fragment
        // ?query
        // #fragment
        auto queryParts = mstr::split(path.substr(pos), '?', 2);
        auto fragmentParts = mstr::split(*(--queryParts.end()), '#', 2);

        // query
        if(queryParts.size() > 1)
            query = fragmentParts[0];
        
        // fragment
        if(fragmentParts.size() > 1)
            fragment = fragmentParts[1];
    }

    // remove query and fragment part from path
    path = path.substr(0, pos);

    // CBM DOS separates the filename from its path with a colon
    // ("/settings/:components.t"). Take the name from after it and drop the
    // colon FROM the path, so path keeps the shape it has in the plain case:
    // the full path, with name being its last component. Leaving the name out
    // of path (as this once did) lost it from the rebuilt url entirely.
    // Only a colon right after a '/' is that separator: one inside a segment
    // ("wiki/Special:FilePath") is part of the name and must stay.
    pos = path.find("/:");
    if (pos != std::string::npos)
    {
        pos++;
        name = path.substr(pos + 1);
        path = path.substr(0, pos) + name;
    }
    else
    {
        // file name (without path), empty for directory
        auto slash = path.rfind('/');
        if(slash != std::string::npos)
            name = path.substr(slash + 1);
        else
            name = path;
    }

    // file extension
    auto dot = name.rfind('.');
    if(dot != std::string::npos)
        extension = name.substr(dot + 1);

    // file base name
    if (extension.size() > 0)
        base_name = name.substr(0, name.size() - extension.size() - 1);
    else
        base_name = name;
}


std::string PeoplesUrlParser::pathToFile(void)
{
    if (name.size() > 0)
        return path.substr(0, path.size() - name.size());
    else
        return path;
}

std::string PeoplesUrlParser::root(void)
{
    // set root URL
    std::string root;
    if ( scheme.size() )
        root = scheme + ":";

    // A port with no host (tcp://:6400, a listener) still needs the "//", or
    // the rebuilt url ("tcp::6400/") parses back with no port at all.
    if ( host.size() || port.size() )
    {
        root += "//";
    }

    if ( user.size() )
    {
        root += user;
        if ( password.size() )
            root += ':' + password;
        root += '@';
    }

    root += host;

    if ( port.size() )
        root += ':' + port;

    //Debug_printv("root[%s]", root.c_str());
    return root;
}

std::string PeoplesUrlParser::base(void)
{
    // set base URL
    //Debug_printv("base[%s]", (root() + "/" + path).c_str());
    if ( !mstr::startsWith(path, "/") )
        path = "/" + path;

    cleanPath();

    return root() + pathToFile() ;
}



uint16_t PeoplesUrlParser::getPort() {
    if(port.size() == 0)
        return 0;

    // 0 for anything that is not a port number (std::stoi would abort on it)
    char *end;
    long value = strtol(port.c_str(), &end, 10);
    return (*end == '\0' && value > 0 && value <= UINT16_MAX) ? value : 0;
}


bool PeoplesUrlParser::hasScheme(const std::string &u) {
    auto pos = u.find(':');
    if (pos == std::string::npos || pos == 0)
        return false;

    // RFC 3986: scheme = ALPHA *( ALPHA / DIGIT / "+" / "-" / "." ). A path
    // cannot pass this test, since '/' is not in the set - which is what keeps
    // a CBM "dir/:file" from being read as the scheme "dir/".
    if (!isalpha((unsigned char)u[0]))
        return false;

    for (size_t i = 1; i < pos; i++) {
        char c = u[i];
        if (!isalnum((unsigned char)c) && c != '+' && c != '-' && c != '.')
            return false;
    }

    return true;
}

std::string PeoplesUrlParser::normalizeLookupPath(const std::string &path, bool literal_name) {
    if (literal_name)
        return path;

    // CBM DOS separates a filename from its path with a colon
    // ("/settings/:components.t"). Normalise it away HERE, before the string is
    // split into components: pathInStream is built by joining those raw
    // components, so it never goes through PeoplesUrlParser and a colon left in
    // place survives into the in-image path, where it matches no entry.
    // Only the path portion is touched, so a query or fragment keeps its own.
    // Most paths have no CBM separator at all; skip the copies for them.
    if (path.find("/:") == std::string::npos)
        return path;
    size_t tail = path.find_first_of("?#");
    std::string head = (tail == std::string::npos) ? path : path.substr(0, tail);
    // Start after a scheme's "://": an authority with no host
    // ("tcp://:6400", a listener) would otherwise lose the colon before
    // its port and read as host "6400".
    size_t from = 0;
    size_t scheme_end = head.find("://");
    if (scheme_end != std::string::npos && head.find('/') == scheme_end + 1)
    {
        from = scheme_end + 3;
    }
    size_t sep;
    while ((sep = head.find("/:", from)) != std::string::npos)
    {
        head.erase(sep + 1, 1);
    }
    return (tail == std::string::npos) ? head : head + path.substr(tail);
}

std::unique_ptr<PeoplesUrlParser> PeoplesUrlParser::parseURL(const std::string &u) {
    // Directly creating a unique_ptr using a private constructor workaround. If direct constructor was available, this wouldn't be needed
    struct MakeUniqueEnabler : public PeoplesUrlParser {};
    auto parser = std::make_unique<MakeUniqueEnabler>();
    parser->resetURL(u);
    return parser;
}

void PeoplesUrlParser::resetURL(const std::string &u, bool isFilePath) {

    if ( u.empty() )
        return;

    //Debug_printv("u[%s]", u.c_str());

    url = u;
    mRawUrl = u;

    //Debug_printv("Before [%s]", url.c_str());

    scheme = "";
    path = "";
    user = "";
    password = "";
    host = "";
    port = "";
    name = "";
    base_name = "";
    extension = "";
    query = "";
    fragment = "";

    std::string pastTheScheme;
    if (!hasScheme(url)) {
        // no scheme - and a colon here belongs to a CBM path, which
        // processPath() deals with
        pastTheScheme = url;
    }
    else {
        auto byColon = mstr::split(url, ':', 2);
        scheme = byColon[0];
        pastTheScheme = byColon[1];
    }

    if(pastTheScheme[0]=='/' && pastTheScheme[1]=='/') {
        // //user:pass@/path
        // //user:pass@authority:80/path
        // //authority:100
        // //authority:30/path            

        processAuthority(pastTheScheme);
    }
    else {
        // we have just a plain old path
        // /path
        // user@server
        // etc.
        path = pastTheScheme;
    }

    processPath(isFilePath);

    // Clean things up before exiting
    rebuildUrl();

    //dump();

    return;        
}

std::string PeoplesUrlParser::rebuildUrl(void)
{
    // set full URL
    if ( !mstr::startsWith(path, "/") )
        path = "/" + path;

    cleanPath();

    url = root() + path;
    //Debug_printv("url[%s]", url.c_str());
    // url += name;
    // Debug_printv("url[%s]", url.c_str());
    if ( query.size() )
        url += '?' + query;
    if ( fragment.size() )
        url += '#' + fragment;

    return url;
}


bool PeoplesUrlParser::isValidUrl()
{
#ifdef VERBOSE_HTTP
    dump();
#endif
    return !scheme.empty() && !(path.empty() && port.empty());
}

std::string PeoplesUrlParser::queryParam(const std::string &key, const std::string &def) {
    // Scan "key=value" pairs separated by '&'.
    std::string::size_type pos = 0;
    while (pos < query.length()) {
        std::string::size_type amp = query.find('&', pos);
        std::string pair = (amp == std::string::npos)
            ? query.substr(pos)
            : query.substr(pos, amp - pos);

        std::string::size_type eq = pair.find('=');
        if (eq != std::string::npos && pair.substr(0, eq) == key)
            return pair.substr(eq + 1);

        if (amp == std::string::npos)
            break;
        pos = amp + 1;
    }
    return def;
}

std::string PeoplesUrlParser::queryValue(const std::string& key, bool caseInsensitive) const
{
    return get_value_from_pairs(query, key, caseInsensitive);
}

std::string PeoplesUrlParser::fragmentValue(const std::string& key, bool caseInsensitive) const
{
    return get_value_from_pairs(fragment, key, caseInsensitive);
}


void PeoplesUrlParser::dump() {
    // Never print the password. In csip://user:password/ it is the port.
    const bool csip = mstr::equals(scheme, "csip", false);
    const std::string secret = csip ? port : password;
    auto hide = [&](std::string u) {
        size_t pos = secret.empty() ? std::string::npos : u.find(csip ? ':' + secret : ':' + secret + '@');
        return pos == std::string::npos ? u : u.replace(pos + 1, secret.size(), "...");
    };
    printf("mRawUrl: %s\r\n", hide(mRawUrl).c_str());
    printf("url:     %s\r\n", hide(url).c_str());
    printf("scheme: %s\r\n", scheme.c_str());
    printf("user pass: %s:(%u bytes)\r\n", user.c_str(), (unsigned)password.size());
    printf("host port: %s:%s\r\n", host.c_str(), csip ? "..." : port.c_str());
    printf("path: %s\r\n", path.c_str());
    printf("pathToFile: %s\r\n", pathToFile().c_str());
    printf("name: %s\r\n", name.c_str());
    printf("base_name: %s\r\n", base_name.c_str());
    printf("extension: %s\r\n", extension.c_str());
    printf("root: %s\r\n", hide(root()).c_str());
    printf("base: %s\r\n", hide(base()).c_str());
    printf("query: %s\r\n", query.c_str());
    printf("fragment: %s\r\n\r\n", fragment.c_str());
}