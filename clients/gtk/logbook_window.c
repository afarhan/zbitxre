// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Ashhar Farhan
//
// logbook_window.c — the station's logbook, in a window of its own.
//
// LOG on the main window opens it. It does what the LOG screen of the zbitx
// front panel does, front_panel/screens.cpp, and is laid out as that is:
// the title, the entry being written, and the list.
//
// The radio keeps the logbook; the window asks it for the newest entries, a
// hundred at most, with the request server.c describes, "log", and shows
// what comes back, LOG_LIST and then a LOG to an entry. A line to an entry,
// in the order the panel shows them: the date and the time in UTC, the
// frequency in kHz, the mode, the other station's callsign, what was sent
// what was received and the operator's name, under a line of headings, the
// newest at the top.
// The radio sends the list again whenever the logbook changes, so an entry
// FT8 logs by itself appears while the window is open.
//
// One entry is marked. The knob that works the selected control moves the mark,
// as the panel's knob does, and the list follows. A tap on an entry marks it and
// opens it; a finger that moves scrolls the list and opens nothing. A press of
// the knob opens the marked entry.
//
// An opened entry is a page of its own, log_entry_page.c, in place of all but the
// title: the whole entry, which can be edited there while EDIT, a tick box on the
// title's bar, is ticked. KK4DAS asked for both on 27 December 2026; the author's
// rule had been that an entry is never changed. EDIT is the radio's LOG_EDIT, and
// is not ticked when the radio starts.
//
// A bad entry can be deleted: the page's DELETE asks "Do you want to delete the
// entry?", with the entry under the question, and YES and NO. NO is marked to
// begin with; the knob moves between the two and a press chooses, or either is
// tapped. On YES the radio is asked to delete the entry, by its number in the
// logbook. What is being searched for goes with the request and is kept, so the
// list that comes back is still of that search: the operator may be deleting
// every entry of one callsign. The mark stays where it was. On NO the page is
// there again.
//
// Above the list is the entry being written, as zbitxv2's logger had it:
// CALL, SENT, RECV, EXCH and NR, the radio's controls of those names, which
// logger.c on the radio describes; and three buttons, "?" beside CALL, and
// WIPE and SAVE at the end. The CW macros fill their callsign, reports and
// exchange from these same fields, so, as the author asked on 18 October
// 2026, they stay as they are when the window is closed and opened again,
// and are cleared only by WIPE or by SAVE; and in CW the macros' buttons
// are a row of their own under the fields, to be sent from here, with
// STOP at its end, which stops the macro being sent. In JTTY the row is
// JTTY's macros and STOP, and in FT8 CQ and HALT, as the author asked on
// 25 October 2026. Each field
// is one line high, and shows its name, dim, in place of a value while it
// is empty.
//
// Under them is a second row, as KK4DAS asked, the station's details: GRID,
// STATE, NAME, QTH and COMMENT, the radio's LOG_GRID and the rest. An entry needs
// none of them. The name, the town and the comment are typed on the full
// keyboard, which has small letters, and are kept as typed. LOOKUP, at the row's
// end, asks QRZ.com about the callsign in CALL, qrz.c, and puts what it says in
// those of them that are empty, as qrz_answer.c has it. It is dropped if CALL is
// another by the time it comes, or the entry was saved or wiped.
//
// QRZ, on the title's bar, opens the page the login there is typed on, qrz_page.c.
//
// A tap on a field brings the window's own keyboard up where the list was,
// under the fields, so that it never covers what is typed, and the field is
// typed into there on its row, its edge marked. The radio has no other
// keyboard to count on, and the author asked for one of few keys that comes
// up whenever a text is typed: the digits with the rub-out after the 0, the
// letters in three rows with the space between V and B, and the four marks
// a callsign, a report or an exchange has. What is typed goes to the radio,
// in capitals but for those three, when the keyboard's CLOSE is touched, or another field, any
// of the buttons, or a macro; there is nothing to cancel. A keyboard
// plugged into the radio works too: Enter or Escape takes what is typed.
//
// "?" searches the logbook for the callsign in CALL, or the beginning of
// one; an empty CALL lists every station. The author's rule is that the
// request to the radio always carries what is searched for; it is empty
// when the logbook is first opened. WIPE clears the fields of both rows and lists
// the whole logbook again. SAVE asks the radio to log the entry. The
// author's rule is that it needs at least CALL, SENT and RECV; the radio
// checks, and says what is missing, or that the entry is logged, and what
// it says is shown beside the title, a refusal in bold. The entry is logged
// in the mode and on the frequency the radio is on, at the radio's time.
//
// ADIF, beside CLOSE, takes the whole logbook away as an ADIF file, which
// logging programs, LoTW and QRZ read: every entry, not the hundred the
// list shows. It asks where to save it, in the operator's home folder to
// begin with, named for the station and the day, VU2ESE_2026-10-24.adi;
// asks the radio for it with "adif", which server.c describes; and says
// beside the title how much has come, and then where it was saved.
//
// CLOSE, or Escape, puts the window away, giving the radio what was being
// typed; what was searched for, and the fields, are there when it is opened
// again.
//
// The sizes follow the window's width, as the main window's do, so that it
// is as readable on the sbitx's screen as on a desktop.
//
// This file knows nothing of the socket: zbitx_gui.c gives it the lines the
// radio sends and a function to send one with.

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <gtk/gtk.h>

#include "keyboard.h"
#include "log_entry_page.h"
#include "logbook_window.h"
#include "qrz.h"
#include "qrz_page.h"

#define ENTRIES_MAX 100
#define LINE_ROOM 288
// as much as the radio keeps of a control's value
#define TEXT_ROOM 64
#define SHOWN_ROOM 384
#define CSS_ROOM 3072
#define ENTRY_FIELDS 9
#define CALL_FIELD 0
#define NOT_EDITING (-1)
#define NO_MARK (-1)
// the plan the sizes are in: the front panel's screen, 480 across
#define PLAN_WIDTH 480
#define DEFAULT_WIDTH 800
#define DEFAULT_HEIGHT 480
#define TITLE_SIZE 11
#define VALUE_SIZE 13
#define ENTRY_SIZE 10
#define KEY_SIZE 14
#define WORD_KEY_SIZE 8
#define BAR_HEIGHT 24
#define FIELD_HEIGHT 24
#define ANSWER_HEIGHT 40
#define MACRO_HEIGHT 28
#define BUTTON_WIDTH 44
#define BUTTON_PADDING 4
// the macros' row is a dozen buttons across, in a smaller font than the rest
#define MACRO_SIZE 9
#define MACROS_MAX 12
#define EMPTY_MACRO "-"
#define MACRO_ROOM 16
#define CHOICES_ROOM 256
#define PAGE_LIST "list"
#define PAGE_KEYS "keys"
#define PAGE_FULL_KEYS "full keys"
#define PAGE_ENTRY "entry"
#define PAGE_ASK "ask"
#define PAGE_QRZ "qrz"
#define LIST_WORD "LOG_LIST"
#define ADIF_BEGIN_WORD "ADIF_BEGIN"
#define ADIF_WORD "ADIF"
#define ADIF_END_WORD "ADIF_END"
#define STATION_CONTROL "MYCALLSIGN"
#define ADIF_SHOWN_EVERY 25
#define ENTRY_WORD "LOG"
#define LOGGER_CONTROL "LOGGER"
#define EDIT_CONTROL "LOG_EDIT"
#define DETAIL_BEGINS "LOG_"
#define NAME_SIZE 8
#define ENTRY_FORMAT "%-10s %-5s %6s %-5s %-11s %-12s %-12s %s"

