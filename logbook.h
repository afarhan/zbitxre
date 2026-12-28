// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Ashhar Farhan
//
// logbook.h — the station's logbook, as zbitxv2 kept it. See logbook.c.

#pragma once

#define LOGBOOK_FIELD_MAX 16
#define LOGBOOK_DETAIL_MAX 64
// the longest record logbook_adif_after() writes, its end counted
#define LOGBOOK_ADIF_MAX 1536

struct logbook_row {
	int id;
	char mode[LOGBOOK_FIELD_MAX];
	char freq[LOGBOOK_FIELD_MAX];
	char qso_date[LOGBOOK_FIELD_MAX];
	char qso_time[LOGBOOK_FIELD_MAX];
	char rst_sent[LOGBOOK_FIELD_MAX];
	char exch_sent[LOGBOOK_FIELD_MAX];
	char callsign_recv[LOGBOOK_FIELD_MAX];
	char rst_recv[LOGBOOK_FIELD_MAX];
	char exch_recv[LOGBOOK_FIELD_MAX];
	char grid[LOGBOOK_DETAIL_MAX];
	char state[LOGBOOK_DETAIL_MAX];
	char qth[LOGBOOK_DETAIL_MAX];
	char name[LOGBOOK_DETAIL_MAX];
	char comments[LOGBOOK_DETAIL_MAX];
};

int logbook_open(const char *path);
void logbook_close(void);
int logbook_has_details(void);
int logbook_find(const char *callsign, struct logbook_row *rows, int room);
int logbook_get(int id, struct logbook_row *row);
int logbook_edit(int id, const struct logbook_row *edited, char *why, int room);
const char *logbook_fault(const char *column, const char *value);
int logbook_to_look_up(int after, struct logbook_row *row);
int logbook_fill(int id, const char *column, const char *value, char *why, int room);
int logbook_looked_up(int id, char *why, int room);
int logbook_delete(int id);
int logbook_add(const struct logbook_row *row, const char *callsign_sent);
void logbook_line(const struct logbook_row *row, char *line, int room);
unsigned long logbook_changes(void);
int logbook_count(void);
const char *logbook_adif_header(void);
int logbook_adif_after(int after, char *record, int room);
