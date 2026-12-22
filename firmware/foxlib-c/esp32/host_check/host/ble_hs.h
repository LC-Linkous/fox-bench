#pragma once
#include <stdint.h>
#define BLE_HS_FOREVER 0x7fffffff
#define BLE_OWN_ADDR_RANDOM 1
#define BLE_GAP_CONN_MODE_NON 0
#define BLE_GAP_DISC_MODE_GEN 2
#define BLE_GAP_EVENT_DISC 7
#define BLE_GAP_EVENT_DISC_COMPLETE 8
typedef struct { uint8_t type; uint8_t val[6]; } ble_addr_t;
struct ble_gap_adv_params { uint8_t conn_mode, disc_mode; uint16_t itvl_min, itvl_max, channel_map; uint8_t filter_policy, high_duty_cycle; };
struct ble_gap_disc_params { uint16_t itvl, window; uint8_t filter_policy, limited, passive, filter_duplicates; };
struct ble_gap_disc_desc { uint8_t event_type, length_data; ble_addr_t addr; int8_t rssi; const uint8_t *data; };
struct ble_gap_event { uint8_t type; union { struct ble_gap_disc_desc disc; struct { int status; uint16_t conn_handle; } connect; struct { int reason; } disconnect; }; };
struct ble_hs_adv_fields { const uint8_t *name; uint8_t name_len; unsigned name_is_complete : 1; };
struct ble_hs_cfg_s { void (*sync_cb)(void); void (*reset_cb)(int); };
extern struct ble_hs_cfg_s ble_hs_cfg;
typedef int ble_gap_event_fn(struct ble_gap_event *, void *);
int ble_hs_id_set_rnd(const uint8_t *); int ble_hs_id_gen_rnd(int, ble_addr_t *);
int ble_gap_adv_set_data(const uint8_t *, int); int ble_gap_adv_rsp_set_data(const uint8_t *, int);
int ble_gap_adv_start(uint8_t, const ble_addr_t *, int32_t, const struct ble_gap_adv_params *, ble_gap_event_fn *, void *);
int ble_gap_adv_stop(void);
int ble_gap_disc(uint8_t, int32_t, const struct ble_gap_disc_params *, ble_gap_event_fn *, void *); int ble_gap_disc_cancel(void);
int ble_hs_adv_parse_fields(struct ble_hs_adv_fields *, const uint8_t *, uint8_t);
#define BLE_GAP_CONN_MODE_UND 2
#define BLE_GAP_EVENT_CONNECT 0
#define BLE_GAP_EVENT_DISCONNECT 1
#define BLE_UUID_TYPE_128 128
#define BLE_GATT_ACCESS_OP_READ_CHR 0
#define BLE_GATT_ACCESS_OP_WRITE_CHR 1
#define BLE_GATT_CHR_F_READ 0x0002
#define BLE_GATT_CHR_F_WRITE_NO_RSP 0x0004
#define BLE_GATT_CHR_F_WRITE 0x0008
#define BLE_GATT_SVC_TYPE_PRIMARY 1
typedef struct { uint8_t type; } ble_uuid_t;
typedef struct { ble_uuid_t u; uint8_t value[16]; } ble_uuid128_t;
struct os_mbuf;
struct ble_gatt_access_ctxt { uint8_t op; struct os_mbuf *om; };
typedef int ble_gatt_access_fn(uint16_t, uint16_t, struct ble_gatt_access_ctxt *, void *);
struct ble_gatt_chr_def { const ble_uuid_t *uuid; ble_gatt_access_fn *access_cb; void *arg; void *descriptors; uint16_t flags; uint8_t min_key_size; uint16_t *val_handle; };
struct ble_gatt_svc_def { uint8_t type; const ble_uuid_t *uuid; const void *includes; const struct ble_gatt_chr_def *characteristics; };
int ble_gatts_count_cfg(const struct ble_gatt_svc_def *); int ble_gatts_add_svcs(const struct ble_gatt_svc_def *);
int ble_hs_mbuf_to_flat(const struct os_mbuf *, void *, uint16_t, uint16_t *);
int ble_gap_terminate(uint16_t, uint8_t);