// a field of the entry being written: the radio's control, what it is called on
// the screen, its row, how much of the row it is given, and whether it is typed
// as it is, small letters too
struct field {
	const char *control;
	const char *name;
	int row;
	int share;
	int is_text;
	char value[TEXT_ROOM];
	GtkWidget *box;
	GtkWidget *shown;
};

static struct field fields[] = {
	{ .control = "CALL", .name = "CALL", .row = 0, .share = 4 },
	{ .control = "SENT", .name = "SENT", .row = 0, .share = 2 },
	{ .control = "RECV", .name = "RECV", .row = 0, .share = 2 },
	{ .control = "EXCH", .name = "EXCH", .row = 0, .share = 3 },
	{ .control = "NR", .name = "NR", .row = 0, .share = 2 },
	{ .control = "LOG_GRID", .name = "GRID", .row = 1, .share = 3 },
	{ .control = "LOG_STATE", .name = "STATE", .row = 1, .share = 2 },
	{ .control = "LOG_NAME", .name = "NAME", .row = 1, .share = 4, .is_text = 1 },
	{ .control = "LOG_QTH", .name = "QTH", .row = 1, .share = 3, .is_text = 1 },
	{ .control = "LOG_COMMENT", .name = "COMMENT", .row = 1, .share = 4, .is_text = 1 },
};
#define FIELDS ((int)(sizeof(fields) / sizeof(fields[0])))

static void (*send)(const char *word, const char *rest);
static const char *(*value_of_control)(const char *control);
static GtkWidget *window;
static GtkWidget *title;
static GtkWidget *said;
static GtkWidget *pages;
static GtkWidget *list;
static GtkWidget *list_scroller;
static GtkWidget *asked_entry;
static GtkWidget *macro_row;
static GtkWidget *entry_rows;
static GtkWidget *edit_tick;
static gulong edit_toggled;
static int macro_count;
// the entry that is open, by its number, and its line of the list
static int opened;
static char opened_line[LINE_ROOM];
static char macro_choices[CHOICES_ROOM];
// what a macro's button is sent with, MACRO, JTTY_MACRO or FT8_DO, and STOP,
// CW_DO or JTTY_DO, or NULL where there is no STOP
static const char *macro_word = "MACRO";
static const char *stop_word = "CW_DO";
static GtkWidget *yes_button;
static GtkWidget *no_button;
static GtkCssProvider *css;
static int css_width;
static guint css_idle;

static char lines[ENTRIES_MAX][LINE_ROOM];
static GtkWidget *rows[ENTRIES_MAX];
static int line_count;
static int lines_expected;
static int rows_shown;
static int mark;
static int is_yes_marked;
static char searched_for[TEXT_ROOM];
static int editing = NOT_EDITING;
static char typed[TEXT_ROOM];
// counts the lookups, and the entries saved and wiped, so that an answer that
// comes after is dropped
static int look_up_number;
static char looked_up[TEXT_ROOM];
// QRZ was touched while an entry was open, which is gone back to
static int is_entry_behind;
// the ADIF file as it comes, where it is to go, and how many entries the
// radio said were coming; no file while none is asked for
static GString *adif_file;
static char *adif_path;
static int adif_coming;
static int adif_got;

static void set_class(GtkWidget *widget, const char *name, int on) {
	GtkStyleContext *style = gtk_widget_get_style_context(widget);

	if (on)
		gtk_style_context_add_class(style, name);
	else
		gtk_style_context_remove_class(style, name);
}

static int is_page_shown(const char *name) {
	return !strcmp(gtk_stack_get_visible_child_name(GTK_STACK(pages)), name);
}

// an entry that is open, or asked about, has the window but for the title: the
// entry being written and the macros are put away
static void show_page(const char *name) {
	int is_whole = !strcmp(name, PAGE_ENTRY) || !strcmp(name, PAGE_ASK)
		|| !strcmp(name, PAGE_QRZ);

	gtk_stack_set_visible_child_name(GTK_STACK(pages), name);
	gtk_widget_set_visible(entry_rows, !is_whole);
	gtk_widget_set_visible(macro_row, !is_whole && macro_count > 0);
}

// a size of the plan, as it is on this window
static int px(int planned) {
	int width = css_width;

	if (width <= 0)
		width = DEFAULT_WIDTH;
	return planned * width / PLAN_WIDTH;
}

