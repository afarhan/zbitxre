// SPDX-License-Identifier: GPL-3.0-or-later
//
// cluster_view.c — the DX cluster's spots on the main screen, in the place
// of the list of controls.
//
// Asked for by KK4DAS on 25 December 2026: the DX, who heard it, the
// frequency, the observation and the time, and a mark for a station that is
// in the log. The owner tunes with the knob or the mouse, and has no need of
// the tuning wheel that is otherwise dropped down there.
//
// Over the list are two tabs, CTRL, the controls as they always were, and
// DX, the spots; and beside them the filter in force, or that there is no
// link, and a button that opens the screen they are chosen on,
// cluster_page.c. The tab that was up is up again at the next start.
//
// A SPOT
//
// The place is too narrow for five columns in one line, so a spot has two:
//
//     JA1ABC   14025.0 1432 ✓
//      W4XYZ  CW 599 tnx
//
// It is green with a tick when it is in the log on its band in its mode,
// yellow with an o when it is there on another band or in another mode, and
// white when it is not there. spots.c says how that is told.
//
// The newest is at the top. While the list is scrolled down it stays as it
// is, and how many have come since is said over it, until it is scrolled
// back up. New ones are put in once a second at the most, however fast they
// come, since a skimmer's feed is several a second.
//
// A tap tunes the radio to the spot, which is the window's to do. It is the
// spot that was under the finger when it came down, whatever has come since;
// and if that place in the list had changed just before, too late for
// anybody to have seen it, the tap is let go.
//
// THE LOG
//
// The radio is asked for the log with "log" once, after which it says when
// the log has changed, and then for all of it with "adif"; server.c
// describes both. The logbook's window asks for the same on the same
// connection, and each passes over what the other asked for. A list for
// another search than the last is that window's, and not a change.
//
// WHAT IS CHOSEN IS KEPT
//
// Writing it to the drive took from a hundredth of a second to half a second
// on the owner's radio, and longer while it was starting, and the window
// waited, its RX button too. So it is written apart from the screen, a moment
// after a tap, and once for several taps together.
//
// The link is cluster_link.c's, and what is chosen cluster_settings.c's.

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "cluster_link.h"
#include "cluster_page.h"
#include "cluster_settings.h"
#include "cluster_view.h"
#include "countries.h"
#include "spot_page.h"

#define COUNTRY_FILE "data/cty.dat"
#define SETTINGS_FILE "cluster.ini"
#define ROWS 60
#define SAID_ROOM 400
#define TEXT_ROOM 80
#define STYLE_ROOM 4096
#define SEARCH_ROOM 32
#define SHOW_AFTER_MS 1000
#define SHOW_ANYWAY_EVERY_S 10
#define LOG_ASKED_AFTER_MS 2000
#define TAP_MOVES_AT_MOST 12
#define CHANGED_TOO_LATE_US 300000
#define HZ_PER_KHZ 1000
#define HZ_PER_TENTH 100
#define CALL_LETTERS 8
#define SAVE_AFTER_MS 500
// the strip of the tabs is shared out in fortieths
#define TAB_COLUMNS 9
#define INFO_COLUMNS 16
#define MENU_COLUMNS 6

// in the plan's pixels, as the window's sizes are
#define SPOT_SIZE 10.5
#define COMMENT_SIZE 9
#define TAB_SIZE 10
#define SIDE_MARGIN 3
#define ROW_MARGIN 2
#define TITLE_SIZE 11
#define CHIP_SIZE 10
#define ZONE_SIZE 10
#define TICK_SIZE 16
#define ZONE_HEIGHT 36
#define NAME_WIDTH 56
#define BACK_WIDTH 48
#define BAR_HEIGHT 40

struct row {
	GtkWidget *box;
	GtkWidget *dx;
	GtkWidget *khz;
	GtkWidget *time;
	GtkWidget *mark;
	GtkWidget *de;
	GtkWidget *comment;
	struct spot spot;
	gint64 changed_us;
};

