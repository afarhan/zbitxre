// SPDX-License-Identifier: GPL-3.0-or-later
//
// freedv_view.c — FreeDV Reporter's stations on the main screen in RADE1 and
// RADE2, and the buttons to the calling frequencies. KK4DAS asked for both on 28
// December 2026: the list at the left as FT8's messages are, a small waterfall
// beside it, and a control that goes to FreeDV's calling frequency on a band.
//
// THE LIST
//
// Over it is how many are on the radio's band, and in all; or, while the station
// is not on the list, why not. A station has two lines:
//
//     W1AW        14.2360
//     hears KK4DAS +5 dB
//
// The second is what it does: "transmits", whom it hears, for as long as it goes
// on saying so and a little after, or else its grid. A station that transmits is
// on red. One that hears the owner is in yellow and stays so for a minute, since
// that is what one wants to know after an over and it is over in a moment. The
// frequency is cyan where the radio is already there.
//
// A tap tunes the radio to the station, which is the window's to do. It is the
// station that was under the finger when it came down; if that place in the list
// had changed just before, too late for anybody to have seen it, the tap is
// let go.
//
// It is made again once a second at the most, and only while it is shown.
//
// THE BUTTONS
//
// One to a band, with the frequency it goes to; freedv_calling.c has them. The one
// the radio is on is lit, and another press goes to the band's next.

#include <math.h>
#include <string.h>

#include "freedv_calling.h"
#include "freedv_view.h"

#define ROWS 250
#define SHOW_EVERY_MS 1000
#define HEARD_SHOWN_US (5 * G_USEC_PER_SEC)
#define HEARS_US_SHOWN_US (60 * G_USEC_PER_SEC)
#define CHANGED_TOO_LATE_US 300000
#define TAP_MOVES_AT_MOST 12
#define TEXT_ROOM 80
#define STYLE_ROOM 1024
#define HZ_PER_MHZ 1000000
#define HZ_PER_KHZ 1000
#define CALLING_ACROSS 2
#define CALLING_MOST 16

// in the plan's pixels, as the window's sizes are
#define CALL_SIZE 10.5
#define DOES_SIZE 9
#define HEAD_SIZE 9
#define TITLE_SIZE 9
#define SIDE_MARGIN 3
#define ROW_MARGIN 2
#define CALLING_HEIGHT 40

struct row {
	GtkWidget *box;
	GtkWidget *lines;
	GtkWidget *callsign;
	GtkWidget *mhz;
	GtkWidget *does;
	struct freedv_station station;
	gint64 changed_us;
};

static struct freedv_window window;
static GtkWidget *view;
static GtkWidget *head;
static GtkWidget *scroller;
static struct row rows[ROWS];
static GtkCssProvider *css;
static int is_listed;
static char status[TEXT_ROOM * 4];

static struct freedv_station pressed;
static int is_press_good;
static double pressed_x;
static double pressed_y;
static double pressed_scroll;

static GtkWidget *calling_box[CALLING_MOST];
static GtkWidget *calling_mhz[CALLING_MOST];

static void set_class(GtkWidget *widget, const char *name, int on) {
	GtkStyleContext *style = gtk_widget_get_style_context(widget);

	if (on)
		gtk_style_context_add_class(style, name);
	else
		gtk_style_context_remove_class(style, name);
}

static void set_text(GtkWidget *label, const char *text) {
	if (strcmp(gtk_label_get_text(GTK_LABEL(label)), text))
		gtk_label_set_text(GTK_LABEL(label), text);
}

static GtkAdjustment *scroll_of_list(void) {
	return gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(scroller));
}

/* the list */

static int hears_us(const struct freedv_station *s) {
	return s->heard_us != 0 && s->heard[0] != 0
		&& !g_ascii_strcasecmp(s->heard, window.value_of("MYCALLSIGN"))
		&& g_get_monotonic_time() - s->heard_us < HEARS_US_SHOWN_US;
}