static void load_style(void) {
	char rules[CSS_ROOM];

	if (css == NULL) {
		css = gtk_css_provider_new();
		gtk_style_context_add_provider_for_screen(gdk_screen_get_default(),
			GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 1);
	}
	snprintf(rules, sizeof(rules),
		".log-window { background-color: #000000; color: #FFFFFF; }"
		".log-title { font-size: %dpx; font-weight: bold; color: #FFFFFF; }"
		".log-said { font-size: %dpx; color: #90A0B0; }"
		".log-said.log-refused { font-family: sans-serif; font-weight: bold;"
		" color: #FFE000; }"
		".log-field { background-color: #101820; box-shadow: inset 0 0 0 1px #405060; }"
		".log-field.log-editing { box-shadow: inset 0 0 0 %dpx #FFC000; }"
		".log-value.log-prompt { font-family: sans-serif; font-weight: normal;"
		" color: #406070; }"
		".log-value { font-family: monospace; font-size: %dpx; font-weight: bold;"
		" color: #FFFFFF; }"
		".log-button { background-image: none; background-color: #101820;"
		" border: 1px solid #405060; border-radius: 0; color: #FFFFFF;"
		" font-size: %dpx; font-weight: bold; text-shadow: none; box-shadow: none;"
		" min-width: 0; min-height: 0; padding: 0 %dpx; }"
		".log-button:active { background-color: #604800; }"
		".log-button:disabled { color: #405060; }"
		".log-name { font-size: %dpx; color: #7090A0; }"
		".log-value.log-heard { color: #7090A0; }"
		".log-tick { font-size: %dpx; font-weight: bold; color: #FFFFFF; }"
		".log-tick check { min-width: %dpx; min-height: %dpx; background-image: none;"
		" background-color: #101820; border: 1px solid #90A0B0; color: #FFC000; }"
		".log-button.log-macro { font-size: %dpx; padding: 0; }"
		".log-button.log-marked { background-color: #604800; }"
		".log-headings { font-family: monospace; font-size: %dpx; font-weight: bold;"
		" color: #00FFFF; background-color: #101820; }"
		".log-entry { font-family: monospace; font-size: %dpx; color: #FFFFFF; }"
		".log-row { background-color: #101820; }"
		".log-row.log-other { background-color: #1C2834; }"
		".log-row.log-marked { background-color: #604800; }"
		".log-question { font-size: %dpx; font-weight: bold; color: #FFFFFF; }"
		".log-key { background-image: none; background-color: #101820;"
		" border: 1px solid #405060; border-radius: 0; color: #FFFFFF;"
		" font-size: %dpx; font-weight: bold; text-shadow: none; box-shadow: none;"
		" min-width: 0; min-height: 0; padding: 0; }"
		".log-key.word-key { font-size: %dpx; }"
		".log-key:active { background-color: #604800; }",
		px(TITLE_SIZE), px(TITLE_SIZE), px(1) + 1, px(VALUE_SIZE),
		px(TITLE_SIZE), px(BUTTON_PADDING), px(NAME_SIZE), px(TITLE_SIZE), px(TITLE_SIZE),
		px(TITLE_SIZE), px(MACRO_SIZE), px(ENTRY_SIZE), px(ENTRY_SIZE),
		px(VALUE_SIZE),
		px(KEY_SIZE), px(WORD_KEY_SIZE));
	gtk_css_provider_load_from_data(css, rules, -1, NULL);
}

static void size_the_fixed_parts(void) {
	int i;

	gtk_widget_set_size_request(title, -1, px(BAR_HEIGHT));
	for (i = 0; i < FIELDS; i++)
		gtk_widget_set_size_request(fields[i].box, -1, px(FIELD_HEIGHT));
	gtk_widget_set_size_request(macro_row, -1, px(MACRO_HEIGHT));
	log_entry_page_set_sizes(px(FIELD_HEIGHT), px(MACRO_HEIGHT));
	qrz_page_set_sizes(px(FIELD_HEIGHT), px(MACRO_HEIGHT));
}

// the sizes are made again, once the window has its new width
static gboolean on_sized_idle(gpointer unused) {
	(void)unused;
	css_idle = 0;
	load_style();
	size_the_fixed_parts();
	return G_SOURCE_REMOVE;
}

static void on_window_sized(GtkWidget *widget, GdkRectangle *allocation, gpointer unused) {
	(void)widget;
	(void)unused;
	if (allocation->width == css_width)
		return;
	css_width = allocation->width;
	if (css_idle == 0)
		css_idle = g_idle_add(on_sized_idle, NULL);
}

/* what the radio says */

static void show_said(const char *text, int is_refused) {
	gtk_label_set_text(GTK_LABEL(said), text);
	set_class(said, "log-refused", is_refused);
}

static void show_title(void) {
	char text[SHOWN_ROOM];

	if (line_count < lines_expected)
		snprintf(text, sizeof(text), "LOGBOOK");
	else if (searched_for[0] != 0)
		snprintf(text, sizeof(text), "LOGBOOK  %d with %s", line_count, searched_for);
	else
		snprintf(text, sizeof(text), "LOGBOOK  %d", line_count);
	gtk_label_set_text(GTK_LABEL(title), text);
}

// each field shows what the radio says it is, but for the one being typed
// into, which shows what is typed
static void show_fields(void) {
	char with_mark[TEXT_ROOM + 2];
	int i;

	for (i = 0; i < FIELDS; i++) {
		set_class(fields[i].box, "log-editing", i == editing);
		if (i == editing) {
			snprintf(with_mark, sizeof(with_mark), "%s_", typed);
			set_class(fields[i].shown, "log-prompt", 0);
			// the end of what is typed is seen
			gtk_label_set_ellipsize(GTK_LABEL(fields[i].shown), PANGO_ELLIPSIZE_START);
			gtk_label_set_text(GTK_LABEL(fields[i].shown), with_mark);
			continue;
		}
		gtk_label_set_ellipsize(GTK_LABEL(fields[i].shown), PANGO_ELLIPSIZE_END);
		set_class(fields[i].shown, "log-prompt", fields[i].value[0] == 0);
		if (fields[i].value[0] == 0)
			gtk_label_set_text(GTK_LABEL(fields[i].shown), fields[i].name);
		else
			gtk_label_set_text(GTK_LABEL(fields[i].shown), fields[i].value);
	}
}

/* the list */

// an entry's line as it is shown: its fields in columns, the first, the
// entry's number in the logbook, left out
static void entry_text(char *shown, int room, const char *line) {
	char copy[LINE_ROOM];
	char *field[ENTRY_FIELDS];
	char *rest = copy;
	int i;

	snprintf(copy, sizeof(copy), "%s", line);
	for (i = 0; i < ENTRY_FIELDS; i++) {
		field[i] = strsep(&rest, "|");
		if (field[i] == NULL)
			field[i] = "";
	}
	snprintf(shown, room, ENTRY_FORMAT, field[1], field[2], field[3], field[4], field[5],
		field[6], field[7], field[8]);
}

// the list is moved, if it must be, to show the marked entry
static gboolean show_the_mark(gpointer unused) {
	GtkAdjustment *scroll = gtk_scrolled_window_get_vadjustment(
		GTK_SCROLLED_WINDOW(list_scroller));
	GtkAllocation where;
	double top = gtk_adjustment_get_value(scroll);
	double page = gtk_adjustment_get_page_size(scroll);

	(void)unused;
	if (mark < 0 || mark >= rows_shown)
		return G_SOURCE_REMOVE;
	gtk_widget_get_allocation(rows[mark], &where);
	if (where.y < top)
		gtk_adjustment_set_value(scroll, where.y);
	else if (where.y + where.height > top + page)
		gtk_adjustment_set_value(scroll, where.y + where.height - page);
	return G_SOURCE_REMOVE;
}

