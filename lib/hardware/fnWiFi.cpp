
#include "fnWiFi.h"

#include <esp_system.h>
#include <esp_wifi.h>
#include <esp_idf_version.h>
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 0, 0)
#include <esp_mac.h>
#endif
#include <esp_event.h>
#include <esp_timer.h>
#include <esp_heap_caps.h>
#include <mdns.h>
#include <esp_crc.h>
#include <lwip/sockets.h>

#include <cstring>
#include <algorithm>
#include <vector>

#include "../../include/debug.h"

//#include "fuji.h"
#include "fnSystem.h"
#include "fnConfig.h"
#include "mlConfig.h"
#include "led.h"

#include "web_server.h"
#include "tcpsvr.h"

#ifdef ENABLE_SSDP
#include "ssdp.h"
#endif

// Global object to manage WiFi

// Fine-grained internal-heap checkpoint for isolating which step inside
// WiFiManager::start() is responsible for its ~80 KB / halved-largest-block
// hit at boot (see src/main.cpp's //log_heap_checkpoint for the coarser,
// whole-main_setup() version this mirrors).
// static void log_wifi_heap_checkpoint(const char *label)
// {
//     Debug_printv("[MEM][wifi] %-28s heap=%lu internal_free=%u internal_largest=%u",
//                  label,
//                  (unsigned long)esp_get_free_heap_size(),
//                  (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
//                  (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
// }

WiFiManager fnWiFi;

// With wifi.auto_reconnect on (default off), once the reconnect attempts are
// used up a timer asks the event loop to try the saved network again. The
// timer only posts the event, so the retry runs on the same task as the WiFi
// events and nothing waits for it.
ESP_EVENT_DEFINE_BASE(FNWIFI_RETRY_EVENT);
static esp_timer_handle_t s_retry_timer = nullptr;
static volatile bool s_retry_pending = false;

static bool auto_reconnect_enabled()
{
    return json_int(mlConfig["wifi"], "auto_reconnect", 0) != 0;
}

static void retry_timer_cb(void *)
{
    if (esp_event_post(FNWIFI_RETRY_EVENT, 0, nullptr, 0, 0) != ESP_OK && s_retry_pending)
        esp_timer_start_once(s_retry_timer, FNWIFI_RECONNECT_DELAY_S * 1000000ULL);
}

static void cancel_retry()
{
    s_retry_pending = false;
    if (s_retry_timer != nullptr)
        esp_timer_stop(s_retry_timer);
}

static void schedule_retry()
{
    if (!auto_reconnect_enabled())
        return;

    if (s_retry_timer == nullptr)
    {
        esp_timer_create_args_t args = {};
        args.callback = retry_timer_cb;
        args.name = "wifi_retry";
        if (esp_timer_create(&args, &s_retry_timer) != ESP_OK)
        {
            s_retry_timer = nullptr;
            Debug_printf("WiFi: could not create the reconnect timer\r\n");
            return;
        }
    }
    esp_timer_stop(s_retry_timer);
    s_retry_pending = true;
    esp_timer_start_once(s_retry_timer, FNWIFI_RECONNECT_DELAY_S * 1000000ULL);
    Debug_printf("WiFi: trying again in %d s\r\n", FNWIFI_RECONNECT_DELAY_S);
}

WiFiManager::~WiFiManager()
{
    stop();
}

// Remove resources and shut down WiFi driver
void WiFiManager::stop()
{
    // Stopping twice aborted: esp_wifi_disconnect() answers
    // ESP_ERR_WIFI_NOT_STARTED and ESP_ERROR_CHECK rebooted the board.
    if (!_started)
    {
        return;
    }

    cancel_retry();

    // Stop services
    if (_connected)
        handle_station_stop();

    // Un-register event handler
    ESP_ERROR_CHECK(esp_event_handler_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, _wifi_event_handler));
    ESP_ERROR_CHECK(esp_event_handler_unregister(IP_EVENT, IP_EVENT_STA_GOT_IP, _wifi_event_handler));
    esp_event_handler_unregister(FNWIFI_RETRY_EVENT, ESP_EVENT_ANY_ID, _wifi_event_handler);

    // Remove event group
    // This is causing a reboot/crash randomly, so we're not going to delete it
    /*
    if (_wifi_event_group != nullptr)
        vEventGroupDelete(_wifi_event_group);
    */

    ESP_ERROR_CHECK(esp_wifi_disconnect());
    ESP_ERROR_CHECK(esp_wifi_stop());
    //ESP_ERROR_CHECK(esp_wifi_deinit());

    if (_scan_records != nullptr)
        free(_scan_records);
    _scan_records = nullptr;
    _scan_record_count = 0;

    _started = false;
    _connected = false;
    cancel_retry();
}

// Overrides the OUI of the WiFi station MAC address. Must run before ANYTHING
// calls esp_read_mac()/esp_wifi_get_mac() for the first time (e.g. main.cpp's
// crypto.setkey(fnWiFi.get_mac_str())) -- esp_read_mac() permanently caches
// the per-type result the first time it's asked, so calling this any later
// leaves ESP_MAC_WIFI_STA stuck on the factory MAC forever, even though
// esp_base_mac_addr_set() below reports success.
void WiFiManager::set_custom_mac()
{
    // Must read the raw factory MAC via esp_efuse_mac_get_default(), NOT
    // esp_read_mac(mac, ESP_MAC_WIFI_STA) -- the latter also caches the
    // per-type table entry with the unmodified value.
    uint8_t mac[6];
    esp_efuse_mac_get_default(mac);
    mac[0]=0x00; mac[1]=0x80; mac[2]=0x10; // OUI 00:80:10 Commodore International
    esp_base_mac_addr_set(mac);
}

