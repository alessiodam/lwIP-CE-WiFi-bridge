#include "bridge.h"
#include "profiles.h"

#include <errno.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/ringbuf.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_app_desc.h"
#include "esp_app_format.h"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_ota_ops.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "lwip/sockets.h"

#define TAG "service"
#define CAPTURE_RING (32 * 1024)
#define LOG_RING (8 * 1024)
#define LOG_LINE_MAX 192
#define UPLOAD_CHUNK 2048
#define STATUS_MAX 2048
#define AP_CLIENTS_MAX 2
#define STREAM_IDLE_MS 1000

typedef struct {
    RingbufHandle_t ring;
    const char *type;
    const void *head;
    size_t head_len;
    volatile bool on;
    atomic_uint gen;
    atomic_int tasks;
} stream_t;

typedef struct {
    stream_t *stream;
    httpd_req_t *req;
    unsigned gen;
} job_t;

typedef struct {
    uint32_t magic;
    uint16_t major;
    uint16_t minor;
    int32_t zone;
    uint32_t sigfigs;
    uint32_t snaplen;
    uint32_t linktype;
} pcap_header_t;

typedef struct {
    char *data;
    size_t used;
    size_t size;
} text_t;

extern const char index_html[] asm("_binary_index_html_start");

static const pcap_header_t s_pcap_header = {0xa1b2c3d4, 2, 4, 0, 0, 65535, 1};
static const char s_alphabet[] = "abcdefghijkmnpqrstuvwxyz23456789";

static SemaphoreHandle_t s_lock;
static httpd_handle_t s_server;
static esp_netif_t *s_netif;
static vprintf_like_t s_vprintf;
static service_info_t s_info;
static volatile bool s_running;
static atomic_uint s_dropped;
static stream_t s_capture = {
    .type = "application/vnd.tcpdump.pcap",
    .head = &s_pcap_header,
    .head_len = sizeof s_pcap_header,
};
static stream_t s_logs = {.type = "text/plain; charset=utf-8"};

static int log_vprintf(const char *format, va_list args)
{
    if (s_logs.on) {
        char line[LOG_LINE_MAX];
        va_list copy;
        int length;

        va_copy(copy, args);
        length = vsnprintf(line, sizeof line, format, copy);
        va_end(copy);
        if (length >= (int)sizeof line) {
            length = sizeof line - 1;
        }
        if (length > 0) {
            xRingbufferSend(s_logs.ring, line, (size_t)length, 0);
        }
    }
    return s_vprintf(format, args);
}

void service_capture(const uint8_t *frame, size_t length)
{
    uint32_t *record;
    size_t keep = length;
    int64_t now;

    if (!s_capture.on) {
        return;
    }
    if (((frame[12] << 8) | frame[13]) == CTL_ETHERTYPE && length > CTL_HEADER) {
        keep = CTL_HEADER;
    }
    if (xRingbufferSendAcquire(s_capture.ring, (void **)&record, 16 + keep, 0) != pdTRUE) {
        atomic_fetch_add(&s_dropped, 1);
        return;
    }
    now = esp_timer_get_time();
    record[0] = (uint32_t)(now / 1000000);
    record[1] = (uint32_t)(now % 1000000);
    record[2] = (uint32_t)keep;
    record[3] = (uint32_t)length;
    memcpy(record + 4, frame, keep);
    xRingbufferSendComplete(s_capture.ring, record);
}

static bool client_gone(httpd_req_t *req)
{
    char byte;
    int got = recv(httpd_req_to_sockfd(req), &byte, 1, MSG_PEEK | MSG_DONTWAIT);

    return got == 0 || (got < 0 && errno != EAGAIN && errno != EWOULDBLOCK);
}

