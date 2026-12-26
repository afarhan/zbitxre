// SPDX-License-Identifier: GPL-3.0-or-later
//
// spot_page.c — the screen a spot is sent to the DX cluster from.
//
// Asked for by KK4DAS on 26 December 2026. SEND SPOT, at the top of the
// screen the cluster is chosen on, opens it. It has three fields, one of
// them typed into, with the keyboard under them:
//
//     CALL     the station being worked: what was last put in the logbook's
//              CALL, by a tap on a spot or by hand, if the radio is still
//              near where it was then. SAVE empties the logbook's CALL, and
//              a spot is most often sent after it, so it is kept here;
//     KHZ      where the radio is;
//     COMMENT  the mode, to be added to.
//
// Under them is the line as it will go to the cluster, or what is wrong with
// it, and SEND.
//
// A spot goes to every cluster in the world and cannot be called back. So
// nothing is sent but by SEND, which asks SURE? and wants a second touch,
// and which will not send the same spot again until something is changed.
//
// What the cluster says in the next REPLY_WITHIN_S is shown at the top: some
// want a callsign registered before they take its spots, and say so. One
// that takes it sends it back as it does to everybody, and that is shown as
// well.

#include <stdlib.h>
#include <string.h>

#include "cluster_link.h"
#include "keyboard.h"
#include "spot_page.h"

#define REPLY_WITHIN_S 10
#define TEXT_ROOM 160
#define HZ_PER_KHZ 1000
#define HZ_PER_TENTH 100
#define TENTHS_PER_KHZ 10

enum { CALL, KHZ, COMMENT, FIELDS };
enum sending { NOT_ASKED, SURE, SENT };

struct field {
	const char *name;
	int columns;
	int longest;
	char value[SPOT_COMMENT_ROOM];
	GtkWidget *box;
	GtkWidget *label;
};

static struct field fields[FIELDS] = {
	{ .name = "CALL", .columns = 3, .longest = SPOT_CALLSIGN_ROOM - 1 },
	{ .name = "KHZ", .columns = 3, .longest = 9 },
	{ .name = "COMMENT", .columns = 6, .longest = SPOT_SENT_COMMENT },
};
#define SEND_COLUMNS 3

static struct spot_page_owner owner;
static GtkWidget *title;
static GtkWidget *line_label;
static GtkWidget *send_button;
static int typing_in;
static enum sending sending;
static char sent_call[SPOT_CALLSIGN_ROOM];
static guint reply_timer;
static int is_answered;

static void set_class(GtkWidget *widget, const char *name, int is_on) {
	GtkStyleContext *style = gtk_widget_get_style_context(widget);

	if (is_on)
		gtk_style_context_add_class(style, name);
	else
		gtk_style_context_remove_class(style, name);
}

static int make_line(char *line, int room, const char **why) {
	if (cluster_link_state() != CLUSTER_ON) {
		*why = "there is no link to a cluster";
		return 0;
	}
	return spot_write(fields[CALL].value, fields[KHZ].value, fields[COMMENT].value, line,
		room, why);
}

static void show_all(void) {
	char text[TEXT_ROOM];
	char line[SPOT_LINE_ROOM];
	const char *why = "";
	const char *mark;
	int is_good;
	int i;

	for (i = 0; i < FIELDS; i++) {
		mark = "";
		if (i == typing_in)
			mark = "_";
		g_snprintf(text, sizeof(text), "%s  %s%s", fields[i].name, fields[i].value, mark);
		gtk_label_set_text(GTK_LABEL(fields[i].label), text);
		set_class(fields[i].box, "in-use", i == typing_in);
	}
	is_good = make_line(line, sizeof(line), &why);
	if (is_good)
		gtk_label_set_text(GTK_LABEL(line_label), line);
	else
		gtk_label_set_text(GTK_LABEL(line_label), why);
	gtk_widget_set_sensitive(send_button, is_good && sending != SENT);
	set_class(send_button, "cluster-sure", sending == SURE);
	if (sending == SURE)
		gtk_button_set_label(GTK_BUTTON(send_button), "SURE?");
	else if (sending == SENT)
		gtk_button_set_label(GTK_BUTTON(send_button), "SENT");
	else
		gtk_button_set_label(GTK_BUTTON(send_button), "SEND");
}

