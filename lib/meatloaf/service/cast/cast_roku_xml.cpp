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

// MEATLOAF-GATE
#if !defined(DISABLE_CAST) && !defined(MIN_CONFIG)

#include "cast_roku_xml.h"

#include <cstdlib>

// Text content of the first <tag>...</tag>; false when absent.
static bool tagText(const std::string &xml, const std::string &tag, std::string &out)
{
    std::string open = "<" + tag + ">", close = "</" + tag + ">";
    size_t a = xml.find(open);
    if (a == std::string::npos) return false;
    a += open.size();
    size_t b = xml.find(close, a);
    if (b == std::string::npos) return false;
    out = xml.substr(a, b - a);
    return true;
}

// Value of attribute `attr` on the first <player ...> element.
static bool playerAttr(const std::string &xml, const std::string &attr, std::string &out)
{
    size_t t = xml.find("<player");
    if (t == std::string::npos) return false;
    size_t end = xml.find('>', t);
    if (end == std::string::npos) return false;
    std::string head = xml.substr(t, end - t);
    std::string key = " " + attr + "=\"";
    size_t a = head.find(key);
    if (a == std::string::npos) return false;
    a += key.size();
    size_t b = head.find('"', a);
    if (b == std::string::npos) return false;
    out = head.substr(a, b - a);
    return true;
}

// "12345 ms" -> whole seconds, floor; -1 when missing/invalid.
static int32_t msToSeconds(const std::string &xml, const std::string &tag)
{
    std::string t;
    if (!tagText(xml, tag, t)) return -1;
    char *end = nullptr;
    long ms = strtol(t.c_str(), &end, 10);
    if (end == t.c_str() || ms < 0) return -1;
    return (int32_t)(ms / 1000);
}

bool rokuParseMediaPlayer(const std::string &xml, CastStatus &out)
{
    std::string st;
    if (!playerAttr(xml, "state", st)) return false;
    CastStatus s;
    if (st == "play") s.state = CastState::Playing;
    else if (st == "pause") s.state = CastState::Paused;
    else if (st == "buffer" || st == "startup") s.state = CastState::Buffering;
    else s.state = CastState::Idle; // close, stop, none, unknown
    s.position = msToSeconds(xml, "position");
    s.duration = msToSeconds(xml, "duration");
    out = s;
    return true;
}

std::string rokuParseDeviceName(const std::string &xml)
{
    std::string n;
    if (tagText(xml, "user-device-name", n) && !n.empty()) return n;
    if (tagText(xml, "friendly-device-name", n) && !n.empty()) return n;
    return "";
}

std::string rokuPercentEncode(const std::string &s)
{
    static const char *hex = "0123456789ABCDEF";
    std::string o;
    for (unsigned char c : s)
    {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '~')
            o += (char)c;
        else
        {
            o += '%';
            o += hex[c >> 4];
            o += hex[c & 15];
        }
    }
    return o;
}

std::string rokuLaunchPath(const CastMedia &m)
{
    if (m.value.empty()) return "";
    if (m.kind == CastMedia::YouTube)
        return "/launch/837?contentId=" + rokuPercentEncode(m.value) + "&mediaType=movie";
    std::string p = "/launch/dev?u=" + rokuPercentEncode(m.value);
    switch (m.media)
    {
    case CastKind::Video: p += "&t=v"; break;
    case CastKind::Audio: p += "&t=a"; break;
    case CastKind::Image: p += "&t=i"; break;
    case CastKind::Unknown: break; // the player asks the server
    }
    return p;
}

int rokuPlayKeyAction(bool want_playing, CastState cur)
{
    if (cur == CastState::Idle || cur == CastState::Error) return -1;
    if (want_playing) return cur == CastState::Paused ? 1 : 0;
    return cur == CastState::Playing ? 1 : 0;
}

std::string rokuPluginId(const std::string &xml)
{
    size_t t = xml.find("<plugin");
    if (t == std::string::npos) return "";
    size_t end = xml.find('>', t);
    if (end == std::string::npos) return "";
    std::string head = xml.substr(t, end - t);
    size_t a = head.find(" id=\"");
    if (a == std::string::npos) return "";
    a += 5;
    size_t b = head.find('"', a);
    return b == std::string::npos ? "" : head.substr(a, b - a);
}


// Text of the first <tag>...</tag>; "" when absent.
static std::string tagText(const std::string &xml, const char *tag)
{
    std::string open = std::string("<") + tag + ">";
    size_t a = xml.find(open);
    if (a == std::string::npos) return "";
    a += open.size();
    size_t b = xml.find('<', a);
    return b == std::string::npos ? "" : xml.substr(a, b - a);
}

// Value of attribute `attr` in an element's start tag `head` ("<app id=... >"); "" when absent.
static std::string attrOf(const std::string &head, const char *attr)
{
    std::string key = std::string(" ") + attr + "=\"";
    size_t a = head.find(key);
    if (a == std::string::npos) return "";
    a += key.size();
    size_t b = head.find('"', a);
    return b == std::string::npos ? "" : head.substr(a, b - a);
}

