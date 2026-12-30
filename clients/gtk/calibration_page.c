// SPDX-License-Identifier: GPL-3.0-or-later
//
// calibration_page.c — FREQ CAL: the radio's crystal checked against a known
// carrier, and set.
//
// Asked for by KK4DAS on 28 December 2026: a way to test the calibration of
// the Si5351's TCXO against WWV, or a signal such as a tinySA's, and to update
// it, from SET. The radio does the work, and crystal_control.c says how; the
// page only says what is wanted and shows what the radio says. It is on the
// radio's own screen only, as RECORDINGS is, since whoever sets the crystal
// should be at the radio and see what is on its antenna socket.
//
// Its rows:
//
//     CRYSTAL      25000869 Hz                       in use
//     REFERENCE    WWV 10 MHz                    >   what to listen to
//     TEST         LISTENING: 23 of 60 s             a press starts or stops it
//     RESULT       reads 1.2 Hz low (0.12 ppm); 40 dB, +/-0.08 Hz
//     UPDATE CAL   to 25000872 Hz                    SURE? and then sets it
//     PREVIOUS     25000850 Hz                       SURE? and then goes back
//
// They are worked as the other rows of SET are: a tap selects one, and a
// second, or the knob's press, does what it says. UPDATE CAL and PREVIOUS
// ask SURE? and forget it was asked after a few seconds. The rows are made
// once, and only what they say is changed, so that a tap is not lost when the
// radio says something meanwhile.
//
// The +/- is how steady the carrier was. There are six rows because six are
// what the radio's screen shows without scrolling.
//
// REFERENCE opens a list of WWV's and CHU's frequencies, and TINYSA and OTHER,
// whose frequency is typed. CHU sends on the upper sideband, with its carrier.
// The radio is told which it is, and says it with the result, so that what it
// prints tells a test of WWV from one of a tinySA on the same frequency.
//
// Leaving the page tells the radio, which goes back to where it was.

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "calibration_page.h"

#define TEXT_ROOM 96
#define WORD_ROOM 16
#define SECONDS_OF_A_TEST 60
#define SURE_FOR_MS 6000
#define HZ_PER_MHZ 1e6
#define HZ_PER_KHZ 1e3
#define MILLION 1e6
#define LOWEST_HZ 1e6
#define HIGHEST_HZ 30e6
// typed without its unit: at or above this it is in kHz
#define KHZ_FROM 1000
#define SMALLEST_SHOWN_HZ 0.05
#define RESULT_PARTS 6
#define NOTHING "-"

struct reference {
	const char *name;
	long hz;
	const char *source;
};

static const struct reference references[] = {
	{ "WWV 2.5 MHz", 2500000, "WWV" }, { "WWV 5 MHz", 5000000, "WWV" },
	{ "WWV 10 MHz", 10000000, "WWV" }, { "WWV 15 MHz", 15000000, "WWV" },
	{ "WWV 20 MHz", 20000000, "WWV" }, { "CHU 3.330 MHz", 3330000, "CHU" },
	{ "CHU 7.850 MHz", 7850000, "CHU" }, { "CHU 14.670 MHz", 14670000, "CHU" },
};
#define REFERENCES ((int)(sizeof(references) / sizeof(references[0])))

struct result {
	char word[WORD_ROOM];
	long carrier_hz;
	double off_ppm;
	double strength_db;
	double spread_hz;
	long crystal_hz;
};

static struct calibration_page_owner owner;
static GtkWidget *list;
static GtkWidget *reference_list;
static GtkWidget *crystal_value;
static GtkWidget *reference_value;
static GtkWidget *test_value;
static GtkWidget *result_value;
static GtkWidget *update_value;
static GtkWidget *previous_value;

static char reference_name[TEXT_ROOM] = "WWV 10 MHz";
static long reference_hz = 10000000;
static const char *reference_source = "WWV";
// whose frequency is being typed
static const char *typed_source = "OTHER";
// UPDATE CAL's or PREVIOUS's word to the radio, while it asks SURE?
static const char *to_be_sure_of = "";
static guint sure_timer;

static void show(GtkWidget *label, const char *text) {
	gtk_label_set_text(GTK_LABEL(label), text);
}

static int status_is(const char *word) {
	size_t length = strlen(word);
	const char *status = owner.value_of(CALIBRATION_STATUS_CONTROL);

	return !strncmp(status, word, length) && (status[length] == 0 || status[length] == ' ');
}

static int read_result(struct result *r) {
	return sscanf(owner.value_of(CALIBRATION_STATUS_CONTROL), "%15s %ld %lf %lf %lf %ld", r->word,
		&r->carrier_hz, &r->off_ppm, &r->strength_db, &r->spread_hz, &r->crystal_hz)
		== RESULT_PARTS;
}