static void mark_at(int which) {
	if (rows_shown == 0) {
		mark = NO_MARK;
		return;
	}
	if (which < 0)
		which = 0;
	if (which >= rows_shown)
		which = rows_shown - 1;
	if (mark >= 0 && mark < rows_shown)
		set_class(rows[mark], "log-marked", 0);
	mark = which;
	set_class(rows[mark], "log-marked", 1);
	g_idle_add(show_the_mark, NULL);
}

static void show_asking(void) {
	set_class(yes_button, "log-marked", is_yes_marked);
	set_class(no_button, "log-marked", !is_yes_marked);
}

// the marked entry is opened. It is kept by its number, since FT8 may log another
// while it is open, and the marked place is then another's
static void open_marked(void) {
	if (mark < 0 || mark >= rows_shown)
		return;
	opened = atoi(lines[mark]);
	snprintf(opened_line, sizeof(opened_line), "%s", lines[mark]);
	show_said("", 0);
	log_entry_page_open(opened);
	show_page(PAGE_ENTRY);
}

static void close_entry(void) {
	show_page(PAGE_LIST);
}

// "Do you want to delete the entry?", for the one that is open, NO marked
static void ask_to_delete(void) {
	char shown[SHOWN_ROOM];

	entry_text(shown, sizeof(shown), opened_line);
	gtk_label_set_text(GTK_LABEL(asked_entry), shown);
	is_yes_marked = 0;
	show_asking();
	show_page(PAGE_ASK);
}

// the radio is asked to delete the entry that was open, by its number, and to
// list again what is being searched for
static void delete_opened(void) {
	char asked[SHOWN_ROOM];

	show_page(PAGE_LIST);
	snprintf(asked, sizeof(asked), "%d %s", opened, searched_for);
	send("logdel", asked);
}

static void on_entry_tapped(GtkGestureMultiPress *gesture, gint presses, gdouble x,
		gdouble y, gpointer which) {
	(void)gesture;
	(void)presses;
	(void)x;
	(void)y;
	mark_at(GPOINTER_TO_INT(which));
	open_marked();
}

// a widget is made to tell a tap: a press and a release in one place, by
// the mouse or a finger. In a list that scrolls, a finger that moves is
// taken by the list for scrolling, and no tap is told
static void tell_taps(GtkWidget *widget, GCallback tapped, gpointer data) {
	GtkGesture *gesture = gtk_gesture_multi_press_new(widget);

	gtk_widget_add_events(widget, GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK
		| GDK_TOUCH_MASK);
	g_signal_connect(gesture, "released", tapped, data);
	g_object_set_data_full(G_OBJECT(widget), "tap", gesture, g_object_unref);
}

static void drop_a_row(GtkWidget *row, gpointer unused) {
	(void)unused;
	gtk_widget_destroy(row);
}

// the list is made again of the lines the radio sent; the mark stays where
// it was, or on the last entry if there are now fewer
static void fill_list(void) {
	char shown[SHOWN_ROOM];
	GtkWidget *label;
	int was_marked = mark;
	int i;

	gtk_container_foreach(GTK_CONTAINER(list), drop_a_row, NULL);
	rows_shown = line_count;
	for (i = 0; i < rows_shown; i++) {
		entry_text(shown, sizeof(shown), lines[i]);
		label = gtk_label_new(shown);
		gtk_label_set_xalign(GTK_LABEL(label), 0);
		gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
		gtk_style_context_add_class(gtk_widget_get_style_context(label), "log-entry");
		rows[i] = gtk_event_box_new();
		gtk_style_context_add_class(gtk_widget_get_style_context(rows[i]), "log-row");
		set_class(rows[i], "log-other", i % 2);
		gtk_container_add(GTK_CONTAINER(rows[i]), label);
		tell_taps(rows[i], G_CALLBACK(on_entry_tapped), GINT_TO_POINTER(i));
		gtk_box_pack_start(GTK_BOX(list), rows[i], FALSE, FALSE, 0);
	}
	gtk_widget_show_all(list);
	mark = NO_MARK;
	if (was_marked < 0)
		was_marked = 0;
	mark_at(was_marked);
	show_title();
}

// LOG_LIST 2 VU2: a list begins, of so many entries
static void take_list_line(const char *value) {
	const char *searched = strchr(value, ' ');

	lines_expected = atoi(value);
	if (lines_expected > ENTRIES_MAX)
		lines_expected = ENTRIES_MAX;
	line_count = 0;
	if (searched == NULL)
		searched = "";
	else
		searched++;
	snprintf(searched_for, sizeof(searched_for), "%s", searched);
	if (lines_expected == 0)
		fill_list();
}

static void take_entry_line(const char *value) {
	if (line_count >= lines_expected)
		return;
	snprintf(lines[line_count], LINE_ROOM, "%s", value);
	line_count++;
	if (line_count == lines_expected)
		fill_list();
}

// EDIT as the radio has it, which is not told that it was ticked
static void show_edit_tick(int is_on) {
	g_signal_handler_block(edit_tick, edit_toggled);
	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(edit_tick), is_on);
	g_signal_handler_unblock(edit_tick, edit_toggled);
	log_entry_page_set_editing(is_on);
}

// the ADIF file's lines, as they come: put together, and saved at the end
static void take_adif_line(const char *name, const char *value) {
	char shown[SHOWN_ROOM];
	GError *error = NULL;

	if (adif_file == NULL)
		return;
	if (!strcmp(name, ADIF_BEGIN_WORD)) {
		adif_coming = atoi(value);
		adif_got = 0;
		g_string_truncate(adif_file, 0);
		return;
	}
	if (!strcmp(name, ADIF_WORD)) {
		g_string_append(adif_file, value);
		g_string_append(adif_file, "\r\n");
		// the first line is the file's header, and every other an entry
		adif_got++;
		if (adif_got % ADIF_SHOWN_EVERY == 0) {
			snprintf(shown, sizeof(shown), "ADIF: %d of %d entries", adif_got - 1,
				adif_coming);
			show_said(shown, 0);
		}
		return;
	}
	if (g_file_set_contents(adif_path, adif_file->str, (gssize)adif_file->len, &error)) {
		snprintf(shown, sizeof(shown), "%d entries saved to %s", atoi(value), adif_path);
		show_said(shown, 0);
	} else {
		snprintf(shown, sizeof(shown), "the logbook could not be saved: %s", error->message);
		show_said(shown, 1);
		g_clear_error(&error);
	}
	g_string_free(adif_file, TRUE);
	adif_file = NULL;
	g_free(adif_path);
	adif_path = NULL;
}

