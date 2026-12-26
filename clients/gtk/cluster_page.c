// SPDX-License-Identifier: GPL-3.0-or-later
//
// cluster_page.c — the screen the DX cluster and its filters are chosen on,
// opened from the DX tab, the one its texts are typed on, and the one the
// CQ zones are ticked on.
//
// The whole of it is in sight at once, a row to each thing that is chosen and
// a button to each choice, the ones in force lit:
//
//     CLUSTER   OFF  VE7CC  NC7J  OTHER  COMMANDS
//     BAND      ALL  MINE  10M  12M  15M  17M  20M  30M  40M  60M  80M
//     MODE      ALL  MINE  CW  PHONE  FT8  OTHER
//     DE        ALL  NA  SA  EU  AF  AS  OC  ZONES
//     DX        ALL  NA  SA  EU  AF  AS  OC
//     SHOW      LOGGED TOO  NOT LOGGED  10 MIN  30 MIN  60 MIN
//
// It is not a list as SET is, where a tap selects and a second acts: several
// bands at once are wanted here, and a filter is changed often. A tap is
// acted on at once, and what it does is seen behind when the arrow is
// touched. What is chosen is kept as it is chosen.
//
// Of the bands, the modes and the regions any number can be lit. From ALL, a
// tap on one leaves that one alone; the last one put out is ALL again, since
// a list that shows nothing is of no use. MINE is the band, or the mode, the
// radio is on, and goes with it.
//
// ZONES opens a list of CQ's forty zones by number and name, two to a row, to
// scroll through and tick, as the owner asked on 26 December 2026 after
// DXwatch's filters; they had been typed, by number, until then. NONE unticks
// them. With none ticked, spots from every zone are shown.
//
// OTHER and COMMANDS open the typing screen, with the full keyboard:
// a host may have small letters, and a command a ";" after it. CLOSE takes
// what was typed and the arrow does not. A host may be typed with a space
// before its port.
//
// SEND SPOT, at the top, opens spot_page.c.
//
// Nothing is connected to until a cluster is touched here, and it is logged
// in on with the owner's callsign, MYCALLSIGN.

#include <string.h>

#include "cluster_page.h"
#include "keyboard.h"
#include "spot_page.h"

#define ALL (-1)
#define MINE (-2)
#define CHIPS_MAX 64
#define TYPED_ROOM CLUSTER_COMMANDS_ROOM
#define LABEL_ROOM 160
#define SECONDS_A_MINUTE 60
#define ZONES_NAMED_AT_MOST 2
#define ZONE_COLUMNS 2
#define TICKED "\u2611"
#define NOT_TICKED "\u2610"

enum choice {
	HOST_OFF, HOST_KNOWN, HOST_OTHER, COMMANDS,
	BANDS, MODES, DE_REGIONS, DX_REGIONS, DE_ZONES,
	LOGGED, AGE,
};

struct chip {
	enum choice choice;
	int n;
	GtkWidget *box;
	GtkWidget *label;
};

struct known_host {
	const char *name;
	const char *host;
};

// each greeted when it was called on 25 December 2026
static const struct known_host known_hosts[] = {
	{ "VE7CC", "dxc.ve7cc.net:23" },
	{ "NC7J", "dxc.nc7j.com:7373" },
};
#define KNOWN_HOSTS ((int)(sizeof(known_hosts) / sizeof(known_hosts[0])))

static const int ages_min[] = { 10, 30, 60 };
#define AGES ((int)(sizeof(ages_min) / sizeof(ages_min[0])))

static struct cluster_page_owner owner;
static struct cluster_settings *chosen;
static struct chip chips[CHIPS_MAX];
static int chip_count;
static GtkWidget *title;
static GtkWidget *text_title;
static GtkWidget *typed_label;
static GtkWidget *zones_title;
static GtkWidget *zone_boxes[CLUSTER_ZONES + 1];
static GtkWidget *zone_ticks[CLUSTER_ZONES + 1];
static char typed[TYPED_ROOM];
static enum choice typed_for;

