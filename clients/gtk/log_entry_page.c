// SPDX-License-Identifier: GPL-3.0-or-later
//
// log_entry_page.c — an entry of the logbook, whole, to be read and edited, as
// KK4DAS asked on 27 December 2026. It is a page of the logbook's window,
// logbook_window.c, which shows it when an entry is tapped, and whose styles it
// uses.
//
// The list has room for little of an entry. The page has all of it, a box to a
// field with the field's name in it, dim, before the value: when and where the
// contact was, what was sent and received, and the station's details. Under
// them are LOOKUP, SAVE, DELETE and CANCEL, and under those the keyboard, when a field
// is being typed into.
//
// The page asks the radio for the entry with logget, and fills its boxes as the
// fields come; log_requests.c describes that and what follows.
//
// EDITING
//
// Nothing can be changed until EDIT, on the window's title bar, is ticked: the
// boxes are for reading only, and LOOKUP and SAVE are dim. The owner wanted it so, and off to
// begin with, so that a finger on the screen does not alter the log. DELETE
// works all the same, as it did before there was an EDIT, and is asked about
// first.
//
// A tap on a box brings the keyboard up. The callsign, the reports and such are
// typed in capitals, on the window's own keyboard; the town, the name and the
// comment on the full one, which has small letters. A keyboard plugged in works
// too: Enter takes what is typed, Escape does also, and with nothing being typed
// closes the page.
//
// SAVE sends the fields that differ from what the radio sent, and then logsave.
// The page closes when the radio says that they are saved. If it refuses, it is
// said why and the page stays as it is, so that nothing typed is lost. CANCEL
// closes the page and changes nothing.
//
// LOOKUP asks QRZ.com about the callsign, qrz.c, and puts what it says in the
// details that are empty, as qrz_answer.c has it. It is as if typed: nothing is
// in the logbook until SAVE.
//
// An entry FT8 logged has the station's grid in what was received. While GRID
// is empty that grid is shown in it, dim, as it is not the entry's own.

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "keyboard.h"
#include "log_entry_page.h"
#include "qrz.h"

#define VALUE_ROOM 64
#define NAME_ROOM 16
#define LINE_ROOM 128
// how many characters the radio keeps of a field, and of a detail
#define FIELD_LONGEST 15
#define DETAIL_LONGEST 63
#define ROWS 4
#define COLUMNS 20
#define GRID_LONGEST 6
#define GRID_SHORTEST 4
#define NOT_EDITING (-1)
#define NO_ENTRY 0
#define NO_KEYS "none"
#define CAPITALS "capitals"
#define FULL "full"

struct entry_field {
	const char *name;
	int row;
	int share;
	int longest;
	// typed as it is, with small letters, and not in capitals
	int is_text;
	char value[VALUE_ROOM];
	// as the radio sent it
	char was[VALUE_ROOM];
	GtkWidget *box;
	GtkWidget *shown;
};

static struct entry_field fields[] = {
	{ .name = "DATE", .row = 0, .share = 6, .longest = FIELD_LONGEST },
	{ .name = "TIME", .row = 0, .share = 4, .longest = FIELD_LONGEST },
	{ .name = "FREQ", .row = 0, .share = 5, .longest = FIELD_LONGEST },
	{ .name = "MODE", .row = 0, .share = 5, .longest = FIELD_LONGEST },
	{ .name = "CALL", .row = 1, .share = 5, .longest = FIELD_LONGEST },
	{ .name = "SENT", .row = 1, .share = 4, .longest = FIELD_LONGEST },
	{ .name = "NR", .row = 1, .share = 3, .longest = FIELD_LONGEST },
	{ .name = "RECV", .row = 1, .share = 4, .longest = FIELD_LONGEST },
	{ .name = "EXCH", .row = 1, .share = 4, .longest = FIELD_LONGEST },
	{ .name = "GRID", .row = 2, .share = 5, .longest = GRID_LONGEST },
	{ .name = "STATE", .row = 2, .share = 5, .longest = DETAIL_LONGEST },
	{ .name = "NAME", .row = 2, .share = 10, .longest = DETAIL_LONGEST, .is_text = 1 },
	{ .name = "QTH", .row = 3, .share = 8, .longest = DETAIL_LONGEST, .is_text = 1 },
	{ .name = "COMMENT", .row = 3, .share = 12, .longest = DETAIL_LONGEST, .is_text = 1 },
};
#define FIELDS ((int)(sizeof(fields) / sizeof(fields[0])))

