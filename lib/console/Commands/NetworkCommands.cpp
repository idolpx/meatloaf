#include "NetworkCommands.h"

#include <esp_ping.h>
#include <ping/ping.h>
#include <ping/ping_sock.h>
#include "lwip/inet.h"
#include "lwip/netdb.h"
#include "lwip/sockets.h"
#include "lwip/tcpip.h"
#include "lwip/priv/tcp_priv.h"
#include "lwip/udp.h"
#include <unistd.h>
#include <esp_wifi.h>
#include <esp_crc.h>
#include <esp_mac.h>

//#include "../device/fuji.h"
#include "fnWiFi.h"
#include "fnSystem.h"
#include "fnConfig.h"
#ifdef ENABLE_ETHERNET
#include "ethernet.h"
#endif

#include "string_utils.h"

#include "../Console.h"
#include "../../include/debug.h"
#include "../../www/ws/activity.h"

#include <algorithm>

#ifdef ENABLE_CONSOLE_TCP
#include "tcpsvr.h"
#endif

#ifndef MIN_CONFIG
#include "web_server.h"
#include "ws/ws.h"
#endif

static const char* wlmode2string(wifi_mode_t mode)
{
    switch(mode) {
        case WIFI_MODE_NULL:
            return "Not initialized";
        case WIFI_MODE_AP:
            return "Accesspoint";
        case WIFI_MODE_STA:
            return "Station";
        case WIFI_MODE_APSTA:
            return "Station + Accesspoint";
        default:
            return "Unknown";
    }
}


// Ping Functions
static void on_ping_success(esp_ping_handle_t hdl, void *args)
{
    //Debug_printv("on_ping_success");
    uint8_t ttl;
    uint16_t seqno;
    uint32_t elapsed_time, recv_len;
    ip_addr_t target_addr;
    esp_ping_get_profile(hdl, ESP_PING_PROF_SEQNO, &seqno, sizeof(seqno));
    esp_ping_get_profile(hdl, ESP_PING_PROF_TTL, &ttl, sizeof(ttl));
    esp_ping_get_profile(hdl, ESP_PING_PROF_IPADDR, &target_addr, sizeof(target_addr));
    esp_ping_get_profile(hdl, ESP_PING_PROF_SIZE, &recv_len, sizeof(recv_len));
    esp_ping_get_profile(hdl, ESP_PING_PROF_TIMEGAP, &elapsed_time, sizeof(elapsed_time));
    Serial.printf("%lu bytes from %s: icmp_seq=%d ttl=%d time=%lu ms\r\n",
           recv_len, inet_ntoa(target_addr.u_addr.ip4), seqno, ttl, elapsed_time);
}

static void on_ping_timeout(esp_ping_handle_t hdl, void *args)
{
    //Debug_printv("on_ping_timeout");
    uint16_t seqno;
    ip_addr_t target_addr;
    esp_ping_get_profile(hdl, ESP_PING_PROF_SEQNO, &seqno, sizeof(seqno));
    esp_ping_get_profile(hdl, ESP_PING_PROF_IPADDR, &target_addr, sizeof(target_addr));
    Serial.printf("From %s icmp_seq=%u timeout\r\n", inet_ntoa(target_addr.u_addr.ip4), seqno);
}

static void on_ping_end(esp_ping_handle_t hdl, void *args)
{
    //Debug_printv("on_ping_end");
    ip_addr_t target_addr;
	uint32_t transmitted;
	uint32_t received;
	uint32_t total_time_ms;
	esp_ping_get_profile(hdl, ESP_PING_PROF_REQUEST, &transmitted, sizeof(transmitted));
	esp_ping_get_profile(hdl, ESP_PING_PROF_REPLY, &received, sizeof(received));
	esp_ping_get_profile(hdl, ESP_PING_PROF_IPADDR, &target_addr, sizeof(target_addr));
	esp_ping_get_profile(hdl, ESP_PING_PROF_DURATION, &total_time_ms, sizeof(total_time_ms));
	uint32_t loss = (uint32_t)((1 - ((float)received) / transmitted) * 100);
	if (IP_IS_V4(&target_addr)) {
		Serial.printf("\r\n--- %s ping statistics", inet_ntoa(*ip_2_ip4(&target_addr)));
	} else {
		Serial.printf("\r\n--- %s ping statistics", inet6_ntoa(*ip_2_ip6(&target_addr)));
	}
	Serial.printf(" ---\r\n%lu packets transmitted, %lu received, %lu%% packet loss, time %lums\r\n",
			 transmitted, received, loss, total_time_ms);
	// delete the ping sessions, so that we clean up all resources and can create a new ping session
	// we don't have to call delete function in the callback, instead we can call delete function from other tasks
	// esp_ping_delete_session(hdl);
}