static void stream_task(void *arg)
{
    job_t job = *(job_t *)arg;
    stream_t *stream = job.stream;
    bool ok;

    free(arg);
    httpd_resp_set_type(job.req, stream->type);
    httpd_resp_set_hdr(job.req, "Cache-Control", "no-store");
    httpd_resp_set_hdr(job.req, "X-Content-Type-Options", "nosniff");
    ok = stream->head_len == 0 || httpd_resp_send_chunk(job.req, stream->head, stream->head_len) == ESP_OK;
    while (ok && s_running && atomic_load(&stream->gen) == job.gen) {
        size_t size;
        void *item = xRingbufferReceive(stream->ring, &size, pdMS_TO_TICKS(STREAM_IDLE_MS));

        if (item != NULL) {
            ok = httpd_resp_send_chunk(job.req, item, size) == ESP_OK;
            vRingbufferReturnItem(stream->ring, item);
        } else {
            ok = !client_gone(job.req);
        }
    }
    if (atomic_load(&stream->gen) == job.gen) {
        stream->on = false;
    }
    if (ok) {
        httpd_resp_send_chunk(job.req, NULL, 0);
    }
    httpd_req_async_handler_complete(job.req);
    atomic_fetch_sub(&stream->tasks, 1);
    vTaskDelete(NULL);
}

static esp_err_t stream_handler(httpd_req_t *req)
{
    stream_t *stream = req->user_ctx;
    job_t *job = malloc(sizeof *job);

    if (job == NULL || httpd_req_async_handler_begin(req, &job->req) != ESP_OK) {
        free(job);
        return httpd_resp_send_500(req);
    }
    job->stream = stream;
    job->gen = atomic_fetch_add(&stream->gen, 1) + 1;
    atomic_fetch_add(&stream->tasks, 1);
    stream->on = true;
    if (xTaskCreate(stream_task, "service_stream", 4096, job, 4, NULL) != pdPASS) {
        stream->on = false;
        atomic_fetch_sub(&stream->tasks, 1);
        httpd_resp_send_500(job->req);
        httpd_req_async_handler_complete(job->req);
        free(job);
    }
    return ESP_OK;
}

static void put(text_t *text, const char *format, ...)
{
    va_list args;
    int length;

    va_start(args, format);
    length = vsnprintf(text->data + text->used, text->size - text->used, format, args);
    va_end(args);
    if (length > 0) {
        text->used += (size_t)length < text->size - text->used ? (size_t)length : text->size - text->used - 1;
    }
}

static void put_json(text_t *text, const char *value)
{
    put(text, "\"");
    for (const unsigned char *c = (const unsigned char *)value; *c; c++) {
        if (*c == '"' || *c == '\\') {
            put(text, "\\%c", *c);
        } else if (*c < 0x20) {
            put(text, "\\u%04x", *c);
        } else {
            put(text, "%c", *c);
        }
    }
    put(text, "\"");
}

static esp_err_t status_handler(httpd_req_t *req)
{
    text_t text = {.size = STATUS_MAX};
    wifi_status_t wifi;
    profile_view_t view;
    esp_err_t err;

    text.data = malloc(text.size);
    if (text.data == NULL) {
        return httpd_resp_send_500(req);
    }
    wifi_get_status(&wifi);
    put(&text, "{\"version\":");
    put_json(&text, esp_app_get_description()->version);
    put(&text, ",\"uptime\":%lld,\"heap\":%u,\"calculator\":%s,\"dropped\":%u,\"wifi\":{\"state\":\"%s\",\"ssid\":",
        esp_timer_get_time() / 1000000, (unsigned)esp_get_free_heap_size(), bridge_attached() ? "true" : "false",
        atomic_load(&s_dropped), wifi.connected ? "connected" : wifi.joining ? "joining" : "idle");
    put_json(&text, wifi.ssid);
    put(&text, ",\"rssi\":%d,\"channel\":%u,\"reason\":%u},\"profiles\":[", wifi.rssi, wifi.channel, wifi.reason);
    for (uint8_t i = 0; profiles_view(i, &view); i++) {
        put(&text, "%s{\"slot\":%u,\"flags\":%u,\"security\":%u,\"ssid\":", i ? "," : "", view.slot, view.flags,
            view.security);
        put_json(&text, view.ssid);
        put(&text, "}");
    }
    put(&text, "]}");
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    err = httpd_resp_send(req, text.data, (ssize_t)text.used);
    free(text.data);
    return err;
}