static struct log_entry_page_calls calls;
static GtkWidget *keys;
static GtkWidget *look_up_button;
static GtkWidget *save_button;
static GtkWidget *delete_button;
static GtkWidget *cancel_button;
static int entry_id;
static int is_loaded;
static int is_editing_on;
static int editing = NOT_EDITING;
static char typed[VALUE_ROOM];
// a field was refused since SAVE, and that is what is said, not that nothing
// was saved because of it
static int is_field_refused;
// counts the entries opened and the lookups, so that an answer that comes when
// the page has gone on to something else is dropped
static int look_up_number;
static char looked_up[VALUE_ROOM];

static struct entry_field *field_named(const char *name) {
	int i;

	for (i = 0; i < FIELDS; i++) {
		if (!strcmp(fields[i].name, name))
			return &fields[i];
	}
	return NULL;
}

static void set_class(GtkWidget *widget, const char *name, int on) {
	GtkStyleContext *style = gtk_widget_get_style_context(widget);

	if (on)
		gtk_style_context_add_class(style, name);
	else
		gtk_style_context_remove_class(style, name);
}

// FM18 or FM18LV
static int is_grid(const char *text) {
	size_t length = strlen(text);

	if (length != GRID_SHORTEST && length != GRID_LONGEST)
		return 0;
	if (!isalpha((unsigned char)text[0]) || !isalpha((unsigned char)text[1])
			|| !isdigit((unsigned char)text[2]) || !isdigit((unsigned char)text[3]))
		return 0;
	return length == GRID_SHORTEST
		|| (isalpha((unsigned char)text[4]) && isalpha((unsigned char)text[5]));
}

static void show_a_field(struct entry_field *field) {
	const char *shown = field->value;
	char with_mark[VALUE_ROOM + 2];
	int is_typed = editing != NOT_EDITING && field == &fields[editing];
	int is_heard = 0;

	if (!is_typed && field->value[0] == 0 && field == field_named("GRID")
			&& is_grid(field_named("EXCH")->value)) {
		shown = field_named("EXCH")->value;
		is_heard = 1;
	}
	if (is_typed) {
		snprintf(with_mark, sizeof(with_mark), "%s_", typed);
		shown = with_mark;
	}
	// the end of what is typed is seen, and else the beginning
	if (is_typed)
		gtk_label_set_ellipsize(GTK_LABEL(field->shown), PANGO_ELLIPSIZE_START);
	else
		gtk_label_set_ellipsize(GTK_LABEL(field->shown), PANGO_ELLIPSIZE_END);
	set_class(field->box, "log-editing", is_typed);
	set_class(field->shown, "log-heard", is_heard);
	gtk_label_set_text(GTK_LABEL(field->shown), shown);
}

static void show_fields(void) {
	int i;

	for (i = 0; i < FIELDS; i++)
		show_a_field(&fields[i]);
	gtk_widget_set_sensitive(look_up_button, is_loaded && is_editing_on);
	gtk_widget_set_sensitive(save_button, is_loaded && is_editing_on);
	gtk_widget_set_sensitive(delete_button, is_loaded);
}

static int is_changed(void) {
	int i;

	for (i = 0; i < FIELDS; i++) {
		if (strcmp(fields[i].value, fields[i].was) != 0)
			return 1;
	}
	return 0;
}

/* typing */

static void done_editing(void) {
	if (editing == NOT_EDITING)
		return;
	snprintf(fields[editing].value, VALUE_ROOM, "%s", typed);
	editing = NOT_EDITING;
	gtk_stack_set_visible_child_name(GTK_STACK(keys), NO_KEYS);
	show_fields();
}