static void set_class(GtkWidget *widget, const char *name, int is_on) {
	GtkStyleContext *style = gtk_widget_get_style_context(widget);

	if (is_on)
		gtk_style_context_add_class(style, name);
	else
		gtk_style_context_remove_class(style, name);
}

/* the bands, the modes and the regions, any number of each */

static unsigned *bits_of(enum choice choice, int *count, int **is_mine) {
	*is_mine = NULL;
	*count = SPOT_CONTINENTS;
	if (choice == DE_REGIONS)
		return &chosen->filter.de_continents;
	if (choice == DX_REGIONS)
		return &chosen->filter.dx_continents;
	if (choice == BANDS) {
		*is_mine = &chosen->is_my_band;
		*count = SPOT_BANDS;
		return &chosen->filter.bands;
	}
	*is_mine = &chosen->is_my_kind;
	*count = SPOT_KINDS;
	return &chosen->filter.kinds;
}

static int is_bit_chosen(enum choice choice, int n) {
	int *is_mine;
	int count;
	const unsigned *bits = bits_of(choice, &count, &is_mine);

	if (is_mine != NULL && *is_mine)
		return n == MINE;
	if (*bits == SPOT_BIT(count) - 1)
		return n == ALL;
	return n >= 0 && (*bits & SPOT_BIT(n)) != 0;
}

static void choose_bit(enum choice choice, int n) {
	int *is_mine;
	int count;
	unsigned *bits = bits_of(choice, &count, &is_mine);
	unsigned all = SPOT_BIT(count) - 1;
	int was_mine = is_mine != NULL && *is_mine;

	if (is_mine != NULL)
		*is_mine = n == MINE;
	if (n == ALL || n == MINE) {
		*bits = all;
		return;
	}
	if (was_mine || *bits == all)
		*bits = 0;
	*bits ^= SPOT_BIT(n);
	if (*bits == 0)
		*bits = all;
}

/* what is lit, and what a tap does */

static int is_known_host(const char *host) {
	int i;

	for (i = 0; i < KNOWN_HOSTS; i++) {
		if (!strcmp(host, known_hosts[i].host))
			return 1;
	}
	return 0;
}

static int is_chosen(const struct chip *chip) {
	switch (chip->choice) {
	case HOST_OFF:
		return chosen->host[0] == 0;
	case HOST_KNOWN:
		return !strcmp(chosen->host, known_hosts[chip->n].host);
	case HOST_OTHER:
		return chosen->host[0] != 0 && !is_known_host(chosen->host);
	case COMMANDS:
		return chosen->commands[0] != 0;
	case DE_ZONES:
		return chosen->filter.de_zones != SPOT_ALL_ZONES;
	case LOGGED:
		return chosen->filter.is_logged_hidden == chip->n;
	case AGE:
		return chosen->filter.oldest_s == chip->n * SECONDS_A_MINUTE;
	default:
		return is_bit_chosen(chip->choice, chip->n);
	}
}

static int zones_chosen(void) {
	int count = 0;
	int zone;

	for (zone = 1; zone <= CLUSTER_ZONES; zone++) {
		if (chosen->filter.de_zones & SPOT_ZONE_BIT(zone))
			count++;
	}
	return count;
}

// the zones by number while there is room for them, and else how many
static void say_zones(char *text, int room) {
	char zones[LABEL_ROOM / 2];
	int count = zones_chosen();

	cluster_settings_say_zones(chosen->filter.de_zones, zones, sizeof(zones));
	if (count == 0)
		g_strlcpy(text, "ZONES", room);
	else if (count <= ZONES_NAMED_AT_MOST)
		g_snprintf(text, room, "ZONES %s", zones);
	else
		g_snprintf(text, room, "%d ZONES", count);
}

static void show_text_of(const struct chip *chip) {
	char text[LABEL_ROOM];

	if (chip->choice == HOST_OTHER && chosen->other_host[0] != 0)
		gtk_label_set_text(GTK_LABEL(chip->label), chosen->other_host);
	if (chip->choice != DE_ZONES)
		return;
	say_zones(text, sizeof(text));
	gtk_label_set_text(GTK_LABEL(chip->label), text);
}

