// PROMPT:
// I need an esp-idf app that will discover a firetv device on the network.  
// It will have functions for sending youtube video links to play on the 
// device with the appropriate app and functions for controlling playback.

// To use this app in ESP-IDF, add the code to main.c, replace WiFi credentials, 
// and build/run it on your ESP32 device. The example in app_main demonstrates 
// discovery, sending a video link, and controlling playback. Note that this uses 
// simple string parsing for XML and JSON, and assumes standard YouTube links. 
// The lounge API is undocumented and may change. For production, add more error 
// handling and perhaps a better XML/JSON parser.
#if 0
#include <string.h>
#include <stdlib.h>
#include <inttypes.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_system.h"
#include "nvs_flash.h"
#include "lwip/err.h"
#include "lwip/sys.h"
#include "lwip/sockets.h"
#include "lwip/dns.h"
#include "lwip/netdb.h"
#include "esp_http_client.h"

#define WIFI_SSID "your_ssid"  // Replace with your WiFi SSID
#define WIFI_PASS "your_password"  // Replace with your WiFi password
#define MAX_HTTP_RECV_BUFFER 4096

static const char *TAG = "firetv_app";
static EventGroupHandle_t s_wifi_event_group;
#define WIFI_CONNECTED_BIT BIT0

static char app_url[128] = {0};
static char lounge_token[128] = {0};

static char *HTTP_BUFFER = NULL;
static size_t HTTP_BUFFER_SIZE = 0;

static void wifi_event_handler(void* arg, esp_event_base_t event_base, int32_t event_id, void* event_data) {
    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
        esp_wifi_connect();
    } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        xEventGroupSetBits(s_wifi_event_group, WIFI_CONNECTED_BIT);
    }
}

static esp_err_t _http_event_handler(esp_http_client_event_t *evt) {
    switch (evt->event_id) {
        case HTTP_EVENT_ON_DATA:
            if (HTTP_BUFFER == NULL) {
                HTTP_BUFFER = malloc(evt->data_len + 1);
                HTTP_BUFFER_SIZE = 0;
            } if (HTTP_BUFFER_SIZE < HTTP_BUFFER_SIZE + evt->data_len) {
                HTTP_BUFFER = realloc(HTTP_BUFFER, HTTP_BUFFER_SIZE + evt->data_len + 1);
            }
            memcpy(HTTP_BUFFER + HTTP_BUFFER_SIZE, evt->data, evt->data_len);
            HTTP_BUFFER_SIZE += evt->data_len;
            HTTP_BUFFER[HTTP_BUFFER_SIZE] = '\0';
            break;
        default:
            break;
    }
    return ESP_OK;
}

static char *extract_substring(const char *str, const char *start, const char *end) {
    char *s = strstr(str, start);
    if (s == NULL) return NULL;
    s += strlen(start);
    char *e = strstr(s, end);
    if (e == NULL) return NULL;
    int len = e - s;
    char *sub = malloc(len + 1);
    strncpy(sub, s, len);
    sub[len] = '\0';
    return sub;
}

