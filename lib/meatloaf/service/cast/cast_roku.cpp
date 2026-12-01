// PROMPT:
// I need an esp-idf app that will discover a roku device on the network.  
// It will have functions for sending youtube video links to play on the device 
// with the appropriate app and functions for controlling playback.

// This is a basic ESP-IDF application for discovering and controlling a Roku device. 
// Replace WIFI_SSID and WIFI_PASS with your network credentials. You can call 
// send_youtube_video with a YouTube URL and control_playback with commands like 
// "Play", "Pause", "Fwd", "Rew", etc.
// To build and flash:

// Create a new ESP-IDF project.
// Copy this code into main/main.c.
// In CMakeLists.txt for main, add: idf_component_register(SRCS "main.c" 
//     INCLUDE_DIRS "." REQUIRES esp_wifi esp_event esp_http_client nvs_flash).
// Configure with idf.py menuconfig if needed (enable WiFi).
// Build and flash with idf.py build flash monitor.

// Note: This assumes a single Roku on the network and basic error handling. 
// For production, add more robustness, like handling multiple devices or retries. 
// The YouTube channel ID is 837, as per Roku standards. The launch uses contentID 
// for the video ID, but some sources use v=ID; this code uses contentID – test 
// and adjust if needed.
#if 0
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_system.h"
#include "nvs_flash.h"
#include "esp_http_client.h"

#include "lwip/err.h"
#include "lwip/sockets.h"
#include "lwip/sys.h"
#include "lwip/netdb.h"
#include "lwip/dns.h"

#define WIFI_SSID "your_wifi_ssid"  // Replace with your WiFi SSID
#define WIFI_PASS "your_wifi_password"  // Replace with your WiFi password
#define MULTICAST_ADDR "239.255.255.250"
#define MULTICAST_PORT 1900
#define YOUTUBE_CHANNEL_ID "837"
#define ECP_PORT 8060

static const char *TAG = "ROKU_APP";
static char roku_ip[16] = {0};  // To store discovered Roku IP

static EventGroupHandle_t s_wifi_event_group;
#define WIFI_CONNECTED_BIT BIT0
#define WIFI_FAIL_BIT      BIT1

static void event_handler(void* arg, esp_event_base_t event_base, int32_t event_id, void* event_data) {
    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
        esp_wifi_connect();
        ESP_LOGI(TAG, "retry to connect to the AP");
    } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t* event = (ip_event_got_ip_t*) event_data;
        ESP_LOGI(TAG, "got ip:" IPSTR, IP2STR(&event->ip_info.ip));
        xEventGroupSetBits(s_wifi_event_group, WIFI_CONNECTED_BIT);
    }
}

static void wifi_init_sta(void) {
    s_wifi_event_group = xEventGroupCreate();

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    esp_event_handler_instance_t instance_any_id;
    esp_event_handler_instance_t instance_got_ip;
    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &event_handler, NULL, &instance_any_id));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &event_handler, NULL, &instance_got_ip));

    wifi_config_t wifi_config = {
        .sta = {
            .ssid = WIFI_SSID,
            .password = WIFI_PASS,
        },
    };
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_config));
    ESP_ERROR_CHECK(esp_wifi_start());

    ESP_LOGI(TAG, "wifi_init_sta finished.");

    EventBits_t bits = xEventGroupWaitBits(s_wifi_event_group, WIFI_CONNECTED_BIT | WIFI_FAIL_BIT, pdFALSE, pdFALSE, portMAX_DELAY);

    if (bits & WIFI_CONNECTED_BIT) {
        ESP_LOGI(TAG, "connected to ap SSID:%s", WIFI_SSID);
    } else if (bits & WIFI_FAIL_BIT) {
        ESP_LOGI(TAG, "Failed to connect to SSID:%s", WIFI_SSID);
    } else {
        ESP_LOGE(TAG, "UNEXPECTED EVENT");
    }
}

static char* extract_youtube_id(const char* url) {
    const char* v_param = strstr(url, "v=");
    if (v_param) {
        v_param += 2;  // Skip "v="
        char* id = malloc(12);  // YouTube ID is 11 chars + null
        if (id) {
            strncpy(id, v_param, 11);
            id[11] = '\0';
            char* amp = strchr(id, '&');
            if (amp) *amp = '\0';  // Trim any extra params
        }
        return id;
    }
    return NULL;
}