/* what the cluster says of it */

static void stop_waiting(void) {
	if (reply_timer != 0)
		g_source_remove(reply_timer);
	reply_timer = 0;
}

static void begin_another(void) {
	sending = NOT_ASKED;
	stop_waiting();
	gtk_label_set_text(GTK_LABEL(title), "SEND A SPOT, TO EVERYBODY");
}

static gboolean on_no_reply(gpointer unused) {
	(void)unused;
	reply_timer = 0;
	if (!is_answered)
		gtk_label_set_text(GTK_LABEL(title), "sent; the cluster has said nothing of it");
	return G_SOURCE_REMOVE;
}

static int is_mine(const struct spot *spot) {
	const char *me = owner.value_of("MYCALLSIGN");
	size_t length = strcspn(me, "-");

	return strlen(spot->de) == length && !g_ascii_strncasecmp(spot->de, me, length)
		&& !strcmp(spot->dx, sent_call);
}

// a line from the cluster, and the spot in it, or NULL if there is none
void spot_page_took(const char *line, const struct spot *spot) {
	char text[TEXT_ROOM];

	if (reply_timer == 0)
		return;
	if (spot == NULL) {
		// a prompt is no answer
		if (g_str_has_suffix(line, ">"))
			return;
		is_answered = 1;
		gtk_label_set_text(GTK_LABEL(title), line);
		return;
	}
	if (spot->is_from_list || !is_mine(spot))
		return;
	stop_waiting();
	g_snprintf(text, sizeof(text), "%s is spotted", spot->dx);
	gtk_label_set_text(GTK_LABEL(title), text);
}

static void send_it(void) {
	char line[SPOT_LINE_ROOM];
	const char *why = "";

	sending = NOT_ASKED;
	if (!make_line(line, sizeof(line), &why) || !cluster_link_send(line)) {
		gtk_label_set_text(GTK_LABEL(title), "not sent: there is no link to a cluster");
		return;
	}
	sending = SENT;
	g_strlcpy(sent_call, fields[CALL].value, sizeof(sent_call));
	gtk_label_set_text(GTK_LABEL(title), "sent; waiting for the cluster");
	stop_waiting();
	is_answered = 0;
	reply_timer = g_timeout_add_seconds(REPLY_WITHIN_S, on_no_reply, NULL);
}

static void on_send(GtkButton *button, gpointer unused) {
	(void)button;
	(void)unused;
	if (sending == SURE)
		send_it();
	else if (sending == NOT_ASKED)
		sending = SURE;
	show_all();
}

/* typing */

static void type_in(int which) {
	typing_in = which;
	if (sending == SURE)
		sending = NOT_ASKED;
	show_all();
}

static gboolean on_field(GtkWidget *box, GdkEventButton *event, gpointer which) {
	(void)box;
	if (event->type == GDK_BUTTON_PRESS)
		type_in(GPOINTER_TO_INT(which));
	return TRUE;
}

static void on_typed(char key) {
	struct field *field = &fields[typing_in];
	int length = (int)strlen(field->value);

	if (key == KEYBOARD_CLOSE) {
		owner.show_page(owner.back_to);
		return;
	}
	if (key == KEYBOARD_RUB_OUT) {
		if (length == 0)
			return;
		field->value[length - 1] = 0;
	}
	else {
		if (length >= field->longest || (key == ' ' && typing_in != COMMENT))
			return;
		field->value[length] = g_ascii_toupper(key);
		field->value[length + 1] = 0;
	}
	begin_another();
	show_all();
}