static void say_what_it_does(const struct freedv_station *s, char *text, int room) {
	const char *whom = s->heard;

	if (whom[0] == 0)
		whom = "a signal";
	if (s->is_transmitting)
		g_strlcpy(text, "transmits", (gsize)room);
	else if (s->heard_us != 0 && (hears_us(s)
			|| g_get_monotonic_time() - s->heard_us < HEARD_SHOWN_US))
		g_snprintf(text, (gulong)room, "hears %s %+d dB", whom, s->snr_db);
	else
		g_strlcpy(text, s->grid, (gsize)room);
}

static void fill_row(struct row *row, const struct freedv_station *s) {
	char text[TEXT_ROOM];

	if (strcmp(row->station.sid, s->sid))
		row->changed_us = g_get_monotonic_time();
	row->station = *s;
	set_text(row->callsign, s->callsign);
	g_snprintf(text, sizeof(text), "%d.%04d", s->hz / HZ_PER_MHZ, s->hz % HZ_PER_MHZ / 100);
	set_text(row->mhz, text);
	say_what_it_does(s, text, sizeof(text));
	set_text(row->does, text);
	set_class(row->box, "transmits", s->is_transmitting);
	set_class(row->does, "hears-us", !s->is_transmitting && hears_us(s));
	set_class(row->mhz, "here", s->hz == window.dial_hz());
	gtk_widget_show(row->box);
}

static void show_list(void) {
	const struct freedv_station *list[ROWS];
	char text[TEXT_ROOM];
	int here = window.dial_hz() / HZ_PER_MHZ;
	int near = 0;
	int count;
	int i;

	count = freedv_stations_list(list, ROWS, window.dial_hz(), window.value_of("MYCALLSIGN"));
	for (i = 0; i < ROWS; i++) {
		if (i < count) {
			fill_row(&rows[i], list[i]);
			near += list[i]->hz / HZ_PER_MHZ == here;
			continue;
		}
		rows[i].station.sid[0] = 0;
		gtk_widget_hide(rows[i].box);
	}
	g_snprintf(text, sizeof(text), "%s: %d   all: %d", window.value_of("BAND"), near, count);
	if (is_listed)
		set_text(head, text);
	else
		set_text(head, status);
}

static gboolean on_time_to_show(gpointer unused) {
	(void)unused;
	if (gtk_widget_get_mapped(view))
		show_list();
	return G_SOURCE_CONTINUE;
}

void freedv_view_say(const char *new_status, int is_on_list) {
	g_strlcpy(status, new_status, sizeof(status));
	is_listed = is_on_list;
	if (view != NULL)
		show_list();
}

static void on_pressed(GtkGestureMultiPress *gesture, gint presses, gdouble x, gdouble y,
		gpointer data) {
	const struct row *row = data;

	(void)gesture;
	(void)presses;
	pressed = row->station;
	is_press_good = g_get_monotonic_time() - row->changed_us > CHANGED_TOO_LATE_US;
	pressed_x = x;
	pressed_y = y;
	pressed_scroll = gtk_adjustment_get_value(scroll_of_list());
}

static void on_released(GtkGestureMultiPress *gesture, gint presses, gdouble x, gdouble y,
		gpointer unused) {
	(void)gesture;
	(void)presses;
	(void)unused;
	if (!is_press_good || fabs(x - pressed_x) > TAP_MOVES_AT_MOST
			|| fabs(y - pressed_y) > TAP_MOVES_AT_MOST
			|| fabs(gtk_adjustment_get_value(scroll_of_list()) - pressed_scroll) > 1)
		return;
	is_press_good = 0;
	window.tune_to(&pressed);
}

static GtkWidget *label_new(const char *style, double xalign) {
	GtkWidget *label = gtk_label_new("");

	set_class(label, style, 1);
	gtk_label_set_xalign(GTK_LABEL(label), (gfloat)xalign);
	return label;
}

