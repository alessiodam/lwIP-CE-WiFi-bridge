#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "esp_wifi_types.h"
#include "wifi_proto.h"

/* Large, bounded control frames carry ML-DSA verification requests. Keep this
 * fallback for standalone firmware builds paired with an older lwIP-CE tree. */
#ifndef LWIP_WIFI_CONTROL_FRAME_MAX
#define LWIP_WIFI_CONTROL_FRAME_MAX 8192
#endif

#define WIFI_SCAN_MAX 20

typedef struct {
    char ssid[LWIP_WIFI_SSID_MAX + 1];
    int8_t rssi;
    uint8_t channel;
    uint8_t security;
} wifi_scan_entry_t;

typedef struct {
    bool connected;
    bool joining;
    uint8_t slot;
    int8_t rssi;
    uint8_t channel;
    uint8_t bssid[6];
    char ssid[LWIP_WIFI_SSID_MAX + 1];
    uint8_t reason;
} wifi_status_t;

#define SERVICE_PASSWORD_LEN 12

typedef struct {
    bool active;
    char ssid[LWIP_WIFI_SSID_MAX + 1];
    char password[SERVICE_PASSWORD_LEN + 1];
    uint8_t ip[4];
} service_info_t;

esp_err_t bridge_init(void);
void bridge_set_wifi(bool up);
void bridge_send(const uint8_t *frame, size_t length);
bool bridge_attached(void);

esp_err_t wifi_init(void);
void wifi_get_status(wifi_status_t *out);
int wifi_scan(wifi_scan_entry_t *out, uint8_t max);
void wifi_join_slot(uint8_t slot);
void wifi_disconnect(void);
void wifi_resume(void);
void wifi_kick(void);

esp_err_t control_init(void);
void control_request(const uint8_t *frame, size_t length);
void control_notify(void);
/* Fills in the reply header for request and sends CTL_HEADER + used bytes. */
void control_reply(const uint8_t *request, uint8_t *reply, uint8_t status, size_t used);

esp_err_t console_init(void);

esp_err_t service_init(void);
esp_err_t service_start(service_info_t *out);
void service_stop(void);
void service_get(service_info_t *out);
void service_capture(const uint8_t *frame, size_t length);

esp_err_t crypto_init(void);
/* Queues a crypto request; false when the frame is not one. */
bool crypto_request(const uint8_t *frame, size_t length);