static int ping(int argc, char **argv)
{
    //By default do 5 pings
    int number_of_pings = 5;

    int opt;
    while ((opt = getopt(argc, argv, "n:")) != -1) {
        switch(opt) {
            case 'n':
                number_of_pings = atoi(optarg);
                break;
            case '?':
                Serial.printf("Unknown option: %c\r\n", optopt);
                break;
            case ':':
                Serial.printf("Missing arg for %c\r\n", optopt);
                break;

            default:
                Serial.printf("Usage: ping -n 5 [HOSTNAME]\r\n");
                Serial.printf("-n: The number of pings. 0 means infinite. Can be aborted with Ctrl+D or Ctrl+C.");
                return 1;
        }
    }

    int argind = optind;

    //Get hostname
    if (argind >= argc) {
        Serial.printf("You need to pass an hostname!\r\n");
        return EXIT_FAILURE;
    }

    char* hostname = argv[argind];

    /* convert hostname to IP address */
    ip_addr_t target_addr;
    struct addrinfo hint;
    struct addrinfo *res = NULL;
    memset(&hint, 0, sizeof(hint));
    memset(&target_addr, 0, sizeof(target_addr));
    auto result = getaddrinfo(hostname, NULL, &hint, &res);

    if (result) {
        Serial.printf("Could not resolve hostname! (getaddrinfo returned %d)\r\n", result);
        return 1;
    }

    struct in_addr addr4 = ((struct sockaddr_in *) (res->ai_addr))->sin_addr;
    inet_addr_to_ip4addr(ip_2_ip4(&target_addr), &addr4);
    freeaddrinfo(res);

    //Configure ping session
    esp_ping_config_t ping_config = ESP_PING_DEFAULT_CONFIG();
    ping_config.target_addr = target_addr;
    ping_config.count = number_of_pings;

    /* set callback functions */
    esp_ping_callbacks_t cbs;
    cbs.on_ping_success = on_ping_success;
    cbs.on_ping_timeout = on_ping_timeout;
    cbs.on_ping_end = on_ping_end;
    cbs.cb_args = nullptr;

    esp_ping_handle_t ping = nullptr;
    esp_err_t err = esp_ping_new_session(&ping_config, &cbs, &ping);
    if (err != ESP_OK || ping == nullptr) {
        Serial.printf("Failed to create ping session: %s\r\n", esp_err_to_name(err));
        return EXIT_FAILURE;
    }

    Serial.printf("PING %s (%s) 56(84) bytes of data.\r\n", hostname, inet_ntoa(*ip_2_ip4(&target_addr)));
    esp_ping_start(ping);

    uint16_t seqno;
    esp_ping_get_profile(ping, ESP_PING_PROF_SEQNO, &seqno, sizeof(seqno));
    
    //Make stdin input non blocking so we can query for input AND check ping seqno

    //Wait for Ctrl+D or Ctr+C or that our task finishes
    //The async tasks decrease number_of_pings, so wait for it to get to 0
    //Wait for Ctrl+D or Ctr+C or that our task finishes
    //while((number_of_pings == 0 || seqno < number_of_pings) && c != 4 && c != 3) {
    while((seqno < number_of_pings)) {
        esp_ping_get_profile(ping, ESP_PING_PROF_SEQNO, &seqno, sizeof(seqno));
        //c = getc(stdin);
        sleep(1);
        //Debug_printv("number_of_pings[%d] seqno[%d]\r\n", number_of_pings, seqno);
    }

    //Reset flags, so we dont end up destroying our terminal env later, when linenoise takes over again

    //Print total statistics
    esp_ping_stop(ping);
    esp_ping_delete_session(ping);
    //Debug_printv("Done! number_of_pings[%d] seqno[%d]\r\n", number_of_pings, seqno);

    return EXIT_SUCCESS;
}


