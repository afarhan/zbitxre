// SPDX-License-Identifier: GPL-3.0-or-later
//
// spot_page.h — the screen a spot is sent to the DX cluster from. See
// spot_page.c.

#pragma once

#include <gtk/gtk.h>

#include "spots.h"

#define SPOT_PAGE "dx-spot"

struct spot_page_owner {
	const char *(*value_of)(const char *control);
	// the station being worked, or "" if there is none on this frequency
	const char *(*station)(void);
	void (*show_page)(const char *name);
	const char *back_to;
};

GtkWidget *spot_page_new(const struct spot_page_owner *owner);
void spot_page_open(void);
void spot_page_key(const GdkEventKey *event);
void spot_page_took(const char *line, const struct spot *spot);