static void begin_editing(int which) {
	const char *page = CAPITALS;

	if (!is_loaded || which == editing)
		return;
	if (!is_editing_on) {
		calls.say("tick EDIT to change an entry", 0);
		return;
	}
	done_editing();
	calls.say("", 0);
	editing = which;
	snprintf(typed, sizeof(typed), "%s", fields[which].value);
	if (fields[which].is_text)
		page = FULL;
	gtk_stack_set_visible_child_name(GTK_STACK(keys), page);
	show_fields();
}

static void type_a_character(char c) {
	size_t length = strlen(typed);

	if (editing == NOT_EDITING || (int)length >= fields[editing].longest)
		return;
	if (!fields[editing].is_text)
		c = (char)toupper((unsigned char)c);
	typed[length] = c;
	typed[length + 1] = 0;
	show_fields();
}

// a character may be of several bytes, in a name another program put in
static void rub_out(void) {
	size_t length = strlen(typed);

	if (editing == NOT_EDITING || length == 0)
		return;
	*g_utf8_find_prev_char(typed, typed + length) = 0;
	show_fields();
}

static void on_key_pressed(char key) {
	if (key == KEYBOARD_RUB_OUT)
		rub_out();
	else if (key == KEYBOARD_CLOSE)
		done_editing();
	else
		type_a_character(key);
}

static void on_field_tapped(GtkGestureMultiPress *gesture, gint presses, gdouble x,
		gdouble y, gpointer which) {
	(void)gesture;
	(void)presses;
	(void)x;
	(void)y;
	begin_editing(GPOINTER_TO_INT(which));
}

/* the buttons */

// the grid of the entry, or the one heard, or empty
static const char *grid_known(void) {
	const char *grid = field_named("GRID")->value;

	if (grid[0] == 0 && is_grid(field_named("EXCH")->value))
		grid = field_named("EXCH")->value;
	return grid;
}

static void on_looked_up(enum qrz_result result, const struct qrz_answer *answer,
		const char *said, void *number) {
	struct qrz_details details;
	const char *value;
	int is_all;
	int filled = 0;
	int i;

	if (GPOINTER_TO_INT(number) != look_up_number || !is_loaded || !is_editing_on
			|| strcmp(looked_up, field_named("CALL")->value) != 0)
		return;
	if (result != QRZ_FOUND) {
		calls.say(said, 1);
		return;
	}
	is_all = qrz_answer_details(answer, looked_up, grid_known(), &details);
	for (i = 0; i < FIELDS; i++) {
		value = qrz_detail_named(&details, fields[i].name);
		if (value[0] == 0 || fields[i].value[0] != 0 || i == editing)
			continue;
		snprintf(fields[i].value, VALUE_ROOM, "%s", value);
		filled++;
	}
	show_fields();
	if (filled == 0)
		calls.say("QRZ has nothing to add", 0);
	else if (!is_all)
		calls.say("only the name: the station may be away from home", 0);
	else
		calls.say("filled in from QRZ; SAVE keeps it", 0);
}

static void on_look_up_pressed(GtkButton *button, gpointer unused) {
	char home[QRZ_CALL_ROOM];

	(void)button;
	(void)unused;
	done_editing();
	snprintf(looked_up, sizeof(looked_up), "%s", field_named("CALL")->value);
	if (!qrz_home_call(looked_up, home, sizeof(home))) {
		calls.say("that is not a callsign to look up", 1);
		return;
	}
	look_up_number++;
	calls.say("asking QRZ", 0);
	qrz_look_up(home, on_looked_up, GINT_TO_POINTER(look_up_number));
}

static void save(void) {
	char line[LINE_ROOM];
	int i;

	done_editing();
	if (!is_loaded || !is_editing_on)
		return;
	if (!is_changed()) {
		calls.close();
		return;
	}
	is_field_refused = 0;
	calls.say("", 0);
	for (i = 0; i < FIELDS; i++) {
		if (!strcmp(fields[i].value, fields[i].was))
			continue;
		snprintf(line, sizeof(line), "%d %s %s", entry_id, fields[i].name, fields[i].value);
		calls.send("logset", line);
	}
	snprintf(line, sizeof(line), "%d", entry_id);
	calls.send("logsave", line);
}