static void ipconfig_wlan()
{
    wifi_mode_t mode = WIFI_MODE_NULL;
    esp_wifi_get_mode(&mode);
    Serial.printf("WLAN\r\n");
    Serial.printf("Mode: %s\r\n", wlmode2string(mode));

    bool is_connected = fnWiFi.connected();
    Serial.printf("Status: %s\r\n", is_connected ? "Connected" : "Disconnected");

    if (!is_connected) {
        return;
    }

    Serial.printf("\r\n");
    Serial.printf("SSID: %s\r\n", fnWiFi.get_current_ssid().c_str());
    Serial.printf("BSSID: %s\r\n", fnWiFi.get_current_bssid_str().c_str());
    wifi_ap_record_t ap = {};
    if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
        Serial.printf("Channel: %d\r\n", ap.primary);
        Serial.printf("RSSI: %d dBm\r\n", ap.rssi);
    }

    Serial.printf("\r\n");
    uint8_t mac[6];
    esp_netif_get_mac(fnWiFi.get_adapter_handle(), mac);
    esp_netif_ip_info_t ip_info;
    esp_netif_get_ip_info(fnWiFi.get_adapter_handle(), &ip_info);
    Serial.printf("MAC: " MACSTR "\r\n", MAC2STR(mac));
    Serial.printf("IPv4: " IPSTR "\r\n", IP2STR(&ip_info.ip));
    Serial.printf("Subnet Mask: " IPSTR "\r\n", IP2STR(&ip_info.netmask));
    Serial.printf("Gateway: " IPSTR "\r\n", IP2STR(&ip_info.gw));

    esp_ip6_addr_t ip6;
    if (esp_netif_get_ip6_linklocal(fnWiFi.get_adapter_handle(), &ip6) == ESP_OK) {
        Serial.printf("IPv6: " IPV6STR "\r\n", IPV62STR(ip6));
    }

    Serial.printf("\r\n");
    const char *hostname = nullptr;
    esp_netif_get_hostname(fnWiFi.get_adapter_handle(), &hostname);
    Serial.printf("Hostname: %s\r\n", hostname ? hostname : "");

    esp_netif_dns_info_t dns;
    if (esp_netif_get_dns_info(fnWiFi.get_adapter_handle(), ESP_NETIF_DNS_MAIN, &dns) == ESP_OK) {
        Serial.printf("DNS1: " IPSTR "\r\n", IP2STR(&dns.ip.u_addr.ip4));
    }
    if (esp_netif_get_dns_info(fnWiFi.get_adapter_handle(), ESP_NETIF_DNS_BACKUP, &dns) == ESP_OK) {
        Serial.printf("DNS2: " IPSTR "\r\n", IP2STR(&dns.ip.u_addr.ip4));
    }
}