static esp_err_t index_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_sendstr(req, index_html);
}

static bool receive(httpd_req_t *req, char *buffer, size_t want)
{
    size_t got = 0;

    while (got < want) {
        int length = httpd_req_recv(req, buffer + got, want - got);

        if (length == HTTPD_SOCK_ERR_TIMEOUT) {
            continue;
        }
        if (length <= 0) {
            return false;
        }
        got += (size_t)length;
    }
    return true;
}

static esp_err_t update_handler(httpd_req_t *req)
{
    static char chunk[UPLOAD_CHUNK];
    const esp_app_desc_t *desc =
        (const esp_app_desc_t *)(chunk + sizeof(esp_image_header_t) + sizeof(esp_image_segment_header_t));
    const esp_partition_t *target = esp_ota_get_next_update_partition(NULL);
    size_t left = req->content_len;
    const char *error = NULL;
    bool first = true;
    esp_ota_handle_t ota;

    if (target == NULL) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Flash this firmware over USB once first");
    }
    if (left < sizeof chunk || left > target->size) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Not a bridge firmware image");
    }
    if (esp_ota_begin(target, OTA_WITH_SEQUENTIAL_WRITES, &ota) != ESP_OK) {
        return httpd_resp_send_500(req);
    }
    ESP_LOGI(TAG, "receiving %u byte update into %s", (unsigned)left, target->label);
    while (left > 0 && error == NULL) {
        size_t want = left < sizeof chunk ? left : sizeof chunk;

        if (!receive(req, chunk, want)) {
            error = "Upload interrupted";
        } else if (first && (desc->magic_word != ESP_APP_DESC_MAGIC_WORD ||
                             strncmp(desc->project_name, esp_app_get_description()->project_name,
                                     sizeof desc->project_name) != 0)) {
            error = "Not a bridge firmware image";
        } else if (esp_ota_write(ota, chunk, want) != ESP_OK) {
            error = "Flash write failed";
        }
        first = false;
        left -= want;
    }
    if (error != NULL) {
        esp_ota_abort(ota);
    } else if (esp_ota_end(ota) != ESP_OK) {
        error = "Image failed verification";
    } else if (esp_ota_set_boot_partition(target) != ESP_OK) {
        error = "Cannot boot the new image";
    }
    if (error != NULL) {
        ESP_LOGW(TAG, "update failed: %s", error);
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, error);
    }
    ESP_LOGI(TAG, "update installed, restarting");
    httpd_resp_sendstr(req, "Update installed, restarting\n");
    vTaskDelay(pdMS_TO_TICKS(500));
    esp_restart();
    return ESP_OK;
}

static esp_err_t start_server(void)
{
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    const httpd_uri_t uris[] = {
        {.uri = "/", .method = HTTP_GET, .handler = index_handler},
        {.uri = "/status", .method = HTTP_GET, .handler = status_handler},
        {.uri = "/capture.pcap", .method = HTTP_GET, .handler = stream_handler, .user_ctx = &s_capture},
        {.uri = "/logs", .method = HTTP_GET, .handler = stream_handler, .user_ctx = &s_logs},
        {.uri = "/update", .method = HTTP_POST, .handler = update_handler},
    };
    esp_err_t err;

    config.stack_size = 6144;
    config.lru_purge_enable = true;
    err = httpd_start(&s_server, &config);
    for (size_t i = 0; err == ESP_OK && i < sizeof uris / sizeof uris[0]; i++) {
        err = httpd_register_uri_handler(s_server, &uris[i]);
    }
    return err;
}