// a line the radio sent, its first word and the rest: the window takes what
// is the logbook's, the entry's fields, and what the radio has to say
void logbook_window_took(const char *name, const char *value) {
	const char *why = value;
	int i;

	if (window == NULL)
		return;
	if (!strcmp(name, LIST_WORD)) {
		take_list_line(value);
		return;
	}
	if (!strcmp(name, ENTRY_WORD)) {
		take_entry_line(value);
		return;
	}
	if (!strcmp(name, ADIF_BEGIN_WORD) || !strcmp(name, ADIF_WORD)
			|| !strcmp(name, ADIF_END_WORD)) {
		take_adif_line(name, value);
		return;
	}
	if (log_entry_page_took(name, value))
		return;
	if (!strcmp(name, EDIT_CONTROL)) {
		show_edit_tick(!strcmp(value, "ON"));
		return;
	}
	if (!strcmp(name, "SAY")) {
		show_said(value, 0);
		return;
	}
	if (!strcmp(name, "WARN")) {
		show_said(value, 1);
		return;
	}
	// ERROR LOGGER CALL is needed to log the entry
	if (!strcmp(name, "ERROR")) {
		if (!strncmp(why, LOGGER_CONTROL " ", strlen(LOGGER_CONTROL " ")))
			why += strlen(LOGGER_CONTROL " ");
		// the details are GRID and the rest on the screen
		if (!strncmp(why, DETAIL_BEGINS, strlen(DETAIL_BEGINS)))
			why += strlen(DETAIL_BEGINS);
		show_said(why, 1);
		return;
	}
	for (i = 0; i < FIELDS; i++) {
		if (strcmp(name, fields[i].control))
			continue;
		snprintf(fields[i].value, TEXT_ROOM, "%s", value);
		show_fields();
	}
}

/* the entry being written */

// the radio is asked for the newest entries with stations whose callsign
// begins as given, which may be what is searched for already
static void ask_for_list(const char *callsign) {
	char asked[TEXT_ROOM];

	snprintf(asked, sizeof(asked), "%s", callsign);
	snprintf(searched_for, sizeof(searched_for), "%s", asked);
	mark = 0;
	send("log", searched_for);
}

// the field being typed into is let go, and the list comes back
static void end_editing(void) {
	editing = NOT_EDITING;
	show_fields();
	if (is_page_shown(PAGE_KEYS) || is_page_shown(PAGE_FULL_KEYS))
		show_page(PAGE_LIST);
}

// what is typed in the field goes to the radio, which is told it even when
// it is nothing, so that a field can be emptied
static void done_editing(void) {
	if (editing == NOT_EDITING)
		return;
	snprintf(fields[editing].value, TEXT_ROOM, "%s", typed);
	send(fields[editing].control, typed);
	end_editing();
}

// the keyboard comes up where the list was, and what is typed goes into
// the field tapped, there on its row; a tap on another field takes what was
// typed in this one first
static void begin_editing(int which) {
	if (which == editing)
		return;
	done_editing();
	editing = which;
	snprintf(typed, sizeof(typed), "%s", fields[which].value);
	show_fields();
	if (fields[which].is_text)
		show_page(PAGE_FULL_KEYS);
	else
		show_page(PAGE_KEYS);
}

static void on_field_tapped(GtkGestureMultiPress *gesture, gint presses, gdouble x,
		gdouble y, gpointer which) {
	(void)gesture;
	(void)presses;
	(void)x;
	(void)y;
	begin_editing(GPOINTER_TO_INT(which));
}

static void type_a_character(char c) {
	size_t length = strlen(typed);

	if (editing == NOT_EDITING || length + 1 >= sizeof(typed))
		return;
	if (!fields[editing].is_text)
		c = (char)toupper((unsigned char)c);
	typed[length] = c;
	typed[length + 1] = 0;
	show_fields();
}

static void rub_out(void) {
	size_t length = strlen(typed);

	if (editing == NOT_EDITING || length == 0)
		return;
	typed[length - 1] = 0;
	show_fields();
}

// a key of the keyboard, keyboard.c, which is the window's one
static void on_key_pressed(char key) {
	if (key == KEYBOARD_RUB_OUT)
		rub_out();
	else if (key == KEYBOARD_CLOSE)
		done_editing();
	else
		type_a_character(key);
}

// STOP, at the end of the macros' row: the macro being sent is stopped,
// and what was waiting dropped, the radio's CW_DO ESC; the author asked
// for it on 18 October 2026, where the sample macros' last, "-", had been
static void on_stop_pressed(GtkButton *button, gpointer unused) {
	(void)button;
	(void)unused;
	send(stop_word, "ESC");
}

// a macro is sent with what is typed given to the radio first, so that the
// callsign just typed is the one it sends
static void on_macro_pressed(GtkButton *button, gpointer unused) {
	(void)unused;
	done_editing();
	send(macro_word, gtk_button_get_label(button));
}

// "?": the logbook is searched for the callsign in CALL, as it is typed if
// it is being typed
static void on_find_pressed(GtkButton *button, gpointer unused) {
	(void)button;
	(void)unused;
	done_editing();
	ask_for_list(fields[CALL_FIELD].value);
}

static struct field *field_named(const char *name) {
	int i;

	for (i = 0; i < FIELDS; i++) {
		if (!strcmp(fields[i].name, name))
			return &fields[i];
	}
	return NULL;
}

// the grid typed, or the one FT8 heard, or empty
static const char *grid_known(void) {
	const char *grid = field_named("GRID")->value;

	if (grid[0] == 0 && qrz_is_grid(field_named("EXCH")->value))
		grid = field_named("EXCH")->value;
	return grid;
}

// what QRZ said of CALL goes into the details that are empty, and to the radio,
// but not into one that is being typed
static void on_looked_up(enum qrz_result result, const struct qrz_answer *answer,
		const char *why, void *number) {
	struct qrz_details details;
	const char *value;
	int is_all;
	int filled = 0;
	int i;

	if (GPOINTER_TO_INT(number) != look_up_number
			|| strcmp(looked_up, fields[CALL_FIELD].value) != 0)
		return;
	if (result != QRZ_FOUND) {
		show_said(why, 1);
		return;
	}
	is_all = qrz_answer_details(answer, looked_up, grid_known(), &details);
	for (i = 0; i < FIELDS; i++) {
		value = qrz_detail_named(&details, fields[i].name);
		if (value[0] == 0 || fields[i].value[0] != 0 || i == editing)
			continue;
		snprintf(fields[i].value, TEXT_ROOM, "%s", value);
		send(fields[i].control, value);
		filled++;
	}
	show_fields();
	if (filled == 0)
		show_said("QRZ has nothing to add", 0);
	else if (!is_all)
		show_said("only the name: the station may be away from home", 0);
	else
		show_said("filled in from QRZ", 0);
}

