// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Ashhar Farhan
//
// test_logbook.c — the logbook read: the newest entries, the newest
// first, without the deleted ones. It makes a logbook of its own in
// build/, with zbitxv2's table, and needs no radio. Then the stations' details:
// the columns put into an older file, the copy made first, an entry read and
// edited, and the details in the ADIF file.

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <sqlite3.h>

#include "logbook.h"

#define LOGBOOK_PATH "build/test_logbook.db"
#define OLD_LOGBOOK_PATH "build/test_logbook_old.db"
#define ROWS 8
#define ADIF_RECORD_MAX LOGBOOK_ADIF_MAX
#define DETAILS_PATH "build/test_logbook_details.db"
#define COPIES 9
#define PATH_ROOM 96
#define WHY_ROOM 80
#define LONG_COMMENT 200

static int checks_failed;

static void expect(int ok, const char *what) {
	if (ok) {
		printf("  ok      %s\n", what);
		return;
	}
	printf("  FAILED  %s\n", what);
	checks_failed++;
}

static void copy_name(char *name, int room, const char *path, int n) {
	if (n == 1)
		snprintf(name, room, "%s.before-details", path);
	else
		snprintf(name, room, "%s.before-details-%d", path, n);
}

static void remove_the_copies(const char *path) {
	char name[PATH_ROOM];
	int n;

	for (n = 1; n <= COPIES; n++) {
		copy_name(name, sizeof(name), path, n);
		remove(name);
	}
}

static void make_a_logbook(const char *path, const char *statements) {
	sqlite3 *db;

	remove(path);
	remove_the_copies(path);
	if (sqlite3_open(path, &db) != SQLITE_OK
			|| sqlite3_exec(db, statements, NULL, NULL, NULL) != SQLITE_OK) {
		printf("the test's own logbook could not be made\n");
		exit(EXIT_FAILURE);
	}
	sqlite3_close(db);
}

// one value out of the file, read past logbook.c
static void ask_the_file(const char *path, const char *question, char *answer, int room) {
	sqlite3 *db;
	sqlite3_stmt *asked = NULL;

	snprintf(answer, room, "no answer");
	if (sqlite3_open_v2(path, &db, SQLITE_OPEN_READONLY, NULL) == SQLITE_OK
			&& sqlite3_prepare_v2(db, question, -1, &asked, NULL) == SQLITE_OK
			&& sqlite3_step(asked) == SQLITE_ROW && sqlite3_column_text(asked, 0) != NULL)
		snprintf(answer, room, "%s", (const char *)sqlite3_column_text(asked, 0));
	sqlite3_finalize(asked);
	sqlite3_close(db);
}

static int says(const char *path, const char *question, const char *answer) {
	char heard[LONG_COMMENT * 2];

	ask_the_file(path, question, heard, sizeof(heard));
	return !strcmp(heard, answer);
}

// a logbook as sbitx v5.4 leaves it: comments and columns of its own, none
// of the details, and none called deleted
static void make_a_details_logbook(void) {
	make_a_logbook(DETAILS_PATH,
		"CREATE TABLE logbook (id INTEGER PRIMARY KEY AUTOINCREMENT NOT NULL, mode TEXT, "
		"freq TEXT, qso_date TEXT, qso_time TEXT, callsign_sent TEXT, rst_sent TEXT, "
		"exch_sent TEXT DEFAULT \"\", callsign_recv TEXT, rst_recv TEXT, "
		"exch_recv TEXT DEFAULT \"\", tx_id TEXT DEFAULT \"\", comments TEXT DEFAULT \"\", "
		"tx_power TEXT DEFAULT \"\");"
		"INSERT INTO logbook (mode, freq, qso_date, qso_time, callsign_sent, rst_sent, "
		"exch_sent, callsign_recv, rst_recv, exch_recv, tx_power) VALUES "
		"('FT8', '7074', '2023-04-04', '1154', 'KK4DAS', '-15', 'FM18', 'W1AW', '-21', "
		"'FN31', '40'),"
		"('LSB', '7200', 'long ago', '', 'KK4DAS', '59', '', 'K1ABC', '59', '', '');"
		"UPDATE logbook SET comments = substr(hex(zeroblob(200)), 1, 200) WHERE id = 2;");
}