#ifdef ENABLE_ETHERNET
static void ipconfig_eth()
{
    esp_netif_ip_info_t ip_info;
    esp_netif_get_ip_info(ethernet.get_adapter_handle(), &ip_info);
    Serial.printf("ETHERNET\r\n");

    bool is_connected = ethernet.connected();
    Serial.printf("Status: %s\r\n", is_connected ? "Connected" : "Disconnected");

    if (!is_connected) {
        return;
    }

    Serial.printf("IP: " IPSTR "\r\n", IP2STR(&ip_info.ip));
    Serial.printf("Subnet Mask: " IPSTR "\r\n", IP2STR(&ip_info.netmask));
    Serial.printf("Gateway: " IPSTR "\r\n", IP2STR(&ip_info.gw));

    esp_ip6_addr_t ip6;
    if (esp_netif_get_ip6_linklocal(ethernet.get_adapter_handle(), &ip6) == ESP_OK) {
        Serial.printf("IPv6: " IPV6STR "\r\n", IPV62STR(ip6));
    }

    Serial.printf("\r\n");
    const char *hostname = nullptr;
    esp_netif_get_hostname(ethernet.get_adapter_handle(), &hostname);
    Serial.printf("Hostname: %s\r\n", hostname ? hostname : "");

    esp_netif_dns_info_t dns;
    if (esp_netif_get_dns_info(ethernet.get_adapter_handle(), ESP_NETIF_DNS_MAIN, &dns) == ESP_OK) {
        Serial.printf("DNS1: " IPSTR "\r\n", IP2STR(&dns.ip.u_addr.ip4));
    }
    if (esp_netif_get_dns_info(ethernet.get_adapter_handle(), ESP_NETIF_DNS_BACKUP, &dns) == ESP_OK) {
        Serial.printf("DNS2: " IPSTR "\r\n", IP2STR(&dns.ip.u_addr.ip4));
    }
}
#endif

static int ifconfig(int argc, char **argv)
{
#ifdef ENABLE_ETHERNET
    ipconfig_eth();
#endif
    ipconfig_wlan();
    return EXIT_SUCCESS;
}

static const char *tcp_state_str(enum tcp_state s)
{
    switch (s) {
        case CLOSED:      return "CLOSED";
        case LISTEN:      return "LISTEN";
        case SYN_SENT:    return "SYN_SENT";
        case SYN_RCVD:    return "SYN_RCVD";
        case ESTABLISHED: return "ESTABLISHED";
        case FIN_WAIT_1:  return "FIN_WAIT_1";
        case FIN_WAIT_2:  return "FIN_WAIT_2";
        case CLOSE_WAIT:  return "CLOSE_WAIT";
        case CLOSING:     return "CLOSING";
        case LAST_ACK:    return "LAST_ACK";
        case TIME_WAIT:   return "TIME_WAIT";
        default:          return "UNKNOWN";
    }
}

static void fmt_addr(char *buf, size_t len, const ip_addr_t *addr, u16_t port)
{
    if (ip_addr_isany(addr))
        snprintf(buf, len, "0.0.0.0:%u", port);
    else {
        char ip[INET6_ADDRSTRLEN];
        ipaddr_ntoa_r(addr, ip, sizeof(ip));
        snprintf(buf, len, "%s:%u", ip, port);
    }
}

static int netstat(int argc, char **argv)
{
    char local[32], remote[32];

    Serial.printf("Proto  %-24s %-24s State\r\n", "Local Address", "Foreign Address");

    LOCK_TCPIP_CORE();

    for (struct tcp_pcb_listen *p = tcp_listen_pcbs.listen_pcbs; p; p = p->next) {
        fmt_addr(local, sizeof(local), &p->local_ip, p->local_port);
        Serial.printf("tcp    %-24s %-24s LISTEN\r\n", local, "*:*");
    }

    for (struct tcp_pcb *p = tcp_active_pcbs; p; p = p->next) {
        fmt_addr(local, sizeof(local), &p->local_ip, p->local_port);
        fmt_addr(remote, sizeof(remote), &p->remote_ip, p->remote_port);
        Serial.printf("tcp    %-24s %-24s %s\r\n", local, remote, tcp_state_str(p->state));
    }

    for (struct tcp_pcb *p = tcp_tw_pcbs; p; p = p->next) {
        fmt_addr(local, sizeof(local), &p->local_ip, p->local_port);
        fmt_addr(remote, sizeof(remote), &p->remote_ip, p->remote_port);
        Serial.printf("tcp    %-24s %-24s TIME_WAIT\r\n", local, remote);
    }

    for (struct udp_pcb *p = udp_pcbs; p; p = p->next) {
        fmt_addr(local, sizeof(local), &p->local_ip, p->local_port);
        if (!ip_addr_isany(&p->remote_ip) && p->remote_port != 0)
            fmt_addr(remote, sizeof(remote), &p->remote_ip, p->remote_port);
        else
            strcpy(remote, "*:*");
        Serial.printf("udp    %-24s %-24s\r\n", local, remote);
    }

    UNLOCK_TCPIP_CORE();

    return EXIT_SUCCESS;
}

