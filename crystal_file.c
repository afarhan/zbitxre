// SPDX-License-Identifier: GPL-3.0-or-later
//
// crystal_file.c — [tcxo] cal in the radio's hw_settings.ini, read and
// changed.
//
// hw_settings.ini has the radio's own calibration, its bands' scales among
// it, which nobody can give back if it is lost, and a radio whose file does
// not say what radio it is will not open. So only the figure of the cal line
// is changed, and every other byte is left as it was found. A file without
// the line is given it, under [tcxo], and one without [tcxo] is given that
// at its end.
//
// The file as it was is written to copy_path first, and if that fails
// nothing is changed. Each is written beside its place, made sure of on the
// drive, and then put in it with rename(), so that whenever the power goes
// there is a whole file there, the old or the new.
//
// The lines are read as core_sdr.c's read_hw_ini() reads them, and as there,
// if there is more than one cal the last is the one that counts; all of them
// are changed.

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "crystal_file.h"

#define FILE_MOST 65536
#define LINE_ROOM 200
#define FIGURE_ROOM 40
#define PATH_ROOM 300
#define SECTION "tcxo"
#define NAME "cal"

struct text {
	char *bytes;
	size_t length;
	mode_t mode;
};

static int read_whole(const char *path, struct text *text) {
	FILE *file = fopen(path, "r");
	struct stat about;

	if (file == NULL)
		return -1;
	text->mode = 0644;
	if (fstat(fileno(file), &about) == 0)
		text->mode = about.st_mode & 0777;
	text->bytes = malloc(FILE_MOST + 1);
	if (text->bytes == NULL) {
		fclose(file);
		return -1;
	}
	text->length = fread(text->bytes, 1, FILE_MOST + 1, file);
	if (ferror(file) || text->length > FILE_MOST) {
		fclose(file);
		free(text->bytes);
		return -1;
	}
	fclose(file);
	text->bytes[text->length] = 0;
	return 0;
}

static int write_whole(const char *path, const struct text *text) {
	char beside[PATH_ROOM];
	FILE *file;
	int is_written;

	if (snprintf(beside, sizeof(beside), "%s.new", path) >= (int)sizeof(beside))
		return -1;
	file = fopen(beside, "w");
	if (file == NULL)
		return -1;
	is_written = fwrite(text->bytes, 1, text->length, file) == text->length
		&& fflush(file) == 0 && fchmod(fileno(file), text->mode) == 0
		&& fsync(fileno(file)) == 0;
	if (fclose(file) != 0)
		is_written = 0;
	if (is_written && rename(beside, path) == 0)
		return 0;
	unlink(beside);
	return -1;
}

static const char *line_after(const char *line) {
	const char *end = strchr(line, '\n');

	if (end == NULL)
		return line + strlen(line);
	return end + 1;
}

static void take_line(const char *line, char *taken) {
	size_t length = line_after(line) - line;

	if (length > LINE_ROOM - 1)
		length = LINE_ROOM - 1;
	memcpy(taken, line, length);
	taken[length] = 0;
}

// where the figure of a cal line begins, or NULL if it is another line
static const char *figure_in(const char *line, const char *section) {
	char taken[LINE_ROOM];
	char name[LINE_ROOM];
	char value[LINE_ROOM];
	const char *figure;

	take_line(line, taken);
	if (strcmp(section, SECTION) || sscanf(taken, " %[^= ] = %s", name, value) != 2
			|| strcmp(name, NAME))
		return NULL;
	figure = strchr(line, '=') + 1;
	while (isspace((unsigned char)*figure))
		figure++;
	return figure;
}

static void follow_section(const char *line, char *section) {
	char taken[LINE_ROOM];
	char found[LINE_ROOM];

	take_line(line, taken);
	if (sscanf(taken, " [%[^]]", found) == 1)
		strcpy(section, found);
}

uint32_t crystal_file_read(const char *path) {
	char section[LINE_ROOM] = "";
	struct text text;
	const char *line;
	const char *figure;
	long hz = CRYSTAL_FILE_NONE;

	if (read_whole(path, &text) < 0)
		return CRYSTAL_FILE_NONE;
	for (line = text.bytes; *line != 0; line = line_after(line)) {
		follow_section(line, section);
		figure = figure_in(line, section);
		if (figure != NULL)
			hz = atol(figure);
	}
	free(text.bytes);
	if (hz < 0)
		return CRYSTAL_FILE_NONE;
	return (uint32_t)hz;
}

static void put(struct text *to, const char *bytes, size_t length) {
	memcpy(to->bytes + to->length, bytes, length);
	to->length += length;
	to->bytes[to->length] = 0;
}

static void put_words(struct text *to, const char *words) {
	put(to, words, strlen(words));
}

// room for a figure in place of each line's own, and for the section
static int make_changed(const struct text *from, struct text *to, uint32_t hz) {
	char section[LINE_ROOM] = "";
	char figure_now[FIGURE_ROOM];
	char line_now[FIGURE_ROOM * 2];
	const char *line;
	const char *next;
	const char *figure;
	const char *tcxo_begins = NULL;
	int is_changed = 0;
	size_t lines = 1;

	for (line = from->bytes; *line != 0; line = line_after(line))
		lines++;
	to->bytes = malloc(from->length + (lines + 2) * FIGURE_ROOM);
	if (to->bytes == NULL)
		return -1;
	to->length = 0;
	to->mode = from->mode;
	snprintf(figure_now, sizeof(figure_now), "%u", (unsigned)hz);
	snprintf(line_now, sizeof(line_now), "%s=%s\n", NAME, figure_now);

	for (line = from->bytes; *line != 0; line = next) {
		next = line_after(line);
		follow_section(line, section);
		figure = figure_in(line, section);
		if (figure == NULL) {
			put(to, line, next - line);
			if (!strcmp(section, SECTION) && tcxo_begins == NULL)
				tcxo_begins = next;
			continue;
		}
		put(to, line, figure - line);
		put_words(to, figure_now);
		figure += strcspn(figure, " \t\r\n");
		put(to, figure, next - figure);
		is_changed = 1;
	}
	if (is_changed)
		return 0;

	to->length = 0;
	if (tcxo_begins != NULL) {
		put(to, from->bytes, tcxo_begins - from->bytes);
		if (to->bytes[to->length - 1] != '\n')
			put_words(to, "\n");
		put_words(to, line_now);
		put_words(to, tcxo_begins);
		return 0;
	}
	put(to, from->bytes, from->length);
	if (to->length > 0 && to->bytes[to->length - 1] != '\n')
		put_words(to, "\n");
	put_words(to, "\n[" SECTION "]\n");
	put_words(to, line_now);
	return 0;
}

int crystal_file_write(const char *path, const char *copy_path, uint32_t hz) {
	struct text was;
	struct text now;
	int result = -1;

	if (read_whole(path, &was) < 0)
		return -1;
	if (make_changed(&was, &now, hz) == 0) {
		if (write_whole(copy_path, &was) == 0)
			result = write_whole(path, &now);
		free(now.bytes);
	}
	free(was.bytes);
	return result;
}
