#include "fnConfig.h"
#include "fnSystem.h"

#include "fsFlash.h"

#include <cstring>
#include <sstream>

#include "../../include/debug.h"

/* Save configuration data to FLASH. If SD is mounted, save a backup copy there.
*/
void fnConfig::save()
{
    int i;

#ifdef ESP_PLATFORM
    Debug_println("fnConfig::save");
#else
    Debug_printf("fnConfig::save \"%s\"\r\n", _general.config_file_path.c_str());
#endif

    if (!_dirty)
    {
        Debug_println("fnConfig::save not dirty, not saving");
        return;
    }
    // Cleared first, set again on failure: another task may change something while this one saves
    _dirty = false;

    // Passwords go to the secrets store. config.ini holds them only when that fails.
    // Only when the networks changed: a config.ini that was missing or empty lists none,
    // and saving some other setting then must not empty the store.
    bool stored = true;
    if (_wifi_unsaved)
    {
        _wifi_unsaved = false;
        stored = wifiSecretsPut(secrets(), _wifi_secrets(), _wifi_keep_unknown);
        if (!stored)
            _wifi_unsaved = true;
    }

    // We're going to write a stringstream so that we have only one write to file at the end
    std::stringstream ss;

#define LINETERM "\r\n"

    // GENERAL
    ss << "[General]" LINETERM;
    ss << "devicename=" << _general.devicename << LINETERM;
    ss << "hsioindex=" << _general.hsio_index << LINETERM;
    ss << "rotationsounds=" << _general.rotation_sounds << LINETERM;
    ss << "configenabled=" << _general.config_enabled << LINETERM;
    ss << "config_ng=" << _general.config_ng << LINETERM;
    ss << "altconfigfile=" << _general.config_filename << LINETERM;
    ss << "boot_mode=" << _general.boot_mode << LINETERM;
    if (_general.timezone.empty() == false)
        ss << "timezone=" << _general.timezone << LINETERM;
    ss << "fnconfig_on_spifs=" << _general.fnconfig_spifs << LINETERM;
    ss << "status_wait_enabled=" << _general.status_wait_enabled << LINETERM;
    ss << "printer_enabled=" << _general.printer_enabled << LINETERM;
    ss << "encrypt_passphrase=0" LINETERM;

    // ss << LINETERM;

    // WIFI
    ss << LINETERM << "[WiFi]" LINETERM;
    ss << "enabled=" << _wifi.enabled << LINETERM;
    ss << "SSID=" << _wifi.ssid << LINETERM;
    ss << "passphrase=" << (stored ? "" : _wifi.passphrase) << LINETERM;

    // WIFI STORED
    for (i = 0; i < MAX_WIFI_STORED; i++)
    {
        if (_wifi_stored[i].enabled)
        {
            ss << LINETERM << "[WiFiStored" << (i + 1) << "]" LINETERM;
            ss << "SSID=" << _wifi_stored[i].ssid << LINETERM;
            ss << "passphrase=" << (stored ? "" : _wifi_stored[i].passphrase) << LINETERM;
        }
    }

    // BLUETOOTH
    ss << LINETERM << "[Bluetooth]" LINETERM;
    ss << "devicename=" << _bt.bt_devname << LINETERM;
    ss << "enabled=" << _bt.bt_status << LINETERM;
    ss << "baud=" << _bt.bt_baud << LINETERM;

    // NETWORK
    ss << LINETERM << "[Network]" LINETERM;
    ss << "sntpserver=" << _network.sntpserver << LINETERM;

    // HOSTS
    for (i = 0; i < MAX_HOST_SLOTS; i++)
    {
        if (_host_slots[i].type != HOSTTYPE_INVALID)
        {
            ss << LINETERM << "[Host" << (i + 1) << "]" LINETERM;
            ss << "type=" << _host_type_names[_host_slots[i].type] << LINETERM;
            ss << "name=" << _host_slots[i].name << LINETERM;
        }
    }

    // MOUNTS
    for (i = 0; i < MAX_MOUNT_SLOTS; i++)
    {
        if (_mount_slots[i].host_slot >= 0)
        {
            ss << LINETERM << "[Mount" << (i + 1) << "]" LINETERM;
            ss << "hostslot=" << (_mount_slots[i].host_slot + 1) << LINETERM; // Write host slot as 1-based
            ss << "path=" << _mount_slots[i].path << LINETERM;
            ss << "mode=" << _mount_mode_names[_mount_slots[i].mode] << LINETERM;
        }
    }

    // PRINTERS
    for (i = 0; i < MAX_PRINTER_SLOTS; i++)
    {
        if (_printer_slots[i].type != PRINTER_CLASS::printer_type::PRINTER_INVALID)
        {
            ss << LINETERM << "[Printer" << (i + 1) << "]" LINETERM;
            ss << "type=" << _printer_slots[i].type << LINETERM;
            ss << "port=" << (_printer_slots[i].port + 1) << LINETERM; // Write port # as 1-based
        }
    }

    // TAPES
    for (i = 0; i < MAX_TAPE_SLOTS; i++)
    {
        if (_tape_slots[i].host_slot >= 0)
        {
            ss << LINETERM << "[Tape" << (i + 1) << "]" LINETERM;
            ss << "hostslot=" << (_tape_slots[i].host_slot + 1) << LINETERM; // Write host slot as 1-based
            ss << "path=" << _tape_slots[i].path << LINETERM;
            ss << "mode=" << _mount_mode_names[_tape_slots[i].mode] << LINETERM;
        }
    }

    // MODEM
    ss << LINETERM << "[Modem]" << LINETERM;
    ss << "modem_enabled=" << _modem.modem_enabled << LINETERM;
    ss << "sniffer_enabled=" << _modem.sniffer_enabled << LINETERM;

    //PHONEBOOK
    for (i = 0; i < MAX_PB_SLOTS; i++)
    {
        if (!_phonebook_slots[i].phnumber.empty())
        {
            ss << LINETERM << "[Phonebook" << (i+1) << "]" LINETERM;
            ss << "number=" << _phonebook_slots[i].phnumber << LINETERM;
            ss << "host=" << _phonebook_slots[i].hostname << LINETERM;
            ss << "port=" << _phonebook_slots[i].port << LINETERM;
        }
    }

    // CASSETTE
    ss << LINETERM << "[Cassette]" << LINETERM;
    ss << "play_record=" << ((_cassette.button) ? "1 Record" : "0 Play") << LINETERM;
    ss << "pulldown=" << ((_cassette.pulldown) ? "1 Pulldown Resistor" : "0 B Button Press") << LINETERM;
    ss << "cassette_enabled=" << _cassette.cassette_enabled << LINETERM;

    // CPM
    ss << LINETERM << "[CPM]" << LINETERM;
    ss << "cpm_enabled=" << _cpm.cpm_enabled << LINETERM;
    ss << "ccp=" << _cpm.ccp << LINETERM;

    // ENABLE DEVICE SLOTS
    ss << LINETERM << "[ENABLE]" << LINETERM;
    ss << "enable_device_slot_1=" << _denable.device_1_enabled << LINETERM;
    ss << "enable_device_slot_2=" << _denable.device_2_enabled << LINETERM;
    ss << "enable_device_slot_3=" << _denable.device_3_enabled << LINETERM;
    ss << "enable_device_slot_4=" << _denable.device_4_enabled << LINETERM;
    ss << "enable_device_slot_5=" << _denable.device_5_enabled << LINETERM;
    ss << "enable_device_slot_6=" << _denable.device_6_enabled << LINETERM;
    ss << "enable_device_slot_7=" << _denable.device_7_enabled << LINETERM;
    ss << "enable_device_slot_8=" << _denable.device_8_enabled << LINETERM;
    ss << "enable_apetime=" << _denable.apetime << LINETERM;
    ss << "enable_pclink=" << _denable.pclink << LINETERM;

    // Bus Over IP
    ss << LINETERM << "[BOIP]" << LINETERM;
    ss << "enabled=" << _boip.boip_enabled << LINETERM;
    ss << "host=" << _boip.host << LINETERM;
    if (_boip.port != CONFIG_DEFAULT_BOIP_PORT)
    {
        ss << "port=" << _boip.port << LINETERM;
    }
    else
    {
        ss << "port=" << LINETERM;
    }

#ifdef BUILD_RS232
    ss << LINETERM << "[RS232]" << LINETERM;
    ss << "baud=" << _rs232.baud << LINETERM;
#endif

#ifndef ESP_PLATFORM
    // SERIAL
    ss << LINETERM << "[Serial]" << LINETERM;
    ss << "port=" << _serial.port << LINETERM;
#ifdef BUILD_COCO
    ss << "baud=" << _serial.baud << LINETERM;
#endif
#ifdef BUILD_ATARI
    ss << "command=" << std::string(_serial_command_pin_names[_serial.command]) << LINETERM;
    ss << "proceed=" << std::string(_serial_proceed_pin_names[_serial.proceed]) << LINETERM;
#endif

#ifdef BUILD_APPLE
    // Bus Over Serial - not used, yet
    ss << LINETERM << "[BOS]" << LINETERM;
    ss << "enabled=" << _bos.bos_enabled << LINETERM;
    ss << "port_name=" << _bos.port_name.c_str() << LINETERM;
    ss << "baud=" << _bos.baud << LINETERM;
    ss << "bits=" << _bos.bits << LINETERM;
    ss << "parity=" << _bos.parity << LINETERM;
    ss << "stop_bits=" << _bos.stop_bits << LINETERM;
    ss << "flowcontrol=" << _bos.flowcontrol << LINETERM;
#endif
#endif

    std::string result = ss.str();

#ifdef ESP_PLATFORM
    // Write the results out
    FILE *fout = NULL;

    // The copy on flash isn't in use, but may still hold a password. It goes
    // first: if this is cut short, the one on SD makes the next boot do it again.
    if (stored && _wifi_clean_flash && !_wifi_keep_flash && !get_general_fnconfig_spifs() && fsFlash.exists(CONFIG_FILENAME))
    {
        fout = fsFlash.file_open(CONFIG_FILENAME, "w");
        bool ok = fout && fwrite(result.c_str(), 1, result.length(), fout) == result.length();
        if (fout && fclose(fout) != 0)
            ok = false;
        if (!ok)
        {
            // Not to SD either: without a password there, the next boot would not try again
            Debug_println("Failed to take the passwords out of the config on FLASH");
            _dirty = true;
            return;
        }
        _wifi_clean_flash = false;
    }

    const bool to_flash = get_general_fnconfig_spifs() && !_wifi_keep_flash;
    if (to_flash) //only if spiffs is enabled
    {
        Debug_println("FLASH Config Storage: Enabled. Saving config to FLASH");
        if ( !(fout = fsFlash.file_open(CONFIG_FILENAME, "w")))
        {
            Debug_println("Failed to Open config on FLASH");
            _dirty = true;
            return;
        }
    }
    else
    {
        Debug_println("FLASH Config Storage: Disabled. Saving config to SD");
        if ( !(fout = fnSDFAT.file_open(CONFIG_FILENAME, "w")))
        {
            Debug_println("Failed to Open config on SD");
            _dirty = true;
            return;
        }
    }
#else
// !ESP_PLATFORM
    // Write the results out
    FILE *fout = fopen(_general.config_file_path.c_str(), FILE_WRITE);
    if (fout == nullptr)
    {
        Debug_printf("Failed to open config file\r\n");
        _dirty = true;
        return;
    }
#endif
    size_t z = fwrite(result.c_str(), 1, result.length(), fout);
    (void)z; // Get around unused var
    Debug_printf("fnConfig::save wrote %u bytes\r\n", (unsigned)z);
    fclose(fout);

#ifdef ESP_PLATFORM
    // Copy to SD if possible, only when wrote FLASH first 
    if (fnSDFAT.running() && to_flash)
    {
        Debug_println("Attempting config copy to SD");
        if (0 == fnSystem.copy_file(&fsFlash, CONFIG_FILENAME, &fnSDFAT, CONFIG_FILENAME))
        {
            Debug_println("Failed to copy config to SD");
            return;
        }
    }
#endif
}