// ------------------------------------------------------------------------
// "wifi" -- every WiFi command under one name, built like "iec".
// The work is in WiFiManager (join, forget, saved_networks); this only
// parses and prints, so BASIC's WIFI can share it.
// ------------------------------------------------------------------------

static const char *WIFI_USAGE =
    "Usage: wifi [scan|connect [<ssid|number> [password]]|disconnect|enable|disable|list|forget <ssid|number>]\r\n"
    "Put an SSID with spaces in quotes: wifi connect \"Home Guest\" secret\r\n";

static int wifiStatus()
{
    Serial.printf("WiFi:      %s\r\n",
                  !Config.get_wifi_enabled() ? "disabled" : (fnWiFi.connected() ? "connected" : "disconnected"));

    if (fnWiFi.connected())
    {
        Serial.printf("SSID:      %s\r\n", fnWiFi.get_current_ssid().c_str());
        Serial.printf("BSSID:     %s\r\n", fnWiFi.get_current_bssid_str().c_str());
        wifi_ap_record_t ap = {};
        if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK)
        {
            Serial.printf("Channel:   %u\r\n", ap.primary);
            Serial.printf("RSSI:      %d dBm\r\n", ap.rssi);
        }
        Serial.printf("IP:        %s\r\n", fnSystem.Net.get_ip4_address_str().c_str());
    }
    else
    {
        Serial.printf("SSID:      %s\r\n", Config.have_wifi_info() ? Config.get_wifi_ssid().c_str() : "(none saved)");
    }
    Serial.printf("MAC:       %s\r\n", fnWiFi.get_mac_str().c_str());
    Serial.printf("Saved:     %u network(s), see \"wifi list\"\r\n", (unsigned)fnWiFi.saved_networks().size());
    return EXIT_SUCCESS;
}

static int wifiScan()
{
    if (!fnWiFi.started())
    {
        Serial.printf(Config.get_wifi_enabled() ? "WiFi is disconnected: \"wifi connect\" first.\r\n"
                                                : "WiFi is disabled: \"wifi enable\" first.\r\n");
        return EXIT_FAILURE;
    }
    uint8_t count = fnWiFi.scan_networks();
    Serial.printf("Found %u network(s). Connect by name or by number.\r\n", count);
    for (uint8_t i = 0; i < count; i++)
    {
        char ssid[MAX_SSID_LEN + 1] = {};
        uint8_t rssi = 0;
        if (fnWiFi.get_scan_result(i, ssid, &rssi) != 0)
        {
            continue;
        }
        uint8_t crc = esp_crc8_le(0, (uint8_t *)ssid, strlen(ssid));
        Serial.printf("[%03d] %4d dBm  %s\r\n", crc, (int8_t)rssi, ssid);
    }
    return EXIT_SUCCESS;
}

// A number from "wifi scan" names the network it was printed with, unless a
// saved network is called exactly that.
static std::string wifiScanName(const char *arg)
{
    std::string name = arg;
    std::string unused;
    if (fnWiFi.saved_password(name, unused))
    {
        return name;
    }

    char *end = nullptr;
    long n = strtol(arg, &end, 10);
    if (*arg != '\0' && *end == '\0' && n >= 0 && n <= 255)
    {
        std::string found = fnWiFi.get_network_name_by_crc8((uint8_t)n);
        if (!found.empty())
        {
            return found;
        }
    }
    return name;
}