static esp_err_t http_post(const char* path, const char* query) {
    char url[128];
    if (query) {
        snprintf(url, sizeof(url), "http://%s:%d%s?%s", roku_ip, ECP_PORT, path, query);
    } else {
        snprintf(url, sizeof(url), "http://%s:%d%s", roku_ip, ECP_PORT, path);
    }

    esp_http_client_config_t config = {
        .url = url,
        .method = HTTP_METHOD_POST,
    };
    esp_http_client_handle_t client = esp_http_client_init(&config);
    esp_err_t err = esp_http_client_perform(client);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "HTTP POST Status = %d", esp_http_client_get_status_code(client));
    } else {
        ESP_LOGE(TAG, "HTTP POST request failed: %s", esp_err_to_name(err));
    }
    esp_http_client_cleanup(client);
    return err;
}

void send_youtube_video(const char* video_url) {
    if (strlen(roku_ip) == 0) {
        ESP_LOGE(TAG, "Roku not discovered");
        return;
    }
    char* video_id = extract_youtube_id(video_url);
    if (!video_id) {
        ESP_LOGE(TAG, "Invalid YouTube URL");
        return;
    }
    char query[32];
    snprintf(query, sizeof(query), "contentID=%s", video_id);
    http_post("/launch/" YOUTUBE_CHANNEL_ID, query);
    free(video_id);
}

void control_playback(const char* command) {  // e.g., "Play", "Pause", "Fwd", "Rew", "InstantReplay"
    if (strlen(roku_ip) == 0) {
        ESP_LOGE(TAG, "Roku not discovered");
        return;
    }
    char path[32];
    snprintf(path, sizeof(path), "/keypress/%s", command);
    http_post(path, NULL);
}

void discover_roku(void) {
    struct sockaddr_in dest_addr;
    dest_addr.sin_addr.s_addr = inet_addr(MULTICAST_ADDR);
    dest_addr.sin_family = AF_INET;
    dest_addr.sin_port = htons(MULTICAST_PORT);

    int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_IP);
    if (sock < 0) {
        ESP_LOGE(TAG, "Unable to create socket: errno %d", errno);
        return;
    }

    // Set timeout
    struct timeval timeout;
    timeout.tv_sec = 5;
    timeout.tv_usec = 0;
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));

    const char* message = "M-SEARCH * HTTP/1.1\r\n"
                          "HOST: 239.255.255.250:1900\r\n"
                          "MAN: \"ssdp:discover\"\r\n"
                          "ST: roku:ecp\r\n"
                          "MX: 3\r\n"
                          "\r\n";

    int err = sendto(sock, message, strlen(message), 0, (struct sockaddr *)&dest_addr, sizeof(dest_addr));
    if (err < 0) {
        ESP_LOGE(TAG, "Error occurred during sending: errno %d", errno);
        close(sock);
        return;
    }
    ESP_LOGI(TAG, "Discovery message sent");

    char rx_buffer[512];
    struct sockaddr_in source_addr;
    socklen_t addr_len = sizeof(source_addr);

    while (1) {
        int len = recvfrom(sock, rx_buffer, sizeof(rx_buffer) - 1, 0, (struct sockaddr *)&source_addr, &addr_len);
        if (len < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                ESP_LOGI(TAG, "Discovery timeout");
            } else {
                ESP_LOGE(TAG, "recvfrom failed: errno %d", errno);
            }
            break;
        } else {
            rx_buffer[len] = 0;  // Null-terminate
            ESP_LOGI(TAG, "Received %d bytes from %s:\n%s", len, inet_ntoa(source_addr.sin_addr), rx_buffer);

            // Parse LOCATION
            const char* location = strstr(rx_buffer, "LOCATION:");
            if (location || strstr(rx_buffer, "Location:")) {
                location = strstr(location, "http://");
                if (location) {
                    // Extract IP
                    sscanf(location, "http://%15[^:]", roku_ip);
                    ESP_LOGI(TAG, "Discovered Roku at %s", roku_ip);
                    break;
                }
            }
        }
    }
    close(sock);
}

void app_main(void) {
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    wifi_init_sta();

    // Discover Roku
    discover_roku();

    // Example usage
    // send_youtube_video("https://www.youtube.com/watch?v=dQw4w9WgXcQ");
    // vTaskDelay(10000 / portTICK_PERIOD_MS);
    // control_playback("Play");
    // control_playback("Pause");
}
#endif