// SPDX-License-Identifier: GPL-3.0-or-later
//
// recordings_page.c — the contacts recorded, to be heard and deleted.
//
// Asked for by KK4DAS on 26 December 2026, with the recording of contacts,
// recorder.c. It is under SET, on the radio's own screen only: the files are
// read here, where the radio keeps them, and not over the radio's protocol,
// as is done with WiFi. The radio plays one in its speaker when it is told
// its name, LISTEN, and never on the air.
//
// The newest is at the top, with when it began, in UTC, where the radio was
// and how long it is, all but the length being in the file's name:
//
//     2026-12-26 14:30:12Z   14249 kHz  USB        12:34   DELETE
//
// A tap on a row plays it, and another stops it; a tap is acted on at once.
// A press of the knob does the same. DELETE
// becomes SURE?, and a tap on that deletes the file, which cannot be had
// back; a tap on any other row lets it be. The one being recorded has
// neither.
//
// A file is deleted apart from the screen: the drive has been seen to take
// half a second, and the window would wait, its RX button too.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "recordings_page.h"
#include "wav_file.h"

#define FOLDER "data/recordings"
#define FILE_ENDS ".wav"
#define NAME_ROOM 64
#define TEXT_ROOM 96
#define SHOWN_MOST 200
#define SECONDS_A_MINUTE 60
#define MARGIN 12
#define EDGE 4
#define DELETE_LETTERS 8
#define NAME_PARTS 8

struct recording {
	char name[NAME_ROOM];
	int seconds;
};

static struct recordings_page_owner owner;
static GtkWidget *shown_in;
static struct recording recordings[SHOWN_MOST];
static int count;
// the one whose DELETE was touched once
static char to_delete[NAME_ROOM];

static int newest_first(const void *a, const void *b) {
	return strcmp(*(const char *const *)b, *(const char *const *)a);
}

static int seconds_of(const char *name) {
	char *path = g_build_filename(FOLDER, name, NULL);
	struct wav_file wav;
	int seconds = 0;

	if (wav_open(&wav, path) == 0) {
		if (wav.rate_hz > 0)
			seconds = (int)(wav.samples / wav.rate_hz);
		wav_close(&wav);
	}
	g_free(path);
	return seconds;
}

static void look_in_the_folder(void) {
	GPtrArray *names = g_ptr_array_new_with_free_func(g_free);
	GDir *dir = g_dir_open(FOLDER, 0, NULL);
	const char *name;
	guint i;

	while (dir != NULL && (name = g_dir_read_name(dir)) != NULL) {
		if (g_str_has_suffix(name, FILE_ENDS) && strlen(name) < NAME_ROOM)
			g_ptr_array_add(names, g_strdup(name));
	}
	if (dir != NULL)
		g_dir_close(dir);
	g_ptr_array_sort(names, newest_first);
	count = 0;
	for (i = 0; i < names->len && count < SHOWN_MOST; i++) {
		snprintf(recordings[count].name, NAME_ROOM, "%s", (char *)names->pdata[i]);
		recordings[count].seconds = seconds_of(recordings[count].name);
		count++;
	}
	g_ptr_array_free(names, TRUE);
}

// 20261226_143012_14249kHz_USB.wav, as recorder.c names them; a file of
// another name is shown by it
static void describe(const char *name, char *text, int room) {
	int year, month, day, hour, minute, second, khz;
	char mode[NAME_ROOM];

	if (sscanf(name, "%4d%2d%2d_%2d%2d%2d_%dkHz_%63[A-Z0-9]", &year, &month, &day, &hour,
			&minute, &second, &khz, mode) != NAME_PARTS) {
		snprintf(text, room, "%.63s", name);
		return;
	}
	snprintf(text, room, "%04d-%02d-%02d %02d:%02d:%02dZ   %d kHz  %.8s", year, month, day,
		hour, minute, second, khz, mode);
}

static int is_being_recorded(int index) {
	return index == 0 && !strcmp(owner.value_of("RECORD"), "ON");
}

static void play_or_stop(gpointer data) {
	int index = GPOINTER_TO_INT(data);

	to_delete[0] = 0;
	if (index >= count || is_being_recorded(index))
		return;
	// the window keeps on the list which of its rows is selected
	g_object_set_data(G_OBJECT(shown_in), "selected", data);
	if (!strcmp(owner.value_of("LISTEN"), recordings[index].name))
		owner.listen_to("");
	else
		owner.listen_to(recordings[index].name);
}

static void on_row_tap(GtkGestureMultiPress *gesture, gint presses, gdouble x, gdouble y,
		gpointer data) {
	(void)gesture;
	(void)presses;
	(void)x;
	(void)y;
	play_or_stop(data);
}

static gboolean after_deleting(gpointer failed) {
	if (failed != NULL)
		owner.show_status("the recording could not be deleted");
	recordings_page_fill(shown_in, &owner);
	return G_SOURCE_REMOVE;
}

static gpointer delete_file(gpointer path) {
	int result = remove(path);

	g_free(path);
	g_idle_add(after_deleting, GINT_TO_POINTER(result != 0));
	return NULL;
}

