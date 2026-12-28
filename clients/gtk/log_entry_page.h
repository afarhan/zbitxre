// SPDX-License-Identifier: GPL-3.0-or-later
//
// log_entry_page.h — an entry of the logbook, whole, to be read and edited.
// See log_entry_page.c.

#pragma once

#include <gtk/gtk.h>

struct log_entry_page_calls {
	// a line to the radio
	void (*send)(const char *word, const char *rest);
	// something said beside the logbook's title, a refusal in bold
	void (*say)(const char *text, int is_refused);
	// the page is done with, or asks whether to delete the entry
	void (*close)(void);
	void (*ask_to_delete)(void);
};

GtkWidget *log_entry_page_new(const struct log_entry_page_calls *calls);
void log_entry_page_set_sizes(int field_height, int button_height);
void log_entry_page_open(int id);
void log_entry_page_set_editing(int is_on);
int log_entry_page_took(const char *name, const char *value);
void log_entry_page_pressed(void);
int log_entry_page_key(GdkEventKey *event);