// Set up requried resources and start WiFi driver
int WiFiManager::start()
{
    //log_wifi_heap_checkpoint("start() entry");

    // Initilize an event group
    if (_wifi_event_group == nullptr)
        _wifi_event_group = xEventGroupCreate();

    // Make sure our network interface is initialized
    ESP_ERROR_CHECK(esp_netif_init());
    //log_wifi_heap_checkpoint("after esp_netif_init()");

    // Assume we've already done these steps if _wifi_sta has a value
    if (_wifi_sta == nullptr)
    {
        // Create the default event loop, which is where the WiFi driver sends events
        ESP_ERROR_CHECK(esp_event_loop_create_default());
        //log_wifi_heap_checkpoint("after esp_event_loop_create_default()");

        // Create a default WIFI station interface
        _wifi_sta = esp_netif_create_default_wifi_sta();
        //log_wifi_heap_checkpoint("after create STA netif");

        // Create a default WIFI access point interface
        _wifi_ap = esp_netif_create_default_wifi_ap();
        //log_wifi_heap_checkpoint("after create AP netif");

        // Configure basic WiFi settings
        wifi_init_config_t wifi_init_cfg = WIFI_INIT_CONFIG_DEFAULT();
        ESP_ERROR_CHECK(esp_wifi_init(&wifi_init_cfg));
        //log_wifi_heap_checkpoint("after esp_wifi_init()");
        ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
        //log_wifi_heap_checkpoint("after esp_wifi_set_storage()");
        Debug_printf("WiFiManager::start() complete\r\n");

        uint8_t mac[6];
        char macStr[18] = {0};
        esp_read_mac(mac, ESP_MAC_WIFI_STA);
        printf("MAC Address: %s\r\n", _mac_to_string(macStr, mac));
    }

    // Disabled ([WiFi] enabled=0) is a choice the user made: boot still needs
    // the netif, the event loop and the driver set up above (Ethernet, the
    // SessionBroker and network drives use them), but the radio stays off
    // until WIFI:ENABLE or "wifi enable" turns it on.
    if (!Config.get_wifi_enabled())
    {
        Debug_printf("WiFi is disabled: not starting the radio\r\n");
        return 0;
    }

    // TODO: Provide way to change WiFi region/country?
    // Default is to automatically set the value based on the AP the device is talking to

    // Register for events we care about
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, _wifi_event_handler, this));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, _wifi_event_handler, this));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_LOST_IP, _wifi_event_handler, this));
    ESP_ERROR_CHECK(esp_event_handler_register(FNWIFI_RETRY_EVENT, ESP_EVENT_ANY_ID, _wifi_event_handler, this));
    //log_wifi_heap_checkpoint("after event handler register");


    // // SoftAP Setup
    // {
    //     /* SoftAP - Wifi Access Point configuration setup */
    //     wifi_config_t ap_config = {
    //         .ap = {
    //             //.ssid = "meatloaf",
    //             //.password = NULL,
    //             .ssid_len = 0,
    //             .channel = 1,
    //             .authmode = WIFI_AUTH_OPEN,
    //             .ssid_hidden = 0,
    //             .max_connection = 4,
    //             .beacon_interval = 100,
    //         },
    //     };

    //     /* DHCP AP configuration */
    //     esp_netif_dhcps_stop(_wifi_ap); /* DHCP client/server must be stopped before setting new IP information. */
    //     esp_netif_ip_info_t ap_ip_info;
    //     memset(&ap_ip_info, 0x00, sizeof(ap_ip_info));
    //     inet_pton(AF_INET, "10.10.0.1", &ap_ip_info.ip);
    //     inet_pton(AF_INET, "10.10.0.1", &ap_ip_info.gw);
    //     inet_pton(AF_INET, "255.255.255.0", &ap_ip_info.netmask);
    //     ESP_ERROR_CHECK(esp_netif_set_ip_info(_wifi_ap, &ap_ip_info));
    //     ESP_ERROR_CHECK(esp_netif_dhcps_start(_wifi_ap));

    //     ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));
    //     ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap_config));
    //     ESP_ERROR_CHECK(esp_wifi_set_bandwidth(WIFI_IF_AP, WIFI_BW_HT20));
    // }

    // Set WiFi mode to Station
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    //log_wifi_heap_checkpoint("after esp_wifi_set_mode(STA)");
    ESP_ERROR_CHECK(esp_wifi_start());
    //log_wifi_heap_checkpoint("after esp_wifi_start()");

    // Disable powersave for lower latency
    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));
    //log_wifi_heap_checkpoint("after esp_wifi_set_ps()");

    // Set a hostname from our configuration
    esp_netif_set_hostname(_wifi_sta, Config.get_general_devicename().c_str());

    _started = true;

    // Go ahead and try connecting to WiFi
    connect();
    //log_wifi_heap_checkpoint("after connect() (esp_wifi_connect issued)");

    return 0;
}

// Attempts to connect using information in Config (if any)
int WiFiManager::connect()
{
    // As join(): don't turn WiFi back on behind a disable.
    if (!Config.get_wifi_enabled())
    {
        return ESP_ERR_INVALID_STATE;
    }

    if (Config.have_wifi_info()) {
        _all_stored_failed = false;
        _stored_index = 0;
        _trying_stored = false;

        // Check if main config works
        Debug_println("WiFiManager attempting to connect:");
        Debug_printf("ssid = %s\r\n", Config.get_wifi_ssid().c_str());
        // Debug_printf("pass = %s\r\n", Config.get_wifi_passphrase().c_str());

        return connect(Config.get_wifi_ssid().c_str(), Config.get_wifi_passphrase().c_str());
    }
    else
    {
        if ( strlen( WIFI_SSID ) )
        {
            Debug_printv("Connection failed.  Trying default WiFi Settings. [%s][%s]", WIFI_SSID, WIFI_PASSWORD);
            return connect( WIFI_SSID, WIFI_PASSWORD );
        }
    }
    return -1;
}