static int discover_firetv() {
    int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock < 0) {
        ESP_LOGE(TAG, "Unable to create socket: errno %d", errno);
        return -1;
    }
    int opt = 1;
    setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(int));

    struct sockaddr_in local_addr = {
        .sin_family = AF_INET,
        .sin_port = htons(0),
        .sin_addr.s_addr = INADDR_ANY,
    };
    if (bind(sock, (struct sockaddr *)&local_addr, sizeof(local_addr)) < 0) {
        ESP_LOGE(TAG, "Socket unable to bind: errno %d", errno);
        close(sock);
        return -1;
    }

    struct ip_mreq mreq = {
        .imr_multiaddr.s_addr = inet_addr("239.255.255.250"),
        .imr_interface.s_addr = INADDR_ANY,
    };
    if (setsockopt(sock, IPPROTO_IP, IP_ADD_MEMBERSHIP, &mreq, sizeof(mreq)) < 0) {
        ESP_LOGE(TAG, "Failed to join multicast group: errno %d", errno);
        close(sock);
        return -1;
    }

    struct sockaddr_in dest_addr = {
        .sin_family = AF_INET,
        .sin_port = htons(1900),
        .sin_addr.s_addr = inet_addr("239.255.255.250"),
    };

    const char *message = "M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nST: urn:dial-multiscreen-org:service:dial:1\r\nMX: 5\r\nUSER-AGENT: ESP32/1.0\r\n\r\n";

    if (sendto(sock, message, strlen(message), 0, (struct sockaddr *)&dest_addr, sizeof(dest_addr)) < 0) {
        ESP_LOGE(TAG, "Error sending M-SEARCH: errno %d", errno);
        close(sock);
        return -1;
    }

    struct timeval tv = { .tv_sec = 5, .tv_usec = 0 };
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    char rx_buffer[1024];
    while (1) {
        int len = recv(sock, rx_buffer, sizeof(rx_buffer) - 1, 0);
        if (len < 0) {
            if (errno == EAGAIN) break;
            ESP_LOGE(TAG, "recv failed: errno %d", errno);
            break;
        }
        rx_buffer[len] = '\0';

        char *location = strstr(rx_buffer, "LOCATION: ");
        if (location) {
            location += 10;
            char *end = strstr(location, "\r\n");
            if (end) {
                *end = '\0';
                char location_copy[256];
                strcpy(location_copy, location);
                esp_http_client_config_t config = {.url = location_copy, .event_handler = _http_event_handler};
                esp_http_client_t *client = esp_http_client_init(&config);
                if (HTTP_BUFFER) {
                    free(HTTP_BUFFER);
                    HTTP_BUFFER = NULL;
                }
                HTTP_BUFFER_SIZE = 0;
                esp_err_t err = esp_http_client_perform(client);
                if (err == ESP_OK && esp_http_client_get_status_code(client) == 200) {
                    char *buffer = HTTP_BUFFER;
                    if (strstr(buffer, "<manufacturer>Amazon</manufacturer>") && strstr(buffer, "<modelName>AFT")) {
                        char *app_header;
                        if (esp_http_client_get_header(client, "Application-URL", &app_header) == ESP_OK) {
                            strcpy(app_url, app_header);
                            esp_http_client_cleanup(client);
                            close(sock);
                            return 0;
                        }
                    }
                }
                esp_http_client_cleanup(client);
            }
        }
    }
    close(sock);
    return -1;
}

static int get_screen_id(char *screen_id_buf) {
    char get_url[256];
    sprintf(get_url, "%s/YouTube", app_url);
    esp_http_client_config_t config = {.url = get_url, .event_handler = _http_event_handler};
    esp_http_client_t *client = esp_http_client_init(&config);
    if (HTTP_BUFFER) {
        free(HTTP_BUFFER);
        HTTP_BUFFER = NULL;
    }
    HTTP_BUFFER_SIZE = 0;
    esp_err_t err = esp_http_client_perform(client);
    if (err == ESP_OK && esp_http_client_get_status_code(client) == 200) {
        char *buffer = HTTP_BUFFER;
        char *state = extract_substring(buffer, "<state>", "</state>");
        if (state) {
            if (strcmp(state, "stopped") == 0) {
                esp_http_client_set_method(client, HTTP_METHOD_POST);
                esp_http_client_set_header(client, "Content-Length", "0");
                err = esp_http_client_perform(client);
                if (err != ESP_OK || esp_http_client_get_status_code(client) != 201 && esp_http_client_get_status_code(client) != 200) {
                    ESP_LOGE(TAG, "Failed to launch YouTube app");
                    free(state);
                    esp_http_client_cleanup(client);
                    free(HTTP_BUFFER);
                    HTTP_BUFFER = NULL;
                    return -1;
                }
                vTaskDelay(3000 / portTICK_PERIOD_MS); // Wait for app to start
                free(HTTP_BUFFER);
                HTTP_BUFFER = NULL;
                HTTP_BUFFER_SIZE = 0;
                esp_http_client_set_method(client, HTTP_METHOD_GET);
                err = esp_http_client_perform(client);
                if (err != ESP_OK) {
                    free(state);
                    esp_http_client_cleanup(client);
                    free(HTTP_BUFFER);
                    HTTP_BUFFER = NULL;
                    return -1;
                }
            }
            free(state);
            buffer = HTTP_BUFFER;
            char *screen_id = extract_substring(buffer, "<ytr:screenId>", "</ytr:screenId>");
            if (screen_id) {
                strcpy(screen_id_buf, screen_id);
                free(screen_id);
                esp_http_client_cleanup(client);
                free(HTTP_BUFFER);
                HTTP_BUFFER = NULL;
                return 0;
            }
        }
    }
    esp_http_client_cleanup(client);
    free(HTTP_BUFFER);
    HTTP_BUFFER = NULL;
    return -1;
}

