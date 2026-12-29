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

#ifndef MEATLOAF_PUP_H
#define MEATLOAF_PUP_H

#include <cstdint>
#include <memory>
#include <string>

class PeoplesUrlParser
{
private:
    void processHostPort(const std::string &hostPort);
    void processAuthorityPath(const std::string &authorityPath);
    void processUserPass(const std::string &userPass);
    void processAuthority(const std::string &pastTheColon);
    void cleanPath();
    void processPath(bool isFilePath);

protected:
    PeoplesUrlParser() {};

public:
    ~PeoplesUrlParser() {};

    std::string mRawUrl;
    std::string url;
    std::string scheme;
    std::string user;
    std::string password;    
    std::string host;
    std::string port;
    std::string path;
    std::string name;
    std::string base_name;
    std::string extension;
    std::string query;
    std::string fragment;

    std::string pathToFile(void);
    std::string root(void);
    std::string base(void);

    uint16_t getPort();

    /**
     * @brief Does this string start with a URL scheme ("http:", "smb:", ...)?
     *
     * Not every colon introduces a scheme: CBM DOS separates a filename from
     * its path with one ("/settings/:components.t"), so splitting on the first
     * colon unconditionally made "/settings/" the scheme. A scheme is
     * "alpha *( alpha / digit / '+' / '-' / '.' )" per RFC 3986, which a path
     * component can never satisfy because it excludes '/'.
     */
    static bool hasScheme(const std::string &u);

    /**
     * @brief Apply MFSOwner's path cleanup before splitting into components.
     *
     * CBM DOS separates a filename from its path with a colon
     * ("/settings/:components.t"), so each "/:" in the path portion loses its
     * colon. Query and fragment bytes are untouched, and the authority of a
     * scheme ("tcp://:6400") is not a path. A literal file name from a
     * fast-loader raw lookup must keep a leading colon (Fishbomb Side B entry
     * 34 is ": .'-..."): literal_name returns the path unchanged.
     */
    static std::string normalizeLookupPath(const std::string &path, bool literal_name = false);

    static std::unique_ptr<PeoplesUrlParser> parseURL(const std::string &u);

    // isFilePath: u may be the path of a local file, where a '#' is part of
    // the name. With a scheme or a host it still starts the fragment.
    void resetURL(const std::string &u, bool isFilePath = false);
    std::string rebuildUrl(void);
    bool isValidUrl();

    /**
     * @brief Look up a key in the URL query string ("a=1&b=2&...").
     * @param key   parameter name to find
     * @param def   value to return if the key is absent
     * @return the parameter's value, or def if not present
     */
    std::string queryParam(const std::string &key, const std::string &def = "");


    std::string queryValue(const std::string& key, bool caseInsensitive = true) const;
    std::string fragmentValue(const std::string& key, bool caseInsensitive = true) const;

    void dump();

};

#endif // MEATLOAF_PUP_H