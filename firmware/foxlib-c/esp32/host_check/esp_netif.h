#pragma once
#include "esp_err.h"
esp_err_t esp_netif_init(void); void *esp_netif_create_default_wifi_ap(void); void *esp_netif_create_default_wifi_sta(void);
typedef struct { uint32_t addr; } esp_ip4_addr_t;
typedef struct { esp_ip4_addr_t ip, netmask, gw; } esp_netif_ip_info_t;
typedef struct esp_netif_obj esp_netif_t;
esp_netif_t *esp_netif_get_handle_from_ifkey(const char *); esp_err_t esp_netif_get_ip_info(esp_netif_t *, esp_netif_ip_info_t *);
