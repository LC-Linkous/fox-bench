#pragma once
#include <stdint.h>
#include "esp_err.h"
typedef enum { WIFI_MODE_NULL, WIFI_MODE_STA, WIFI_MODE_AP, WIFI_MODE_APSTA } wifi_mode_t;
typedef enum { WIFI_IF_STA, WIFI_IF_AP } wifi_interface_t;
typedef enum { WIFI_AUTH_OPEN, WIFI_AUTH_WPA2_PSK } wifi_auth_mode_t;
typedef enum { WIFI_STORAGE_FLASH, WIFI_STORAGE_RAM } wifi_storage_t;
typedef struct { uint8_t ssid[32]; uint8_t password[64]; uint8_t ssid_len; uint8_t channel; wifi_auth_mode_t authmode; uint8_t ssid_hidden; uint8_t max_connection; } wifi_ap_config_t;
typedef union { wifi_ap_config_t ap; } wifi_config_t;
typedef struct { int dummy; } wifi_init_config_t;
#define WIFI_INIT_CONFIG_DEFAULT() { 0 }
typedef enum { WIFI_SCAN_TYPE_ACTIVE, WIFI_SCAN_TYPE_PASSIVE } wifi_scan_type_t;
typedef struct { struct { uint32_t min, max; } active; uint32_t passive; } wifi_scan_time_t;
typedef struct { uint8_t *ssid; uint8_t *bssid; uint8_t channel; _Bool show_hidden; wifi_scan_type_t scan_type; wifi_scan_time_t scan_time; } wifi_scan_config_t;
typedef struct { uint8_t ssid[33]; int8_t rssi; uint8_t primary; } wifi_ap_record_t;
esp_err_t esp_wifi_init(const wifi_init_config_t *); esp_err_t esp_wifi_set_storage(wifi_storage_t); esp_err_t esp_wifi_set_mode(wifi_mode_t);
esp_err_t esp_wifi_set_config(wifi_interface_t, wifi_config_t *); esp_err_t esp_wifi_start(void); esp_err_t esp_wifi_stop(void);
esp_err_t esp_wifi_set_mac(wifi_interface_t, const uint8_t[6]); esp_err_t esp_wifi_get_mac(wifi_interface_t, uint8_t[6]);
esp_err_t esp_wifi_set_max_tx_power(int8_t); esp_err_t esp_wifi_scan_start(const wifi_scan_config_t *, _Bool); esp_err_t esp_wifi_scan_get_ap_records(uint16_t *, wifi_ap_record_t *);
esp_err_t esp_wifi_scan_stop(void); esp_err_t esp_wifi_clear_ap_list(void);
/* promiscuous mode, the station list, the channel (sense.c) */
typedef enum { WIFI_PKT_MGMT, WIFI_PKT_CTRL, WIFI_PKT_DATA, WIFI_PKT_MISC } wifi_promiscuous_pkt_type_t;
typedef struct { signed rssi : 8; unsigned rate : 5; unsigned : 1; unsigned sig_mode : 2; unsigned : 16; unsigned mcs : 7; unsigned cwb : 1; unsigned : 16; unsigned smoothing : 1; unsigned not_sounding : 1; unsigned : 1; unsigned aggregation : 1; unsigned stbc : 2; unsigned fec_coding : 1; unsigned sgi : 1; signed noise_floor : 8; unsigned ampdu_cnt : 8; unsigned channel : 4; unsigned secondary_channel : 4; unsigned : 8; unsigned timestamp : 32; unsigned : 32; unsigned : 31; unsigned ant : 1; unsigned sig_len : 12; unsigned : 12; unsigned rx_state : 8; } wifi_pkt_rx_ctrl_t;
typedef struct { wifi_pkt_rx_ctrl_t rx_ctrl; uint8_t payload[0]; } wifi_promiscuous_pkt_t;
typedef struct { uint32_t filter_mask; } wifi_promiscuous_filter_t;
#define WIFI_PROMIS_FILTER_MASK_MGMT (1)
typedef void (*wifi_promiscuous_cb_t)(void *buf, wifi_promiscuous_pkt_type_t type);
esp_err_t esp_wifi_set_promiscuous(bool); esp_err_t esp_wifi_set_promiscuous_rx_cb(wifi_promiscuous_cb_t); esp_err_t esp_wifi_set_promiscuous_filter(const wifi_promiscuous_filter_t *);
typedef enum { WIFI_SECOND_CHAN_NONE } wifi_second_chan_t;
esp_err_t esp_wifi_set_channel(uint8_t, wifi_second_chan_t);
typedef struct { uint8_t mac[6]; int8_t rssi; uint32_t flags; } wifi_sta_info_t;
typedef struct { wifi_sta_info_t sta[10]; int num; } wifi_sta_list_t;
esp_err_t esp_wifi_ap_get_sta_list(wifi_sta_list_t *);
