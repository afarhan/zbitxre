// SPDX-License-Identifier: GPL-3.0-or-later
//
// qrz_answer.c — what QRZ.com answers, read, and what of it goes into the
// logbook. Nothing here asks QRZ for anything; qrz.c does.
//
// An answer is XML, by QRZ's specification 1.34:
//
//     <QRZDatabase version="1.34" xmlns="http://xmldata.qrz.com">
//       <Callsign>
//         <call>W1AW</call> <fname>Hiram</fname> <name>Maxim</name>
//         <addr2>Newington</addr2> <state>CT</state> <grid>FN31pr</grid> ...
//       </Callsign>
//       <Session>
//         <Key>...</Key> <SubExp>Wed Jan 1 12:34:03 2027</SubExp>
//         <Error>...</Error> <Message>...</Message>
//       </Session>
//     </QRZDatabase>
//
// QRZ may add to it at any time and in any order, so what is not known is passed
// over. An answer without a Key means that there is no session, or no more.
//
// WHAT GOES INTO THE LOGBOOK
//
// QRZ has where a station lives, and the logbook is of where it was. So:
//
//   - a callsign with a stroke, W1AW/4 or DL/W1AW, is looked up without what is
//     added, and only the name is taken.
//   - if a grid is known already, heard on the air or typed, and QRZ's does not
//     begin with the same four characters, the station is away from home, and
//     only the name is taken. So it is too if QRZ gives no grid to compare.
//   - else all are taken, QRZ's grid, which is mostly of six characters, too.
//
// QRZ says where its grid is from. One that is only the middle of a state or of
// a country is no grid, and is not used.
//
// The logbook is typed and exported in plain letters, so José is Jose. A name in
// letters that cannot be made so is left out.

#include <glib.h>
#include <string.h>

#include "qrz_answer.h"

#define CALLSIGN "Callsign"
#define SESSION "Session"
#define NOT_SUBSCRIBED "non-subscriber"
#define GRID_SHORT 4
#define GRID_LONG 6

struct part {
	const char *of;
	const char *name;
	size_t at;
};

#define PART(of, name, member) { of, name, offsetof(struct qrz_answer, member) }

static const struct part parts[] = {
	PART(SESSION, "Key", key), PART(SESSION, "Error", error),
	PART(SESSION, "Message", message), PART(SESSION, "SubExp", subscribed_until),
	PART(CALLSIGN, "call", call), PART(CALLSIGN, "fname", first_name),
	PART(CALLSIGN, "name", last_name), PART(CALLSIGN, "addr2", town),
	PART(CALLSIGN, "state", state), PART(CALLSIGN, "grid", grid),
	PART(CALLSIGN, "geoloc", grid_from),
};
#define PARTS ((int)(sizeof(parts) / sizeof(parts[0])))

struct reading {
	struct qrz_answer *answer;
	int is_qrz;
};

/* the XML */

static void on_element(GMarkupParseContext *context, const char *name, const char **keys,
		const char **values, gpointer data, GError **error) {
	struct reading *reading = data;

	(void)context;
	(void)keys;
	(void)values;
	(void)error;
	if (!strcmp(name, "QRZDatabase"))
		reading->is_qrz = 1;
}

// a text too long for its room is cut, though not within a character
static void cut_at_a_character(char *text, size_t room) {
	char *at = text + room - 1;

	if (strlen(text) < room)
		return;
	while (((unsigned char)*at & 0xC0) == 0x80)
		at--;
	*at = 0;
}

static void on_text(GMarkupParseContext *context, const char *text, gsize length,
		gpointer data, GError **error) {
	struct reading *reading = data;
	const GSList *inside = g_markup_parse_context_get_element_stack(context);
	const char *name;
	const char *of;
	char *copy;
	int i;

	(void)error;
	if (inside == NULL || inside->next == NULL)
		return;
	name = inside->data;
	of = inside->next->data;
	for (i = 0; i < PARTS; i++) {
		if (strcmp(parts[i].name, name) != 0 || strcmp(parts[i].of, of) != 0)
			continue;
		copy = g_strstrip(g_strndup(text, length));
		cut_at_a_character(copy, QRZ_TEXT_ROOM);
		g_strlcpy((char *)reading->answer + parts[i].at, copy, QRZ_TEXT_ROOM);
		g_free(copy);
	}
}

// whether it is an answer of QRZ's at all, and not some other page
int qrz_answer_read(const char *text, long length, struct qrz_answer *answer) {
	static const GMarkupParser parser = { .start_element = on_element, .text = on_text };
	struct reading reading = { .answer = answer };
	GMarkupParseContext *context;
	char *other = NULL;
	gsize used;
	int is_read;

	memset(answer, 0, sizeof(*answer));
	if (length <= 0)
		return 0;
	if (!g_utf8_validate(text, length, NULL)) {
		other = g_convert(text, length, "UTF-8", "ISO-8859-1", NULL, &used, NULL);
		if (other == NULL)
			return 0;
		text = other;
		length = (long)used;
	}
	context = g_markup_parse_context_new(&parser, 0, &reading, NULL);
	is_read = g_markup_parse_context_parse(context, text, length, NULL)
		&& g_markup_parse_context_end_parse(context, NULL) && reading.is_qrz;
	g_markup_parse_context_free(context);
	g_free(other);
	return is_read;
}

