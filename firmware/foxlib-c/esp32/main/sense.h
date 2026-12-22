/* SPDX-License-Identifier: GPL-3.0-or-later
 * sense.h -- the sense section on the ESP32 (netsense.py): the fox that listens (sense.c). */
#ifndef FOXBENCH_SENSE_H
#define FOXBENCH_SENSE_H
#include <stdbool.h>
#include "netcfg.h"
void sense_init(const net_cfg_t *cfg);
/* before a wake: the BLE scan for tags and crowd, the relay's Wi-Fi scan, the honeypot's probe listen on `channel`.
 * Returns NULL to go on the air, or the reason to skip this wake (as fox.skip) */
const char *sense_before_up(int cycle, net_kind_t kind, int channel, const char *const *our_names, int n_names);
void sense_while_up(int cycle, net_kind_t kind, const char *name_on_air);   /* honeypot: who joined the access point */
void sense_after_down(void);
#endif