int WiFiManager::connect(const char *ssid, const char *password)
{
    Debug_printf("WiFi connect attempt to SSID \"%s\"\r\n", ssid == nullptr ? "" : ssid);
    cancel_retry();

    // Only set an SSID and password if given
    if (ssid != nullptr)
    {
        // Disconnect if we're connected to a different ssid
        if (_connected == true)
        {
            std::string current_ssid = get_current_ssid();
            if (current_ssid.compare(ssid) != 0)
            {
                Debug_printf("Disconnecting from current SSID \"%s\"\r\n", current_ssid.c_str());
                _disconnecting = true;
                esp_wifi_disconnect();
                // Must delay before changing our disconnecting flag, as the network tries to reconnect before completing the new connection
                // and uses the old settings still, and connecting you to the wrong (old) wifi details.
                fnSystem.delay(500);
                _disconnecting = false;
            }
        }

        // Set the new values
        wifi_config_t wifi_config;
        memset(&wifi_config, 0, sizeof(wifi_config));

        strlcpy((char *)wifi_config.sta.ssid, ssid, sizeof(wifi_config.sta.ssid));
        strlcpy((char *)wifi_config.sta.password, password, sizeof(wifi_config.sta.password));

        // Debug_printf("WiFi config double-check: \"%s\", \"%s\"\r\n", (char *)wifi_config.sta.ssid, (char *)wifi_config.sta.password );

        wifi_config.sta.pmf_cfg.capable = true;
        // Scan every channel and join the strongest AP for this SSID. The
        // default fast scan joins the FIRST match it hears, which on a mesh
        // can be a distant node while one sits in the same room.
        wifi_config.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
        wifi_config.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
        // Not ESP_ERROR_CHECK: while the station is still connecting this
        // answers ESP_ERR_WIFI_STATE, and aborting on it rebooted the board.
        esp_err_t se = esp_wifi_set_config(WIFI_IF_STA, &wifi_config);
        if (se != ESP_OK)
        {
            Debug_printf("esp_wifi_set_config returned %d\r\n", se);
            return se;
        }
    }

    // Now connect
    _reconnect_attempts = 0;
    esp_err_t e = esp_wifi_connect();
    Debug_printf("esp_wifi_connect returned %d\r\n", e);
    return e;
}

static EventGroupHandle_t wifi_event_group;

void WiFiManager::conn_event_handler(void* arg, esp_event_base_t event_base, int32_t event_id, void* event_data)
{
    if (event_base == WIFI_EVENT) {
        switch (event_id) {
            case WIFI_EVENT_STA_START:
                Debug_println("WIFI_EVENT_STA_START received, connecting");
                esp_wifi_connect();
                break;
            case WIFI_EVENT_STA_DISCONNECTED:
                Debug_println("WIFI_EVENT_STA_DISCONNECTED: settting WIFI_FAIL_BIT");
                xEventGroupSetBits(wifi_event_group, WIFI_FAIL_BIT);
                break;
            case WIFI_EVENT_STA_CONNECTED:
                Debug_printf("WIFI_EVENT_STA_CONNECTED received, ssid: %s, channel: %d\r\n", ((wifi_event_sta_connected_t*)event_data)->ssid, ((wifi_event_sta_connected_t*)event_data)->channel);
                xEventGroupSetBits(wifi_event_group, WIFI_NO_IP_YET_BIT);
                break;
            default:
                Debug_printf("Ignoring event_id: %lu\r\n", event_id);
                break;
        }
    }

    if (event_base == IP_EVENT) {
        switch (event_id) {
            case IP_EVENT_STA_GOT_IP:
                // not sure this can happen in our scenario
                Debug_println("IP_EVENT_STA_GOT_IP received, setting WIFI_CONNECTED_BIT");
                xEventGroupSetBits(wifi_event_group, WIFI_CONNECTED_BIT);
                break;
            default:
                Debug_printf("Ignoring event_id: %lu\r\n", event_id);
                break;
        }
    }

}

int WiFiManager::test_connect(const char *ssid, const char *password)
{
    stop();
    if (wifi_event_group == nullptr)
        wifi_event_group = xEventGroupCreate();

    ESP_ERROR_CHECK(esp_netif_init());
    if (_wifi_sta == nullptr)
    {
        ESP_ERROR_CHECK(esp_event_loop_create_default());
        _wifi_sta = esp_netif_create_default_wifi_ap();

        wifi_init_config_t wifi_init_cfg = WIFI_INIT_CONFIG_DEFAULT();
        ESP_ERROR_CHECK(esp_wifi_init(&wifi_init_cfg));
        ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    }

    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, conn_event_handler, this));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, conn_event_handler, this));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_LOST_IP, conn_event_handler, this));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA) );

    wifi_config_t wifi_config;
    memset(&wifi_config, 0, sizeof(wifi_config));

    strlcpy((char *)wifi_config.sta.ssid, ssid, sizeof(wifi_config.sta.ssid));
    strlcpy((char *)wifi_config.sta.password, password, sizeof(wifi_config.sta.password));
    if (strlen(password) == 0) {
        wifi_config.sta.threshold.authmode = WIFI_AUTH_OPEN;
    }

    // Debug_printf("wifi_config.sta.ssid: >%s<\r\n", wifi_config.sta.ssid);
    // Debug_printf("wifi_config.sta.pass: >%s<\r\n", wifi_config.sta.password);

    wifi_config.sta.pmf_cfg.capable = true;
    wifi_config.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    wifi_config.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_config));

    ESP_ERROR_CHECK(esp_wifi_start());
    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));
    esp_netif_set_hostname(_wifi_sta, Config.get_general_devicename().c_str());

    esp_err_t result = block();

    // clean up
    ESP_ERROR_CHECK(esp_event_handler_unregister(IP_EVENT, IP_EVENT_STA_LOST_IP, conn_event_handler));
    ESP_ERROR_CHECK(esp_event_handler_unregister(IP_EVENT, IP_EVENT_STA_GOT_IP, conn_event_handler));
    ESP_ERROR_CHECK(esp_event_handler_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, conn_event_handler));
    vEventGroupDelete(wifi_event_group);
    wifi_event_group = nullptr;

    return result;
}

esp_err_t WiFiManager::block()
{
    EventBits_t bits = xEventGroupWaitBits(wifi_event_group,
		WIFI_NO_IP_YET_BIT | WIFI_CONNECTED_BIT | WIFI_FAIL_BIT,
		pdFALSE,
		pdFALSE,
		30000 / portTICK_PERIOD_MS);
		// portMAX_DELAY);

    if (bits & WIFI_CONNECTED_BIT) {
        return ESP_OK;
    } else if (bits & WIFI_FAIL_BIT) {
        return ESP_FAIL;
    } else if (bits & WIFI_NO_IP_YET_BIT) {
        return ESP_OK;
    } else {
        return ESP_FAIL;
    }
}

bool WiFiManager::connected()
{
    return _connected;
}