static struct cluster_window window;
static struct cluster_settings settings;
static char *settings_path;

static GtkWidget *control_tab;
static GtkWidget *dx_tab;
static guint save_due;
static GThread *writer;
static int is_writing;
static GtkWidget *info;
static GtkWidget *info_box;
static GtkWidget *menu;
static GtkWidget *view;
static GtkWidget *scroller;
static GtkWidget *remark;
static struct row rows[ROWS];
static int rows_used;
static GtkCssProvider *css;

static guint show_timer;
static guint log_timer;
static char last_search[SEARCH_ROOM];
static int is_log_known;
static char callsign[CLUSTER_CALLSIGN_ROOM];
static char link_said[SAID_ROOM];
static char last_band[TEXT_ROOM];
static char last_mode[TEXT_ROOM];

static struct spot pressed_spot;
static int is_press_good;
static double pressed_x;
static double pressed_y;
static double pressed_scroll;

static void set_class(GtkWidget *widget, const char *name, int is_on) {
	GtkStyleContext *style = gtk_widget_get_style_context(widget);

	if (is_on)
		gtk_style_context_add_class(style, name);
	else
		gtk_style_context_remove_class(style, name);
}

static GtkAdjustment *scroll_of_list(void) {
	return gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(scroller));
}

static int is_scrolled(void) {
	return gtk_adjustment_get_value(scroll_of_list()) > 1;
}

/* what is shown */

static int is_same_spot(const struct spot *a, const struct spot *b) {
	return a->hz == b->hz && a->at_s == b->at_s && !strcmp(a->dx, b->dx)
		&& !strcmp(a->de, b->de);
}

static void fill_row(struct row *row, const struct spot *spot) {
	enum spot_logged logged = spots_log_has(spot);
	char text[TEXT_ROOM];
	time_t at = (time_t)spot->at_s;
	struct tm utc;

	if (!is_same_spot(&row->spot, spot))
		row->changed_us = g_get_monotonic_time();
	row->spot = *spot;
	gtk_label_set_text(GTK_LABEL(row->dx), spot->dx);
	snprintf(text, sizeof(text), "%d.%d", spot->hz / HZ_PER_KHZ,
		spot->hz % HZ_PER_KHZ / HZ_PER_TENTH);
	gtk_label_set_text(GTK_LABEL(row->khz), text);
	gmtime_r(&at, &utc);
	snprintf(text, sizeof(text), "%02d%02d", utc.tm_hour, utc.tm_min);
	gtk_label_set_text(GTK_LABEL(row->time), text);
	gtk_label_set_text(GTK_LABEL(row->de), spot->de);
	gtk_label_set_text(GTK_LABEL(row->comment), spot->comment);
	set_class(row->box, "spot-logged", logged == SPOT_LOGGED_HERE);
	set_class(row->box, "spot-elsewhere", logged == SPOT_LOGGED_ELSEWHERE);
	gtk_label_set_text(GTK_LABEL(row->mark), " ");
	if (logged == SPOT_LOGGED_HERE)
		gtk_label_set_text(GTK_LABEL(row->mark), "\u2713");
	if (logged == SPOT_LOGGED_ELSEWHERE)
		gtk_label_set_text(GTK_LABEL(row->mark), "o");
}

static void show_info(const struct spot_filter *filter, int waiting) {
	char text[TEXT_ROOM];
	enum cluster_state state = cluster_link_state();

	set_class(info, "cluster-lost", state != CLUSTER_ON);
	set_class(info, "cluster-new", state == CLUSTER_ON && waiting > 0);
	if (state == CLUSTER_OFF)
		snprintf(text, sizeof(text), "OFF");
	else if (state != CLUSTER_ON)
		snprintf(text, sizeof(text), "NO LINK");
	else if (waiting > 0)
		snprintf(text, sizeof(text), "\u2191 %d NEW", waiting);
	else
		cluster_settings_say(filter, text, sizeof(text));
	gtk_label_set_text(GTK_LABEL(info), text);
}