static void crystals(long *now, long *before) {
	*now = 0;
	*before = 0;
	sscanf(owner.value_of(CALIBRATION_CRYSTAL_CONTROL), "%ld %ld", now, before);
}

static void show_crystals(void) {
	char text[TEXT_ROOM];
	long now;
	long before;

	crystals(&now, &before);
	snprintf(text, sizeof(text), "%ld Hz", now);
	show(crystal_value, text);
	snprintf(text, sizeof(text), "%ld Hz", before);
	if (before == 0)
		snprintf(text, sizeof(text), "none");
	if (!strcmp(to_be_sure_of, "PREVIOUS"))
		snprintf(text, sizeof(text), "SURE?  back to %ld Hz", before);
	show(previous_value, text);
}

static void show_test(void) {
	char text[TEXT_ROOM] = "press to start";
	long hz;
	int seconds = 0;

	if (status_is("LISTENING")) {
		sscanf(owner.value_of(CALIBRATION_STATUS_CONTROL), "%*s %ld %d", &hz, &seconds);
		snprintf(text, sizeof(text), "LISTENING: %d of %d s, press to stop", seconds,
			SECONDS_OF_A_TEST);
	}
	show(test_value, text);
}

static const char *what_is_wrong(const char *word) {
	if (!strcmp(word, "WEAK"))
		return "too weak: try another";
	if (!strcmp(word, "UNCLEAR"))
		return "no use: another carrier near it";
	if (!strcmp(word, "UNSTEADY"))
		return "no use: not steady";
	if (!strcmp(word, "STRONG"))
		return "too strong: turn it down";
	if (!strcmp(word, "CARD"))
		return "sound card not timed: test again";
	return NULL;
}

static void describe_off(const struct result *r, char *text, int room) {
	double off_hz = r->off_ppm * r->carrier_hz / MILLION;
	const char *way = "low";

	if (off_hz > 0)
		way = "high";
	if (fabs(off_hz) < SMALLEST_SHOWN_HZ)
		snprintf(text, room, "reads right, within 0.1 Hz");
	else
		snprintf(text, room, "reads %.1f Hz %s (%.2f ppm)", fabs(off_hz), way,
			fabs(r->off_ppm));
}

static void show_result(void) {
	char off[TEXT_ROOM] = NOTHING;
	char result[TEXT_ROOM * 2];
	char update[TEXT_ROOM] = "after a good test";
	struct result r;
	int is_result = read_result(&r);
	long now;
	long before;

	crystals(&now, &before);
	if (status_is("SPOILED"))
		snprintf(off, sizeof(off), "the radio was tuned: test again");
	if (status_is("IN_USE"))
		snprintf(off, sizeof(off), "%ld Hz is in use: TEST checks it", now);
	if (is_result) {
		describe_off(&r, off, sizeof(off));
		if (what_is_wrong(r.word) != NULL)
			snprintf(off, sizeof(off), "%s", what_is_wrong(r.word));
		if (!strcmp(r.word, "FAR"))
			snprintf(update, sizeof(update), "too far off: is the reference right?");
		if (!strcmp(r.word, "GOOD") && r.crystal_hz == now)
			snprintf(update, sizeof(update), "no need: it is right");
		else if (!strcmp(r.word, "GOOD") && !strcmp(to_be_sure_of, "SET"))
			snprintf(update, sizeof(update), "SURE?  to %ld Hz", r.crystal_hz);
		else if (!strcmp(r.word, "GOOD"))
			snprintf(update, sizeof(update), "to %ld Hz", r.crystal_hz);
	}
	snprintf(result, sizeof(result), "%s", off);
	if (is_result)
		snprintf(result, sizeof(result), "%s; %.0f dB, \u00b1%.2f Hz", off, r.strength_db,
			r.spread_hz);
	show(result_value, result);
	show(update_value, update);
}

void calibration_page_show(void) {
	if (list == NULL)
		return;
	show_crystals();
	show(reference_value, reference_name);
	show_test();
	show_result();
}

// the status line, where the radio's refusals go, is not on this page
void calibration_page_refused(const char *why) {
	if (list == NULL)
		return;
	calibration_page_show();
	show(result_value, why);
}

static void forget_sure(void) {
	to_be_sure_of = "";
	if (sure_timer != 0)
		g_source_remove(sure_timer);
	sure_timer = 0;
}

static gboolean on_sure_too_late(gpointer unused) {
	(void)unused;
	sure_timer = 0;
	to_be_sure_of = "";
	calibration_page_show();
	return G_SOURCE_REMOVE;
}

