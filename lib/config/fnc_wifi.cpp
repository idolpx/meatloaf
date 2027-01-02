#include "fnConfig.h"
#include "fnWiFi.h"
#include "crypt.h"
#include "string_utils.h"
#include <cstring>
#include "../../include/debug.h"

/* Replaces stored SSID with up to num_octets bytes, but stops if '\0' is reached
*/
void fnConfig::store_wifi_ssid(const char *ssid_octets, int num_octets)
{
    // Compare whole strings. Comparing only the first num_octets characters
    // of the stored SSID treated "Home" as equal to a stored "Home Guest",
    // so the new SSID was silently not saved.
    std::string ssid(ssid_octets, strnlen(ssid_octets, num_octets));
    if (_wifi.ssid == ssid)
        return;

    Debug_println("new SSID provided");

    _wifi.ssid = ssid;
    _dirty = true;
    _wifi_unsaved = true;
}

/* Replaces stored passphrase with up to num_octets bytes, but stops if '\0' is reached
*/
void fnConfig::store_wifi_passphrase(const char *passphrase_octets, int num_octets)
{
    // Whole-string compare, as for the SSID: a new passphrase that was the
    // start of the old one was not saved.
    std::string passphrase(passphrase_octets, strnlen(passphrase_octets, num_octets));

    // Joined as an open network: that is known now, so save() must not keep an old password.
    if (_wifi_keep_unknown && passphrase.empty())
        secrets().remove("wifi", _wifi.ssid);

    if (_wifi.passphrase == passphrase)
        return;

    _wifi.passphrase = passphrase;
    _dirty = true;
    _wifi_unsaved = true;
}

/* Stores whether Wifi is enabled or not */
void fnConfig::store_wifi_enabled(bool status)
{
    _wifi.enabled = status;
    _dirty = true;
}

// The current network first, then the stored ones in use.
std::vector<WifiSecret> fnConfig::_wifi_secrets()
{
    std::vector<WifiSecret> nets = {{_wifi.ssid, &_wifi.passphrase}};
    for (auto &net : _wifi_stored)
        if (net.enabled)
            nets.push_back({net.ssid, &net.passphrase});
    return nets;
}

// Undoes the retired encrypt_passphrase. Only the current network's was ever encrypted.
void fnConfig::_decrypt_wifi()
{
    if (_general.encrypt_passphrase)
        _wifi.passphrase = crypto.crypt(_wifi.passphrase);
    _general.encrypt_passphrase = false;
}

void fnConfig::_read_section_wifi(std::stringstream &ss)
{
    Debug_println("Reading wifi section");

    // Throw out any existing data
    reset_wifi();

    std::string line;
    // Read lines until one starts with '[' which indicates a new section
    while (_read_line(ss, line, '[') >= 0)
    {
        std::string name;
        std::string value;
        if (_split_name_value(line, name, value))
        {
            // Debug_printf(" name: >%s<\r\n", name.c_str());

            if (strcasecmp(name.c_str(), "SSID") == 0)
            {
                _wifi.ssid = value;
            }
            else if (strcasecmp(name.c_str(), "passphrase") == 0)
            {
                _wifi.passphrase = value;
            }
            else if (strcasecmp(name.c_str(), "enabled") == 0)
            {
                if (strcasecmp(value.c_str(), "1") == 0)
                    _wifi.enabled = true;
                else
                    _wifi.enabled = false;
            }
        }
    }
}

void fnConfig::_read_section_wifi_stored(std::stringstream &ss, int index)
{
    Debug_printf("Reading stored wifi section for index: %d\r\n", index);

    _wifi_stored[index].ssid.clear();
    _wifi_stored[index].passphrase.clear();
    _wifi_stored[index].enabled = false;

    std::string line;
    // Read lines until one starts with '[' which indicates a new section
    while (_read_line(ss, line, '[') >= 0)
    {
        std::string name;
        std::string value;
        // If there's a section, it means it's 'enabled' - we're borrowing the wifi_info structure for alternate purpose
        _wifi_stored[index].enabled = true;

        if (_split_name_value(line, name, value))
        {
            if (strcasecmp(name.c_str(), "SSID") == 0)
            {
                _wifi_stored[index].ssid = value;
            }
            else if (strcasecmp(name.c_str(), "passphrase") == 0)
            {
                _wifi_stored[index].passphrase = value;
            }
        }
    }
}

void fnConfig::store_wifi_stored_ssid(int index, const std::string &ssid)
{ 
    _wifi_stored[index].ssid = ssid;
    _dirty = true;
    _wifi_unsaved = true;
}

void fnConfig::store_wifi_stored_passphrase(int index, const std::string &passphrase)
{
    _wifi_stored[index].passphrase = passphrase;
    _dirty = true;
    _wifi_unsaved = true;
}

void fnConfig::store_wifi_stored_enabled(int index, bool enabled)
{ 
    _wifi_stored[index].enabled = enabled;
    _dirty = true;
    _wifi_unsaved = true;
}