static void show_chosen(void) {
	int i;

	for (i = 0; i < chip_count; i++) {
		set_class(chips[i].box, "in-use", gtk_widget_get_sensitive(
			gtk_widget_get_parent(chips[i].box)) && is_chosen(&chips[i]));
		show_text_of(&chips[i]);
	}
}

static void show_typed(void) {
	char with_mark[TYPED_ROOM + 1];

	g_snprintf(with_mark, sizeof(with_mark), "%s_", typed);
	gtk_label_set_text(GTK_LABEL(typed_label), with_mark);
}

static void open_text(enum choice what) {
	typed_for = what;
	if (what == HOST_OTHER) {
		gtk_label_set_text(GTK_LABEL(text_title), "CLUSTER, AS dxc.example.net:7300");
		g_strlcpy(typed, chosen->other_host, sizeof(typed));
	}
	else {
		gtk_label_set_text(GTK_LABEL(text_title), "SENT AFTER LOGIN, AS SET/FT8;SET/SKIMMER");
		g_strlcpy(typed, chosen->commands, sizeof(typed));
	}
	show_typed();
	owner.show_page(CLUSTER_TEXT_PAGE);
}

/* the zones, ticked */

static void show_zones(void) {
	char text[LABEL_ROOM];
	int count = zones_chosen();
	int is_ticked;
	int zone;

	for (zone = 1; zone <= CLUSTER_ZONES; zone++) {
		is_ticked = (chosen->filter.de_zones & SPOT_ZONE_BIT(zone)) != 0;
		set_class(zone_boxes[zone], "in-use", is_ticked);
		if (is_ticked)
			gtk_label_set_text(GTK_LABEL(zone_ticks[zone]), TICKED);
		else
			gtk_label_set_text(GTK_LABEL(zone_ticks[zone]), NOT_TICKED);
	}
	g_strlcpy(text, "HEARD IN ANY CQ ZONE", sizeof(text));
	if (count > 0)
		g_snprintf(text, sizeof(text), "HEARD IN THESE CQ ZONES: %d", count);
	gtk_label_set_text(GTK_LABEL(zones_title), text);
}

static void zones_changed(void) {
	show_zones();
	show_chosen();
	owner.filter_changed();
}

static void on_zone_tap(GtkGestureMultiPress *gesture, gint presses, gdouble x, gdouble y,
		gpointer zone) {
	(void)gesture;
	(void)presses;
	(void)x;
	(void)y;
	chosen->filter.de_zones ^= SPOT_ZONE_BIT(GPOINTER_TO_INT(zone));
	zones_changed();
}

static void on_no_zones(GtkButton *button, gpointer unused) {
	(void)button;
	(void)unused;
	chosen->filter.de_zones = SPOT_ALL_ZONES;
	zones_changed();
}

static void open_zones(void) {
	show_zones();
	owner.show_page(CLUSTER_ZONES_PAGE);
}

static void set_host(const char *host) {
	if (!strcmp(host, chosen->host))
		return;
	g_strlcpy(chosen->host, host, sizeof(chosen->host));
	owner.link_changed();
}

static gboolean on_chip_pressed(GtkWidget *box, GdkEventButton *event, gpointer which) {
	const struct chip *chip = which;

	(void)box;
	// a double tap is two taps, and GTK tells of it once more
	if (event->type != GDK_BUTTON_PRESS || event->button != 1)
		return TRUE;
	switch (chip->choice) {
	case HOST_OFF:
		set_host("");
		break;
	case HOST_KNOWN:
		set_host(known_hosts[chip->n].host);
		break;
	case HOST_OTHER:
	case COMMANDS:
		open_text(chip->choice);
		return TRUE;
	case DE_ZONES:
		open_zones();
		return TRUE;
	case LOGGED:
		chosen->filter.is_logged_hidden = chip->n;
		owner.filter_changed();
		break;
	case AGE:
		chosen->filter.oldest_s = chip->n * SECONDS_A_MINUTE;
		owner.filter_changed();
		break;
	default:
		choose_bit(chip->choice, chip->n);
		owner.filter_changed();
	}
	show_chosen();
	return TRUE;
}