static void on_look_up_pressed(GtkButton *button, gpointer unused) {
	char home[QRZ_CALL_ROOM];

	(void)button;
	(void)unused;
	done_editing();
	snprintf(looked_up, sizeof(looked_up), "%s", fields[CALL_FIELD].value);
	if (!qrz_home_call(looked_up, home, sizeof(home))) {
		show_said("LOOKUP needs a callsign in CALL", 1);
		return;
	}
	look_up_number++;
	show_said("asking QRZ", 0);
	qrz_look_up(home, on_looked_up, GINT_TO_POINTER(look_up_number));
}

static void close_qrz(void) {
	if (is_entry_behind)
		show_page(PAGE_ENTRY);
	else
		show_page(PAGE_LIST);
}

static const char *own_callsign(void) {
	return value_of_control(STATION_CONTROL);
}

static void on_qrz_pressed(GtkButton *button, gpointer unused) {
	(void)button;
	(void)unused;
	if (is_page_shown(PAGE_QRZ))
		return;
	done_editing();
	is_entry_behind = is_page_shown(PAGE_ENTRY) || is_page_shown(PAGE_ASK);
	show_said("", 0);
	qrz_page_open();
	show_page(PAGE_QRZ);
}

// the fields are cleared, here and on the radio, and the whole logbook
// is listed again
static void on_wipe_pressed(GtkButton *button, gpointer unused) {
	int i;

	(void)button;
	(void)unused;
	look_up_number++;
	end_editing();
	for (i = 0; i < FIELDS; i++)
		fields[i].value[0] = 0;
	show_fields();
	show_said("", 0);
	send(LOGGER_CONTROL, "WIPE");
	ask_for_list("");
}

// the radio is asked to log the entry; it says what is missing, or that it
// is logged, and then the whole logbook is listed, the new entry at its top
static void on_save_pressed(GtkButton *button, gpointer unused) {
	(void)button;
	(void)unused;
	done_editing();
	look_up_number++;
	show_said("", 0);
	send(LOGGER_CONTROL, "SAVE");
	ask_for_list("");
}

static void on_yes_pressed(GtkButton *button, gpointer unused) {
	(void)button;
	(void)unused;
	delete_opened();
}

static void on_no_pressed(GtkButton *button, gpointer unused) {
	(void)button;
	(void)unused;
	show_page(PAGE_ENTRY);
}

// where the ADIF file is to go is asked, and then the radio for it
static void on_adif_pressed(GtkButton *button, gpointer unused) {
	GtkWidget *chooser;
	GDateTime *now;
	gchar *day;
	char name[SHOWN_ROOM];
	const char *station = value_of_control(STATION_CONTROL);

	(void)button;
	(void)unused;
	done_editing();
	if (adif_file != NULL)
		return;
	now = g_date_time_new_now_utc();
	day = g_date_time_format(now, "%Y-%m-%d");
	snprintf(name, sizeof(name), "%s_%s.adi", station[0] != 0 ? station : "zbitx", day);
	g_free(day);
	g_date_time_unref(now);
	chooser = gtk_file_chooser_dialog_new("Save the logbook as ADIF", GTK_WINDOW(window),
		GTK_FILE_CHOOSER_ACTION_SAVE, "_Cancel", GTK_RESPONSE_CANCEL,
		"_Save", GTK_RESPONSE_ACCEPT, NULL);
	gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(chooser), TRUE);
	gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(chooser), g_get_home_dir());
	gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(chooser), name);
	if (gtk_dialog_run(GTK_DIALOG(chooser)) == GTK_RESPONSE_ACCEPT) {
		adif_path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(chooser));
		adif_file = g_string_new(NULL);
		adif_coming = 0;
		show_said("asking the radio for the logbook", 0);
		send("adif", "");
	}
	gtk_widget_destroy(chooser);
}

static void on_edit_toggled(GtkToggleButton *tick, gpointer unused) {
	const char *value = "OFF";

	(void)unused;
	if (gtk_toggle_button_get_active(tick))
		value = "ON";
	send(EDIT_CONTROL, value);
	show_said("", 0);
	log_entry_page_set_editing(!strcmp(value, "ON"));
}

static void on_close_pressed(GtkButton *button, gpointer unused) {
	(void)button;
	(void)unused;
	done_editing();
	gtk_widget_hide(window);
}

/* the knob, and a keyboard plugged in */

// the knob that works the selected control: the mark moves, or, while the
// question is asked, goes between YES and NO
void logbook_window_turned(int notches) {
	if (!logbook_window_is_open() || notches == 0)
		return;
	if (is_page_shown(PAGE_ASK)) {
		is_yes_marked = !is_yes_marked;
		show_asking();
		return;
	}
	if (is_page_shown(PAGE_LIST))
		mark_at(mark + notches);
}

// a press of that knob: the marked entry is opened, the answer marked is given,
// or what is typed is taken
void logbook_window_pressed(void) {
	if (!logbook_window_is_open())
		return;
	if (is_page_shown(PAGE_KEYS) || is_page_shown(PAGE_FULL_KEYS))
		done_editing();
	else if (is_page_shown(PAGE_ENTRY))
		log_entry_page_pressed();
	else if (is_page_shown(PAGE_QRZ))
		qrz_page_pressed();
	else if (!is_page_shown(PAGE_ASK))
		open_marked();
	else if (is_yes_marked)
		delete_opened();
	else
		show_page(PAGE_ENTRY);
}

static gboolean on_key(GtkWidget *widget, GdkEventKey *event, gpointer unused) {
	guint32 character = gdk_keyval_to_unicode(event->keyval);
	int is_enter = event->keyval == GDK_KEY_Return || event->keyval == GDK_KEY_KP_Enter;

	(void)widget;
	(void)unused;
	if (is_page_shown(PAGE_ENTRY))
		return log_entry_page_key(event);
	if (is_page_shown(PAGE_QRZ))
		return qrz_page_key(event);
	if (editing != NOT_EDITING) {
		if (is_enter || event->keyval == GDK_KEY_Escape)
			done_editing();
		else if (event->keyval == GDK_KEY_BackSpace)
			rub_out();
		else if (character >= ' ' && character <= '~')
			type_a_character((char)character);
		return TRUE;
	}
	if (event->keyval == GDK_KEY_Escape && is_page_shown(PAGE_ASK))
		show_page(PAGE_ENTRY);
	else if (event->keyval == GDK_KEY_Escape)
		gtk_widget_hide(window);
	else if (event->keyval == GDK_KEY_Up)
		logbook_window_turned(-1);
	else if (event->keyval == GDK_KEY_Down)
		logbook_window_turned(1);
	else if (is_enter)
		logbook_window_pressed();
	else
		return FALSE;
	return TRUE;
}

