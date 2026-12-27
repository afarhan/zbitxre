// SPDX-License-Identifier: GPL-3.0-or-later
//
// cluster_view.h — the DX cluster's spots on the main screen. See
// cluster_view.c.

#pragma once

#include <gtk/gtk.h>

#include "spots.h"

// what the view asks of the window it is in
struct cluster_window {
	void (*send_line)(const char *name, const char *value);
	const char *(*value_of)(const char *control);
	void (*tune_to)(const struct spot *spot);
	void (*tab_chosen)(int is_dx);
	const char *(*station)(void);
	void (*show_page)(const char *name);
	void (*tell_taps)(GtkWidget *widget, GCallback tapped, gpointer data);
	const char *main_page;
};

GtkWidget *cluster_view_tabs_new(const struct cluster_window *window);
GtkWidget *cluster_view_list_new(void);
GtkWidget *cluster_view_page_new(void);
GtkWidget *cluster_view_spot_page_new(void);
void cluster_view_begin(void);
void cluster_view_end(void);
void cluster_view_set_scale(double scale);
int cluster_view_is_shown(void);
void cluster_view_took(const char *name, const char *value);
void cluster_view_radio_changed(void);