static void show_remark(int count) {
	const char *text = link_said;

	if (settings.host[0] == 0)
		text = "No cluster is chosen";
	else if (cluster_link_state() == CLUSTER_ON)
		text = "No spots yet that the filter lets through";
	gtk_label_set_text(GTK_LABEL(remark), text);
	gtk_widget_set_visible(remark, count == 0);
	gtk_widget_set_visible(scroller, count > 0);
}

static void show_spots(void) {
	const struct spot *shown[ROWS];
	struct spot_filter filter;
	int count;
	int waiting;
	int i;

	cluster_settings_filter(&settings, window.value_of("BAND"), window.value_of("MODE"),
		&filter);
	count = spots_shown(&filter, time(NULL), shown, ROWS);
	if (rows_used > 0 && count > 0 && is_scrolled()) {
		for (waiting = 0; waiting < count; waiting++) {
			if (is_same_spot(shown[waiting], &rows[0].spot))
				break;
		}
		show_info(&filter, waiting);
		return;
	}
	for (i = 0; i < count; i++)
		fill_row(&rows[i], shown[i]);
	for (i = 0; i < ROWS; i++)
		gtk_widget_set_visible(rows[i].box, i < count);
	rows_used = count;
	show_info(&filter, 0);
	show_remark(count);
}

static void show_afresh(void) {
	gtk_adjustment_set_value(scroll_of_list(), 0);
	show_spots();
}

static gboolean on_time_to_show(gpointer unused) {
	(void)unused;
	show_timer = 0;
	show_spots();
	return G_SOURCE_REMOVE;
}

static void show_soon(void) {
	if (show_timer == 0)
		show_timer = g_timeout_add(SHOW_AFTER_MS, on_time_to_show, NULL);
}

// spots grow old with nothing coming
static gboolean on_show_anyway(gpointer unused) {
	(void)unused;
	show_soon();
	return G_SOURCE_CONTINUE;
}

static void on_scrolled(GtkAdjustment *scroll, gpointer unused) {
	(void)scroll;
	(void)unused;
	if (!is_scrolled())
		show_soon();
}

/* what is chosen, kept */

static gpointer write_settings(gpointer copy) {
	cluster_settings_save(settings_path, copy);
	g_free(copy);
	g_atomic_int_set(&is_writing, 0);
	return NULL;
}

// g_memdup2() would do for the copy, but is not in the GLib of the Raspberry
// Pi OS before bookworm, where the window then did not build
static gboolean on_save_due(gpointer unused) {
	struct cluster_settings *copy;

	(void)unused;
	if (g_atomic_int_get(&is_writing))
		return G_SOURCE_CONTINUE;
	if (writer != NULL)
		g_thread_join(writer);
	g_atomic_int_set(&is_writing, 1);
	copy = g_new(struct cluster_settings, 1);
	*copy = settings;
	writer = g_thread_new("cluster.ini", write_settings, copy);
	save_due = 0;
	return G_SOURCE_REMOVE;
}

static void save_soon(void) {
	if (save_due == 0)
		save_due = g_timeout_add(SAVE_AFTER_MS, on_save_due, NULL);
}

// the window is closing: what was not yet written is
void cluster_view_end(void) {
	if (writer != NULL)
		g_thread_join(writer);
	writer = NULL;
	if (save_due != 0)
		cluster_settings_save(settings_path, &settings);
	save_due = 0;
}

/* the link */

static void take_cluster_line(const char *line) {
	struct spot spot;

	if (!spot_read(line, time(NULL), &spot)) {
		spot_page_took(line, NULL);
		return;
	}
	spot_page_took(line, &spot);
	if (spots_add(&spot))
		show_soon();
}

