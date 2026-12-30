// SPDX-License-Identifier: GPL-3.0-or-later
//
// calibration_page.h — FREQ CAL: the radio's crystal checked against a known
// carrier, and set. See calibration_page.c.

#pragma once

#include <gtk/gtk.h>

#define CALIBRATION_PAGE "calibration"
#define CALIBRATION_REFERENCES_PAGE "calibration-references"
#define CALIBRATION_ROW "FREQ CAL"
#define CALIBRATION_DO_CONTROL "CAL_DO"
#define CALIBRATION_CRYSTAL_CONTROL "CAL_CRYSTAL"
#define CALIBRATION_STATUS_CONTROL "CAL_STATUS"
#define CALIBRATION_GROUP "CRYSTAL"

// what the page asks of the window it is in
struct calibration_page_owner {
	void (*send)(const char *control, const char *value);
	const char *(*value_of)(const char *control);
	GtkWidget *(*row_new)(const char *name, GtkWidget **value);
	void (*row_add_arrow)(GtkWidget *row);
	void (*row_add)(GtkWidget *list, GtkWidget *row, void (*act)(gpointer data), gpointer data);
	void (*show_page)(const char *page);
	void (*open_list)(const char *page, GtkWidget *list);
	void (*type_a_frequency)(void);
};

void calibration_page_make(GtkWidget *list, GtkWidget *references,
	const struct calibration_page_owner *owner);
void calibration_page_open(void);
void calibration_page_closed(void);
void calibration_page_show(void);
void calibration_page_refused(const char *why);
void calibration_page_typed(const char *text);