/* Initiates a WiFi network scan and returns number of networks found
*/
uint8_t WiFiManager::scan_networks(uint8_t maxresults)
{
    // Free any existing scan records
    if (_scan_records != nullptr)
        free(_scan_records);
    _scan_records = nullptr;
    _scan_record_count = 0;

    wifi_scan_config_t scan_conf = {};
    scan_conf.channel = 0; // 0 = all regulatory-allowed channels
    scan_conf.show_hidden = false;
    scan_conf.scan_type = WIFI_SCAN_TYPE_ACTIVE;
    scan_conf.scan_time.active.min = 100; // ms; 100 is what Arduino-ESP uses
    scan_conf.scan_time.active.max = 300; // ms; 300 is what Arduino-ESP uses
    // channel_bitmap left zero: bitmap=0 defers to channel=0 (scan all channels).
    // Setting 0xFFFF here includes reserved bits that the driver rejects as invalid.

    bool temporary_disconnect = false;
    uint16_t result = 0;
    uint8_t final_count = 0;

    // If we're currently connected, disconnect to allow the scan to happen
    if (_connected == true)
    {
        temporary_disconnect = true;
        _disconnecting = true;
        esp_wifi_disconnect();
        _disconnecting = false;
    }

    _scan_in_progress = true;
    esp_err_t e = esp_wifi_scan_start(&scan_conf, true);
    if (e == ESP_OK)
    {
        e = esp_wifi_scan_get_ap_num(&result);
        if (e != ESP_OK)
        {
            Debug_printf("esp_wifi_scan_get_ap_num returned error %d\r\n", e);
        }
    }
    else
    {
        Debug_printf("esp_wifi_scan_start returned error %d\r\n", e);
        _scan_in_progress = false; // no WIFI_EVENT_SCAN_DONE will clear it
    }

    if (e == ESP_OK)
    {
        Debug_printf("esp_wifi_scan returned %d results\r\n", result);

        // Boundary check
        if (result > maxresults)
            result = maxresults;

        // Allocate memory to store the results
        if (result > 0)
        {
            uint16_t numloaded = result;
            _scan_records = (wifi_ap_record_t *)malloc(result * sizeof(wifi_ap_record_t));

            e = esp_wifi_scan_get_ap_records(&numloaded, _scan_records);
            if (e != ESP_OK)
            {
                Debug_printf("esp_wifi_scan_get_ap_records returned error %d\r\n", e);
                if (_scan_records != nullptr)
                    free(_scan_records);
                _scan_records = nullptr;
                _scan_record_count = 0;

                final_count = 0;
            }
            else
            {
                _scan_record_count = remove_duplicate_scan_results(_scan_records, numloaded);
                final_count = _scan_record_count;
            }
        }
    }

    // Reconnect to WiFi if we disconnected ourselves
    if (temporary_disconnect == true)
        esp_wifi_connect();

    return final_count;
}

/* Remove duplicate entries in the scan results
*/
int WiFiManager::remove_duplicate_scan_results(wifi_ap_record_t scan_records[], uint16_t record_count)
{
    if (record_count <= 1)
        return record_count;

    int current_index = 0;
    while (current_index < record_count - 1)
    {
        char *current_ssid = (char *) &scan_records[current_index].ssid;
        int compare_index = current_index + 1;
        // Compare current SSID to others in array
        while (compare_index < record_count)
        {
            if (strcmp(current_ssid, (char *) &scan_records[compare_index].ssid) == 0)
            {
                // Keep the entry with better signal strength
                if(scan_records[compare_index].rssi > scan_records[current_index].rssi)
                    memcpy(&scan_records[current_index], &scan_records[compare_index], sizeof(wifi_ap_record_t));

                int move_index = compare_index + 1;
                // Move up all following records one position
                while (move_index < record_count)
                {
                    memcpy(&scan_records[move_index - 1], &scan_records[move_index], sizeof(wifi_ap_record_t));
                    move_index++;
                }
                memset(&scan_records[move_index - 1], 0, sizeof(wifi_ap_record_t));
                // We now have one record less
                record_count--;
            }
            else
                compare_index++;
        }
        current_index++;
    }
    return record_count;
}

int WiFiManager::get_scan_result(uint8_t index, char ssid[32], uint8_t *rssi, uint8_t *channel, char bssid[18], uint8_t *encryption)
{
    // >=: index == count read past the list (and dereferenced a null
    // pointer when there had been no scan).
    if (index >= _scan_record_count)
    {
        return -1;
    }

    wifi_ap_record_t *ap = &_scan_records[index];

    if (ssid != nullptr)
        strlcpy(ssid, (const char *)ap->ssid, 32);

    if (bssid != nullptr)
        _mac_to_string(bssid, ap->bssid);

    if (rssi != nullptr)
        *rssi = ap->rssi;
    if (channel != nullptr)
        *channel = ap->primary;
    if (encryption != nullptr)
        *encryption = ap->authmode;

    return 0;
}

std::string WiFiManager::get_current_ssid()
{
    wifi_ap_record_t apinfo;
    esp_err_t e = esp_wifi_sta_get_ap_info(&apinfo);

    if (ESP_OK == e)
        return std::string((char *)apinfo.ssid);

    return std::string();
}

int WiFiManager::get_mac(uint8_t mac[6])
{
    esp_err_t e = esp_read_mac(mac, ESP_MAC_WIFI_STA);
    return e;
}

char *WiFiManager::_mac_to_string(char dest[18], uint8_t mac[6])
{
    if (dest != NULL)
        sprintf(dest, "%02X:%02X:%02X:%02X:%02X:%02X", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);

    return dest;
}

std::string WiFiManager::get_mac_str()
{
    std::string result;
    uint8_t mac[6];
    char macStr[18] = {0};
    esp_read_mac(mac, ESP_MAC_WIFI_STA);

    result += _mac_to_string(macStr, mac);
    return result;
}

const char *_wifi_country_string(wifi_country_t *cinfo)
{
    static char buff[100];

    snprintf(buff, sizeof(buff), "ccode=0x%02hx%02hx%02hx, firstchan=%hu, numchan=%hu, maxpwr=%hd, policy=%s",
             cinfo->cc[0], cinfo->cc[1], cinfo->cc[2], cinfo->schan, cinfo->nchan, cinfo->max_tx_power,
             cinfo->policy == WIFI_COUNTRY_POLICY_MANUAL ? "manual" : "auto");

    return buff;
}