static void check_the_columns_are_added(void) {
	char name[PATH_ROOM];
	FILE *in_the_way;
	int n;

	make_a_details_logbook();
	expect(logbook_open(DETAILS_PATH) == 0 && logbook_has_details(),
		"an older logbook is given the columns of the details");
	expect(says(DETAILS_PATH, "select count(*) from logbook where grid = '' and state = '' "
			"and qth = '' and name = '' and looked_up = '-';", "2")
		&& says(DETAILS_PATH, "select tx_power || callsign_recv from logbook where id = 1;",
			"40W1AW"),
		"the entries that were there have them empty, and keep what they had");
	copy_name(name, sizeof(name), DETAILS_PATH, 1);
	expect(says(name, "select count(*) from logbook;", "2")
		&& says(name, "select count(*) from pragma_table_info('logbook') "
			"where name = 'grid';", "0"),
		"and a whole copy of the logbook as it was is beside it");
	logbook_close();
	copy_name(name, sizeof(name), DETAILS_PATH, 2);
	expect(logbook_open(DETAILS_PATH) == 0 && logbook_has_details()
		&& access(name, F_OK) != 0,
		"opened again, it is not copied again");
	logbook_close();

	make_a_details_logbook();
	copy_name(name, sizeof(name), DETAILS_PATH, 1);
	in_the_way = fopen(name, "w");
	fputs("an earlier copy", in_the_way);
	fclose(in_the_way);
	logbook_open(DETAILS_PATH);
	logbook_close();
	in_the_way = fopen(name, "r");
	expect(fgetc(in_the_way) == 'a', "a copy that is there already is not written over");
	fclose(in_the_way);
	copy_name(name, sizeof(name), DETAILS_PATH, 2);
	expect(says(name, "select count(*) from logbook;", "2"), "the new one has the next name");

	make_a_details_logbook();
	for (n = 1; n <= COPIES; n++) {
		copy_name(name, sizeof(name), DETAILS_PATH, n);
		in_the_way = fopen(name, "w");
		fclose(in_the_way);
	}
	expect(logbook_open(DETAILS_PATH) == 0 && !logbook_has_details()
		&& says(DETAILS_PATH, "select count(*) from pragma_table_info('logbook') "
			"where name = 'grid';", "0"),
		"where no copy can be made, the logbook opens and is left as it was");
}

// goes on from the logbook that could not be given the details
static void check_without_the_details(void) {
	struct logbook_row row;
	struct logbook_row rows[ROWS];
	char record[ADIF_RECORD_MAX];
	char why[WHY_ROOM] = "";

	expect(logbook_find("", rows, ROWS) == 2 && rows[1].grid[0] == 0
		&& logbook_adif_after(0, record, sizeof(record)) == 1,
		"without the details it is still read, and taken away as ADIF");
	expect(logbook_get(1, &row) == 0, "and an entry is got");
	expect(logbook_add(&row, "KK4DAS") == 3 && logbook_find("", rows, ROWS) == 3,
		"and one is added");
	snprintf(row.name, sizeof(row.name), "Hiram");
	expect(logbook_edit(1, &row, why, sizeof(why)) < 0 && why[0] != 0,
		"but an edit that gives a detail is refused, and it is said why");
	row.name[0] = 0;
	snprintf(row.rst_sent, sizeof(row.rst_sent), "-01");
	expect(logbook_edit(1, &row, why, sizeof(why)) == 0
		&& says(DETAILS_PATH, "select rst_sent from logbook where id = 1;", "-01"),
		"and one of the other fields is made");
	logbook_close();
}

