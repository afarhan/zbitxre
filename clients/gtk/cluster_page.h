// SPDX-License-Identifier: GPL-3.0-or-later
//
// cluster_page.h — the screen the DX cluster and its filters are chosen on.
// See cluster_page.c.

#pragma once

#include <gtk/gtk.h>

#include "cluster_settings.h"

#define CLUSTER_PAGE "dx-cluster"
#define CLUSTER_TEXT_PAGE "dx-cluster-text"
#define CLUSTER_ZONES_PAGE "dx-cluster-zones"

struct cluster_page_owner {
	struct cluster_settings *settings;
	void (*filter_changed)(void);
	void (*link_changed)(void);
	void (*show_page)(const char *name);
	void (*tell_taps)(GtkWidget *widget, GCallback tapped, gpointer data);
	const char *main_page;
	int has_countries;
};

GtkWidget *cluster_page_new(const struct cluster_page_owner *owner);
GtkWidget *cluster_page_text_new(void);
GtkWidget *cluster_page_zones_new(void);
void cluster_page_say(const char *text);
void cluster_page_open(void);
void cluster_page_key(const GdkEventKey *event);