const char *_wifi_cipher_string(wifi_cipher_type_t cipher)
{
    const char *cipherstrings[WIFI_CIPHER_TYPE_UNKNOWN] =
        {
            "WIFI_CIPHER_TYPE_NONE",
            "WIFI_CIPHER_TYPE_WEP40",
            "WIFI_CIPHER_TYPE_WEP104",
            "WIFI_CIPHER_TYPE_TKIP",
            "WIFI_CIPHER_TYPE_CCMP",
            "WIFI_CIPHER_TYPE_TKIP_CCMP",
            "WIFI_CIPHER_TYPE_AES_CMAC128"};

    if (cipher < WIFI_CIPHER_TYPE_UNKNOWN)
        return cipherstrings[cipher];
    else
        return "WIFI_CIPHER_TYPE_UNKNOWN";
}

const char *_wifi_auth_string(wifi_auth_mode_t mode)
{
    const char *modestrings[WIFI_AUTH_MAX] =
        {
            "WIFI_AUTH_OPEN",
            "WIFI_AUTH_WEP",
            "WIFI_AUTH_WPA_PSK",
            "WIFI_AUTH_WPA2_PSK",
            "WIFI_AUTH_WPA_WPA2_PSK",
            "WIFI_AUTH_WPA2_ENTERPRISE",
            "WIFI_AUTH_WPA3_PSK",
            "WIFI_AUTH_WPA2_WPA3_PSK"};

    if (mode < WIFI_AUTH_MAX)
        return modestrings[mode];
    else
        return "UNKNOWN MODE";
}

const char *WiFiManager::get_current_detail_str()
{
    static char buff[256];
    buff[0] = '\0';

    wifi_ap_record_t apinfo;
    esp_err_t e = esp_wifi_sta_get_ap_info(&apinfo);

    if (ESP_OK == e)
    {
        const char *second = "20-none";
        if (apinfo.second == WIFI_SECOND_CHAN_ABOVE)
            second = "40-above";
        else if (apinfo.second == WIFI_SECOND_CHAN_BELOW)
            second = "40-below";

        snprintf(buff, sizeof(buff),
                 "chan=%hu, chan2=%s, rssi=%hd, auth=%s, paircipher=%s, groupcipher=%s, ant=%u "
                 "11b=%c, 11g=%c, 11n=%c, lowr=%c, wps=%c, (%s)",
                 apinfo.primary, second,
                 apinfo.rssi,
                 _wifi_auth_string(apinfo.authmode),
                 _wifi_cipher_string(apinfo.pairwise_cipher), _wifi_cipher_string(apinfo.group_cipher),
                 apinfo.ant,
                 apinfo.phy_11b ? 'y' : 'n', apinfo.phy_11g ? 'y' : 'n', apinfo.phy_11n ? 'y' : 'n',
                 apinfo.phy_lr ? 'y' : 'n',
                 apinfo.wps ? 'y' : 'n',
                 _wifi_country_string(&apinfo.country));
    }

    return buff;
}

int WiFiManager::get_current_bssid(uint8_t bssid[6])
{
    wifi_ap_record_t apinfo;
    esp_err_t e = esp_wifi_sta_get_ap_info(&apinfo);

    if (ESP_OK == e)
        memcpy(bssid, apinfo.bssid, 6);

    return e;
}

int WiFiManager::get_current_rssi(int8_t &rssi)
{
    wifi_ap_record_t apinfo;
    esp_err_t e = esp_wifi_sta_get_ap_info(&apinfo);

    if (ESP_OK == e)
        rssi = apinfo.rssi;

    return e;
}

std::string WiFiManager::get_current_bssid_str()
{
    wifi_ap_record_t apinfo;
    esp_err_t e = esp_wifi_sta_get_ap_info(&apinfo);

    if (ESP_OK == e)
    {
        char mac[18] = {0};
        return std::string(_mac_to_string(mac, apinfo.bssid));
    }

    return std::string();
}

void WiFiManager::set_hostname(const char *hostname)
{
    Debug_printf("WiFiManager::set_hostname(%s)\r\n", hostname);
    esp_netif_set_hostname(_wifi_sta, hostname);
}

void WiFiManager::handle_station_stop()
{
    _connected = false;
    fnLedManager.set(eLed::LED_WIFI, false);
#ifndef MIN_CONFIG
    httpServer.updateNetworkState();
#endif
    fnSystem.Net.stop_sntp_client();
#ifdef ENABLE_CONSOLE_TCP
    tcp_server.stop();
#endif
}

void add_mdns_services()
{
    mdns_txt_item_t wdi[3] = {{"path","/"}, {"u","meatloaf"}, {"p",""}};
    mdns_txt_item_t hti[3] = {{"u",""},{"p",""}, {"path","/"}};
    mdns_service_add(NULL,"_webdav","_tcp",80,wdi,3);
    mdns_service_add(NULL,"_http","_tcp",80,hti,3);
}

