#pragma once
#include <stdint.h>
struct os_mbuf; int os_mbuf_append(struct os_mbuf *, const void *, uint16_t); uint16_t OS_MBUF_PKTLEN(const struct os_mbuf *);
