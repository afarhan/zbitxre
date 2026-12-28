// SPDX-License-Identifier: GPL-3.0-or-later
//
// freedv_view.h — FreeDV Reporter's stations on the main screen. See
// freedv_view.c.

#pragma once

#include <gtk/gtk.h>

#include "freedv_stations.h"

// what the view asks of the window it is in
struct freedv_window {
	void (*tune_to)(const struct freedv_station *station);
	void (*go_to)(int hz);
	const char *(*value_of)(const char *control);
	int (*dial_hz)(void);
};

GtkWidget *freedv_view_list_new(const struct freedv_window *window);
GtkWidget *freedv_view_calling_new(void);
void freedv_view_set_scale(double scale);
void freedv_view_say(const char *status, int is_listed);
void freedv_view_radio_changed(void);