static void check_editing(void) {
	static const struct {
		size_t at;
		const char *value;
		const char *what;
	} bad[] = {
		{ offsetof(struct logbook_row, callsign_recv), "", "no callsign" },
		{ offsetof(struct logbook_row, mode), "", "no mode" },
		{ offsetof(struct logbook_row, qso_date), "2026-02-29", "a day there is not" },
		{ offsetof(struct logbook_row, qso_date), "26-2-9", "a date cut short" },
		{ offsetof(struct logbook_row, qso_time), "2460", "a time there is not" },
		{ offsetof(struct logbook_row, qso_time), "04:45", "a time with a colon" },
		{ offsetof(struct logbook_row, freq), "7.1.3", "a frequency with two points" },
		{ offsetof(struct logbook_row, freq), "0", "no frequency" },
		{ offsetof(struct logbook_row, grid), "ZZ99", "a locator there is not" },
	};
	struct logbook_row row;
	struct logbook_row wrong;
	struct logbook_row again;
	char why[WHY_ROOM];
	char what[LONG_COMMENT];
	unsigned long changes;
	int i;

	make_a_details_logbook();
	logbook_open(DETAILS_PATH);
	expect(logbook_get(99, &row) < 0, "an entry that is not there is not got");
	expect(logbook_get(1, &row) == 0 && row.id == 1 && !strcmp(row.callsign_recv, "W1AW")
		&& !strcmp(row.exch_recv, "FN31"), "one that is there is, by its number");

	changes = logbook_changes();
	expect(logbook_edit(1, &row, why, sizeof(why)) == 0 && logbook_changes() == changes,
		"an edit that changes nothing is no change");
	snprintf(row.callsign_recv, sizeof(row.callsign_recv), "w1aw/4");
	snprintf(row.qso_date, sizeof(row.qso_date), "2024-02-29");
	snprintf(row.grid, sizeof(row.grid), "FM18lv");
	snprintf(row.state, sizeof(row.state), "VA");
	snprintf(row.qth, sizeof(row.qth), "Reston");
	snprintf(row.name, sizeof(row.name), "O'Brien; drop table logbook");
	snprintf(row.comments, sizeof(row.comments), "Good signal, 73");
	expect(logbook_edit(1, &row, why, sizeof(why)) == 0 && logbook_changes() == changes + 1,
		"an entry is edited, and it is a change of the logbook");
	logbook_close();
	logbook_open(DETAILS_PATH);
	expect(logbook_get(1, &again) == 0 && !strcmp(again.callsign_recv, "W1AW/4")
		&& !strcmp(again.qso_date, "2024-02-29") && !strcmp(again.grid, "FM18lv")
		&& !strcmp(again.state, "VA") && !strcmp(again.qth, "Reston")
		&& !strcmp(again.name, row.name) && !strcmp(again.comments, row.comments)
		&& !strcmp(again.rst_recv, "-21"),
		"opened again it is as edited, the callsign in capitals, the rest as it was");
	expect(says(DETAILS_PATH, "select tx_power || callsign_sent from logbook where id = 1;",
			"40KK4DAS")
		&& says(DETAILS_PATH, "select callsign_recv from logbook where id = 2;", "K1ABC"),
		"what a row does not hold is not touched, nor is another entry");

	for (i = 0; i < (int)(sizeof(bad) / sizeof(bad[0])); i++) {
		wrong = again;
		snprintf(wrong.qth, sizeof(wrong.qth), "Elsewhere");
		snprintf((char *)&wrong + bad[i].at, LOGBOOK_FIELD_MAX, "%s", bad[i].value);
		why[0] = 0;
		snprintf(what, sizeof(what), "%s is refused, and nothing is written", bad[i].what);
		expect(logbook_edit(1, &wrong, why, sizeof(why)) < 0 && why[0] != 0
			&& says(DETAILS_PATH, "select qth from logbook where id = 1;", "Reston"), what);
	}

	expect(logbook_get(2, &row) == 0, "an entry with an odd date is got");
	snprintf(row.name, sizeof(row.name), "Ana");
	expect(logbook_edit(2, &row, why, sizeof(why)) == 0
		&& says(DETAILS_PATH, "select name || qso_date from logbook where id = 2;",
			"Analong ago"), "and can be given a name, its date left");
	expect(says(DETAILS_PATH, "select length(comments) from logbook where id = 2;", "200"),
		"and its long comment is not cut short");
	expect(logbook_edit(99, &row, why, sizeof(why)) < 0, "nor is one that is not there edited");
}

