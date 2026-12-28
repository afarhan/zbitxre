// SPDX-License-Identifier: GPL-3.0-or-later
//
// log_requests.h — an entry of the logbook read, edited and filled in by the
// network's clients. See log_requests.c.

#pragma once

// room for the longest text log_requests_next() gives
#define LOG_REQUEST_TEXT_MAX 1280

void log_requests_begin(int client);
int log_requests_took(int client, const char *line, char *answer, int room);
int log_requests_next(int client, char *text, int room);