static void say_link(void) {
	char text[SAID_ROOM];

	g_strlcpy(text, link_said, sizeof(text));
	if (settings.host[0] == 0)
		g_strlcpy(text, "DX CLUSTER", sizeof(text));
	else if (cluster_link_state() == CLUSTER_ON)
		snprintf(text, sizeof(text), "connected to %.*s", CLUSTER_HOST_ROOM, link_said);
	if (!countries_are_loaded())
		g_strlcat(text, "  (no regions: run setup/fetch_countries.sh)", sizeof(text));
	cluster_page_say(text);
}

static void take_link_state(enum cluster_state state, const char *said) {
	(void)state;
	g_strlcpy(link_said, said, sizeof(link_said));
	say_link();
	show_soon();
}

static void start_link(void) {
	if (settings.host[0] == 0) {
		cluster_link_stop();
		return;
	}
	cluster_link_start(settings.host, callsign, settings.commands, take_cluster_line,
		take_link_state);
}

/* the log */

static gboolean on_time_to_ask(gpointer unused) {
	(void)unused;
	log_timer = 0;
	window.send_line("adif", "");
	return G_SOURCE_REMOVE;
}

static void take_log_list(const char *value) {
	const char *search = value + strcspn(value, " ");
	int is_another_search;

	is_another_search = strncmp(search, last_search, sizeof(last_search) - 1) != 0;
	g_strlcpy(last_search, search, sizeof(last_search));
	if (is_log_known && is_another_search)
		return;
	is_log_known = 1;
	if (log_timer == 0)
		log_timer = g_timeout_add(LOG_ASKED_AFTER_MS, on_time_to_ask, NULL);
}

static void ask_for_log(void) {
	is_log_known = 0;
	window.send_line("log", "");
}

/* what is chosen on the page */

static void on_filter_changed(void) {
	save_soon();
	show_afresh();
}

static void on_link_changed(void) {
	save_soon();
	g_strlcpy(callsign, window.value_of("MYCALLSIGN"), sizeof(callsign));
	start_link();
	if (settings.host[0] != 0)
		ask_for_log();
	show_afresh();
}

GtkWidget *cluster_view_page_new(void) {
	const struct cluster_page_owner owner = {
		&settings, on_filter_changed, on_link_changed, window.show_page, window.tell_taps,
		window.main_page,
		countries_are_loaded(),
	};
	GtkWidget *page = cluster_page_new(&owner);

	say_link();
	return page;
}

GtkWidget *cluster_view_spot_page_new(void) {
	const struct spot_page_owner owner = {
		window.value_of, window.station, window.show_page, CLUSTER_PAGE,
	};

	return spot_page_new(&owner);
}

// a line the radio sent, its first word and the rest
void cluster_view_took(const char *name, const char *value) {
	if (settings.host[0] == 0)
		return;
	if (!strcmp(name, "MYCALLSIGN") && strcmp(value, callsign)) {
		g_strlcpy(callsign, value, sizeof(callsign));
		start_link();
	}
	else if (!strcmp(name, "CONTROL") && !strcmp(value, "END"))
		ask_for_log();
	else if (!strcmp(name, "LOG_LIST"))
		take_log_list(value);
	else if (!strcmp(name, "ADIF_BEGIN"))
		spots_log_begin();
	else if (!strcmp(name, "ADIF"))
		spots_log_take(value);
	else if (!strcmp(name, "ADIF_END")) {
		spots_log_end();
		show_soon();
	}
}

// the radio may be on another band or in another mode, which are the
// filter's when it is MINE
void cluster_view_radio_changed(void) {
	const char *band = window.value_of("BAND");
	const char *mode = window.value_of("MODE");
	int is_other = (settings.is_my_band && strcmp(band, last_band))
		|| (settings.is_my_kind && strcmp(mode, last_mode));

	g_strlcpy(last_band, band, sizeof(last_band));
	g_strlcpy(last_mode, mode, sizeof(last_mode));
	if (is_other && scroller != NULL)
		show_afresh();
}

/* taps */

