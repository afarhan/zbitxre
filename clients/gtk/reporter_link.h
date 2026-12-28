// SPDX-License-Identifier: GPL-3.0-or-later
//
// reporter_link.h — the connection to FreeDV Reporter. See reporter_link.c.

#pragma once

enum reporter_link_state {
	REPORTER_LINK_OFF, REPORTER_LINK_CONNECTING, REPORTER_LINK_ON, REPORTER_LINK_WAITING,
	REPORTER_LINK_REFUSED,
};

typedef void (*reporter_link_fn)(enum reporter_link_state state, const char *said);
typedef void (*reporter_event_fn)(const char *json);

void reporter_link_start(const char *server, const char *who, reporter_link_fn take_state,
	reporter_event_fn take_event);
void reporter_link_stop(void);
int reporter_link_send(const char *event, const char *json);
enum reporter_link_state reporter_link_state(void);
void reporter_link_hurry(int times);
