// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Ashhar Farhan
//
// logbook.c — the station's logbook, as zbitxv2 kept it.
//
// The logbook is zbitxv2's own file, sbitx.db, an SQLite database, in the
// radio's data folder, so that a station's log goes on from the one
// program to the other. Its table is zbitxv2's, and the names here are
// its columns':
//
//     logbook: id, mode, freq, qso_date, qso_time, callsign_sent, rst_sent,
//              exch_sent, callsign_recv, rst_recv, exch_recv, tx_id,
//              comments, and in later files deleted
//
// freq is in kHz, qso_date is 2026-04-08 and qso_time 0445, both UTC.
//
// logbook_add() puts in a new entry, as zbitxv2's logbook_add() did, with
// the callsign of the station that made it, ours, in callsign_sent. It is
// how a contact made in FT8 is logged; ft8_qso.c says when.
//
// The author's rule for a logbook was that an entry in it is never changed,
// but a bad one can be deleted. logbook_delete() takes one out for good, by
// its number, as zbitxv2 did. KK4DAS asked on 27 December 2026 that an entry
// can be edited too, on this fork.
//
// THE DETAILS
//
// KK4DAS asked for the other station's locator, state, QTH and operator's
// name, and for comments, to be kept with an entry. zbitxv2's table has only
// the comments, so these columns are put on the end of it, where programs
// that name the columns they want do not see them:
//
//     grid, state, qth, name, looked_up
//
// looked_up is empty in an entry QRZ.com has not been asked about, "yes" in
// one it has, and "-" in every entry that was there before the column was.
//
// logbook_open() adds the columns to a file that lacks them. It first copies
// the logbook to a file beside it, sbitx.db.before-details, and never over a
// copy that is there already: the next is sbitx.db.before-details-2. The
// columns are added all together or not at all. If either cannot be done the
// file is left as it was, the logbook works without the details, and
// logbook_has_details() says 0.
//
// logbook_get() reads one entry by its number. logbook_edit() is given the
// entry as it should be, and writes the fields that differ, in one statement,
// so that all are written or none. Only what differs is checked and written:
// an old entry with an odd date can still be given a name, and a comment
// longer than a row holds is not cut short by an edit of something else.
// logbook_fault() says what is wrong with a value, before it is written.
//
// logbook_to_look_up() gives the FT8 entries that have not been looked up, one
// after another. logbook_fill() writes a detail in an entry only if there is
// none and the entry has not been looked up, and logbook_looked_up() says that
// it now has been; log_requests.c says who asks.
//
// logbook_find() gives the newest entries, the newest first, leaving out
// those marked deleted. Given a callsign, or the beginning of one, it gives
// only the entries with stations whose callsign begins so, as zbitxv2's
// search did; capitals and small letters are the same to it. A file from
// before zbitxv2 had the "deleted" column is read without it.
//
// logbook_line() writes an entry as the line of text it is shown as, by the
// front panel and by the network's clients alike, the fields with a |
// between them in the order zbitxv2's panel showed them:
//
//     972|2026-04-08|04:45|7130|LSB|VU2XZ|59|59
//
// the entry's number in the logbook, the date and the time in UTC, the
// frequency in kHz, the mode, the other station's callsign, what was sent
// and what was received. The last two are the report, and the exchange
// after it if there was one: "-14 MK97".
//
// logbook_changes() counts the entries added and deleted since the program
// began, so that whoever shows the logbook can tell that what it shows is
// no longer what is there.
//
// The whole logbook can be taken away as an ADIF file, the format logging
// programs, LoTW and QRZ read: logbook_adif_header() is the file's first
// line, and logbook_adif_after() each entry's record, a line to an entry,
// the oldest first:
//
//     <CALL:5>VU2XZ <QSO_DATE:8>20260408 <TIME_ON:4>0445 <FREQ:5>7.130
//     <BAND:3>40m <MODE:3>SSB <SUBMODE:3>LSB <RST_SENT:2>59 <RST_RCVD:2>59
//     <STATION_CALLSIGN:6>VU2ESE <EOR>
//
// (on one line). The radio's modes are ADIF's: USB and LSB are SSB, CWR is
// CW, RADE1 and RADE2 are FreeDV's digital voice, and JTTY, which ADIF
// does not yet have, is MFSK as FT4 is. An exchange that is a grid, as FT8
// sends, is GRIDSQUARE (ours MY_GRIDSQUARE); any other is SRX_STRING (ours
// STX_STRING). A record has one GRIDSQUARE: the entry's locator, if it has
// one, and not the grid in the exchange. The details are STATE, QTH, NAME and
// COMMENT. logbook_count() says how many entries there are.
//
// It needs the SQLite library, as zbitxv2 did.
//
// For the thread that owns the controls.