static void on_pressed(GtkGestureMultiPress *gesture, gint presses, gdouble x, gdouble y,
		gpointer data) {
	const struct row *row = data;

	(void)gesture;
	(void)presses;
	pressed_spot = row->spot;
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
	window.tune_to(&pressed_spot);
}

static void choose_tab(int is_dx) {
	settings.is_shown = is_dx;
	set_class(dx_tab, "in-use", is_dx);
	set_class(control_tab, "in-use", !is_dx);
	gtk_widget_set_visible(view, is_dx);
	gtk_widget_set_visible(info, is_dx);
	gtk_widget_set_visible(gtk_bin_get_child(GTK_BIN(menu)), is_dx);
	window.tab_chosen(is_dx);
	if (is_dx)
		show_afresh();
}

static gboolean on_tab_pressed(GtkWidget *tab, GdkEventButton *event, gpointer unused) {
	int is_dx = tab == dx_tab;

	(void)event;
	(void)unused;
	if (is_dx == settings.is_shown)
		return TRUE;
	choose_tab(is_dx);
	save_soon();
	return TRUE;
}

static gboolean on_info_pressed(GtkWidget *box, GdkEventButton *event, gpointer unused) {
	(void)box;
	(void)event;
	(void)unused;
	show_afresh();
	return TRUE;
}

static gboolean on_menu_pressed(GtkWidget *box, GdkEventButton *event, gpointer unused) {
	(void)box;
	(void)event;
	(void)unused;
	if (settings.is_shown)
		cluster_page_open();
	return TRUE;
}

int cluster_view_is_shown(void) {
	return settings.is_shown;
}

/* how it is made */

static GtkWidget *label_new(const char *text, const char *style, double xalign) {
	GtkWidget *label = gtk_label_new(text);

	set_class(label, style, 1);
	gtk_label_set_xalign(GTK_LABEL(label), xalign);
	return label;
}

static GtkWidget *tab_new(const char *text) {
	GtkWidget *tab = gtk_event_box_new();

	set_class(tab, "tile", 1);
	set_class(tab, "cluster-tab", 1);
	gtk_container_add(GTK_CONTAINER(tab), gtk_label_new(text));
	gtk_widget_add_events(tab, GDK_BUTTON_PRESS_MASK);
	g_signal_connect(tab, "button-press-event", G_CALLBACK(on_tab_pressed), NULL);
	return tab;
}

GtkWidget *cluster_view_tabs_new(const struct cluster_window *its_window) {
	GtkWidget *tabs = gtk_grid_new();

	window = *its_window;
	settings_path = g_build_filename(g_get_user_config_dir(), "zbitx", SETTINGS_FILE, NULL);
	cluster_settings_load(settings_path, &settings);
	if (countries_load(COUNTRY_FILE) < 0)
		printf("%s is not there: spots are not chosen by region\n", COUNTRY_FILE);

	control_tab = tab_new("CTRL");
	dx_tab = tab_new("DX");
	info_box = gtk_event_box_new();
	info = label_new("", "cluster-info", 0.5);
	gtk_label_set_ellipsize(GTK_LABEL(info), PANGO_ELLIPSIZE_END);
	gtk_container_add(GTK_CONTAINER(info_box), info);
	set_class(info_box, "tile", 1);
	gtk_widget_add_events(info_box, GDK_BUTTON_PRESS_MASK);
	g_signal_connect(info_box, "button-press-event", G_CALLBACK(on_info_pressed), NULL);
	menu = gtk_event_box_new();
	gtk_container_add(GTK_CONTAINER(menu), label_new("\u2630", "cluster-info", 0.5));
	set_class(menu, "tile", 1);
	gtk_widget_add_events(menu, GDK_BUTTON_PRESS_MASK);
	g_signal_connect(menu, "button-press-event", G_CALLBACK(on_menu_pressed), NULL);

	gtk_grid_set_column_homogeneous(GTK_GRID(tabs), TRUE);
	gtk_grid_set_row_homogeneous(GTK_GRID(tabs), TRUE);
	gtk_grid_attach(GTK_GRID(tabs), control_tab, 0, 0, TAB_COLUMNS, 1);
	gtk_grid_attach(GTK_GRID(tabs), dx_tab, TAB_COLUMNS, 0, TAB_COLUMNS, 1);
	gtk_grid_attach(GTK_GRID(tabs), info_box, 2 * TAB_COLUMNS, 0, INFO_COLUMNS, 1);
	gtk_grid_attach(GTK_GRID(tabs), menu, 2 * TAB_COLUMNS + INFO_COLUMNS, 0, MENU_COLUMNS, 1);
	return tabs;
}