/* making the window */

static GtkWidget *button_new(const char *text, const char *class, GCallback pressed,
		gpointer data) {
	GtkWidget *button = gtk_button_new_with_label(text);

	gtk_style_context_add_class(gtk_widget_get_style_context(button), class);
	gtk_widget_set_can_focus(button, FALSE);
	g_signal_connect(button, "clicked", pressed, data);
	return button;
}

static GtkWidget *label_new(const char *text, const char *class) {
	GtkWidget *label = gtk_label_new(text);

	gtk_style_context_add_class(gtk_widget_get_style_context(label), class);
	return label;
}

// the title, what the radio says, and EDIT, QRZ, ADIF and CLOSE
static GtkWidget *create_bar(void) {
	GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, px(4));

	title = label_new("LOGBOOK", "log-title");
	said = label_new("", "log-said");
	gtk_label_set_xalign(GTK_LABEL(said), 0);
	gtk_label_set_ellipsize(GTK_LABEL(said), PANGO_ELLIPSIZE_END);
	gtk_box_pack_start(GTK_BOX(bar), title, FALSE, FALSE, px(4));
	gtk_box_pack_start(GTK_BOX(bar), said, TRUE, TRUE, px(4));
	gtk_box_pack_end(GTK_BOX(bar), button_new("CLOSE", "log-button",
		G_CALLBACK(on_close_pressed), NULL), FALSE, FALSE, 0);
	gtk_box_pack_end(GTK_BOX(bar), button_new("ADIF", "log-button",
		G_CALLBACK(on_adif_pressed), NULL), FALSE, FALSE, 0);
	gtk_box_pack_end(GTK_BOX(bar), button_new("QRZ", "log-button",
		G_CALLBACK(on_qrz_pressed), NULL), FALSE, FALSE, 0);
	edit_tick = gtk_check_button_new_with_label("EDIT");
	set_class(edit_tick, "log-tick", 1);
	gtk_widget_set_can_focus(edit_tick, FALSE);
	edit_toggled = g_signal_connect(edit_tick, "toggled", G_CALLBACK(on_edit_toggled), NULL);
	gtk_box_pack_end(GTK_BOX(bar), edit_tick, FALSE, FALSE, px(4));
	return bar;
}

// the entry being written: the fields, "?" after CALL, and WIPE and SAVE at the
// end of the first row; the station's details on the second, and LOOKUP
static GtkWidget *create_fields(void) {
	GtkWidget *row = gtk_grid_new();
	int column = 0;
	int details_column = 0;
	int i;

	gtk_grid_set_column_homogeneous(GTK_GRID(row), TRUE);
	for (i = 0; i < FIELDS; i++) {
		fields[i].shown = label_new("", "log-value");
		fields[i].box = gtk_event_box_new();
		gtk_style_context_add_class(gtk_widget_get_style_context(fields[i].box),
			"log-field");
		gtk_container_add(GTK_CONTAINER(fields[i].box), fields[i].shown);
		tell_taps(fields[i].box, G_CALLBACK(on_field_tapped), GINT_TO_POINTER(i));
		if (fields[i].row > 0) {
			gtk_grid_attach(GTK_GRID(row), fields[i].box, details_column, fields[i].row,
				fields[i].share, 1);
			details_column += fields[i].share;
			continue;
		}
		gtk_grid_attach(GTK_GRID(row), fields[i].box, column, 0, fields[i].share, 1);
		column += fields[i].share;
		if (i != CALL_FIELD)
			continue;
		gtk_grid_attach(GTK_GRID(row), button_new("?", "log-button",
			G_CALLBACK(on_find_pressed), NULL), column, 0, 1, 1);
		column++;
	}
	gtk_grid_attach(GTK_GRID(row), button_new("WIPE", "log-button",
		G_CALLBACK(on_wipe_pressed), NULL), column, 0, 2, 1);
	column += 2;
	gtk_grid_attach(GTK_GRID(row), button_new("SAVE", "log-button",
		G_CALLBACK(on_save_pressed), NULL), column, 0, 2, 1);
	gtk_grid_attach(GTK_GRID(row), button_new("LOOKUP", "log-button",
		G_CALLBACK(on_look_up_pressed), NULL), details_column, 1, 2, 1);
	return row;
}

// the headings, and under them the entries, which scroll
static GtkWidget *create_list_page(void) {
	GtkWidget *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	GtkWidget *headings;
	char shown[SHOWN_ROOM];

	snprintf(shown, sizeof(shown), ENTRY_FORMAT, "Date", "UTC", "kHz", "Mode", "Callsign",
		"Sent", "Rcvd", "Name");
	headings = label_new(shown, "log-headings");
	gtk_label_set_xalign(GTK_LABEL(headings), 0);
	gtk_label_set_ellipsize(GTK_LABEL(headings), PANGO_ELLIPSIZE_END);
	gtk_box_pack_start(GTK_BOX(page), headings, FALSE, FALSE, 0);

	list = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	list_scroller = gtk_scrolled_window_new(NULL, NULL);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(list_scroller), GTK_POLICY_NEVER,
		GTK_POLICY_ALWAYS);
	gtk_scrolled_window_set_overlay_scrolling(GTK_SCROLLED_WINDOW(list_scroller), FALSE);
	gtk_container_add(GTK_CONTAINER(list_scroller), list);
	gtk_box_pack_start(GTK_BOX(page), list_scroller, TRUE, TRUE, 0);
	return page;
}


// a button of the macros' row, whose label may be cut short with "...", so
// that a dozen of them never make the window wider than the screen
static void macro_button_add(const char *label, GCallback pressed) {
	GtkWidget *button = button_new(label, "log-button", pressed, NULL);

	gtk_style_context_add_class(gtk_widget_get_style_context(button), "log-macro");
	gtk_label_set_ellipsize(GTK_LABEL(gtk_bin_get_child(GTK_BIN(button))),
		PANGO_ELLIPSIZE_END);
	gtk_box_pack_start(GTK_BOX(macro_row), button, TRUE, TRUE, 0);
}