static int wifiConnect(int argc, char **argv)
{
    std::string ssid;
    std::string password;

    if (argc > 4)
    {
        Serial.printf("Too many arguments. %s", WIFI_USAGE);
        return EXIT_FAILURE;
    }

    if (argc < 3)
    {
        // No SSID: the saved network.
        if (!Config.have_wifi_info())
        {
            Serial.printf("No network saved. %s", WIFI_USAGE);
            return EXIT_FAILURE;
        }
        ssid = Config.get_wifi_ssid();
        password = Config.get_wifi_passphrase();
    }
    else
    {
        ssid = wifiScanName(argv[2]);
        if (argc == 4)
        {
            password = argv[3];
        }
        else if (fnWiFi.saved_password(ssid, password))
        {
            Serial.printf("Using the saved password.\r\n");
        }
        else
        {
            Serial.printf("No password: joining as an open network.\r\n");
        }
    }

    if (ssid.empty() || ssid.length() > MAX_SSID_LEN || password.length() > MAX_PASSPHRASE_LEN)
    {
        Serial.printf("The SSID must be 1 to %d characters, the password at most %d.\r\n", MAX_SSID_LEN, MAX_PASSPHRASE_LEN);
        return EXIT_FAILURE;
    }

    if (!Config.get_wifi_enabled())
    {
        Serial.printf("WiFi is disabled: \"wifi enable\" first.\r\n");
        return EXIT_FAILURE;
    }

    Serial.printf("Connecting to \"%s\"...\r\n", ssid.c_str());
    int e = fnWiFi.join(ssid, password);
    if (e == ESP_OK)
    {
        Serial.printf("Connected, IP %s. Saved.\r\n", fnSystem.Net.get_ip4_address_str().c_str());
        notify_activity("wifi", "connected", ssid);
        return EXIT_SUCCESS;
    }

    Serial.printf("Could not connect to \"%s\". Nothing saved.\r\n", ssid.c_str());
    if (Config.have_wifi_info())
    {
        Serial.printf("Going back to \"%s\".\r\n", Config.get_wifi_ssid().c_str());
    }
    notify_activity("wifi", "failed", ssid);
    return EXIT_FAILURE;
}

static int wifiDisconnect()
{
    if (fnWiFi.started())
    {
        fnWiFi.stop();
    }
    notify_activity("wifi", "disconnected");
    Serial.printf("Disconnected. Settings kept: \"wifi connect\" reconnects.\r\n");
    return EXIT_SUCCESS;
}

static int wifiEnable(bool enable)
{
    Config.store_wifi_enabled(enable);
    Config.save();
    if (enable && !fnWiFi.started())
    {
        fnWiFi.start();
    }
    else if (!enable && fnWiFi.started())
    {
        fnWiFi.stop();
    }
    notify_activity("wifi", enable ? "enabled" : "disabled");
    Serial.printf("WiFi %s.\r\n", enable ? "enabled" : "disabled");
    return EXIT_SUCCESS;
}

static int wifiList()
{
    std::vector<std::string> networks = fnWiFi.saved_networks();
    if (networks.empty())
    {
        Serial.printf("No networks saved.\r\n");
        return EXIT_SUCCESS;
    }
    bool have_current = Config.have_wifi_info();
    for (size_t i = 0; i < networks.size(); i++)
    {
        Serial.printf("%2u  %s%s\r\n", (unsigned)(i + 1), networks[i].c_str(),
                      (i == 0 && have_current) ? "  (current)" : "");
    }
    return EXIT_SUCCESS;
}

static int wifiForget(int argc, char **argv)
{
    if (argc != 3)
    {
        Serial.printf("Usage: wifi forget <ssid|number from \"wifi list\">\r\n");
        return EXIT_FAILURE;
    }

    // A saved SSID by name first, then a number from "wifi list".
    std::vector<std::string> networks = fnWiFi.saved_networks();
    std::string ssid = argv[2];
    if (std::find(networks.begin(), networks.end(), ssid) == networks.end())
    {
        char *end = nullptr;
        long n = strtol(argv[2], &end, 10);
        if (*argv[2] == '\0' || *end != '\0' || n < 1 || n > (long)networks.size())
        {
            Serial.printf("\"%s\" is not a saved network. See \"wifi list\".\r\n", argv[2]);
            return EXIT_FAILURE;
        }
        ssid = networks[n - 1];
    }

    bool was_current = Config.have_wifi_info() && Config.get_wifi_ssid() == ssid;
    fnWiFi.forget(ssid);
    notify_activity("wifi", "forgot", ssid);
    Serial.printf("Forgot \"%s\".\r\n", ssid.c_str());
    if (was_current)
    {
        Serial.printf("No network is saved now. The connection stays until \"wifi disconnect\" or a reboot.\r\n");
    }
    return EXIT_SUCCESS;
}