// a keyboard plugged into the radio: Enter goes to the next field, and never
// sends
void spot_page_key(const GdkEventKey *event) {
	guint32 character = gdk_keyval_to_unicode(event->keyval);

	if (event->keyval == GDK_KEY_Escape)
		on_typed(KEYBOARD_CLOSE);
	else if (event->keyval == GDK_KEY_BackSpace)
		on_typed(KEYBOARD_RUB_OUT);
	else if (event->keyval == GDK_KEY_Return || event->keyval == GDK_KEY_KP_Enter
			|| event->keyval == GDK_KEY_Tab)
		type_in((typing_in + 1) % FIELDS);
	else if (character >= ' ' && character <= '~')
		on_typed((char)character);
}

/* opening, and how it is made */

void spot_page_open(void) {
	const char *mode = owner.value_of("MODE");
	int tenths = (atoi(owner.value_of("FREQ")) + HZ_PER_TENTH / 2) / HZ_PER_TENTH;

	if (!strcmp(mode, "USB") || !strcmp(mode, "LSB"))
		mode = "SSB";
	g_strlcpy(fields[CALL].value, owner.station(), sizeof(fields[CALL].value));
	g_snprintf(fields[KHZ].value, sizeof(fields[KHZ].value), "%d.%d",
		tenths / TENTHS_PER_KHZ, tenths % TENTHS_PER_KHZ);
	g_strlcpy(fields[COMMENT].value, mode, sizeof(fields[COMMENT].value));
	typing_in = COMMENT;
	if (fields[CALL].value[0] == 0)
		typing_in = CALL;
	begin_another();
	show_all();
	owner.show_page(SPOT_PAGE);
}

static void on_back(GtkButton *button, gpointer unused) {
	(void)button;
	(void)unused;
	owner.show_page(owner.back_to);
}

static GtkWidget *button_new(const char *text, GCallback pressed) {
	GtkWidget *button = gtk_button_new_with_label(text);

	set_class(button, "key", 1);
	set_class(button, "cluster-back", 1);
	gtk_widget_set_can_focus(button, FALSE);
	g_signal_connect(button, "clicked", pressed, NULL);
	return button;
}

static GtkWidget *label_new(void) {
	GtkWidget *label = gtk_label_new("");

	set_class(label, "cluster-field", 1);
	gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
	return label;
}

GtkWidget *spot_page_new(const struct spot_page_owner *its_owner) {
	GtkWidget *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	GtkWidget *grid = gtk_grid_new();
	int column = 0;
	int i;

	owner = *its_owner;
	title = gtk_label_new("");
	set_class(title, "cluster-title", 1);
	gtk_label_set_ellipsize(GTK_LABEL(title), PANGO_ELLIPSIZE_END);
	gtk_box_pack_start(GTK_BOX(bar), button_new("\u2190", G_CALLBACK(on_back)), FALSE,
		FALSE, 0);
	gtk_box_pack_start(GTK_BOX(bar), title, TRUE, TRUE, 0);

	gtk_grid_set_column_homogeneous(GTK_GRID(grid), TRUE);
	for (i = 0; i < FIELDS; i++) {
		fields[i].box = gtk_event_box_new();
		fields[i].label = label_new();
		set_class(fields[i].box, "tile", 1);
		gtk_container_add(GTK_CONTAINER(fields[i].box), fields[i].label);
		gtk_widget_add_events(fields[i].box, GDK_BUTTON_PRESS_MASK);
		g_signal_connect(fields[i].box, "button-press-event", G_CALLBACK(on_field),
			GINT_TO_POINTER(i));
		gtk_grid_attach(GTK_GRID(grid), fields[i].box, column, 0, fields[i].columns, 1);
		column += fields[i].columns;
	}
	line_label = label_new();
	send_button = button_new("SEND", G_CALLBACK(on_send));
	gtk_grid_attach(GTK_GRID(grid), line_label, 0, 1, column - SEND_COLUMNS, 1);
	gtk_grid_attach(GTK_GRID(grid), send_button, column - SEND_COLUMNS, 1, SEND_COLUMNS, 1);

	gtk_box_pack_start(GTK_BOX(page), bar, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(page), grid, FALSE, FALSE, 0);
	gtk_box_pack_end(GTK_BOX(page), keyboard_new("key", on_typed), TRUE, TRUE, 0);
	return page;
}