void WiFiManager::_wifi_event_handler(void *arg, esp_event_base_t event_base,
                                      int32_t event_id, void *event_data)
{
    // Get a pointer to our fnWiFi object
    WiFiManager *pFnWiFi = (WiFiManager *)arg;
    int connection_attempts = FNWIFI_RECONNECT_RETRIES;

    if (event_base == FNWIFI_RETRY_EVENT)
    {
        if (!s_retry_pending)
            return;
        s_retry_pending = false;

        wifi_ap_record_t ap;
        if (!pFnWiFi->_started || pFnWiFi->_joining || pFnWiFi->_connected ||
            !auto_reconnect_enabled() || !Config.get_wifi_enabled() || !Config.have_wifi_info() ||
            esp_wifi_sta_get_ap_info(&ap) == ESP_OK)
            return;

        if (pFnWiFi->_scan_in_progress || pFnWiFi->_disconnecting)
        {
            schedule_retry();
            return;
        }

        Debug_printf("WiFi: trying the saved network again\r\n");
        pFnWiFi->_matched_wifis.clear();
        if (pFnWiFi->connect() != ESP_OK)
            schedule_retry();
        return;
    }

    // IP_EVENT NOTIFICATIONS
    if (event_base == IP_EVENT)
    {
        switch (event_id)
        {
        // Consider WiFi connected once we get an IP address
        case IP_EVENT_STA_GOT_IP:
            Debug_println("IP_EVENT_STA_GOT_IP");
            Debug_printf("Obtained IP address: %s\r\n", fnSystem.Net.get_ip4_address_str().c_str());
            pFnWiFi->_connected = true;
            fnLedManager.set(eLed::LED_WIFI, true);
            fnSystem.Net.start_sntp_client();

#ifndef MIN_CONFIG
            // Start the Web / WebDAV server NOW, not on first request.
            //
            // The lazy path (startOnDemand(), still implemented below in
            // web_server.cpp) held port 80 with a small listener and started
            // httpd on first access. That saves memory only if httpd can
            // still start later - and it could not: httpd asks for an 8192
            // byte task stack, and once the system has been up a while the
            // largest contiguous internal block settles at 8180. Twelve bytes
            // short, every time, reported as ESP_ERR_HTTPD_TASK with plenty
            // of free_internal but no block big enough.
            //
            // Task stacks are internal-DRAM only with no PSRAM fallback, so
            // this is the same lesson as console_exec and the updatedb task:
            // claim big stacks at boot, while the heap is still unfragmented,
            // never on demand.
            httpServer.updateNetworkState();

            // Give the interface an IPv6 link-local address BEFORE mDNS starts.
            // Resolvers (macOS getaddrinfo, and so Finder) query A and AAAA
            // together and wait for both. With no IPv6 address the responder
            // answered neither the AAAA nor a negative NSEC record, so every
            // lookup of <name>.local sat out the resolver's full 5-second
            // timeout. Finder opens a fresh connection per request, so one file
            // copy paid that 5s ~200 times -- slow enough that its client gave
            // up mid-PUT and the file was left at the zero length its
            // placeholder PUT created.
            esp_netif_create_ip6_linklocal(pFnWiFi->_wifi_sta);

            // Start mDNS Service
            mdns_init();
            mdns_hostname_set(Config.get_general_devicename().c_str());
            add_mdns_services();
            Serial.printf( ANSI_GREEN_BOLD "mDNS Service Started!" ANSI_RESET "\r\n");
#endif

#ifdef ENABLE_SSDP
            // Start SSDP Service
            SSDPDevice.start();
            Serial.printf( ANSI_GREEN_BOLD "SSDP Service Started!" ANSI_RESET "\r\n");
#endif

#ifdef ENABLE_CONSOLE_TCP
            // Start TCP Console
            tcp_server.start();
#endif
            break;
        case IP_EVENT_STA_LOST_IP:
#ifndef MIN_CONFIG
            httpServer.updateNetworkState();
#endif
            Debug_println("IP_EVENT_STA_LOST_IP");
            break;
        case IP_EVENT_ETH_GOT_IP:
            Debug_println("IP_EVENT_ETH_GOT_IP");
            break;
        }
    }
    // WIFI_EVENT NOTIFICATIONS
    else if (event_base == WIFI_EVENT)
    {
        switch (event_id)
        {
        case WIFI_EVENT_WIFI_READY:
            Debug_println("WIFI_EVENT_WIFI_READY");
            break;
        case WIFI_EVENT_SCAN_DONE:
            pFnWiFi->_scan_in_progress = false;
            Debug_println("WIFI_EVENT_SCAN_DONE");
            break;
        case WIFI_EVENT_STA_START:
            Debug_println("WIFI_EVENT_STA_START");
            break;
        case WIFI_EVENT_STA_STOP:
            mdns_free();
            Debug_println("WIFI_EVENT_STA_STOP");
            break;
        case WIFI_EVENT_STA_CONNECTED:
        {
            wifi_ap_record_t ap = {};
            if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK)
                Debug_printf("WIFI_EVENT_STA_CONNECTED ssid[%s] bssid[%02X:%02X:%02X:%02X:%02X:%02X] channel[%d] rssi[%d]\r\n",
                             ap.ssid, ap.bssid[0], ap.bssid[1], ap.bssid[2], ap.bssid[3], ap.bssid[4], ap.bssid[5],
                             ap.primary, ap.rssi);
            else
                Debug_println("WIFI_EVENT_STA_CONNECTED");
        }
            pFnWiFi->_reconnect_attempts = 0;
            cancel_retry();
            if (pFnWiFi->_trying_stored)
            {
                // we were trying stored values, and found a good connection
                int i = pFnWiFi->_matched_wifis.at(pFnWiFi->_stored_index).index;
                Debug_printf("Found stored entry to connect to. Shuffling everything above %d down 1\r\n", i);

                // copy the values that worked
                std::string working_ssid = Config.get_wifi_stored_ssid(i);
                std::string working_passphrase = Config.get_wifi_stored_passphrase(i);

                // shuffle the old stored wifi entries down 1 position until hit the found stored wifi
                for (int j = i - 1; j >= 0; j--)
                {
                    Config.store_wifi_stored_ssid(j + 1, Config.get_wifi_stored_ssid(j));
                    Config.store_wifi_stored_passphrase(j + 1, Config.get_wifi_stored_passphrase(j));
                    Config.store_wifi_stored_enabled(j + 1, true); // Always true as we're copying down the stack of stored configs
                }

                // move the old config into pos 0 so it's tried first next time.
                Config.store_wifi_stored_ssid(0, Config.get_wifi_ssid());
                Config.store_wifi_stored_passphrase(0, Config.get_wifi_passphrase());
                Config.store_wifi_stored_enabled(0, true);

                // store working values into current config
                Config.store_wifi_ssid(working_ssid.c_str(), working_ssid.length());
                Config.store_wifi_passphrase(working_passphrase.c_str(), working_passphrase.length());

                // save our changes
                Config.save();
            }
            break;
        // Set WiFi to disconnected
        case WIFI_EVENT_STA_DISCONNECTED:
            if (pFnWiFi->_connected == true)
            {
                Debug_println("WIFI_EVENT_STA_DISCONNECTED");
                pFnWiFi->handle_station_stop();
            }

            // if we are currently attempting to disconnect, don't attempt to reconnect
            if (pFnWiFi->_disconnecting) return;

            // join() is waiting: retry the network it asked for, then report
            // the failure to it rather than trying the stored list.
            if (pFnWiFi->_joining)
            {
                Debug_printf("WiFi join: disconnected, reason %d\r\n",
                             event_data ? ((wifi_event_sta_disconnected_t *)event_data)->reason : -1);
                if (pFnWiFi->_scan_in_progress == false && pFnWiFi->_reconnect_attempts < connection_attempts)
                {
                    pFnWiFi->_reconnect_attempts++;
                    Debug_printf("WiFi join attempt %u of %d\r\n", pFnWiFi->_reconnect_attempts, connection_attempts);
                    esp_wifi_connect();
                }
                else
                {
                    pFnWiFi->_join_failed = true;
                }
                break;
            }

            // Try to reconnect
            if (pFnWiFi->_scan_in_progress == false &&
                pFnWiFi->_reconnect_attempts < connection_attempts && Config.have_wifi_info())
            {
                pFnWiFi->_reconnect_attempts++;
                Debug_printf("WiFi reconnect attempt %u of %d\r\n", pFnWiFi->_reconnect_attempts, connection_attempts);
                esp_wifi_connect();
            }
            else if (pFnWiFi->_scan_in_progress == false &&
                pFnWiFi->_reconnect_attempts == connection_attempts && Config.have_wifi_info() && !pFnWiFi->_trying_stored)
            {
                // we have tried the current wifi config but it failed.
                // Start trying stored configs if there are any.
                // If we haven't yet scanned the network for bssids, do so, then match any with our current stored entries
                // as it's pointless trying to connect to anything not seen by network, as it clearly won't connect.
                // TODO: will this stop us connecting to hidden wifis? is that even possible?

                std::vector<std::string> network_names = pFnWiFi->get_network_names();
                std::vector<WiFiManager::stored_wifi> stored_wifis = pFnWiFi->get_stored_wifis();
                std::vector<stored_wifi> common_names = pFnWiFi->match_stored_with_network_wifis(network_names, stored_wifis);

                // copy the common names to our manager to iterate over
                std::copy(common_names.begin(), common_names.end(), std::back_inserter(pFnWiFi->_matched_wifis));

                // no entries in common between stored and seen networks
                if (common_names.empty())
                {
                    schedule_retry();
                    return;
                }

                pFnWiFi->_trying_stored = true;
                pFnWiFi->_reconnect_attempts = 0;

                Debug_printf("Trying wifi stored config 0, SSID: %s\r\n", common_names.at(0).ssid);
                pFnWiFi->connect(common_names.at(0).ssid, Config.get_wifi_stored_passphrase(common_names.at(0).index).c_str());
            }
            else if (pFnWiFi->_scan_in_progress == false &&
                pFnWiFi->_reconnect_attempts == connection_attempts && Config.have_wifi_info() && pFnWiFi->_trying_stored)
            {
                // Try next common if available
                pFnWiFi->_reconnect_attempts = 0;
                pFnWiFi->_stored_index++;
                int i = pFnWiFi->_stored_index;
                if (i < pFnWiFi->_matched_wifis.size())
                {
                    Debug_printf("Trying wifi stored config %d, SSID: %s\r\n", i, pFnWiFi->_matched_wifis.at(i).ssid);
                    pFnWiFi->connect(pFnWiFi->_matched_wifis.at(i).ssid, Config.get_wifi_stored_passphrase(pFnWiFi->_matched_wifis.at(i).index).c_str());
                }
                else
                {
                    schedule_retry();
                }
            }
            else if (pFnWiFi->_scan_in_progress && Config.have_wifi_info())
            {
                // A disconnect during a scan is not retried now; try later.
                schedule_retry();
            }
            break;
        case WIFI_EVENT_STA_AUTHMODE_CHANGE:
            Debug_println("WIFI_EVENT_STA_AUTHMODE_CHANGE");
            break;
        }
    }
}

