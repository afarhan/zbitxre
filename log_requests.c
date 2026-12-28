// SPDX-License-Identifier: GPL-3.0-or-later
//
// log_requests.c — an entry of the logbook read, edited and filled in by the
// network's clients, as KK4DAS asked on 27 December 2026. server.c gives this
// file the lines it does not know as its own, and sends what comes back; what
// is written to the logbook, and what is refused, logbook.c says.
//
// READING AN ENTRY
//
//     logget 972
//     LOG_FIELD 972 DATE 2026-04-08
//     LOG_FIELD 972 TIME 0445
//     ...
//     LOG_FIELD 972 COMMENT
//     LOG_FIELD_END 972
//
// a line to a field, one that is empty too, in the order of the table below.
// A client that asks for another before it is answered is sent the last.
//
// EDITING ONE
//
//     logset 972 NAME Hiram
//     logset 972 QTH Newington
//     logsave 972
//     LOG_SAVED 972
//
// A field goes in a line of its own, since a whole entry would not fit the
// line the radio takes. They are kept until logsave, which writes them
// together or not at all; if one of them was refused so is logsave, and all
// are to be sent again. What is kept is the fields and not the entry, so that
// a change somebody else made meanwhile to another field is not undone. A
// logset for another entry forgets those of the one before.
//
// The owner decided that an entry can be edited only while LOG_EDIT is ON,
// and it is OFF until it is turned on, each time the radio starts. The radio
// refuses, and not the client, so that this holds for every client.
//
// FILLING IN WHAT WAS LOGGED BY FT8
//
// FT8 logs a contact by itself, and a client that can ask QRZ.com about the
// station fills in the rest. The radio does not ask: its thread is not to
// wait for the internet.
//
//     logwants
//     LOG_WANT 973 W1AW FN31
//     logfill 973 NAME Hiram
//     logdone 973
//
// logwants is answered with each FT8 entry that has not been looked up, the
// oldest first, with the callsign and the grid heard, if there was one; and
// from then on the client is told of each as it is logged. logfill writes a
// detail only where there is none, and only until logdone says that the entry
// has been looked up, so it needs no LOG_EDIT: it cannot change what is in
// the logbook. A client that could not ask says no logdone, and is told of the
// entry again when it next sends logwants.
//
// A refusal is a line, ERROR, the request's word, and why.
//
// For the thread that owns the controls.

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "control.h"
#include "log_requests.h"
#include "logbook.h"
#include "server.h"

#define NO_ENTRY 0
#define WHY_ROOM 80
#define NAME_ROOM 16
#define GET_WORD "logget"
#define SET_WORD "logset"
#define SAVE_WORD "logsave"
#define WANTS_WORD "logwants"
#define FILL_WORD "logfill"
#define DONE_WORD "logdone"
#define EDIT_CONTROL "LOG_EDIT"

// a field as the clients name it, and where it is in the logbook
struct field {
	const char *name;
	const char *column;
	size_t at;
	int room;
	int is_detail;
};