static void make_row(struct row *row, int is_other) {
	GtkWidget *lines = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	GtkWidget *upper = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	GtkWidget *lower = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	GtkGesture *gesture;

	row->dx = label_new("", "spot", 0);
	row->khz = label_new("", "spot", 1);
	row->time = label_new("", "spot-time", 1);
	row->mark = label_new("", "spot", 0.5);
	row->de = label_new("", "spot-de", 0);
	row->comment = label_new("", "spot-comment", 0);
	gtk_label_set_ellipsize(GTK_LABEL(row->dx), PANGO_ELLIPSIZE_END);
	gtk_label_set_ellipsize(GTK_LABEL(row->comment), PANGO_ELLIPSIZE_END);
	gtk_label_set_width_chars(GTK_LABEL(row->mark), 2);
	gtk_label_set_width_chars(GTK_LABEL(row->de), CALL_LETTERS);
	gtk_box_pack_start(GTK_BOX(upper), row->dx, TRUE, TRUE, 0);
	gtk_box_pack_start(GTK_BOX(upper), row->khz, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(upper), row->time, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(upper), row->mark, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(lower), row->de, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(lower), row->comment, TRUE, TRUE, 0);
	gtk_box_pack_start(GTK_BOX(lines), upper, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(lines), lower, FALSE, FALSE, 0);

	set_class(lines, "spot-lines", 1);
	row->box = gtk_event_box_new();
	set_class(row->box, "spot-row", 1);
	set_class(row->box, "spot-other-row", is_other);
	gtk_container_add(GTK_CONTAINER(row->box), lines);
	gtk_widget_add_events(row->box, GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK
		| GDK_TOUCH_MASK);
	gesture = gtk_gesture_multi_press_new(row->box);
	g_signal_connect(gesture, "pressed", G_CALLBACK(on_pressed), row);
	g_signal_connect(gesture, "released", G_CALLBACK(on_released), NULL);
	g_object_set_data_full(G_OBJECT(row->box), "tap", gesture, g_object_unref);
	gtk_widget_show_all(lines);
}

GtkWidget *cluster_view_list_new(void) {
	GtkWidget *list = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	int i;

	for (i = 0; i < ROWS; i++) {
		make_row(&rows[i], i % 2);
		gtk_box_pack_start(GTK_BOX(list), rows[i].box, FALSE, FALSE, 0);
	}
	gtk_widget_show(list);
	// the finger and the wheel scroll it; a bar would take a sixth of the
	// little width there is
	scroller = gtk_scrolled_window_new(NULL, NULL);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroller), GTK_POLICY_NEVER,
		GTK_POLICY_EXTERNAL);
	gtk_container_add(GTK_CONTAINER(scroller), list);
	g_signal_connect(scroll_of_list(), "value-changed", G_CALLBACK(on_scrolled), NULL);
	remark = label_new("", "cluster-remark", 0.5);
	gtk_label_set_line_wrap(GTK_LABEL(remark), TRUE);
	gtk_label_set_line_wrap_mode(GTK_LABEL(remark), PANGO_WRAP_WORD_CHAR);
	gtk_label_set_justify(GTK_LABEL(remark), GTK_JUSTIFY_CENTER);
	gtk_label_set_max_width_chars(GTK_LABEL(remark), 1);

	view = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	gtk_box_pack_start(GTK_BOX(view), scroller, TRUE, TRUE, 0);
	gtk_box_pack_start(GTK_BOX(view), remark, TRUE, TRUE, 0);
	gtk_widget_set_no_show_all(view, TRUE);
	return view;
}