static void stop_server(void)
{
    s_running = false;
    s_capture.on = false;
    s_logs.on = false;
    while (atomic_load(&s_capture.tasks) > 0 || atomic_load(&s_logs.tasks) > 0) {
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    if (s_server != NULL) {
        httpd_stop(s_server);
        s_server = NULL;
    }
}

static esp_err_t bring_up(void)
{
    wifi_config_t config = {0};
    esp_netif_ip_info_t ip;
    uint8_t mac[6];
    esp_err_t err;

    if (s_capture.ring == NULL) {
        s_capture.ring = xRingbufferCreate(CAPTURE_RING, RINGBUF_TYPE_NOSPLIT);
        s_logs.ring = xRingbufferCreate(LOG_RING, RINGBUF_TYPE_NOSPLIT);
        if (s_capture.ring == NULL || s_logs.ring == NULL) {
            return ESP_ERR_NO_MEM;
        }
    }
    if (s_netif == NULL) {
        err = esp_netif_init();
        if (err != ESP_OK) {
            return err;
        }
        s_netif = esp_netif_create_default_wifi_ap();
    }
    err = esp_wifi_set_mode(WIFI_MODE_APSTA);
    if (err != ESP_OK) {
        return err;
    }
    esp_wifi_get_mac(WIFI_IF_AP, mac);
    snprintf(s_info.ssid, sizeof s_info.ssid, "lwip-bridge-%02x%02x", mac[4], mac[5]);
    for (int i = 0; i < SERVICE_PASSWORD_LEN; i++) {
        s_info.password[i] = s_alphabet[esp_random() & 31];
    }
    s_info.password[SERVICE_PASSWORD_LEN] = 0;
    config.ap.ssid_len = (uint8_t)strlen(s_info.ssid);
    memcpy(config.ap.ssid, s_info.ssid, config.ap.ssid_len);
    memcpy(config.ap.password, s_info.password, SERVICE_PASSWORD_LEN);
    config.ap.authmode = WIFI_AUTH_WPA2_PSK;
    config.ap.max_connection = AP_CLIENTS_MAX;
    config.ap.pmf_cfg.capable = true;
    err = esp_wifi_set_config(WIFI_IF_AP, &config);
    memset(&config, 0, sizeof config);
    if (err != ESP_OK) {
        return err;
    }
    s_running = true;
    err = start_server();
    if (err != ESP_OK) {
        return err;
    }
    if (esp_netif_get_ip_info(s_netif, &ip) == ESP_OK) {
        memcpy(s_info.ip, &ip.ip.addr, sizeof s_info.ip);
    }
    s_info.active = true;
    return ESP_OK;
}

esp_err_t service_start(service_info_t *out)
{
    esp_err_t err = ESP_OK;

    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (!s_info.active) {
        err = bring_up();
        if (err == ESP_OK) {
            ESP_LOGI(TAG, "on, SSID %s", s_info.ssid);
        } else {
            ESP_LOGW(TAG, "cannot start: %s", esp_err_to_name(err));
            stop_server();
            esp_wifi_set_mode(WIFI_MODE_STA);
            memset(&s_info, 0, sizeof s_info);
        }
    }
    if (out != NULL) {
        *out = s_info;
    }
    xSemaphoreGive(s_lock);
    return err;
}

void service_stop(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_info.active) {
        stop_server();
        esp_wifi_set_mode(WIFI_MODE_STA);
        memset(&s_info, 0, sizeof s_info);
        ESP_LOGI(TAG, "off");
    }
    xSemaphoreGive(s_lock);
}

void service_get(service_info_t *out)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    *out = s_info;
    xSemaphoreGive(s_lock);
}

esp_err_t service_init(void)
{
    s_lock = xSemaphoreCreateMutex();
    if (s_lock == NULL) {
        return ESP_ERR_NO_MEM;
    }
    s_vprintf = esp_log_set_vprintf(log_vprintf);
    return ESP_OK;
}
