// SPDX-License-Identifier: GPL-3.0-or-later
//
// qrz_page.h — the page the login at QRZ.com is typed on. See qrz_page.c.

#pragma once

#include <gtk/gtk.h>

GtkWidget *qrz_page_new(void (*close)(void), const char *(*own_callsign)(void));
void qrz_page_set_sizes(int field_height, int button_height);
void qrz_page_open(void);
void qrz_page_pressed(void);
int qrz_page_key(GdkEventKey *event);