// the window is made and shown: the tab that was up is put up
void cluster_view_begin(void) {
	choose_tab(settings.is_shown);
	g_timeout_add_seconds(SHOW_ANYWAY_EVERY_S, on_show_anyway, NULL);
}

// the letters go with the size of the window, as the window's own do
void cluster_view_set_scale(double scale) {
	char rules[STYLE_ROOM];

	if (css == NULL) {
		css = gtk_css_provider_new();
		gtk_style_context_add_provider_for_screen(gdk_screen_get_default(),
			GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
	}
	snprintf(rules, sizeof(rules),
		".cluster-tab label { font-size: %dpx; font-weight: bold; color: #FFFFFF; }"
		".cluster-info { font-size: %dpx; font-weight: bold; color: #00FFFF; }"
		".cluster-info.cluster-lost { color: #FF6060; }"
		".cluster-info.cluster-new { color: #FFC000; }"
		".cluster-remark { font-size: %dpx; color: #90A0B0; }"
		".spot-row { background-color: #101820; }"
		".spot-lines { padding: %dpx %dpx; }"
		".spot-row.spot-other-row { background-color: #1C2834; }"
		".spot, .spot-time { font-family: monospace; font-size: %dpx; color: #FFFFFF; }"
		".spot { font-weight: bold; }"
		".spot-time { color: #90A0B0; margin-left: %dpx; }"
		".spot-logged .spot { color: #60E060; }"
		".spot-elsewhere .spot { color: #FFE000; }"
		".spot-de, .spot-comment { font-family: monospace; font-size: %dpx; }"
		".spot-de { color: #00FFFF; margin: 0 %dpx; }"
		".spot-comment { color: #C0C8D0; }"
		".cluster-title { font-size: %dpx; font-weight: bold; color: #FFFFFF; }"
		".cluster-back { min-width: %dpx; min-height: %dpx; }"
		".cluster-chip { font-size: %dpx; font-weight: bold; color: #FFFFFF; }"
		".cluster-chip:disabled { color: #405060; }"
		".cluster-zone-name { font-size: %dpx; color: #FFFFFF; }"
		".cluster-tick { font-size: %dpx; color: #00FFFF; min-height: %dpx;"
		" padding-left: %dpx; padding-right: %dpx; }"
		".cluster-field { font-size: %dpx; font-weight: bold; color: #FFFFFF;"
		" min-height: %dpx; }"
		".cluster-sure { background-color: #A02020; }"
		".cluster-row-name { font-size: %dpx; color: #00FFFF; min-width: %dpx;"
		" padding-left: %dpx; }",
		(int)(TAB_SIZE * scale), (int)(TAB_SIZE * scale), (int)(TAB_SIZE * scale),
		(int)(ROW_MARGIN * scale), (int)(SIDE_MARGIN * scale), (int)(SPOT_SIZE * scale),
		(int)(SIDE_MARGIN * scale), (int)(COMMENT_SIZE * scale), (int)(SIDE_MARGIN * scale),
		(int)(TITLE_SIZE * scale), (int)(BACK_WIDTH * scale), (int)(BAR_HEIGHT * scale),
		(int)(CHIP_SIZE * scale), (int)(ZONE_SIZE * scale), (int)(TICK_SIZE * scale),
		(int)(ZONE_HEIGHT * scale), (int)(SIDE_MARGIN * scale), (int)(SIDE_MARGIN * scale),
		(int)(TITLE_SIZE * scale), (int)(ZONE_HEIGHT * scale),
		(int)(CHIP_SIZE * scale), (int)(NAME_WIDTH * scale),
		(int)(SIDE_MARGIN * scale));
	gtk_css_provider_load_from_data(css, rules, -1, NULL);
}