static void on_save_pressed(GtkButton *button, gpointer unused) {
	(void)button;
	(void)unused;
	save();
}

static void on_delete_pressed(GtkButton *button, gpointer unused) {
	(void)button;
	(void)unused;
	done_editing();
	calls.ask_to_delete();
}

static void on_cancel_pressed(GtkButton *button, gpointer unused) {
	(void)button;
	(void)unused;
	done_editing();
	calls.close();
}

/* what the window has to say */

void log_entry_page_open(int id) {
	char asked[NAME_ROOM];
	int i;

	entry_id = id;
	is_loaded = 0;
	look_up_number++;
	is_field_refused = 0;
	editing = NOT_EDITING;
	for (i = 0; i < FIELDS; i++) {
		fields[i].value[0] = 0;
		fields[i].was[0] = 0;
	}
	gtk_stack_set_visible_child_name(GTK_STACK(keys), NO_KEYS);
	show_fields();
	snprintf(asked, sizeof(asked), "%d", id);
	calls.send("logget", asked);
}

void log_entry_page_set_editing(int is_on) {
	if (!is_on)
		done_editing();
	is_editing_on = is_on;
	show_fields();
}

// "972 NAME Hiram"
static void take_a_field(const char *value) {
	struct entry_field *field;
	char name[NAME_ROOM];
	int id;
	int used = 0;

	if (sscanf(value, "%d %15s%n", &id, name, &used) != 2 || id != entry_id)
		return;
	field = field_named(name);
	if (field == NULL)
		return;
	value += used;
	if (*value == ' ')
		value++;
	snprintf(field->was, VALUE_ROOM, "%s", value);
	snprintf(field->value, VALUE_ROOM, "%s", value);
}

static int take_a_refusal(const char *value) {
	if (!strncmp(value, "logset ", strlen("logset "))) {
		if (!is_field_refused)
			calls.say(value + strlen("logset "), 1);
		is_field_refused = 1;
		return 1;
	}
	if (!strncmp(value, "logsave ", strlen("logsave "))) {
		if (!is_field_refused)
			calls.say(value + strlen("logsave "), 1);
		return 1;
	}
	if (!strncmp(value, "logget ", strlen("logget "))) {
		calls.say(value + strlen("logget "), 1);
		return 1;
	}
	return 0;
}

// a line the radio sent: 1 if it is the page's
int log_entry_page_took(const char *name, const char *value) {
	if (!strcmp(name, "LOG_FIELD")) {
		if (!is_loaded)
			take_a_field(value);
		return 1;
	}
	if (!strcmp(name, "LOG_FIELD_END")) {
		if (atoi(value) == entry_id)
			is_loaded = 1;
		show_fields();
		return 1;
	}
	if (!strcmp(name, "LOG_SAVED")) {
		if (atoi(value) == entry_id) {
			calls.say("the entry is saved", 0);
			calls.close();
		}
		return 1;
	}
	if (!strcmp(name, "ERROR"))
		return take_a_refusal(value);
	return 0;
}

// the knob is pressed: what is typed is taken, or the page is closed, but not
// with changes that would be lost
void log_entry_page_pressed(void) {
	if (editing != NOT_EDITING)
		done_editing();
	else if (is_changed())
		calls.say("SAVE or CANCEL the changes", 0);
	else
		calls.close();
}

// a key of a keyboard plugged in: 1 if the page has a use for it
int log_entry_page_key(GdkEventKey *event) {
	guint32 character = gdk_keyval_to_unicode(event->keyval);
	int is_enter = event->keyval == GDK_KEY_Return || event->keyval == GDK_KEY_KP_Enter;

	if (editing == NOT_EDITING) {
		if (event->keyval != GDK_KEY_Escape)
			return 0;
		calls.close();
		return 1;
	}
	if (is_enter || event->keyval == GDK_KEY_Escape)
		done_editing();
	else if (event->keyval == GDK_KEY_BackSpace)
		rub_out();
	else if (character >= ' ' && character <= '~')
		type_a_character((char)character);
	return 1;
}