// goes on from the logbook that was edited
static void check_the_details_in_adif(void) {
	struct logbook_row full;
	char record[ADIF_RECORD_MAX];
	const char *first;
	int id;
	int i;

	expect(logbook_adif_after(0, record, sizeof(record)) == 1
		&& strstr(record, "<GRIDSQUARE:6>FM18lv <STATION_CALLSIGN:6>KK4DAS <STATE:2>VA "
			"<QTH:6>Reston ") != NULL
		&& strstr(record, "<COMMENT:15>Good signal, 73 <EOR>") != NULL,
		"the details are in the entry's record");
	first = strstr(record, "<GRIDSQUARE:");
	expect(first != NULL && strstr(first + 1, "<GRIDSQUARE:") == NULL
		&& strstr(record, "FN31") == NULL,
		"with one locator, the entry's own and not the exchange's");
	expect(logbook_adif_after(1, record, sizeof(record)) == 2
		&& strstr(record, "<COMMENT:200>") != NULL, "a long comment goes whole");

	memset(&full, 'M', sizeof(full));
	for (i = 0; i < (int)sizeof(full); i++) {
		if ((i - (int)offsetof(struct logbook_row, mode)) % LOGBOOK_FIELD_MAX
				== LOGBOOK_FIELD_MAX - 1 && i < (int)offsetof(struct logbook_row, grid))
			((char *)&full)[i] = 0;
	}
	full.grid[LOGBOOK_DETAIL_MAX - 1] = 0;
	full.state[LOGBOOK_DETAIL_MAX - 1] = 0;
	full.qth[LOGBOOK_DETAIL_MAX - 1] = 0;
	full.name[LOGBOOK_DETAIL_MAX - 1] = 0;
	full.comments[LOGBOOK_DETAIL_MAX - 1] = 0;
	id = logbook_add(&full, "KK4DAS");
	expect(id == 3 && logbook_adif_after(2, record, sizeof(record)) == 3
		&& strcmp(record + strlen(record) - strlen("<EOR>"), "<EOR>") == 0,
		"an entry with every field full is a whole record");
	expect(says(DETAILS_PATH, "select looked_up = '' from logbook where id = 3;", "1"),
		"a new entry is one that has not been looked up");
	logbook_close();
	remove(DETAILS_PATH);
	remove_the_copies(DETAILS_PATH);
}

