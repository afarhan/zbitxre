// SPDX-License-Identifier: GPL-3.0-or-later
//
// cluster_link.h — the connection to a DX cluster. See cluster_link.c.

#pragma once

#define CLUSTER_HOST_ROOM 64
#define CLUSTER_CALLSIGN_ROOM 16
#define CLUSTER_COMMANDS_ROOM 128
#define CLUSTER_LINE_ROOM 256

enum cluster_state {
	CLUSTER_OFF, CLUSTER_CONNECTING, CLUSTER_LOGGING_IN, CLUSTER_ON, CLUSTER_WAITING,
};

typedef void (*cluster_line_fn)(const char *line);
typedef void (*cluster_state_fn)(enum cluster_state state, const char *said);

int cluster_link_start(const char *host, const char *callsign, const char *commands,
	cluster_line_fn take_line, cluster_state_fn take_state);
void cluster_link_stop(void);
int cluster_link_send(const char *text);
enum cluster_state cluster_link_state(void);
void cluster_link_hurry(int times);