#include <ctype.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <sqlite3.h>

#include "logbook.h"

#define TIME_DIGITS 4
#define HOUR_DIGITS 2
// room for every field at its longest, before the line is cut
#define WHOLE_LINE_MAX (12 * LOGBOOK_FIELD_MAX)

static unsigned long changes;

#define STATEMENT_MAX 512
// where a record's fields are in what is selected for it
#define ADIF_COMMENTS 11
#define ADIF_GRID 12
#define ADIF_FIELDS 16
#define ADIF_COMMENT_MAX 256
#define COPY_NAME ".before-details"
#define COPIES_MAX 9
#define PATH_ROOM 512
#define PAGES_ALL (-1)
#define DATE_LENGTH 10
#define MONTHS 12
#define FEBRUARY 2
#define HOURS 24
#define MINUTES 60

// a column of the table, and where it is in a row
struct column {
	const char *name;
	size_t at;
	int room;
	int is_detail;
};

#define SHORT_COLUMN(field) \
	{ #field, offsetof(struct logbook_row, field), LOGBOOK_FIELD_MAX, 0 }
#define DETAIL_COLUMN(field) \
	{ #field, offsetof(struct logbook_row, field), LOGBOOK_DETAIL_MAX, 1 }

static const struct column columns[] = {
	SHORT_COLUMN(mode), SHORT_COLUMN(freq), SHORT_COLUMN(qso_date),
	SHORT_COLUMN(qso_time), SHORT_COLUMN(rst_sent), SHORT_COLUMN(exch_sent),
	SHORT_COLUMN(callsign_recv), SHORT_COLUMN(rst_recv), SHORT_COLUMN(exch_recv),
	DETAIL_COLUMN(grid), DETAIL_COLUMN(state), DETAIL_COLUMN(qth), DETAIL_COLUMN(name),
	DETAIL_COLUMN(comments),
};
#define COLUMNS ((int)(sizeof(columns) / sizeof(columns[0])))

// what a file is given that lacks it; comments is lacking only in the files
// of before zbitxv2
struct added_column {
	const char *name;
	const char *usual;
};

static const struct added_column added_columns[] = {
	{ "comments", "" }, { "grid", "" }, { "state", "" }, { "qth", "" }, { "name", "" },
	{ "looked_up", "-" },
};
#define ADDED_COLUMNS ((int)(sizeof(added_columns) / sizeof(added_columns[0])))

static sqlite3 *db;
static int has_details;
static int has_comments;

static int has_column(const char *name) {
	sqlite3_stmt *found = NULL;
	int is_there = 0;

	if (sqlite3_prepare_v2(db, "select 1 from pragma_table_info('logbook') where name = ?;",
			-1, &found, NULL) != SQLITE_OK)
		return 0;
	sqlite3_bind_text(found, 1, name, -1, SQLITE_TRANSIENT);
	is_there = sqlite3_step(found) == SQLITE_ROW;
	sqlite3_finalize(found);
	return is_there;
}

static int has_every_column(void) {
	int i;

	for (i = 0; i < ADDED_COLUMNS; i++) {
		if (!has_column(added_columns[i].name))
			return 0;
	}
	return 1;
}

static int copy_to(const char *path) {
	sqlite3 *copy = NULL;
	sqlite3_backup *copying;
	int is_done = 0;

	if (sqlite3_open(path, &copy) == SQLITE_OK) {
		copying = sqlite3_backup_init(copy, "main", db, "main");
		if (copying != NULL) {
			is_done = sqlite3_backup_step(copying, PAGES_ALL) == SQLITE_DONE;
			if (sqlite3_backup_finish(copying) != SQLITE_OK)
				is_done = 0;
		}
	}
	if (sqlite3_close(copy) != SQLITE_OK)
		is_done = 0;
	if (!is_done)
		return -1;
	return 0;
}

// the copy is made under another name and then given its own, so that a
// copy cut short is never taken for a whole one
static int keep_a_copy(const char *path) {
	char unfinished[PATH_ROOM];
	char kept[PATH_ROOM];
	int n;

	if (snprintf(unfinished, sizeof(unfinished), "%s" COPY_NAME ".part", path)
			>= (int)sizeof(unfinished))
		return -1;
	snprintf(kept, sizeof(kept), "%s" COPY_NAME, path);
	for (n = 2; access(kept, F_OK) == 0; n++) {
		if (n > COPIES_MAX)
			return -1;
		snprintf(kept, sizeof(kept), "%s" COPY_NAME "-%d", path, n);
	}
	remove(unfinished);
	if (copy_to(unfinished) < 0 || rename(unfinished, kept) < 0) {
		remove(unfinished);
		return -1;
	}
	return 0;
}

static int add_the_columns(void) {
	char statement[STATEMENT_MAX];
	int i;

	if (sqlite3_exec(db, "begin immediate;", NULL, NULL, NULL) != SQLITE_OK)
		return -1;
	for (i = 0; i < ADDED_COLUMNS; i++) {
		if (has_column(added_columns[i].name))
			continue;
		snprintf(statement, sizeof(statement),
			"alter table logbook add column %s text default '%s';",
			added_columns[i].name, added_columns[i].usual);
		if (sqlite3_exec(db, statement, NULL, NULL, NULL) != SQLITE_OK) {
			sqlite3_exec(db, "rollback;", NULL, NULL, NULL);
			return -1;
		}
	}
	if (sqlite3_exec(db, "commit;", NULL, NULL, NULL) != SQLITE_OK) {
		sqlite3_exec(db, "rollback;", NULL, NULL, NULL);
		return -1;
	}
	return 0;
}

// opens the logbook; 0, or -1 if there is no such file. It is not made if
// it is not there
int logbook_open(const char *path) {
	logbook_close();
	if (sqlite3_open_v2(path, &db, SQLITE_OPEN_READWRITE, NULL) != SQLITE_OK) {
		logbook_close();
		return -1;
	}
	if (has_column("id") && !has_every_column() && keep_a_copy(path) == 0)
		add_the_columns();
	has_details = has_every_column();
	has_comments = has_column("comments");
	return 0;
}

void logbook_close(void) {
	if (db != NULL)
		sqlite3_close(db);
	db = NULL;
	has_details = 0;
	has_comments = 0;
}

int logbook_has_details(void) {
	return has_details;
}

static int is_kept(const struct column *column) {
	if (!strcmp(column->name, "comments"))
		return has_comments;
	return has_details || !column->is_detail;
}

static char *field_of(struct logbook_row *row, const struct column *column) {
	return (char *)row + column->at;
}

static const char *value_in(const struct logbook_row *row, const struct column *column) {
	return (const char *)row + column->at;
}

// the columns as a statement selects them, the id first; one the file does
// not have is an empty text
static void name_the_columns(char *names, int room) {
	int used = snprintf(names, room, "id");
	int i;

	for (i = 0; i < COLUMNS; i++) {
		if (is_kept(&columns[i]))
			used += snprintf(names + used, room - used, ", %s", columns[i].name);
		else
			used += snprintf(names + used, room - used, ", ''");
	}
}

// a column's text, cut to what a field holds; one that is empty in the file
// is an empty text
static void take_text(sqlite3_stmt *row, int column, char *field, int room) {
	const unsigned char *text = sqlite3_column_text(row, column);

	field[0] = 0;
	if (text != NULL)
		snprintf(field, room, "%s", (const char *)text);
}

static void take_row(sqlite3_stmt *found, struct logbook_row *row) {
	int i;

	row->id = sqlite3_column_int(found, 0);
	for (i = 0; i < COLUMNS; i++)
		take_text(found, i + 1, field_of(row, &columns[i]), columns[i].room);
}

// the statement that finds the entries, with the callsign's beginning put
// in where the ? is, so that no character in it can be taken for SQL
static sqlite3_stmt *prepare(const char *also, const char *callsign, int room) {
	char names[STATEMENT_MAX / 2];
	char statement[STATEMENT_MAX];
	sqlite3_stmt *prepared = NULL;

	name_the_columns(names, sizeof(names));
	snprintf(statement, sizeof(statement),
		"select %s from logbook where callsign_recv like ? || '%%' %s "
		"order by id desc limit %d;", names, also, room);
	if (sqlite3_prepare_v2(db, statement, -1, &prepared, NULL) != SQLITE_OK)
		return NULL;
	sqlite3_bind_text(prepared, 1, callsign, -1, SQLITE_TRANSIENT);
	return prepared;
}

// the newest entries, the newest first, no more than there is room for,
// with stations whose callsign begins as given; an empty beginning, or
// NULL, is every station. Says how many, or -1 if the logbook is not open
// or cannot be read
int logbook_find(const char *callsign, struct logbook_row *rows, int room) {
	sqlite3_stmt *found;
	int count = 0;

	if (db == NULL)
		return -1;
	if (callsign == NULL)
		callsign = "";
	found = prepare("and deleted = 0", callsign, room);
	if (found == NULL)
		found = prepare("", callsign, room);
	if (found == NULL)
		return -1;
	while (count < room && sqlite3_step(found) == SQLITE_ROW) {
		take_row(found, &rows[count]);
		count++;
	}
	sqlite3_finalize(found);
	return count;
}

// a report and its exchange, as they are shown together
static void join(char *joined, int room, const char *report, const char *exchange) {
	if (exchange[0] != 0)
		snprintf(joined, room, "%s %s", report, exchange);
	else
		snprintf(joined, room, "%s", report);
}

// 0445 is shown as 04:45; anything else as it is
static void show_time(char *shown, int room, const char *qso_time) {
	if (strlen(qso_time) == TIME_DIGITS)
		snprintf(shown, room, "%.2s:%s", qso_time, qso_time + HOUR_DIGITS);
	else
		snprintf(shown, room, "%s", qso_time);
}

// the entry as a line of text, cut to the room there is
void logbook_line(const struct logbook_row *row, char *line, int room) {
	char sent[2 * LOGBOOK_FIELD_MAX];
	char received[2 * LOGBOOK_FIELD_MAX];
	char at[LOGBOOK_FIELD_MAX];
	char whole[WHOLE_LINE_MAX];

	join(sent, sizeof(sent), row->rst_sent, row->exch_sent);
	join(received, sizeof(received), row->rst_recv, row->exch_recv);
	show_time(at, sizeof(at), row->qso_time);
	snprintf(whole, sizeof(whole), "%d|%s|%s|%s|%s|%s|%s|%s", row->id,
		row->qso_date, at, row->freq, row->mode, row->callsign_recv, sent, received);
	snprintf(line, room, "%.*s", room - 1, whole);
}

unsigned long logbook_changes(void) {
	return changes;
}

// takes the entry of that number out of the logbook; 0, or -1 if there
// was no such entry or the logbook could not be written
int logbook_delete(int id) {
	sqlite3_stmt *prepared = NULL;
	int is_done;

	if (db == NULL)
		return -1;
	if (sqlite3_prepare_v2(db, "delete from logbook where id = ?;", -1, &prepared, NULL)
			!= SQLITE_OK)
		return -1;
	sqlite3_bind_int(prepared, 1, id);
	is_done = sqlite3_step(prepared) == SQLITE_DONE;
	sqlite3_finalize(prepared);
	if (!is_done || sqlite3_changes(db) != 1)
		return -1;
	changes++;
	return 0;
}

// a new entry, with our callsign; the row's number is not used, the
// logbook gives the entry its own. Says the entry's number, or -1 if the
// logbook is not open or cannot be written
int logbook_add(const struct logbook_row *row, const char *callsign_sent) {
	char names[STATEMENT_MAX / 2] = "callsign_sent";
	char places[STATEMENT_MAX / 4] = "?";
	char statement[STATEMENT_MAX];
	sqlite3_stmt *prepared = NULL;
	int is_done;
	int place = 1;
	int i;

	if (db == NULL)
		return -1;
	for (i = 0; i < COLUMNS; i++) {
		if (!is_kept(&columns[i]))
			continue;
		strcat(names, ", ");
		strcat(names, columns[i].name);
		strcat(places, ", ?");
	}
	// left out, it would be "-", as in the entries of before
	if (has_details) {
		strcat(names, ", looked_up");
		strcat(places, ", ''");
	}
	snprintf(statement, sizeof(statement), "insert into logbook (%s) values (%s);", names,
		places);
	if (sqlite3_prepare_v2(db, statement, -1, &prepared, NULL) != SQLITE_OK)
		return -1;
	sqlite3_bind_text(prepared, place++, callsign_sent, -1, SQLITE_TRANSIENT);
	for (i = 0; i < COLUMNS; i++) {
		if (is_kept(&columns[i]))
			sqlite3_bind_text(prepared, place++, value_in(row, &columns[i]), -1,
				SQLITE_TRANSIENT);
	}
	is_done = sqlite3_step(prepared) == SQLITE_DONE;
	sqlite3_finalize(prepared);
	if (!is_done)
		return -1;
	changes++;
	return (int)sqlite3_last_insert_rowid(db);
}

// how many entries the logbook has, those marked deleted left out; -1 if
// it is not open or cannot be read
int logbook_count(void) {
	sqlite3_stmt *counted = NULL;
	int count = -1;

	if (db == NULL)
		return -1;
	if (sqlite3_prepare_v2(db, "select count(*) from logbook where deleted = 0;", -1,
			&counted, NULL) != SQLITE_OK
			&& sqlite3_prepare_v2(db, "select count(*) from logbook;", -1, &counted, NULL)
			!= SQLITE_OK)
		return -1;
	if (sqlite3_step(counted) == SQLITE_ROW)
		count = sqlite3_column_int(counted, 0);
	sqlite3_finalize(counted);
	return count;
}

const char *logbook_adif_header(void) {
	return "zbitxre logbook <ADIF_VER:5>3.1.4 <PROGRAMID:7>zbitxre <EOH>";
}

struct adif_band {
	int low_khz;
	int high_khz;
	const char *name;
};

static const struct adif_band adif_bands[] = {
	{ 1800, 2000, "160m" }, { 3500, 4000, "80m" }, { 5060, 5450, "60m" },
	{ 7000, 7300, "40m" }, { 10100, 10150, "30m" }, { 14000, 14350, "20m" },
	{ 18068, 18168, "17m" }, { 21000, 21450, "15m" }, { 24890, 24990, "12m" },
	{ 28000, 29700, "10m" }, { 50000, 54000, "6m" },
};

struct adif_mode {
	const char *ours;
	const char *mode;
	const char *submode;
};

static const struct adif_mode adif_modes[] = {
	{ "USB", "SSB", "USB" }, { "LSB", "SSB", "LSB" }, { "CWR", "CW", "" },
	{ "RADE1", "DIGITALVOICE", "FREEDV" }, { "RADE2", "DIGITALVOICE", "FREEDV" },
	{ "FT4", "MFSK", "FT4" }, { "JTTY", "MFSK", "JTTY" },
};

// a field put on the end of the record, if it has a value and there is room
static void adif_field(char *record, int room, const char *name, const char *value) {
	int used = (int)strlen(record);

	if (value[0] == 0 || used >= room)
		return;
	snprintf(record + used, room - used, "<%s:%d>%s ", name, (int)strlen(value), value);
}

// what is left of a text when all but its digits are taken out:
// 2026-04-08 is 20260408
static void only_digits(char *digits, int room, const char *text) {
	int n = 0;

	for (; *text != 0 && n < room - 1; text++)
		if (isdigit((unsigned char)*text))
			digits[n++] = *text;
	digits[n] = 0;
}

// a Maidenhead grid of four or six characters: MK97, MK97fa
static int is_grid(const char *text) {
	int length = (int)strlen(text);

	if (length != 4 && length != 6)
		return 0;
	if (toupper((unsigned char)text[0]) < 'A' || toupper((unsigned char)text[0]) > 'R'
			|| toupper((unsigned char)text[1]) < 'A' || toupper((unsigned char)text[1]) > 'R'
			|| !isdigit((unsigned char)text[2]) || !isdigit((unsigned char)text[3]))
		return 0;
	return length == 4 || (isalpha((unsigned char)text[4]) && isalpha((unsigned char)text[5]));
}

// a record is a line: a line end in a comment would end it
static void one_line(char *text) {
	for (; *text != 0; text++) {
		if (iscntrl((unsigned char)*text))
			*text = ' ';
	}
}

/* one entry, read and edited */

// one entry, or the first, of those a condition with a number in it is true of,
// those marked deleted left out
static int get_where(const char *condition, int number, struct logbook_row *row) {
	static const char *const kinds[] = { "and deleted = 0", "" };
	char names[STATEMENT_MAX / 2];
	char statement[STATEMENT_MAX];
	sqlite3_stmt *found = NULL;
	int is_there;
	int i;

	if (db == NULL)
		return -1;
	name_the_columns(names, sizeof(names));
	for (i = 0; found == NULL && i < (int)(sizeof(kinds) / sizeof(kinds[0])); i++) {
		snprintf(statement, sizeof(statement),
			"select %s from logbook where %s %s order by id limit 1;", names, condition,
			kinds[i]);
		if (sqlite3_prepare_v2(db, statement, -1, &found, NULL) != SQLITE_OK)
			found = NULL;
	}
	if (found == NULL)
		return -1;
	sqlite3_bind_int(found, 1, number);
	is_there = sqlite3_step(found) == SQLITE_ROW;
	if (is_there)
		take_row(found, row);
	sqlite3_finalize(found);
	if (!is_there)
		return -1;
	return 0;
}

// the entry of that number; 0, or -1 if there is none
int logbook_get(int id, struct logbook_row *row) {
	return get_where("id = ?", id, row);
}

// the next entry after the one numbered so (0 for the first) that FT8 logged
// and nobody has looked up; 0, or -1 if there is none
int logbook_to_look_up(int after, struct logbook_row *row) {
	if (!has_details)
		return -1;
	return get_where("id > ? and mode = 'FT8' and looked_up = ''", after, row);
}

static int are_digits(const char *text, int count) {
	int i;

	for (i = 0; i < count; i++) {
		if (!isdigit((unsigned char)text[i]))
			return 0;
	}
	return 1;
}

// 2026-04-08, and a day there is
static int is_date(const char *text) {
	static const int days[MONTHS] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
	int year, month, day, longest;

	if (strlen(text) != DATE_LENGTH || !are_digits(text, 4) || text[4] != '-'
			|| !are_digits(text + 5, 2) || text[7] != '-' || !are_digits(text + 8, 2))
		return 0;
	year = atoi(text);
	month = atoi(text + 5);
	day = atoi(text + 8);
	if (month < 1 || month > MONTHS)
		return 0;
	longest = days[month - 1];
	if (month == FEBRUARY && year % 4 == 0 && (year % 100 != 0 || year % 400 == 0))
		longest++;
	return day >= 1 && day <= longest;
}

// 0445
static int is_time(const char *text) {
	if (strlen(text) != TIME_DIGITS || !are_digits(text, TIME_DIGITS))
		return 0;
	return atoi(text) / 100 < HOURS && atoi(text) % 100 < MINUTES;
}

// 7130 or 7130.5
static int is_frequency(const char *text) {
	int points = 0;
	int i;

	for (i = 0; text[i] != 0; i++) {
		if (text[i] == '.')
			points++;
		else if (!isdigit((unsigned char)text[i]))
			return 0;
	}
	return points <= 1 && atof(text) > 0;
}

// what is wrong with a field's new value, or NULL
const char *logbook_fault(const char *column, const char *value) {
	if (!strcmp(column, "callsign_recv") && value[0] == 0)
		return "the entry needs a callsign";
	if (!strcmp(column, "mode") && value[0] == 0)
		return "the entry needs a mode";
	if (!strcmp(column, "qso_date") && !is_date(value))
		return "the date is to be as 2026-04-08";
	if (!strcmp(column, "qso_time") && !is_time(value))
		return "the time is to be as 0445";
	if (!strcmp(column, "freq") && !is_frequency(value))
		return "the frequency is to be in kHz, as 7130";
	if (!strcmp(column, "grid") && value[0] != 0 && !is_grid(value))
		return "the locator is to be as FM18 or FM18lv";
	// the fields of an entry's line have it between them
	if (strcmp(column, "comments") != 0 && strchr(value, '|') != NULL)
		return "a | cannot be in it";
	return NULL;
}

static int write_the_changes(int id, const struct logbook_row *edited,
		const int *is_changed) {
	char statement[STATEMENT_MAX] = "update logbook set ";
	const char *between = "";
	sqlite3_stmt *prepared = NULL;
	int is_done;
	int place = 1;
	int i;

	for (i = 0; i < COLUMNS; i++) {
		if (!is_changed[i])
			continue;
		strcat(statement, between);
		strcat(statement, columns[i].name);
		strcat(statement, " = ?");
		between = ", ";
	}
	strcat(statement, " where id = ?;");
	if (sqlite3_prepare_v2(db, statement, -1, &prepared, NULL) != SQLITE_OK)
		return -1;
	for (i = 0; i < COLUMNS; i++) {
		if (is_changed[i])
			sqlite3_bind_text(prepared, place++, value_in(edited, &columns[i]), -1,
				SQLITE_TRANSIENT);
	}
	sqlite3_bind_int(prepared, place, id);
	is_done = sqlite3_step(prepared) == SQLITE_DONE;
	sqlite3_finalize(prepared);
	if (!is_done || sqlite3_changes(db) != 1)
		return -1;
	return 0;
}

// the entry of that number is made as given, the row's own number not used;
// 0, also when nothing differs, or -1 with why, and then nothing is changed
int logbook_edit(int id, const struct logbook_row *edited, char *why, int room) {
	struct logbook_row now;
	struct logbook_row wanted = *edited;
	int is_changed[COLUMNS];
	const char *fault;
	int count = 0;
	int i;

	for (i = 0; wanted.callsign_recv[i] != 0; i++)
		wanted.callsign_recv[i] = (char)toupper((unsigned char)wanted.callsign_recv[i]);
	if (logbook_get(id, &now) < 0) {
		snprintf(why, room, "the entry is not in the logbook");
		return -1;
	}
	for (i = 0; i < COLUMNS; i++) {
		is_changed[i] = strcmp(value_in(&now, &columns[i]), value_in(&wanted, &columns[i])) != 0;
		if (!is_changed[i])
			continue;
		if (!is_kept(&columns[i])) {
			snprintf(why, room, "this logbook has no place for the details");
			return -1;
		}
		fault = logbook_fault(columns[i].name, value_in(&wanted, &columns[i]));
		if (fault != NULL) {
			snprintf(why, room, "%s", fault);
			return -1;
		}
		count++;
	}
	if (count == 0)
		return 0;
	if (write_the_changes(id, &wanted, is_changed) < 0) {
		snprintf(why, room, "the logbook could not be written");
		return -1;
	}
	changes++;
	return 0;
}

static const struct column *detail_named(const char *name) {
	int i;

	for (i = 0; i < COLUMNS; i++) {
		if (columns[i].is_detail && !strcmp(columns[i].name, name))
			return &columns[i];
	}
	return NULL;
}

// a column of an entry nobody has looked up is given a value, if it is empty.
// Says how many entries that was, or -1 if it could not be written
static int write_if_empty(int id, const char *column, const char *value) {
	char statement[STATEMENT_MAX];
	sqlite3_stmt *prepared = NULL;
	int is_done;

	snprintf(statement, sizeof(statement), "update logbook set %s = ? where id = ? "
		"and looked_up = '' and ifnull(%s, '') = '';", column, column);
	if (sqlite3_prepare_v2(db, statement, -1, &prepared, NULL) != SQLITE_OK)
		return -1;
	sqlite3_bind_text(prepared, 1, value, -1, SQLITE_TRANSIENT);
	sqlite3_bind_int(prepared, 2, id);
	is_done = sqlite3_step(prepared) == SQLITE_DONE;
	sqlite3_finalize(prepared);
	if (!is_done)
		return -1;
	return sqlite3_changes(db);
}

static int is_to_be_looked_up(int id) {
	struct logbook_row row;

	return has_details && get_where("id = ? and looked_up = ''", id, &row) == 0;
}

// a detail of an entry nobody has looked up; 0, also when there is one already,
// which is left, or -1 with why
int logbook_fill(int id, const char *column, const char *value, char *why, int room) {
	const char *fault = logbook_fault(column, value);
	int written;

	if (detail_named(column) == NULL)
		fault = "it is not a detail";
	else if (!is_to_be_looked_up(id))
		fault = "the entry is not one to be looked up";
	if (fault != NULL) {
		snprintf(why, room, "%s", fault);
		return -1;
	}
	if (value[0] == 0)
		return 0;
	written = write_if_empty(id, column, value);
	if (written < 0) {
		snprintf(why, room, "the logbook could not be written");
		return -1;
	}
	if (written > 0)
		changes++;
	return 0;
}

// the entry has been looked up, whatever was found; 0, or -1 with why
int logbook_looked_up(int id, char *why, int room) {
	if (!is_to_be_looked_up(id)) {
		snprintf(why, room, "the entry is not one to be looked up");
		return -1;
	}
	if (write_if_empty(id, "looked_up", "yes") != 1) {
		snprintf(why, room, "the logbook could not be written");
		return -1;
	}
	return 0;
}

// the next entry after the one numbered so (0 for the first) as an ADIF
// record, a line of text without its end. Says the entry's number, 0 if
// there is none after it, or -1 if the logbook cannot be read
int logbook_adif_after(int after, char *record, int room) {
	// what of an entry goes into its record, the comments and the details last
	static const char *const taken =
		"select id, mode, freq, qso_date, qso_time, callsign_sent, rst_sent, exch_sent, "
		"callsign_recv, rst_recv, exch_recv, %s, %s from logbook where id > ? %s "
		"order by id limit 1;";
	static const char *const kinds[] = { "and deleted = 0", "" };
	const char *comments = "''";
	const char *details = "'', '', '', ''";
	char statement[STATEMENT_MAX];
	sqlite3_stmt *found = NULL;
	char field[ADIF_FIELDS][LOGBOOK_FIELD_MAX * 4];
	char comment[ADIF_COMMENT_MAX];
	char digits[LOGBOOK_FIELD_MAX];
	char mhz[LOGBOOK_FIELD_MAX];
	const char *mode, *submode = "";
	double khz;
	int id, i, step;

	if (db == NULL || room < 1)
		return -1;
	if (has_comments)
		comments = "comments";
	if (has_details)
		details = "grid, state, qth, name";
	for (i = 0; found == NULL && i < (int)(sizeof(kinds) / sizeof(kinds[0])); i++) {
		snprintf(statement, sizeof(statement), taken, comments, details, kinds[i]);
		if (sqlite3_prepare_v2(db, statement, -1, &found, NULL) != SQLITE_OK)
			found = NULL;
	}
	if (found == NULL)
		return -1;
	sqlite3_bind_int(found, 1, after);
	step = sqlite3_step(found);
	if (step != SQLITE_ROW) {
		sqlite3_finalize(found);
		return step == SQLITE_DONE ? 0 : -1;
	}
	id = sqlite3_column_int(found, 0);
	for (i = 1; i < ADIF_FIELDS; i++) {
		take_text(found, i, field[i], sizeof(field[i]));
		one_line(field[i]);
	}
	take_text(found, ADIF_COMMENTS, comment, sizeof(comment));
	one_line(comment);
	sqlite3_finalize(found);

	record[0] = 0;
	adif_field(record, room, "CALL", field[8]);
	only_digits(digits, sizeof(digits), field[3]);
	adif_field(record, room, "QSO_DATE", digits);
	only_digits(digits, sizeof(digits), field[4]);
	adif_field(record, room, "TIME_ON", digits);
	khz = atof(field[2]);
	mhz[0] = 0;
	if (khz > 0)
		snprintf(mhz, sizeof(mhz), "%.6g", khz / 1000.0);
	adif_field(record, room, "FREQ", mhz);
	for (i = 0; i < (int)(sizeof(adif_bands) / sizeof(adif_bands[0])); i++)
		if (khz >= adif_bands[i].low_khz && khz <= adif_bands[i].high_khz)
			adif_field(record, room, "BAND", adif_bands[i].name);
	mode = field[1];
	for (i = 0; i < (int)(sizeof(adif_modes) / sizeof(adif_modes[0])); i++)
		if (!strcmp(field[1], adif_modes[i].ours)) {
			mode = adif_modes[i].mode;
			submode = adif_modes[i].submode;
		}
	adif_field(record, room, "MODE", mode);
	adif_field(record, room, "SUBMODE", submode);
	adif_field(record, room, "RST_SENT", field[6]);
	adif_field(record, room, "RST_RCVD", field[9]);
	adif_field(record, room, is_grid(field[7]) ? "MY_GRIDSQUARE" : "STX_STRING", field[7]);
	if (!is_grid(field[10]))
		adif_field(record, room, "SRX_STRING", field[10]);
	else if (field[ADIF_GRID][0] == 0)
		adif_field(record, room, "GRIDSQUARE", field[10]);
	adif_field(record, room, "GRIDSQUARE", field[ADIF_GRID]);
	adif_field(record, room, "STATION_CALLSIGN", field[5]);
	adif_field(record, room, "STATE", field[ADIF_GRID + 1]);
	adif_field(record, room, "QTH", field[ADIF_GRID + 2]);
	adif_field(record, room, "NAME", field[ADIF_GRID + 3]);
	adif_field(record, room, "COMMENT", comment);
	if ((int)strlen(record) + 6 > room)
		return -1;
	strcat(record, "<EOR>");
	return id;
}