/* making the page */

static GtkWidget *button_new(const char *text, GCallback pressed) {
	GtkWidget *button = gtk_button_new_with_label(text);

	set_class(button, "log-button", 1);
	gtk_widget_set_can_focus(button, FALSE);
	g_signal_connect(button, "clicked", pressed, NULL);
	return button;
}

static void create_a_field(struct entry_field *field, int which) {
	GtkWidget *inside = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
	GtkWidget *name = gtk_label_new(field->name);
	GtkGesture *gesture;

	set_class(name, "log-name", 1);
	field->shown = gtk_label_new("");
	set_class(field->shown, "log-value", 1);
	gtk_label_set_xalign(GTK_LABEL(field->shown), 0);
	gtk_box_pack_start(GTK_BOX(inside), name, FALSE, FALSE, 4);
	gtk_box_pack_start(GTK_BOX(inside), field->shown, TRUE, TRUE, 0);
	field->box = gtk_event_box_new();
	set_class(field->box, "log-field", 1);
	gtk_container_add(GTK_CONTAINER(field->box), inside);
	gtk_widget_add_events(field->box, GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK
		| GDK_TOUCH_MASK);
	gesture = gtk_gesture_multi_press_new(field->box);
	g_signal_connect(gesture, "released", G_CALLBACK(on_field_tapped),
		GINT_TO_POINTER(which));
	g_object_set_data_full(G_OBJECT(field->box), "tap", gesture, g_object_unref);
}

static GtkWidget *create_fields(void) {
	GtkWidget *grid = gtk_grid_new();
	int column[ROWS] = { 0 };
	int i;

	gtk_grid_set_column_homogeneous(GTK_GRID(grid), TRUE);
	for (i = 0; i < FIELDS; i++) {
		create_a_field(&fields[i], i);
		gtk_grid_attach(GTK_GRID(grid), fields[i].box, column[fields[i].row], fields[i].row,
			fields[i].share, 1);
		column[fields[i].row] += fields[i].share;
	}
	return grid;
}

GtkWidget *log_entry_page_new(const struct log_entry_page_calls *what_to_call) {
	GtkWidget *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	GtkWidget *buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);

	calls = *what_to_call;
	look_up_button = button_new("LOOKUP", G_CALLBACK(on_look_up_pressed));
	save_button = button_new("SAVE", G_CALLBACK(on_save_pressed));
	delete_button = button_new("DELETE", G_CALLBACK(on_delete_pressed));
	cancel_button = button_new("CANCEL", G_CALLBACK(on_cancel_pressed));
	gtk_box_set_homogeneous(GTK_BOX(buttons), TRUE);
	gtk_box_pack_start(GTK_BOX(buttons), look_up_button, TRUE, TRUE, 0);
	gtk_box_pack_start(GTK_BOX(buttons), save_button, TRUE, TRUE, 0);
	gtk_box_pack_start(GTK_BOX(buttons), delete_button, TRUE, TRUE, 0);
	gtk_box_pack_start(GTK_BOX(buttons), cancel_button, TRUE, TRUE, 0);
	keys = gtk_stack_new();
	gtk_stack_add_named(GTK_STACK(keys), gtk_box_new(GTK_ORIENTATION_VERTICAL, 0), NO_KEYS);
	gtk_stack_add_named(GTK_STACK(keys), keyboard_new("log-key", on_key_pressed), CAPITALS);
	gtk_stack_add_named(GTK_STACK(keys), keyboard_new_full("log-key", on_key_pressed), FULL);
	gtk_box_pack_start(GTK_BOX(page), create_fields(), FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(page), buttons, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(page), keys, TRUE, TRUE, 0);
	show_fields();
	return page;
}

void log_entry_page_set_sizes(int field_height, int button_height) {
	int i;

	for (i = 0; i < FIELDS; i++)
		gtk_widget_set_size_request(fields[i].box, -1, field_height);
	gtk_widget_set_size_request(save_button, -1, button_height);
}