static void drop_a_macro(GtkWidget *button, gpointer unused) {
	(void)unused;
	gtk_widget_destroy(button);
}

// the macros' buttons, in CW: made again when the radio's macros change,
// and the row put away in the other modes, where a macro is refused
void logbook_window_set_macros(const char *choices, const char *macro, const char *stop) {
	char copy[CHOICES_ROOM];
	char *saved = NULL;
	char *one;
	int count = 0;

	if (window == NULL || (!strcmp(choices, macro_choices) && macro == macro_word
			&& stop == stop_word))
		return;
	macro_word = macro;
	stop_word = stop;
	snprintf(macro_choices, sizeof(macro_choices), "%s", choices);
	gtk_container_foreach(GTK_CONTAINER(macro_row), drop_a_macro, NULL);
	snprintf(copy, sizeof(copy), "%s", choices);
	for (one = strtok_r(copy, "/", &saved); one != NULL && count < MACROS_MAX;
			one = strtok_r(NULL, "/", &saved)) {
		// a macro labelled "-" is a place left empty in the macros' file
		if (!strcmp(one, EMPTY_MACRO))
			continue;
		macro_button_add(one, G_CALLBACK(on_macro_pressed));
		count++;
	}
	if (count > 0 && stop_word != NULL)
		macro_button_add("STOP", G_CALLBACK(on_stop_pressed));
	macro_count = count;
	gtk_widget_show_all(macro_row);
	show_page(gtk_stack_get_visible_child_name(GTK_STACK(pages)));
}

// the question, the entry it is asked about, and YES and NO
static GtkWidget *create_ask_page(void) {
	GtkWidget *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, px(8));
	GtkWidget *answers = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, px(16));

	asked_entry = label_new("", "log-entry");
	gtk_label_set_ellipsize(GTK_LABEL(asked_entry), PANGO_ELLIPSIZE_END);
	yes_button = button_new("YES", "log-button", G_CALLBACK(on_yes_pressed), NULL);
	no_button = button_new("NO", "log-button", G_CALLBACK(on_no_pressed), NULL);
	gtk_widget_set_size_request(yes_button, px(2 * BUTTON_WIDTH), px(ANSWER_HEIGHT));
	gtk_widget_set_size_request(no_button, px(2 * BUTTON_WIDTH), px(ANSWER_HEIGHT));
	gtk_box_pack_start(GTK_BOX(answers), yes_button, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(answers), no_button, FALSE, FALSE, 0);
	gtk_widget_set_halign(answers, GTK_ALIGN_CENTER);
	gtk_box_pack_start(GTK_BOX(page), label_new("Do you want to delete the entry?",
		"log-question"), FALSE, FALSE, px(16));
	gtk_box_pack_start(GTK_BOX(page), asked_entry, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(page), answers, FALSE, FALSE, px(8));
	return page;
}

static void create_window(GtkWindow *main_window) {
	struct log_entry_page_calls calls = {
		.send = send, .say = show_said, .close = close_entry, .ask_to_delete = ask_to_delete,
	};
	GtkWidget *all = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	int width = DEFAULT_WIDTH;
	int height = DEFAULT_HEIGHT;

	if (main_window != NULL)
		gtk_window_get_size(main_window, &width, &height);
	css_width = width;
	load_style();
	window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
	gtk_style_context_add_class(gtk_widget_get_style_context(window), "log-window");
	gtk_window_set_title(GTK_WINDOW(window), "zbitx logbook");
	gtk_window_set_default_size(GTK_WINDOW(window), width, height);
	if (main_window != NULL && gtk_window_is_maximized(main_window))
		gtk_window_maximize(GTK_WINDOW(window));

	pages = gtk_stack_new();
	gtk_stack_add_named(GTK_STACK(pages), create_list_page(), PAGE_LIST);
	gtk_stack_add_named(GTK_STACK(pages), keyboard_new("log-key", on_key_pressed), PAGE_KEYS);
	gtk_stack_add_named(GTK_STACK(pages), keyboard_new_full("log-key", on_key_pressed),
		PAGE_FULL_KEYS);
	gtk_stack_add_named(GTK_STACK(pages), log_entry_page_new(&calls), PAGE_ENTRY);
	gtk_stack_add_named(GTK_STACK(pages), create_ask_page(), PAGE_ASK);
	gtk_stack_add_named(GTK_STACK(pages), qrz_page_new(close_qrz, own_callsign), PAGE_QRZ);
	gtk_box_pack_start(GTK_BOX(all), create_bar(), FALSE, FALSE, 0);
	entry_rows = create_fields();
	gtk_box_pack_start(GTK_BOX(all), entry_rows, FALSE, FALSE, 0);
	macro_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	gtk_box_set_homogeneous(GTK_BOX(macro_row), TRUE);
	gtk_box_pack_start(GTK_BOX(all), macro_row, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(all), pages, TRUE, TRUE, 0);
	gtk_container_add(GTK_CONTAINER(window), all);
	size_the_fixed_parts();

	g_signal_connect(window, "size-allocate", G_CALLBACK(on_window_sized), NULL);
	g_signal_connect(window, "key-press-event", G_CALLBACK(on_key), NULL);
	g_signal_connect(window, "delete-event", G_CALLBACK(gtk_widget_hide_on_delete), NULL);
}

int logbook_window_is_open(void) {
	return window != NULL && gtk_widget_get_visible(window);
}

// the window is opened, or brought to the front, and the radio is asked for
// the entries of what was last searched for, every station at first. The
// first time, the fields are as the radio has them, which the caller says;
// after that the window keeps them, and follows what the radio says of them
// while it is put away. The caller's copy is not used again: the radio does
// not tell a client of a change it made itself, so the caller has not seen
// what was typed here, and opening the window had emptied the fields
void logbook_window_open(GtkWindow *main_window,
		void (*send_line)(const char *word, const char *rest),
		const char *(*value_of)(const char *control), const char *macros,
		const char *macro, const char *stop) {
	int i;

	send = send_line;
	value_of_control = value_of;
	if (window == NULL) {
		create_window(main_window);
		for (i = 0; i < FIELDS; i++)
			snprintf(fields[i].value, TEXT_ROOM, "%s", value_of(fields[i].control));
		show_edit_tick(!strcmp(value_of(EDIT_CONTROL), "ON"));
	}
	editing = NOT_EDITING;
	gtk_widget_show_all(window);
	logbook_window_set_macros(macros, macro, stop);
	show_page(PAGE_LIST);
	show_fields();
	show_said("", 0);
	gtk_window_present(GTK_WINDOW(window));
	ask_for_list(searched_for);
}