static void create_row(struct row *row, GtkWidget *list, int i) {
	GtkWidget *lines = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	GtkWidget *first = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	GtkGesture *gesture;

	row->box = gtk_event_box_new();
	row->callsign = label_new("freedv-call", 0);
	row->mhz = label_new("freedv-mhz", 1);
	row->does = label_new("freedv-does", 0);
	gtk_label_set_ellipsize(GTK_LABEL(row->callsign), PANGO_ELLIPSIZE_END);
	gtk_label_set_ellipsize(GTK_LABEL(row->does), PANGO_ELLIPSIZE_END);
	gtk_box_pack_start(GTK_BOX(first), row->callsign, TRUE, TRUE, 0);
	gtk_box_pack_start(GTK_BOX(first), row->mhz, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(lines), first, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(lines), row->does, FALSE, FALSE, 0);
	gtk_container_add(GTK_CONTAINER(row->box), lines);
	row->lines = lines;
	set_class(row->box, "freedv-row", 1);
	set_class(row->box, "other", i % 2);
	gtk_widget_add_events(row->box, GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK
		| GDK_TOUCH_MASK);
	gesture = gtk_gesture_multi_press_new(row->box);
	g_signal_connect(gesture, "pressed", G_CALLBACK(on_pressed), row);
	g_signal_connect(gesture, "released", G_CALLBACK(on_released), NULL);
	g_object_set_data_full(G_OBJECT(row->box), "tap", gesture, g_object_unref);
	gtk_widget_show_all(lines);
	gtk_widget_set_no_show_all(row->box, TRUE);
	gtk_box_pack_start(GTK_BOX(list), row->box, FALSE, FALSE, 0);
}

GtkWidget *freedv_view_list_new(const struct freedv_window *new_window) {
	GtkWidget *list = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	int i;

	window = *new_window;
	view = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	head = label_new("freedv-head", 0);
	gtk_label_set_ellipsize(GTK_LABEL(head), PANGO_ELLIPSIZE_END);
	scroller = gtk_scrolled_window_new(NULL, NULL);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroller), GTK_POLICY_NEVER,
		GTK_POLICY_AUTOMATIC);
	gtk_scrolled_window_set_overlay_scrolling(GTK_SCROLLED_WINDOW(scroller), FALSE);
	for (i = 0; i < ROWS; i++)
		create_row(&rows[i], list, i);
	gtk_container_add(GTK_CONTAINER(scroller), list);
	gtk_box_pack_start(GTK_BOX(view), head, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(view), scroller, TRUE, TRUE, 0);
	gtk_widget_show_all(view);
	gtk_widget_hide(view);
	gtk_widget_set_no_show_all(view, TRUE);
	g_timeout_add(SHOW_EVERY_MS, on_time_to_show, NULL);
	return view;
}

/* the buttons */

static int is_rade1(void) {
	return !strcmp(window.value_of("MODE"), "RADE1");
}

static gboolean on_calling_pressed(GtkWidget *box, GdkEventButton *event, gpointer band) {
	(void)box;
	// GTK tells a double click as two clicks and then as one thing more
	if (event->type != GDK_BUTTON_PRESS)
		return TRUE;
	window.go_to(freedv_calling_next(GPOINTER_TO_INT(band), window.dial_hz(), is_rade1()));
	return TRUE;
}

static void show_calling(void) {
	char text[TEXT_ROOM];
	int hz;
	int i;

	for (i = 0; i < freedv_calling_bands(); i++) {
		hz = freedv_calling_shown(i, window.dial_hz(), is_rade1());
		g_snprintf(text, sizeof(text), "%d.%03d", hz / HZ_PER_MHZ,
			hz % HZ_PER_MHZ / HZ_PER_KHZ);
		if (hz % HZ_PER_KHZ != 0)
			g_snprintf(text, sizeof(text), "%d.%04d", hz / HZ_PER_MHZ,
				hz % HZ_PER_MHZ / 100);
		set_text(calling_mhz[i], text);
		set_class(calling_box[i], "in-use",
			freedv_calling_is_on(i, window.dial_hz(), is_rade1()));
	}
}