int32_t WiFiManager::localIP()
{
    std::string result;
    esp_netif_ip_info_t ip_info;
    esp_netif_get_ip_info(get_adapter_handle(), &ip_info);
    return ip_info.ip.addr;
}

std::string WiFiManager::get_network_name_by_crc8(uint8_t crc8)
{
    std::vector<std::string> network_names = fnWiFi.get_network_names();
    for (std::string _network_name: network_names)
    {
        uint8_t c_crc8 = esp_crc8_le(0, (uint8_t *)_network_name.c_str(), _network_name.length());
        Debug_printf("[%03d] - %s\r\n", crc8, _network_name.c_str());
        if ( c_crc8 == crc8 )
        {
            return _network_name;
        }
    }
    return std::string();
}

std::vector<std::string> WiFiManager::get_network_names()
{
    struct
    {
        char ssid[MAX_SSID_LEN+1];
        uint8_t rssi;
    } detail;

    std::vector<std::string> network_names;
    if (_scan_record_count == 0) {
        // get the names of the networks in range, as we haven't done it yet
        scan_networks();
        _scan_in_progress = false;
    }
    for (int i = 0; i < _scan_record_count; i++) {
        get_scan_result(i, detail.ssid, &detail.rssi);
        network_names.push_back(detail.ssid);
    }

    return network_names;
}

std::vector<WiFiManager::stored_wifi> WiFiManager::get_stored_wifis()
{
    std::vector<WiFiManager::stored_wifi> stored_wifis;
    int i;
    for ( i = 0; i < MAX_WIFI_STORED; i++)
    {
        if(Config.get_wifi_stored_enabled(i))
        {
            WiFiManager::stored_wifi d;
            strcpy(d.ssid, Config.get_wifi_stored_ssid(i).c_str());
            d.index = i;
            stored_wifis.push_back(d);
        }
    }
    return stored_wifis;
}

std::vector<WiFiManager::stored_wifi> WiFiManager::match_stored_with_network_wifis(std::vector<std::string> network_names, std::vector<WiFiManager::stored_wifi> stored_wifis)
{
    Debug_printf("Found following networks:\r\n");
    for (std::string _network_name: network_names)
    {
        uint8_t id = esp_crc8_le(0, (uint8_t *)_network_name.c_str(), _network_name.length());
        Debug_printf("[%03d] - %s\r\n", id, _network_name.c_str());
    }

    Debug_printf("Found following stored networks:\r\n");
    for (stored_wifi d: stored_wifis)
    {
        uint8_t id = esp_crc8_le(0, (uint8_t *)d.ssid, strlen(d.ssid));
        Debug_printf("[%03d] - %s, index: %d\r\n", id, d.ssid, d.index);
    }

    std::vector<stored_wifi> common_names;
    // We are not using set_intersect() as it requires the lists to be sorted but we want to preserve the stored names order

    for (stored_wifi d: stored_wifis)
    {
        if (std::find(network_names.begin(), network_names.end(), d.ssid) != network_names.end())
        {
            common_names.push_back(d);
        }
    }

    Debug_printf("Common names:\r\n");
    for (stored_wifi d: common_names)
    {
        uint8_t id = esp_crc8_le(0, (uint8_t *)d.ssid, strlen(d.ssid));
        Debug_printf("[%03d] - %s, index: %d\r\n", id, d.ssid, d.index);
    }

    return common_names;
}