static int wifi(int argc, char **argv)
{
    if (argc < 2)
    {
        return wifiStatus();
    }

    if (strcmp(argv[1], "scan") == 0)
    {
        return wifiScan();
    }
    else if (strcmp(argv[1], "connect") == 0)
    {
        return wifiConnect(argc, argv);
    }
    else if (strcmp(argv[1], "disconnect") == 0)
    {
        return wifiDisconnect();
    }
    else if (strcmp(argv[1], "enable") == 0)
    {
        return wifiEnable(true);
    }
    else if (strcmp(argv[1], "disable") == 0)
    {
        return wifiEnable(false);
    }
    else if (strcmp(argv[1], "list") == 0)
    {
        return wifiList();
    }
    else if (strcmp(argv[1], "forget") == 0)
    {
        return wifiForget(argc, argv);
    }

    Serial.printf("%s", WIFI_USAGE);
    return EXIT_FAILURE;
}

// The old top-level commands: kept for a release, pointing at "wifi".
static int scan(int argc, char **argv)
{
    Serial.printf("Note: \"scan\" is now \"wifi scan\" and will be removed in a later release.\r\n");
    return wifiScan();
}

static int connect(int argc, char **argv)
{
    Serial.printf("Note: \"connect\" is now \"wifi connect\" and will be removed in a later release.\r\n");
    // Shift into wifi's argument layout: argv[0] "wifi", argv[1] "connect".
    char *wargv[5] = { (char *)"wifi", (char *)"connect", nullptr, nullptr, nullptr };
    int wargc = 2;
    for (int i = 1; i < argc && wargc < 5; i++)
    {
        wargv[wargc++] = argv[i];
    }
    if (argc > 3)
    {
        wargc = 5; // too many: let wifiConnect say so
    }
    return wifiConnect(wargc, wargv);
}

static int disconnect(int argc, char **argv)
{
    Serial.printf("Note: \"disconnect\" is now \"wifi disconnect\" and will be removed in a later release.\r\n");
    return wifiDisconnect();
}


namespace ESP32Console::Commands
{
    const ConsoleCommand getPingCommand()
    {
        return ConsoleCommand("ping", &ping, "Ping host");
    }

    const ConsoleCommand getIfconfigCommand()
    {
        return ConsoleCommand("ifconfig", &ifconfig, "Show network interface configuration");
    }

    const ConsoleCommand getNetstatCommand()
    {
        return ConsoleCommand("netstat", &netstat, "List open sockets and connections");
    }

    const ConsoleCommand getScanCommand()
    {
        return ConsoleCommand("scan", &scan, "Scan for wifi networks");
    }

    const ConsoleCommand getConnectCommand()
    {
        return ConsoleCommand("connect", &connect, "Connect to wifi");
    }

    const ConsoleCommand getDisconnectCommand()
    {
        return ConsoleCommand("disconnect", &disconnect, "Disconnect from wifi");
    }

    const ConsoleCommand getWiFiCommand()
    {
        return ConsoleCommand("wifi", &wifi,
            "Show/control WiFi. Usage: wifi [scan|connect [<ssid|number> [password]]|disconnect|enable|disable|list|forget <ssid|number>]");
    }

#ifndef MIN_CONFIG
    static int ws_send(int argc, char **argv)
    {
        if (argc < 2) {
            Serial.printf("Usage: ws <message>\r\n");
            return EXIT_FAILURE;
        }
        std::string msg;
        for (int i = 1; i < argc; i++) {
            if (i > 1) msg += ' ';
            msg += argv[i];
        }
        msg += "\r\n";
        ws_send_all(msg.c_str(), msg.size());
        return EXIT_SUCCESS;
    }

    const ConsoleCommand getWsCommand()
    {
        return ConsoleCommand("ws", &ws_send, "Send a message to all WebSocket clients");
    }
#endif
}