#define FIELD(name, column) \
	{ name, #column, offsetof(struct logbook_row, column), LOGBOOK_FIELD_MAX, 0 }
#define DETAIL(name, column) \
	{ name, #column, offsetof(struct logbook_row, column), LOGBOOK_DETAIL_MAX, 1 }

static const struct field fields[] = {
	FIELD("DATE", qso_date), FIELD("TIME", qso_time), FIELD("FREQ", freq),
	FIELD("MODE", mode), FIELD("CALL", callsign_recv), FIELD("SENT", rst_sent),
	FIELD("NR", exch_sent), FIELD("RECV", rst_recv), FIELD("EXCH", exch_recv),
	DETAIL("GRID", grid), DETAIL("STATE", state), DETAIL("QTH", qth),
	DETAIL("NAME", name), DETAIL("COMMENT", comments),
};
#define FIELDS ((int)(sizeof(fields) / sizeof(fields[0])))

struct asker {
	// the entry to be sent, or NO_ENTRY
	int asked_for;
	// the entry being edited, or NO_ENTRY, and what of it has been set
	int edited;
	int is_refused;
	int is_set[FIELDS];
	struct logbook_row row;
	// whether it is told of the entries to look up, the last it was told of,
	// and how the logbook stood when there were no more
	int wants;
	int is_looking;
	int told_of;
	unsigned long changes;
};

static struct asker askers[SERVER_CLIENTS_MAX];

void log_requests_begin(int client) {
	memset(&askers[client], 0, sizeof(askers[client]));
}

static char *value_of(struct logbook_row *row, const struct field *field) {
	return (char *)row + field->at;
}

static const struct field *field_named(const char *name) {
	int i;

	for (i = 0; i < FIELDS; i++) {
		if (!strcmp(fields[i].name, name))
			return &fields[i];
	}
	return NULL;
}

static int is_editing_on(void) {
	const char *value = control_get(EDIT_CONTROL);

	return value != NULL && !strcmp(value, "ON");
}

// "972 NAME Hiram": the number, the field, and the value, which may be empty
// and may have spaces in it. The field, or NULL with why
static const struct field *read_a_field(const char *asked, int *id, const char **value,
		char *why, int room) {
	const struct field *field;
	char name[NAME_ROOM];
	int used = 0;

	if (sscanf(asked, "%d %15s%n", id, name, &used) != 2 || *id <= NO_ENTRY) {
		snprintf(why, room, "an entry's number, a field and its value");
		return NULL;
	}
	field = field_named(name);
	if (field == NULL) {
		snprintf(why, room, "an entry has no field %s", name);
		return NULL;
	}
	*value = asked + used;
	if (**value == ' ')
		(*value)++;
	if ((int)strlen(*value) >= field->room) {
		snprintf(why, room, "%s is too long", name);
		return NULL;
	}
	return field;
}

static int set_a_field(struct asker *asker, const char *asked, char *why, int room) {
	const struct field *field;
	const char *value;
	const char *fault;
	int id = NO_ENTRY;

	field = read_a_field(asked, &id, &value, why, room);
	if (id != asker->edited) {
		asker->edited = id;
		asker->is_refused = 0;
		memset(asker->is_set, 0, sizeof(asker->is_set));
	}
	if (field != NULL && !is_editing_on()) {
		snprintf(why, room, EDIT_CONTROL " is OFF");
		field = NULL;
	}
	if (field != NULL) {
		fault = logbook_fault(field->column, value);
		if (fault != NULL) {
			snprintf(why, room, "%s", fault);
			field = NULL;
		}
	}
	if (field == NULL) {
		asker->is_refused = 1;
		return -1;
	}
	snprintf(value_of(&asker->row, field), field->room, "%s", value);
	asker->is_set[field - fields] = 1;
	return 0;
}

static int save_the_fields(struct asker *asker, int id, char *why, int room) {
	struct logbook_row row;
	int edited = asker->edited;
	int i;

	asker->edited = NO_ENTRY;
	if (!is_editing_on()) {
		snprintf(why, room, EDIT_CONTROL " is OFF");
		return -1;
	}
	if (id == NO_ENTRY || id != edited) {
		snprintf(why, room, "nothing of that entry was set");
		return -1;
	}
	if (asker->is_refused) {
		snprintf(why, room, "a field was refused; nothing is changed");
		return -1;
	}
	if (logbook_get(id, &row) < 0) {
		snprintf(why, room, "the entry is not in the logbook");
		return -1;
	}
	for (i = 0; i < FIELDS; i++) {
		if (asker->is_set[i])
			snprintf(value_of(&row, &fields[i]), fields[i].room, "%s",
				value_of(&asker->row, &fields[i]));
	}
	return logbook_edit(id, &row, why, room);
}

static int fill_a_field(const char *asked, char *why, int room) {
	const struct field *field;
	const char *value;
	int id = NO_ENTRY;

	field = read_a_field(asked, &id, &value, why, room);
	if (field == NULL)
		return -1;
	if (!field->is_detail) {
		snprintf(why, room, "%s is not a detail", field->name);
		return -1;
	}
	return logbook_fill(id, field->column, value, why, room);
}

// what follows the word on the line, or NULL if the line is of another word
static const char *after_word(const char *line, const char *word) {
	size_t length = strlen(word);

	if (strncmp(line, word, length) != 0)
		return NULL;
	if (line[length] == 0)
		return line + length;
	if (line[length] != ' ')
		return NULL;
	return line + length + 1;
}

// a line from a client: 1 if it is one of these requests, and then the answer
// is a line to be sent, or empty; 0 if it is something else
int log_requests_took(int client, const char *line, char *answer, int room) {
	struct asker *asker = &askers[client];
	const char *word = NULL;
	const char *asked;
	char why[WHY_ROOM] = "";
	int result = 0;

	answer[0] = 0;
	if ((asked = after_word(line, GET_WORD)) != NULL) {
		asker->asked_for = atoi(asked);
		if (asker->asked_for <= NO_ENTRY) {
			asker->asked_for = NO_ENTRY;
			snprintf(answer, room, "ERROR " GET_WORD " an entry's number\n");
		}
		return 1;
	}
	if (after_word(line, WANTS_WORD) != NULL) {
		asker->wants = 1;
		asker->is_looking = 1;
		asker->told_of = NO_ENTRY;
		return 1;
	}
	if ((asked = after_word(line, SET_WORD)) != NULL) {
		word = SET_WORD;
		result = set_a_field(asker, asked, why, sizeof(why));
	} else if ((asked = after_word(line, SAVE_WORD)) != NULL) {
		word = SAVE_WORD;
		result = save_the_fields(asker, atoi(asked), why, sizeof(why));
		if (result == 0)
			snprintf(answer, room, "LOG_SAVED %d\n", atoi(asked));
	} else if ((asked = after_word(line, FILL_WORD)) != NULL) {
		word = FILL_WORD;
		result = fill_a_field(asked, why, sizeof(why));
	} else if ((asked = after_word(line, DONE_WORD)) != NULL) {
		word = DONE_WORD;
		result = logbook_looked_up(atoi(asked), why, sizeof(why));
	}
	if (word == NULL)
		return 0;
	if (result < 0)
		snprintf(answer, room, "ERROR %s %s\n", word, why);
	return 1;
}

static void write_the_entry(int id, char *text, int room) {
	struct logbook_row row;
	int used = 0;
	int i;

	if (logbook_get(id, &row) < 0) {
		snprintf(text, room, "ERROR " GET_WORD " the entry is not in the logbook\n");
		return;
	}
	for (i = 0; i < FIELDS; i++)
		used += snprintf(text + used, room - used, "LOG_FIELD %d %s %s\n", id,
			fields[i].name, value_of(&row, &fields[i]));
	snprintf(text + used, room - used, "LOG_FIELD_END %d\n", id);
}

// what a client is still to be sent, a whole entry or one to be looked up: 1
// with the text, its line ends in it, or 0 if there is nothing. The caller
// asks when it has room for LOG_REQUEST_TEXT_MAX, so that a client that is
// slow to take the logbook's list is not disconnected for asking
int log_requests_next(int client, char *text, int room) {
	struct asker *asker = &askers[client];
	struct logbook_row row;
	const char *grid;

	if (asker->asked_for != NO_ENTRY) {
		write_the_entry(asker->asked_for, text, room);
		asker->asked_for = NO_ENTRY;
		return 1;
	}
	if (!asker->wants)
		return 0;
	if (!asker->is_looking && asker->changes == logbook_changes())
		return 0;
	asker->changes = logbook_changes();
	asker->is_looking = logbook_to_look_up(asker->told_of, &row) == 0;
	if (!asker->is_looking)
		return 0;
	asker->told_of = row.id;
	grid = row.exch_recv;
	if (logbook_fault("grid", grid) != NULL)
		grid = "";
	snprintf(text, room, "LOG_WANT %d %s %s\n", row.id, row.callsign_recv, grid);
	return 1;
}
