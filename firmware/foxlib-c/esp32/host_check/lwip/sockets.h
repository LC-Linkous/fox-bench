#pragma once
#include <stdint.h>
#include <stddef.h>
#define AF_INET 2
#define SOCK_DGRAM 2
#define IPPROTO_UDP 17
#define INADDR_ANY 0
#define MSG_DONTWAIT 8
#define F_GETFL 3
#define F_SETFL 4
#define O_NONBLOCK 1
typedef uint32_t socklen_t;
struct in_addr { uint32_t s_addr; };
struct sockaddr { uint8_t sa_len, sa_family; char sa_data[14]; };
struct sockaddr_in { uint8_t sin_len, sin_family; uint16_t sin_port; struct in_addr sin_addr; char sin_zero[8]; };
int socket(int, int, int); int bind(int, const struct sockaddr *, socklen_t); int close(int); int fcntl(int, int, ...);
int recvfrom(int, void *, size_t, int, struct sockaddr *, socklen_t *); int sendto(int, const void *, size_t, int, const struct sockaddr *, socklen_t);
uint16_t htons(uint16_t); uint32_t htonl(uint32_t);