// The <app id="dev" ...>Name</app> element: its start tag and text. false when there is none.
static bool devApp(const std::string &xml, std::string &head, std::string &name)
{
    size_t pos = 0;
    while ((pos = xml.find("<app ", pos)) != std::string::npos)
    {
        size_t end = xml.find('>', pos);
        if (end == std::string::npos) return false;
        head = xml.substr(pos, end - pos);
        size_t close = xml.find("</app>", end);
        if (attrOf(head, "id") == "dev" && close != std::string::npos)
        {
            name = xml.substr(end + 1, close - end - 1);
            return true;
        }
        pos = end;
    }
    return false;
}

bool rokuDeveloperEnabled(const std::string &xml) { return tagText(xml, "developer-enabled") == "true"; }

std::string rokuSerialNumber(const std::string &xml) { return tagText(xml, "serial-number"); }

std::string rokuPlayerVersion(const std::string &xml)
{
    std::string head, name;
    if (!devApp(xml, head, name) || name != ROKU_PLAYER_NAME) return "";
    return attrOf(head, "version");
}

bool rokuPlayerIsCurrent(const std::string &xml)
{
    // media-player names the channel in <plugin id= name=>, active-app in <app id=>Name</app>.
    size_t t = xml.find("<plugin");
    if (t != std::string::npos)
    {
        size_t end = xml.find('>', t);
        if (end == std::string::npos) return false;
        std::string head = xml.substr(t, end - t);
        return attrOf(head, "id") == "dev" && attrOf(head, "name") == ROKU_PLAYER_NAME;
    }
    if (xml.find("<active-app") == std::string::npos) return false;
    std::string head, name;
    return devApp(xml, head, name) && name == ROKU_PLAYER_NAME;
}

std::string rokuInputSeek(int32_t sec) { return "/input?seek=" + std::to_string(sec < 0 ? 0 : sec); }

std::string rokuInputCmd(const char *cmd) { return std::string("/input?cmd=") + cmd; }

std::string rokuInstallBody(const std::string &boundary, const uint8_t *zip, size_t len)
{
    std::string b;
    b += "--" + boundary + "\r\n";
    b += "Content-Disposition: form-data; name=\"mysubmit\"\r\n\r\nInstall\r\n";
    b += "--" + boundary + "\r\n";
    b += "Content-Disposition: form-data; name=\"archive\"; filename=\"meatloaf-player.zip\"\r\n";
    b += "Content-Type: application/octet-stream\r\n\r\n";
    b.append((const char *)zip, len);
    b += "\r\n--" + boundary + "--\r\n";
    return b;
}

CastResult rokuInstallResult(int code, const std::string &body)
{
    if (code == 401) return CastResult::Fail("roku developer password rejected: install <password>");
    if (code >= 200 && code < 300 &&
        (body.find("Install Success") != std::string::npos ||
         body.find("Identical to previous version") != std::string::npos))
        return CastResult::Ok();
    return CastResult::Fail("roku player install failed");
}

static std::string digestParam(const std::string &h, const char *key)
{
    std::string k = std::string(key) + "=";
    size_t pos = 0;
    while ((pos = h.find(k, pos)) != std::string::npos)
    {
        // a whole parameter name: at the start or after a space or comma
        if (pos == 0 || h[pos - 1] == ' ' || h[pos - 1] == ',')
        {
            size_t a = pos + k.size();
            if (a < h.size() && h[a] == '"')
            {
                size_t b = h.find('"', a + 1);
                return b == std::string::npos ? "" : h.substr(a + 1, b - a - 1);
            }
            size_t b = h.find_first_of(", ", a);
            return h.substr(a, b == std::string::npos ? std::string::npos : b - a);
        }
        pos += k.size();
    }
    return "";
}

bool rokuParseDigestChallenge(const std::string &header, RokuDigest &out)
{
    if (header.compare(0, 7, "Digest ") != 0) return false;
    RokuDigest d;
    d.realm = digestParam(header, "realm");
    d.nonce = digestParam(header, "nonce");
    d.qop = digestParam(header, "qop");
    if (d.nonce.empty()) return false;
    out = d;
    return true;
}

std::string rokuDigestAuthorization(const RokuDigest &d, const std::string &user, const std::string &password,
                                    const std::string &method, const std::string &uri, const std::string &cnonce,
                                    const std::function<std::string(const std::string &)> &md5hex)
{
    const std::string nc = "00000001";
    const std::string ha1 = md5hex(user + ":" + d.realm + ":" + password);
    const std::string ha2 = md5hex(method + ":" + uri);
    const std::string resp = md5hex(ha1 + ":" + d.nonce + ":" + nc + ":" + cnonce + ":auth:" + ha2);
    return "Digest username=\"" + user + "\", realm=\"" + d.realm + "\", nonce=\"" + d.nonce + "\", uri=\"" + uri +
           "\", algorithm=\"MD5\", qop=auth, nc=" + nc + ", cnonce=\"" + cnonce + "\", response=\"" + resp + "\"";
}

#endif // DISABLE_CAST