static void do_when_sure(const char *word) {
	int is_sure = !strcmp(to_be_sure_of, word);

	forget_sure();
	if (is_sure)
		owner.send(CALIBRATION_DO_CONTROL, word);
	else {
		to_be_sure_of = word;
		sure_timer = g_timeout_add(SURE_FOR_MS, on_sure_too_late, NULL);
	}
	calibration_page_show();
}

static void act_on_reference(gpointer unused) {
	(void)unused;
	forget_sure();
	owner.open_list(CALIBRATION_REFERENCES_PAGE, reference_list);
}

static void act_on_test(gpointer unused) {
	char text[TEXT_ROOM];

	(void)unused;
	forget_sure();
	snprintf(text, sizeof(text), "TEST %ld %s", reference_hz, reference_source);
	if (status_is("LISTENING"))
		snprintf(text, sizeof(text), "STOP");
	owner.send(CALIBRATION_DO_CONTROL, text);
}

static void act_on_update(gpointer unused) {
	struct result r;
	long now;
	long before;

	(void)unused;
	crystals(&now, &before);
	if (read_result(&r) && !strcmp(r.word, "GOOD") && r.crystal_hz != now)
		do_when_sure("SET");
}

static void act_on_previous(gpointer unused) {
	long now;
	long before;

	(void)unused;
	crystals(&now, &before);
	if (before != 0)
		do_when_sure("PREVIOUS");
}

// a result is of the reference it was taken with, and goes with it
static void choose(const char *name, long hz, const char *source) {
	snprintf(reference_name, sizeof(reference_name), "%s", name);
	reference_hz = hz;
	reference_source = source;
	owner.send(CALIBRATION_DO_CONTROL, "STOP");
	calibration_page_show();
	owner.show_page(CALIBRATION_PAGE);
}

static void act_on_choice(gpointer chosen) {
	const struct reference *r = chosen;

	choose(r->name, r->hz, r->source);
}

static void act_on_typed(gpointer source) {
	typed_source = source;
	owner.type_a_frequency();
}

void calibration_page_typed(const char *text) {
	char name[TEXT_ROOM];
	char *end;
	double hz = g_ascii_strtod(text, &end) * HZ_PER_MHZ;

	if (hz / HZ_PER_MHZ >= KHZ_FROM)
		hz = hz / HZ_PER_MHZ * HZ_PER_KHZ;
	if (end == text || *end != 0 || hz < LOWEST_HZ || hz > HIGHEST_HZ) {
		owner.show_page(CALIBRATION_PAGE);
		if (text[0] != 0)
			show(result_value, "that is not from 1 to 30 MHz");
		return;
	}
	snprintf(name, sizeof(name), "%s %.6f MHz", typed_source, hz / HZ_PER_MHZ);
	choose(name, lround(hz), typed_source);
}

static GtkWidget *add_row(const char *name, void (*act)(gpointer data), int opens_more) {
	GtkWidget *value;
	GtkWidget *row = owner.row_new(name, &value);

	if (opens_more)
		owner.row_add_arrow(row);
	owner.row_add(list, row, act, NULL);
	return value;
}

static void add_typed(const char *source) {
	GtkWidget *value;
	GtkWidget *row = owner.row_new(source, &value);

	show(value, "type its frequency");
	owner.row_add_arrow(row);
	owner.row_add(reference_list, row, act_on_typed, (gpointer)source);
}

void calibration_page_make(GtkWidget *page_list, GtkWidget *references_list,
		const struct calibration_page_owner *whose) {
	GtkWidget *value;
	GtkWidget *row;
	int i;

	owner = *whose;
	list = page_list;
	reference_list = references_list;
	crystal_value = add_row("CRYSTAL", NULL, 0);
	reference_value = add_row("REFERENCE", act_on_reference, 1);
	test_value = add_row("TEST", act_on_test, 0);
	result_value = add_row("RESULT", NULL, 0);
	update_value = add_row("UPDATE CAL", act_on_update, 0);
	previous_value = add_row("PREVIOUS", act_on_previous, 0);

	for (i = 0; i < REFERENCES; i++) {
		row = owner.row_new(references[i].name, &value);
		owner.row_add(reference_list, row, act_on_choice, (gpointer)&references[i]);
	}
	add_typed("TINYSA");
	add_typed("OTHER");
}

void calibration_page_open(void) {
	forget_sure();
	calibration_page_show();
	owner.open_list(CALIBRATION_PAGE, list);
}

void calibration_page_closed(void) {
	forget_sure();
	owner.send(CALIBRATION_DO_CONTROL, "CLOSE");
}
