#pragma once
#include <stddef.h>
#include "esp_err.h"
typedef void *httpd_handle_t;
typedef enum { HTTP_GET = 1, HTTP_POST = 3 } httpd_method_t;
typedef struct httpd_req { size_t content_len; void *user_ctx; } httpd_req_t;
typedef struct { const char *uri; httpd_method_t method; esp_err_t (*handler)(httpd_req_t *); void *user_ctx; } httpd_uri_t;
typedef struct { int server_port, max_open_sockets, max_uri_handlers; int lru_purge_enable; int (*uri_match_fn)(const char *, const char *, size_t); int task_priority, stack_size; } httpd_config_t;
#define HTTPD_DEFAULT_CONFIG() (httpd_config_t){ 80, 7, 8, 0, NULL, 5, 4096 }
int httpd_uri_match_wildcard(const char *, const char *, size_t);
esp_err_t httpd_start(httpd_handle_t *, const httpd_config_t *); esp_err_t httpd_stop(httpd_handle_t);
esp_err_t httpd_register_uri_handler(httpd_handle_t, const httpd_uri_t *);
esp_err_t httpd_resp_set_type(httpd_req_t *, const char *); esp_err_t httpd_resp_set_hdr(httpd_req_t *, const char *, const char *);
esp_err_t httpd_resp_send(httpd_req_t *, const char *, long); int httpd_req_recv(httpd_req_t *, char *, size_t);