int qrz_answer_is_subscribed(const struct qrz_answer *answer) {
	return answer->subscribed_until[0] != 0
		&& g_ascii_strcasecmp(answer->subscribed_until, NOT_SUBSCRIBED) != 0;
}

/* what goes into the logbook */

static int is_callsign(const char *text) {
	int letters = 0;
	int digits = 0;

	for (; *text != 0; text++) {
		if (g_ascii_isalpha(*text))
			letters++;
		else if (g_ascii_isdigit(*text))
			digits++;
		else
			return 0;
	}
	return letters > 0 && digits > 0 && letters + digits >= 3;
}

// the callsign without what is added to it, W1AW of W1AW/4, DL/W1AW and
// VP2E/W1AW/P: the longest part, and of two as long the last. 0 if there is no
// callsign in it, such as <...>, which FT8 has for one it has not heard whole
int qrz_home_call(const char *callsign, char *home, int room) {
	char **pieces = g_strsplit(callsign, "/", -1);
	size_t longest = 0;
	int i;

	home[0] = 0;
	for (i = 0; pieces[i] != NULL; i++) {
		if (!is_callsign(pieces[i]) || strlen(pieces[i]) < longest
				|| (int)strlen(pieces[i]) >= room)
			continue;
		longest = strlen(pieces[i]);
		g_strlcpy(home, pieces[i], room);
	}
	g_strfreev(pieces);
	return longest > 0;
}

// FM18 or FM18lv
int qrz_is_grid(const char *text) {
	size_t length = strlen(text);
	int i;

	if (length != GRID_SHORT && length != GRID_LONG)
		return 0;
	for (i = 0; i < (int)length; i++) {
		if (i == 2 || i == 3) {
			if (!g_ascii_isdigit(text[i]))
				return 0;
		} else if (!g_ascii_isalpha(text[i])) {
			return 0;
		}
	}
	return g_ascii_toupper(text[0]) <= 'R' && g_ascii_toupper(text[1]) <= 'R'
		&& (length == GRID_SHORT || (g_ascii_toupper(text[4]) <= 'X'
			&& g_ascii_toupper(text[5]) <= 'X'));
}

// QRZ's grid as FM18lv, or empty if it has none that is the station's own. A
// longer one is cut to six
static void take_grid(const struct qrz_answer *answer, char *grid) {
	static const char *const of_no_use[] = { "state", "dxcc", "none" };
	int i;

	g_strlcpy(grid, answer->grid, GRID_LONG + 1);
	for (i = 0; i < (int)G_N_ELEMENTS(of_no_use); i++) {
		if (!g_ascii_strcasecmp(answer->grid_from, of_no_use[i]))
			grid[0] = 0;
	}
	if (!qrz_is_grid(grid)) {
		grid[0] = 0;
		return;
	}
	for (i = 0; grid[i] != 0; i++) {
		if (i < GRID_SHORT)
			grid[i] = g_ascii_toupper(grid[i]);
		else
			grid[i] = g_ascii_tolower(grid[i]);
	}
}

static int question_marks(const char *text) {
	int count = 0;

	for (; *text != 0; text++) {
		if (*text == '?')
			count++;
	}
	return count;
}

// in plain letters, one space between words, and without a |, which the radio
// has between the fields of an entry
static void take_text(const char *text, char *to) {
	char *plain = g_str_to_ascii(text, "C");
	int length = 0;
	int i;

	to[0] = 0;
	if (question_marks(plain) == question_marks(text)) {
		for (i = 0; plain[i] != 0 && length < QRZ_DETAIL_ROOM - 1; i++) {
			if (g_ascii_isgraph(plain[i]) && plain[i] != '|')
				to[length++] = plain[i];
			else if (length > 0 && to[length - 1] != ' ')
				to[length++] = ' ';
		}
		to[length] = 0;
		g_strchomp(to);
	}
	g_free(plain);
}

// what is known of the station with that callsign: what QRZ says, as far as it
// is of where the station was. grid_known is the grid heard or typed, or empty.
// 0 if only the name is taken, since the station may be away from home
int qrz_answer_details(const struct qrz_answer *answer, const char *callsign,
		const char *grid_known, struct qrz_details *details) {
	char grid[GRID_LONG + 1];
	char *name = g_strconcat(answer->first_name, " ", answer->last_name, NULL);

	memset(details, 0, sizeof(*details));
	take_text(name, details->name);
	g_free(name);
	if (strchr(callsign, '/') != NULL)
		return 0;
	take_grid(answer, grid);
	if (grid_known[0] != 0 && g_ascii_strncasecmp(grid, grid_known, GRID_SHORT) != 0)
		return 0;
	g_strlcpy(details->grid, grid, sizeof(details->grid));
	take_text(answer->state, details->state);
	take_text(answer->town, details->qth);
	return 1;
}

// a detail by its name on the screen and to the radio, or empty if QRZ has no
// such detail
const char *qrz_detail_named(const struct qrz_details *details, const char *name) {
	if (!strcmp(name, "GRID"))
		return details->grid;
	if (!strcmp(name, "STATE"))
		return details->state;
	if (!strcmp(name, "QTH"))
		return details->qth;
	if (!strcmp(name, "NAME"))
		return details->name;
	return "";
}