static int get_lounge_token(const char *screen_id) {
    char body[256];
    sprintf(body, "{\"screen_ids\":\"%s\"}", screen_id);
    esp_http_client_config_t config = {.url = "https://www.youtube.com/api/lounge/pairing/get_lounge_token_batch", .event_handler = _http_event_handler};
    esp_http_client_t *client = esp_http_client_init(&config);
    esp_http_client_set_method(client, HTTP_METHOD_POST);
    esp_http_client_set_header(client, "Content-Type", "application/json");
    esp_http_client_set_post_field(client, body, strlen(body));
    if (HTTP_BUFFER) {
        free(HTTP_BUFFER);
        HTTP_BUFFER = NULL;
    }
    HTTP_BUFFER_SIZE = 0;
    esp_err_t err = esp_http_client_perform(client);
    if (err == ESP_OK && esp_http_client_get_status_code(client) == 200) {
        char *buffer = HTTP_BUFFER;
        char *token = extract_substring(buffer, "\"loungeToken\":\"", "\"");
        if (token) {
            strcpy(lounge_token, token);
            free(token);
            esp_http_client_cleanup(client);
            free(HTTP_BUFFER);
            HTTP_BUFFER = NULL;
            return 0;
        }
    }
    esp_http_client_cleanup(client);
    free(HTTP_BUFFER);
    HTTP_BUFFER = NULL;
    return -1;
}

static void send_command(const char *sc, const char *extra) {
    char url[512];
    sprintf(url, "https://www.youtube.com/api/lounge/bc/bind?loungeIdToken=%s&VER=8&CVER=1&RID=1337", lounge_token);
    char body[256];
    sprintf(body, "ofs=0&count=1&req0__sc=%s&%s", sc, extra);
    esp_http_client_config_t config = {.url = url, .event_handler = _http_event_handler};
    esp_http_client_t *client = esp_http_client_init(&config);
    esp_http_client_set_method(client, HTTP_METHOD_POST);
    esp_http_client_set_header(client, "Content-Type", "application/x-www-form-urlencoded");
    esp_http_client_set_header(client, "Origin", "https://www.youtube.com");
    esp_http_client_set_post_field(client, body, strlen(body));
    if (HTTP_BUFFER) {
        free(HTTP_BUFFER);
        HTTP_BUFFER = NULL;
    }
    HTTP_BUFFER_SIZE = 0;
    esp_err_t err = esp_http_client_perform(client);
    if (err == ESP_OK && esp_http_client_get_status_code(client) == 200) {
        ESP_LOGI(TAG, "Command '%s' sent successfully", sc);
    } else {
        ESP_LOGE(TAG, "Failed to send command '%s'", sc);
    }
    esp_http_client_cleanup(client);
    free(HTTP_BUFFER);
    HTTP_BUFFER = NULL;
}

static char *get_video_id(const char *link) {
    char *v = strstr(link, "v=");
    if (v) {
        v += 2;
        char *id = malloc(12);
        strncpy(id, v, 11);
        id[11] = '\0';
        return id;
    }
    return NULL;
}

void send_youtube_video(const char *link) {
    char screen_id[64];
    if (get_screen_id(screen_id) == 0) {
        ESP_LOGI(TAG, "Screen ID obtained: %s", screen_id);
        if (get_lounge_token(screen_id) == 0) {
            ESP_LOGI(TAG, "Lounge token obtained: %s", lounge_token);
            char *video_id = get_video_id(link);
            if (video_id) {
                char extra[64];
                sprintf(extra, "req0_videoId=%s", video_id);
                send_command("setPlaylist", extra);
                free(video_id);
            }
        }
    }
}

void pause_playback() {
    send_command("pause", "");
}

void resume_playback() {
    send_command("resume", "");
}

void seek_to(int seconds) {
    char extra[64];
    sprintf(extra, "req0_newCurrentTime=%d", seconds);
    send_command("seekTo", extra);
}

void app_main(void) {
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    s_wifi_event_group = xEventGroupCreate();

    esp_event_handler_instance_t instance_any_id;
    esp_event_handler_instance_t instance_got_ip;
    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL, &instance_any_id));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_event_handler, NULL, &instance_got_ip));

    wifi_config_t wifi_config = {
        .sta = {
            .ssid = WIFI_SSID,
            .password = WIFI_PASS,
        },
    };
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_config));
    ESP_ERROR_CHECK(esp_wifi_start());

    xEventGroupWaitBits(s_wifi_event_group, WIFI_CONNECTED_BIT, pdFALSE, pdTRUE, portMAX_DELAY);

    if (discover_firetv() == 0) {
        ESP_LOGI(TAG, "Fire TV discovered with app_url: %s", app_url);

        // Example usage
        send_youtube_video("https://www.youtube.com/watch?v=dQw4w9WgXcQ");

        vTaskDelay(10000 / portTICK_PERIOD_MS); // Wait 10 seconds
        pause_playback();

        vTaskDelay(5000 / portTICK_PERIOD_MS); // Wait 5 seconds
        resume_playback();

        vTaskDelay(5000 / portTICK_PERIOD_MS);
        seek_to(30); // Seek to 30 seconds
    } else {
        ESP_LOGE(TAG, "No Fire TV device found");
    }
}
#endif