void WiFiManager::store_wifi(std::string ssid, std::string password)
{
    // The new network becomes current. The old current one goes to the top of
    // the stored list, unless it is the same network. The new network and any
    // repeat are dropped from the rest of the list, so it never holds an SSID
    // twice (it used to collect the old current network again on every
    // change); of repeats, the first one (tried first) is kept.
    std::string old_ssid = Config.get_wifi_ssid();
    std::vector<std::pair<std::string, std::string>> stored;
    if (Config.have_wifi_info() && old_ssid != ssid)
    {
        stored.push_back({old_ssid, Config.get_wifi_passphrase()});
    }

    for (int i = 0; i < MAX_WIFI_STORED; i++)
    {
        if (!Config.get_wifi_stored_enabled(i))
        {
            continue;
        }
        std::string s = Config.get_wifi_stored_ssid(i);
        if (s.empty() || s == ssid ||
            std::any_of(stored.begin(), stored.end(), [&](const std::pair<std::string, std::string> &n) { return n.first == s; }))
        {
            continue;
        }
        stored.push_back({s, Config.get_wifi_stored_passphrase(i)});
    }
    write_stored(stored);

    // save the new SSID as current
    Config.store_wifi_ssid(ssid.c_str(), ssid.size());
    // Clear text here, it will be encrypted internally if enabled for encryption
    Config.store_wifi_passphrase(password.c_str(), password.size());

    Config.save();
}

// Writes the stored list in order and clears the slots after it.
void WiFiManager::write_stored(const std::vector<std::pair<std::string, std::string>> &networks)
{
    for (int i = 0; i < MAX_WIFI_STORED; i++)
    {
        if (i < (int)networks.size())
        {
            Config.store_wifi_stored_ssid(i, networks[i].first);
            Config.store_wifi_stored_passphrase(i, networks[i].second);
            Config.store_wifi_stored_enabled(i, true);
        }
        else if (Config.get_wifi_stored_enabled(i))
        {
            Config.store_wifi_stored_ssid(i, "");
            Config.store_wifi_stored_passphrase(i, "");
            Config.store_wifi_stored_enabled(i, false);
        }
    }
}

int WiFiManager::join(const std::string &ssid, const std::string &password, bool save, uint32_t timeout_ms)
{
    // Disabled is a choice the user made: don't turn WiFi back on behind it.
    if (!Config.get_wifi_enabled())
    {
        return ESP_ERR_INVALID_STATE;
    }

    if (!_started)
    {
        start();
    }

    // Stop whatever the station is doing, connected or still trying, before
    // giving it new settings. A connect while an earlier one was still
    // trying used to crash the board.
    _joining = true;
    cancel_retry();
    _join_failed = false;
    _trying_stored = false;
    _stored_index = 0;
    _matched_wifis.clear();
    _disconnecting = true;
    esp_wifi_disconnect();
    fnSystem.delay(500);
    _disconnecting = false;
    // The disconnect event normally did this; don't count the old
    // connection as the new one if it hasn't arrived yet.
    if (_connected)
    {
        handle_station_stop();
    }

    int e = connect(ssid.c_str(), password.c_str());
    if (e == ESP_OK)
    {
        // Connected means an address: _connected is set on IP_EVENT_STA_GOT_IP.
        uint32_t waited = 0;
        while (!_connected && !_join_failed && waited < timeout_ms)
        {
            fnSystem.delay(100);
            waited += 100;
        }
        e = _connected ? ESP_OK : ESP_FAIL;
    }
    _joining = false;

    if (e == ESP_OK)
    {
        if (save)
        {
            store_wifi(ssid, password);
        }
        return ESP_OK;
    }

    // Didn't work: go back to the saved network, if there is one.
    Debug_printf("WiFi join to \"%s\" failed\r\n", ssid.c_str());
    _disconnecting = true;
    esp_wifi_disconnect();
    fnSystem.delay(500);
    _disconnecting = false;
    if (Config.have_wifi_info())
    {
        connect();
    }
    return e;
}

bool WiFiManager::saved_password(const std::string &ssid, std::string &password)
{
    if (Config.have_wifi_info() && Config.get_wifi_ssid() == ssid)
    {
        password = Config.get_wifi_passphrase();
        return true;
    }
    for (int i = 0; i < MAX_WIFI_STORED; i++)
    {
        if (Config.get_wifi_stored_enabled(i) && Config.get_wifi_stored_ssid(i) == ssid)
        {
            password = Config.get_wifi_stored_passphrase(i);
            return true;
        }
    }
    return false;
}

std::vector<std::string> WiFiManager::saved_networks()
{
    std::vector<std::string> networks;
    if (Config.have_wifi_info())
    {
        networks.push_back(Config.get_wifi_ssid());
    }
    for (int i = 0; i < MAX_WIFI_STORED; i++)
    {
        std::string s = Config.get_wifi_stored_ssid(i);
        if (Config.get_wifi_stored_enabled(i) && !s.empty() &&
            std::find(networks.begin(), networks.end(), s) == networks.end())
        {
            networks.push_back(s);
        }
    }
    return networks;
}

int WiFiManager::forget(const std::string &ssid)
{
    int removed = 0;

    // Forgetting the current network leaves WiFi unset: the stored list is
    // not promoted. The connection stays up until a disconnect or reboot.
    if (Config.have_wifi_info() && Config.get_wifi_ssid() == ssid)
    {
        Config.store_wifi_ssid("", 0);
        Config.store_wifi_passphrase("", 0);
        removed++;
    }

    std::vector<std::pair<std::string, std::string>> stored;
    for (int i = 0; i < MAX_WIFI_STORED; i++)
    {
        if (!Config.get_wifi_stored_enabled(i))
        {
            continue;
        }
        std::string s = Config.get_wifi_stored_ssid(i);
        if (s == ssid)
        {
            removed++;
            continue;
        }
        stored.push_back({s, Config.get_wifi_stored_passphrase(i)});
    }

    if (removed)
    {
        write_stored(stored);
        Config.save();
    }
    return removed;
}
