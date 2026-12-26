// SPDX-License-Identifier: GPL-3.0-or-later
//
// recordings_page.h — the contacts recorded, to be heard and deleted. See
// recordings_page.c.

#pragma once

#include <gtk/gtk.h>

#define RECORDINGS_PAGE "recordings"

// what the page asks of the window it is in
struct recordings_page_owner {
	void (*listen_to)(const char *file);
	const char *(*value_of)(const char *control);
	void (*tell_taps)(GtkWidget *widget, GCallback tapped, gpointer data);
	void (*show_status)(const char *text);
	int row_height;
};

void recordings_page_fill(GtkWidget *list, const struct recordings_page_owner *owner);
void recordings_page_opened(void);