/* a text, typed */

// "dxc.example.net 7300" is dxc.example.net:7300
static int tidy_host(char *host) {
	char *port;
	char *at;

	g_strstrip(host);
	port = strpbrk(host, " :");
	if (port != NULL) {
		*port++ = ':';
		at = port + strspn(port, " :");
		memmove(port, at, strlen(at) + 1);
		if (port[0] == 0 || port[strspn(port, "0123456789")] != 0)
			return 0;
	}
	if (strlen(host) >= CLUSTER_HOST_ROOM)
		return 0;
	for (at = host; *at != 0; at++) {
		if (!g_ascii_isalnum(*at) && strchr(".-:", *at) == NULL)
			return 0;
	}
	return 1;
}

static void take_typed(void) {
	if (typed_for == HOST_OTHER) {
		if (!tidy_host(typed)) {
			gtk_label_set_text(GTK_LABEL(text_title), "THAT IS NOT A HOST AND ITS PORT");
			show_typed();
			return;
		}
		g_strlcpy(chosen->other_host, typed, sizeof(chosen->other_host));
		// saved even if the host in use stays as it was
		owner.filter_changed();
		set_host(typed);
	}
	else {
		g_strstrip(typed);
		if (strcmp(typed, chosen->commands)) {
			g_strlcpy(chosen->commands, typed, sizeof(chosen->commands));
			owner.link_changed();
		}
	}
	show_chosen();
	owner.show_page(CLUSTER_PAGE);
}

static void type_character(char c) {
	size_t length = strlen(typed);

	if (length + 1 >= sizeof(typed))
		return;
	typed[length] = c;
	typed[length + 1] = 0;
	show_typed();
}

static void on_typed_key(char key) {
	size_t length = strlen(typed);

	if (key == KEYBOARD_CLOSE)
		take_typed();
	else if (key != KEYBOARD_RUB_OUT)
		type_character(key);
	else if (length > 0) {
		typed[length - 1] = 0;
		show_typed();
	}
}

// a key of a keyboard plugged into the radio, on the typing screen
void cluster_page_key(const GdkEventKey *event) {
	guint32 character = gdk_keyval_to_unicode(event->keyval);

	if (event->keyval == GDK_KEY_Return || event->keyval == GDK_KEY_KP_Enter)
		on_typed_key(KEYBOARD_CLOSE);
	else if (event->keyval == GDK_KEY_BackSpace)
		on_typed_key(KEYBOARD_RUB_OUT);
	else if (event->keyval == GDK_KEY_Escape)
		owner.show_page(CLUSTER_PAGE);
	else if (character >= ' ' && character <= '~')
		type_character((char)character);
}

/* how the screens are made */

static void on_back(GtkButton *button, gpointer page) {
	(void)button;
	owner.show_page(page);
}

static GtkWidget *top_bar_new(const char *back_to, GtkWidget **its_title) {
	GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	GtkWidget *back = gtk_button_new_with_label("\u2190");

	set_class(back, "key", 1);
	set_class(back, "cluster-back", 1);
	gtk_widget_set_can_focus(back, FALSE);
	g_signal_connect(back, "clicked", G_CALLBACK(on_back), (gpointer)back_to);
	*its_title = gtk_label_new("");
	set_class(*its_title, "cluster-title", 1);
	gtk_label_set_ellipsize(GTK_LABEL(*its_title), PANGO_ELLIPSIZE_END);
	gtk_box_pack_start(GTK_BOX(bar), back, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(bar), *its_title, TRUE, TRUE, 0);
	return bar;
}

static void on_send_spot(GtkButton *button, gpointer unused) {
	(void)button;
	(void)unused;
	spot_page_open();
}