// the button and not the row under it takes the touch
static gboolean on_delete(GtkWidget *button, GdkEventButton *event, gpointer data) {
	int index = GPOINTER_TO_INT(data);

	(void)button;
	if (event->type != GDK_BUTTON_PRESS || index >= count)
		return TRUE;
	if (strcmp(to_delete, recordings[index].name)) {
		snprintf(to_delete, sizeof(to_delete), "%s", recordings[index].name);
		recordings_page_fill(shown_in, &owner);
		return TRUE;
	}
	to_delete[0] = 0;
	if (!strcmp(owner.value_of("LISTEN"), recordings[index].name))
		owner.listen_to("");
	g_thread_unref(g_thread_new("delete", delete_file,
		g_build_filename(FOLDER, recordings[index].name, NULL)));
	return TRUE;
}

static void add_class(GtkWidget *widget, const char *name) {
	gtk_style_context_add_class(gtk_widget_get_style_context(widget), name);
}

static GtkWidget *label_new(const char *text) {
	GtkWidget *label = gtk_label_new(text);

	add_class(label, "tile-value");
	gtk_widget_set_margin_start(label, MARGIN);
	gtk_widget_set_margin_end(label, MARGIN);
	return label;
}

static void add_row(GtkWidget *list, int index) {
	const struct recording *r = &recordings[index];
	GtkWidget *row = gtk_event_box_new();
	GtkWidget *inside = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	GtkWidget *about = gtk_event_box_new();
	GtkWidget *line = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	GtkWidget *button = gtk_event_box_new();
	GtkWidget *title;
	GtkWidget *word;
	char text[TEXT_ROOM];
	int is_playing = !strcmp(owner.value_of("LISTEN"), r->name);
	int is_sure = !strcmp(to_delete, r->name);

	describe(r->name, text, sizeof(text));
	title = label_new(text);
	gtk_label_set_xalign(GTK_LABEL(title), 0);
	gtk_label_set_ellipsize(GTK_LABEL(title), PANGO_ELLIPSIZE_END);
	gtk_box_pack_start(GTK_BOX(line), title, TRUE, TRUE, 0);
	snprintf(text, sizeof(text), "%d:%02d", r->seconds / SECONDS_A_MINUTE,
		r->seconds % SECONDS_A_MINUTE);
	if (is_playing)
		snprintf(text, sizeof(text), "PLAYING");
	if (is_being_recorded(index))
		snprintf(text, sizeof(text), "RECORDING");
	gtk_box_pack_start(GTK_BOX(line), label_new(text), FALSE, FALSE, 0);
	gtk_container_add(GTK_CONTAINER(about), line);
	// the row is the tile, so that the edge of the one selected is seen
	add_class(row, "tile");
	if (is_playing)
		add_class(row, "in-use");
	owner.tell_taps(about, G_CALLBACK(on_row_tap), GINT_TO_POINTER(index));
	gtk_box_pack_start(GTK_BOX(inside), about, TRUE, TRUE, 0);

	if (!is_being_recorded(index)) {
		word = label_new("DELETE");
		if (is_sure)
			gtk_label_set_text(GTK_LABEL(word), "SURE?");
		gtk_label_set_width_chars(GTK_LABEL(word), DELETE_LETTERS);
		gtk_container_add(GTK_CONTAINER(button), word);
		add_class(button, "tile");
		if (is_sure)
			add_class(button, "on");
		g_signal_connect(button, "button-press-event", G_CALLBACK(on_delete),
			GINT_TO_POINTER(index));
		gtk_box_pack_start(GTK_BOX(inside), button, FALSE, FALSE, EDGE);
	}
	gtk_container_add(GTK_CONTAINER(row), inside);
	gtk_widget_set_size_request(row, -1, owner.row_height);
	g_object_set_data(G_OBJECT(row), "act", (gpointer)play_or_stop);
	g_object_set_data(G_OBJECT(row), "act-data", GINT_TO_POINTER(index));
	gtk_box_pack_start(GTK_BOX(list), row, FALSE, FALSE, 0);
}

void recordings_page_opened(void) {
	to_delete[0] = 0;
}

void recordings_page_fill(GtkWidget *list, const struct recordings_page_owner *whose) {
	GList *children = gtk_container_get_children(GTK_CONTAINER(list));
	GtkWidget *none;
	GList *child;
	int i;

	if (whose != &owner)
		owner = *whose;
	shown_in = list;
	for (child = children; child != NULL; child = child->next)
		gtk_widget_destroy(GTK_WIDGET(child->data));
	g_list_free(children);
	look_in_the_folder();
	for (i = 0; i < count; i++)
		add_row(list, i);
	if (count == 0) {
		none = label_new("Nothing recorded yet: RECORD is at the right of the bottom row");
		gtk_widget_set_size_request(none, -1, owner.row_height);
		gtk_box_pack_start(GTK_BOX(list), none, FALSE, FALSE, 0);
	}
	gtk_widget_show_all(list);
}