int main(void) {
	struct logbook_row rows[ROWS];
	char record[ADIF_RECORD_MAX];
	int count;

	expect(logbook_find("", rows, ROWS) < 0, "with no logbook open there is nothing to read");
	expect(logbook_open("build/no_such_folder/sbitx.db") < 0, "a logbook that is not there does not open");

	make_a_logbook(LOGBOOK_PATH,
		"CREATE TABLE logbook (id INTEGER PRIMARY KEY AUTOINCREMENT NOT NULL, mode TEXT, "
		"freq TEXT, qso_date TEXT, qso_time TEXT, callsign_sent TEXT, rst_sent TEXT, "
		"exch_sent TEXT DEFAULT \"\", callsign_recv TEXT, rst_recv TEXT, "
		"exch_recv TEXT DEFAULT \"\", tx_id TEXT DEFAULT \"\", comments TEXT DEFAULT \"\", "
		"deleted default 0);"
		"INSERT INTO logbook (mode, freq, qso_date, qso_time, callsign_sent, rst_sent, "
		"exch_sent, callsign_recv, rst_recv, exch_recv) VALUES "
		"('FT8', '7074', '2023-04-04', '1154', 'VU2ESE', '-15', 'MK97', 'YG9DFZ', '-21', 'OI33'),"
		"('CW', '7030', '2023-04-05', '0101', 'VU2ESE', '599', '', 'DELETED', '599', ''),"
		"('LSB', '7130', '2026-04-08', '0445', 'VU2ESE', '59', '', 'VU2XZ', '59', '');"
		"UPDATE logbook SET deleted = 1 WHERE callsign_recv = 'DELETED';"
		"UPDATE logbook SET exch_recv = NULL WHERE callsign_recv = 'VU2XZ';");
	expect(logbook_open(LOGBOOK_PATH) == 0, "zbitxv2's logbook opens");
	count = logbook_find("", rows, ROWS);
	expect(count == 2, "of three entries the deleted one is left out");
	expect(rows[0].id == 3 && strcmp(rows[0].callsign_recv, "VU2XZ") == 0
		&& strcmp(rows[0].mode, "LSB") == 0 && strcmp(rows[0].freq, "7130") == 0
		&& strcmp(rows[0].qso_date, "2026-04-08") == 0 && strcmp(rows[0].qso_time, "0445") == 0
		&& strcmp(rows[0].rst_sent, "59") == 0 && rows[0].exch_recv[0] == 0,
		"the newest is first, with its fields, an empty one as an empty text");
	expect(rows[1].id == 1 && strcmp(rows[1].callsign_recv, "YG9DFZ") == 0
		&& strcmp(rows[1].exch_sent, "MK97") == 0 && strcmp(rows[1].rst_recv, "-21") == 0,
		"and the older one after it");
	expect(logbook_find(NULL, rows, 1) == 1 && rows[0].id == 3,
		"asked for one, it gives the newest");
	expect(logbook_find("YG9", rows, ROWS) == 1 && strcmp(rows[0].callsign_recv, "YG9DFZ") == 0,
		"given the beginning of a callsign, it gives the entries with that station");
	expect(logbook_find("vu2", rows, ROWS) == 1 && rows[0].id == 3,
		"small letters find it as capitals do");
	expect(logbook_find("2XZ", rows, ROWS) == 0, "the middle of a callsign finds nothing");
	expect(logbook_find("DEL", rows, ROWS) == 0, "nor is a deleted entry found");
	expect(logbook_find("x'; drop table logbook; --", rows, ROWS) == 0
		&& logbook_find("", rows, ROWS) == 2,
		"and what is searched for is never taken for anything but a callsign");

	expect(logbook_delete(1) == 0 && logbook_find("", rows, ROWS) == 1 && rows[0].id == 3,
		"an entry is deleted by its number, and is no longer found");
	expect(logbook_delete(1) < 0 && logbook_delete(99) < 0,
		"deleting one that is not there says so");
	logbook_close();
	expect(logbook_open(LOGBOOK_PATH) == 0 && logbook_find("", rows, ROWS) == 1,
		"closed and opened again, the logbook is still without it");

	{
		struct logbook_row added = {
			.mode = "FT8", .freq = "14074", .qso_date = "2026-10-03", .qso_time = "0915",
			.rst_sent = "-12", .exch_sent = "MK97", .callsign_recv = "G0XYZ",
			.rst_recv = "-07", .exch_recv = "IO91",
		};
		int id = logbook_add(&added, "VU2ESE");

		expect(id > 0 && logbook_find("G0X", rows, ROWS) == 1 && rows[0].id == id
			&& !strcmp(rows[0].rst_sent, "-12") && !strcmp(rows[0].rst_recv, "-07")
			&& !strcmp(rows[0].exch_recv, "IO91") && !strcmp(rows[0].freq, "14074")
			&& !strcmp(rows[0].qso_time, "0915"),
			"an entry is added, with every field, and found");
		expect(logbook_find("", rows, ROWS) == 2 && rows[0].id == id,
			"and it is the newest, and not marked deleted");
	}

	// the whole logbook as ADIF, the oldest first, the deleted left out
	logbook_close();
	make_a_logbook(LOGBOOK_PATH,
		"CREATE TABLE logbook (id INTEGER PRIMARY KEY AUTOINCREMENT NOT NULL, mode TEXT, "
		"freq TEXT, qso_date TEXT, qso_time TEXT, callsign_sent TEXT, rst_sent TEXT, "
		"exch_sent TEXT DEFAULT \"\", callsign_recv TEXT, rst_recv TEXT, "
		"exch_recv TEXT DEFAULT \"\", tx_id TEXT DEFAULT \"\", comments TEXT DEFAULT \"\", "
		"deleted default 0);"
		"INSERT INTO logbook (mode, freq, qso_date, qso_time, callsign_sent, rst_sent, "
		"exch_sent, callsign_recv, rst_recv, exch_recv) VALUES "
		"('FT8', '7074', '2023-04-04', '1154', 'VU2ESE', '-15', 'MK97', 'YG9DFZ', '-21', 'OI33'),"
		"('CW', '7030', '2023-04-05', '0101', 'VU2ESE', '599', '', 'DELETED', '599', ''),"
		"('LSB', '7130', '2026-04-08', '0445', 'VU2ESE', '59', '', 'VU2XZ', '59', ''),"
		"('CW', '14010', '2026-10-24', '0530', 'VU2ESE', '599', '001', 'W1AW', '579', 'CT');"
		"UPDATE logbook SET deleted = 1 WHERE callsign_recv = 'DELETED';"
		"UPDATE logbook SET comments = 'old' || char(10) || 'friend' WHERE id = 4;");
	expect(logbook_open(LOGBOOK_PATH) == 0 && logbook_count() == 3,
		"the logbook counts its entries, the deleted left out");
	expect(strstr(logbook_adif_header(), "<EOH>") != NULL, "the ADIF file has a header");
	expect(logbook_adif_after(0, record, sizeof(record)) == 1
		&& !strcmp(record, "<CALL:6>YG9DFZ <QSO_DATE:8>20230404 <TIME_ON:4>1154 "
			"<FREQ:5>7.074 <BAND:3>40m <MODE:3>FT8 <RST_SENT:3>-15 <RST_RCVD:3>-21 "
			"<MY_GRIDSQUARE:4>MK97 <GRIDSQUARE:4>OI33 <STATION_CALLSIGN:6>VU2ESE <EOR>"),
		"an FT8 entry is a record, the grids as grids");
	expect(logbook_adif_after(1, record, sizeof(record)) == 3
		&& !strcmp(record, "<CALL:5>VU2XZ <QSO_DATE:8>20260408 <TIME_ON:4>0445 "
			"<FREQ:4>7.13 <BAND:3>40m <MODE:3>SSB <SUBMODE:3>LSB <RST_SENT:2>59 "
			"<RST_RCVD:2>59 <STATION_CALLSIGN:6>VU2ESE <EOR>"),
		"the next is after the deleted one, LSB as ADIF has it, empty fields left out");
	expect(logbook_adif_after(3, record, sizeof(record)) == 4
		&& !strcmp(record, "<CALL:4>W1AW <QSO_DATE:8>20261024 <TIME_ON:4>0530 "
			"<FREQ:5>14.01 <BAND:3>20m <MODE:2>CW <RST_SENT:3>599 <RST_RCVD:3>579 "
			"<STX_STRING:3>001 <SRX_STRING:2>CT <STATION_CALLSIGN:6>VU2ESE "
			"<COMMENT:10>old friend <EOR>"),
		"a contest exchange is a string, and a comment's line end does not end the line");
	expect(logbook_adif_after(4, record, sizeof(record)) == 0, "after the last there is none");
	logbook_close();

	make_a_logbook(OLD_LOGBOOK_PATH,
		"CREATE TABLE logbook (id INTEGER PRIMARY KEY AUTOINCREMENT NOT NULL, mode TEXT, "
		"freq TEXT, qso_date TEXT, qso_time TEXT, callsign_sent TEXT, rst_sent TEXT, "
		"exch_sent TEXT, callsign_recv TEXT, rst_recv TEXT, exch_recv TEXT);"
		"INSERT INTO logbook (mode, freq, qso_date, qso_time, callsign_sent, rst_sent, "
		"exch_sent, callsign_recv, rst_recv, exch_recv) VALUES "
		"('CW', '14010', '2022-01-01', '0000', 'VU2ESE', '599', '', 'W1AW', '579', '');");
	expect(logbook_open(OLD_LOGBOOK_PATH) == 0 && logbook_find("", rows, ROWS) == 1
		&& strcmp(rows[0].callsign_recv, "W1AW") == 0,
		"a logbook from before the deleted column is read too");
	expect(logbook_adif_after(0, record, sizeof(record)) == 1
		&& strstr(record, "<CALL:4>W1AW ") != NULL,
		"and taken away as ADIF, though it has no comments column");
	logbook_close();

	remove_the_copies(LOGBOOK_PATH);
	remove_the_copies(OLD_LOGBOOK_PATH);
	check_the_columns_are_added();
	check_without_the_details();
	check_editing();
	check_the_details_in_adif();

	if (checks_failed > 0) {
		printf("%d checks failed\n", checks_failed);
		return EXIT_FAILURE;
	}
	printf("logbook: all checks passed\n");
	return EXIT_SUCCESS;
}