static GtkWidget *row_new(GtkWidget *page, const char *name) {
	GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	GtkWidget *label = gtk_label_new(name);
	GtkWidget *choices = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);

	set_class(label, "cluster-row-name", 1);
	gtk_label_set_xalign(GTK_LABEL(label), 0);
	gtk_box_set_homogeneous(GTK_BOX(choices), TRUE);
	gtk_box_pack_start(GTK_BOX(row), label, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(row), choices, TRUE, TRUE, 0);
	gtk_box_pack_start(GTK_BOX(page), row, TRUE, TRUE, 0);
	return choices;
}

static GtkWidget *chip_add(GtkWidget *row, const char *text, enum choice choice, int n) {
	struct chip *chip = &chips[chip_count];

	if (chip_count == CHIPS_MAX)
		return NULL;
	chip_count++;
	chip->choice = choice;
	chip->n = n;
	chip->box = gtk_event_box_new();
	chip->label = gtk_label_new(text);
	set_class(chip->box, "tile", 1);
	set_class(chip->label, "cluster-chip", 1);
	gtk_label_set_ellipsize(GTK_LABEL(chip->label), PANGO_ELLIPSIZE_END);
	gtk_container_add(GTK_CONTAINER(chip->box), chip->label);
	gtk_widget_add_events(chip->box, GDK_BUTTON_PRESS_MASK);
	g_signal_connect(chip->box, "button-press-event", G_CALLBACK(on_chip_pressed), chip);
	gtk_box_pack_start(GTK_BOX(row), chip->box, TRUE, TRUE, 0);
	return chip->box;
}

static void add_regions(GtkWidget *row, enum choice choice) {
	int i;

	chip_add(row, "ALL", choice, ALL);
	for (i = 0; i < SPOT_CONTINENTS; i++)
		chip_add(row, cluster_settings_continent_name(i), choice, i);
	// without the country file no station is anywhere
	gtk_widget_set_sensitive(row, owner.has_countries);
}

GtkWidget *cluster_page_new(const struct cluster_page_owner *its_owner) {
	GtkWidget *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	GtkWidget *rows = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	GtkWidget *send = gtk_button_new_with_label("SEND SPOT");
	GtkWidget *bar;
	GtkWidget *row;
	char text[LABEL_ROOM];
	int i;

	owner = *its_owner;
	chosen = owner.settings;
	bar = top_bar_new(owner.main_page, &title);
	set_class(send, "key", 1);
	set_class(send, "cluster-back", 1);
	gtk_widget_set_can_focus(send, FALSE);
	g_signal_connect(send, "clicked", G_CALLBACK(on_send_spot), NULL);
	gtk_box_pack_end(GTK_BOX(bar), send, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(page), bar, FALSE, FALSE, 0);
	gtk_box_set_homogeneous(GTK_BOX(rows), TRUE);
	gtk_box_pack_start(GTK_BOX(page), rows, TRUE, TRUE, 0);

	row = row_new(rows, "CLUSTER");
	chip_add(row, "OFF", HOST_OFF, 0);
	for (i = 0; i < KNOWN_HOSTS; i++)
		chip_add(row, known_hosts[i].name, HOST_KNOWN, i);
	chip_add(row, "OTHER", HOST_OTHER, 0);
	chip_add(row, "COMMANDS", COMMANDS, 0);

	row = row_new(rows, "BAND");
	chip_add(row, "ALL", BANDS, ALL);
	chip_add(row, "MINE", BANDS, MINE);
	for (i = 0; i < SPOT_BANDS; i++)
		chip_add(row, spot_band_name(i), BANDS, i);

	row = row_new(rows, "MODE");
	chip_add(row, "ALL", MODES, ALL);
	chip_add(row, "MINE", MODES, MINE);
	for (i = 0; i < SPOT_KINDS; i++)
		chip_add(row, cluster_settings_kind_name(i), MODES, i);

	row = row_new(rows, "DE");
	add_regions(row, DE_REGIONS);
	chip_add(row, "ZONES", DE_ZONES, 0);
	add_regions(row_new(rows, "DX"), DX_REGIONS);

	row = row_new(rows, "SHOW");
	chip_add(row, "LOGGED TOO", LOGGED, 0);
	chip_add(row, "NOT LOGGED", LOGGED, 1);
	for (i = 0; i < AGES; i++) {
		g_snprintf(text, sizeof(text), "%d MIN", ages_min[i]);
		chip_add(row, text, AGE, ages_min[i]);
	}
	return page;
}