GtkWidget *freedv_view_calling_new(void) {
	GtkWidget *grid = gtk_grid_new();
	GtkWidget *lines;
	GtkWidget *title;
	int i;

	gtk_grid_set_column_homogeneous(GTK_GRID(grid), TRUE);
	for (i = 0; i < freedv_calling_bands(); i++) {
		lines = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
		title = label_new("freedv-title", 0.5);
		gtk_label_set_text(GTK_LABEL(title), freedv_calling_band(i));
		calling_mhz[i] = label_new("freedv-calling", 0.5);
		gtk_box_pack_start(GTK_BOX(lines), title, TRUE, TRUE, 0);
		gtk_box_pack_start(GTK_BOX(lines), calling_mhz[i], TRUE, TRUE, 0);
		calling_box[i] = gtk_event_box_new();
		set_class(calling_box[i], "tile", 1);
		gtk_widget_set_hexpand(calling_box[i], TRUE);
		gtk_container_add(GTK_CONTAINER(calling_box[i]), lines);
		gtk_widget_add_events(calling_box[i], GDK_BUTTON_PRESS_MASK);
		g_signal_connect(calling_box[i], "button-press-event",
			G_CALLBACK(on_calling_pressed), GINT_TO_POINTER(i));
		gtk_grid_attach(GTK_GRID(grid), calling_box[i], i % CALLING_ACROSS,
			i / CALLING_ACROSS, 1, 1);
	}
	gtk_widget_show_all(grid);
	gtk_widget_hide(grid);
	gtk_widget_set_no_show_all(grid, TRUE);
	return grid;
}

// the radio is on another frequency or band, or in another mode
void freedv_view_radio_changed(void) {
	if (view == NULL || calling_box[0] == NULL)
		return;
	show_calling();
	if (gtk_widget_get_mapped(view))
		show_list();
}

void freedv_view_set_scale(double scale) {
	char rules[STYLE_ROOM];
	int i;

	if (css == NULL) {
		css = gtk_css_provider_new();
		gtk_style_context_add_provider_for_screen(gdk_screen_get_default(),
			GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
	}
	g_snprintf(rules, sizeof(rules),
		".freedv-row { background-color: #101820; }"
		".freedv-row.other { background-color: #1C2834; }"
		".freedv-row.transmits { background-color: #802010; }"
		".freedv-call { font-size: %dpx; font-weight: bold; color: #FFFFFF; }"
		".freedv-mhz { font-size: %dpx; color: #FFFFFF; }"
		".freedv-mhz.here { color: #00FFFF; }"
		".freedv-does { font-size: %dpx; color: #90A0B0; }"
		".transmits .freedv-does { color: #FFFFFF; }"
		".freedv-does.hears-us { color: #FFE000; font-weight: bold; }"
		".freedv-head { font-size: %dpx; color: #00FFFF; padding: 0 %dpx; }"
		".freedv-title { font-size: %dpx; color: #00FFFF; }"
		".freedv-calling { font-size: %dpx; font-weight: bold; color: #FFFFFF; }",
		(int)(CALL_SIZE * scale), (int)(CALL_SIZE * scale), (int)(DOES_SIZE * scale), (int)(HEAD_SIZE * scale),
		(int)(SIDE_MARGIN * scale), (int)(TITLE_SIZE * scale), (int)(CALL_SIZE * scale));
	gtk_css_provider_load_from_data(css, rules, -1, NULL);
	for (i = 0; i < ROWS && rows[i].lines != NULL; i++) {
		gtk_widget_set_margin_start(rows[i].lines, (int)(SIDE_MARGIN * scale));
		gtk_widget_set_margin_end(rows[i].lines, (int)(SIDE_MARGIN * scale));
		gtk_widget_set_margin_top(rows[i].lines, (int)(ROW_MARGIN * scale));
		gtk_widget_set_margin_bottom(rows[i].lines, (int)(ROW_MARGIN * scale));
	}
	for (i = 0; i < freedv_calling_bands() && calling_box[i] != NULL; i++)
		gtk_widget_set_size_request(calling_box[i], -1, (int)(CALLING_HEIGHT * scale));
}