GtkWidget *cluster_page_text_new(void) {
	GtkWidget *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);

	gtk_box_pack_start(GTK_BOX(page), top_bar_new(CLUSTER_PAGE, &text_title), FALSE, FALSE, 0);
	typed_label = gtk_label_new("");
	set_class(typed_label, "typed", 1);
	// the end of a long line of commands is what is being typed
	gtk_label_set_ellipsize(GTK_LABEL(typed_label), PANGO_ELLIPSIZE_START);
	gtk_box_pack_start(GTK_BOX(page), typed_label, FALSE, FALSE, 0);
	gtk_box_pack_end(GTK_BOX(page), keyboard_new_full("key", on_typed_key), TRUE, TRUE, 0);
	return page;
}

static GtkWidget *zone_new(int zone) {
	GtkWidget *box = gtk_event_box_new();
	GtkWidget *line = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	GtkWidget *tick = gtk_label_new(NOT_TICKED);
	GtkWidget *name;
	char text[LABEL_ROOM];

	g_snprintf(text, sizeof(text), "%2d  %s", zone, cluster_settings_zone_name(zone));
	name = gtk_label_new(text);
	set_class(box, "tile", 1);
	set_class(tick, "cluster-tick", 1);
	set_class(name, "cluster-zone-name", 1);
	gtk_label_set_xalign(GTK_LABEL(name), 0);
	gtk_label_set_ellipsize(GTK_LABEL(name), PANGO_ELLIPSIZE_END);
	gtk_box_pack_start(GTK_BOX(line), tick, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(line), name, TRUE, TRUE, 0);
	gtk_container_add(GTK_CONTAINER(box), line);
	owner.tell_taps(box, G_CALLBACK(on_zone_tap), GINT_TO_POINTER(zone));
	zone_boxes[zone] = box;
	zone_ticks[zone] = tick;
	return box;
}

GtkWidget *cluster_page_zones_new(void) {
	GtkWidget *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	GtkWidget *bar = top_bar_new(CLUSTER_PAGE, &zones_title);
	GtkWidget *none = gtk_button_new_with_label("NONE");
	GtkWidget *scroller = gtk_scrolled_window_new(NULL, NULL);
	GtkWidget *grid = gtk_grid_new();
	int zone;

	set_class(none, "key", 1);
	set_class(none, "cluster-back", 1);
	gtk_widget_set_can_focus(none, FALSE);
	g_signal_connect(none, "clicked", G_CALLBACK(on_no_zones), NULL);
	gtk_box_pack_end(GTK_BOX(bar), none, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(page), bar, FALSE, FALSE, 0);

	gtk_grid_set_column_homogeneous(GTK_GRID(grid), TRUE);
	for (zone = 1; zone <= CLUSTER_ZONES; zone++)
		gtk_grid_attach(GTK_GRID(grid), zone_new(zone), (zone - 1) % ZONE_COLUMNS,
			(zone - 1) / ZONE_COLUMNS, 1, 1);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroller), GTK_POLICY_NEVER,
		GTK_POLICY_ALWAYS);
	gtk_scrolled_window_set_overlay_scrolling(GTK_SCROLLED_WINDOW(scroller), FALSE);
	gtk_container_add(GTK_CONTAINER(scroller), grid);
	gtk_box_pack_start(GTK_BOX(page), scroller, TRUE, TRUE, 0);
	return page;
}

// what the link has to say, along the top
void cluster_page_say(const char *text) {
	if (title != NULL)
		gtk_label_set_text(GTK_LABEL(title), text);
}

void cluster_page_open(void) {
	show_chosen();
	owner.show_page(CLUSTER_PAGE);
}
