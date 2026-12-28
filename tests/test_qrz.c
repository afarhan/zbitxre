// SPDX-License-Identifier: GPL-3.0-or-later
//
// test_qrz.c — stations looked up on QRZ.com: the login's file, the answers and
// what of them goes into the logbook, the asking, and what FT8 logged.
//
// QRZ is never contacted. A script named curl, put first on the PATH, stands for
// curl and QRZ both: it writes down what it was given and answers from files the
// test puts in a folder of its own. The answers are made up, in the form of QRZ's
// specification 1.34.

#include <glib.h>
#include <glib/gstdio.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "qrz.h"
#include "qrz_ft8.h"
#include "qrz_settings.h"

#define PATIENCE_MS 5000
#define QUIET_MS 300
#define UNTIL_ASKED_MS 900
#define USER "w1aw"
#define PASSWORD "p\"a\\s s=&%'#;@"
#define KEY "0123456789abcdef0123456789abcdef"

static const char stand_in[] =
	"#!/bin/sh\n"
	"cd \"$(dirname \"$0\")\"\n"
	"echo \"$@\" >> args\n"
	"in=$(cat)\n"
	"printf '%s\\n' \"$in\" >> given\n"
	"[ -f broken ] && exit 6\n"
	"case \"$in\" in\n"
	"*password=*) echo login >> asked; cat login;;\n"
	"*) call=$(printf '%s\\n' \"$in\" | sed -n 's/.*\"callsign=\\(.*\\)\"/\\1/p')\n"
	"echo \"$call\" >> asked; [ -f \"once_$call\" ] && cat \"once_$call\" && rm \"once_$call\""
	" && exit 0; cat \"answer_$call\";;\n"
	"esac\n";

#define ANSWER(callsign, session) "<?xml version=\"1.0\" encoding=\"utf-8\" ?>\n" \
	"<QRZDatabase version=\"1.34\" xmlns=\"http://xmldata.qrz.com\">\n" \
	callsign "<Session>" session "<GMTime>Sun Dec 27 12:00:00 2026</GMTime></Session>\n" \
	"</QRZDatabase>\n"
#define WITH_KEY "<Key>" KEY "</Key><Count>7</Count><SubExp>Wed Jan 1 12:34:03 2031</SubExp>"
#define W1AW "<Callsign><call>W1AW</call><fname>Hiram P</fname><name>Maxim &amp; Co</name>" \
	"<addr1>225 Main St</addr1><addr2>Newington</addr2><state>CT</state>" \
	"<grid>FN31PR</grid><geoloc>user</geoloc><new>x</new></Callsign>\n"

static int checks_failed;
static char *folder;
static enum qrz_result last_result;
static struct qrz_answer last_answer;
static char last_said[256];
static int answers;
static int logins_changed;
static GString *sent;

static void expect(int ok, const char *what) {
	if (ok) {
		printf("  ok      %s\n", what);
		return;
	}
	printf("  FAILED  %s\n", what);
	checks_failed++;
}

static void put(const char *name, const char *text) {
	char *path = g_build_filename(folder, name, NULL);

	g_file_set_contents(path, text, -1, NULL);
	g_free(path);
}

static void drop(const char *name) {
	char *path = g_build_filename(folder, name, NULL);

	g_unlink(path);
	g_free(path);
}

static char *what_was(const char *name) {
	char *path = g_build_filename(folder, name, NULL);
	char *text = NULL;

	if (!g_file_get_contents(path, &text, NULL, NULL))
		text = g_strdup("");
	g_free(path);
	return text;
}

static int was(const char *name, const char *wanted) {
	char *text = what_was(name);
	int is_so = !strcmp(text, wanted);

	if (!is_so)
		printf("          %s: %s\n", name, text);
	g_free(text);
	return is_so;
}

static int has(const char *name, const char *wanted) {
	char *text = what_was(name);
	int is_so = strstr(text, wanted) != NULL;

	g_free(text);
	return is_so;
}

static void wait_ms(int ms) {
	gint64 until = g_get_monotonic_time() + ms * 1000;

	while (g_get_monotonic_time() < until) {
		if (!g_main_context_iteration(NULL, FALSE))
			g_usleep(2000);
	}
}

/* the file */

static void test_settings(void) {
	char *path = g_build_filename(folder, "deeper", "qrz.ini", NULL);
	struct qrz_login login = { USER, PASSWORD };
	struct qrz_login again;
	struct stat about = { 0 };

	qrz_settings_load(path, &again);
	expect(again.user[0] == 0 && again.password[0] == 0, "without a file there is no login");
	expect(qrz_settings_save(path, &login), "a login is saved");
	qrz_settings_load(path, &again);
	expect(!strcmp(again.user, USER) && !strcmp(again.password, PASSWORD),
		"and read again, with whatever signs");
	stat(path, &about);
	expect((about.st_mode & 0777) == 0600, "only the owner can read the file");
	g_chmod(path, 0644);
	g_strlcpy(login.password, " two spaces ", sizeof(login.password));
	qrz_settings_save(path, &login);
	stat(path, &about);
	expect((about.st_mode & 0777) == 0600, "nor can others after one that was open to all");
	qrz_settings_load(path, &again);
	expect(!strcmp(again.password, " two spaces "), "spaces at its ends are kept");
	g_file_set_contents(path, "[qrz]\nuser=w1aw\n", -1, NULL);
	qrz_settings_load(path, &again);
	expect(again.user[0] == 0, "a name without a password is no login");
	g_file_set_contents(path, "\0\0\0\0\0\0", 6, NULL);
	qrz_settings_load(path, &again);
	expect(again.user[0] == 0, "nor is a file of zeros");
	expect(qrz_settings_forget(path) && !g_file_test(path, G_FILE_TEST_EXISTS),
		"it is forgotten");
	expect(qrz_settings_forget(path), "and may be so twice");
	g_free(path);
}

/* the answers */

static int reads(const char *text, struct qrz_answer *answer) {
	return qrz_answer_read(text, (long)strlen(text), answer);
}

static int is_home(const char *callsign, const char *wanted) {
	char home[QRZ_CALL_ROOM];

	return qrz_home_call(callsign, home, sizeof(home)) == (wanted[0] != 0)
		&& !strcmp(home, wanted);
}

static void test_answers(void) {
	struct qrz_answer a;
	struct qrz_details d;
	char longest[400];

	expect(reads(ANSWER(W1AW, WITH_KEY), &a) && !strcmp(a.call, "W1AW")
		&& !strcmp(a.key, KEY) && !strcmp(a.last_name, "Maxim & Co")
		&& !strcmp(a.town, "Newington"), "an answer is read");
	expect(qrz_answer_is_subscribed(&a), "the account is subscribed");
	expect(qrz_answer_details(&a, "W1AW", "", &d) == 1 && !strcmp(d.grid, "FN31pr")
		&& !strcmp(d.state, "CT") && !strcmp(d.qth, "Newington")
		&& !strcmp(d.name, "Hiram P Maxim & Co"), "all of it goes into the logbook");
	expect(qrz_answer_details(&a, "W1AW", "fn31", &d) == 1 && !strcmp(d.grid, "FN31pr"),
		"so it does if the grid heard is the same");
	expect(qrz_answer_details(&a, "W1AW", "EM34", &d) == 0 && d.grid[0] == 0
		&& d.state[0] == 0 && d.qth[0] == 0 && d.name[0] != 0,
		"with another grid heard only the name does");
	expect(qrz_answer_details(&a, "W1AW/4", "", &d) == 0 && d.grid[0] == 0 && d.name[0] != 0,
		"and with a stroke in the callsign");
	g_strlcpy(a.grid_from, "dxcc", sizeof(a.grid_from));
	expect(qrz_answer_details(&a, "W1AW", "", &d) == 1 && d.grid[0] == 0 && d.state[0] != 0,
		"the middle of a country is no grid");
	g_strlcpy(a.grid_from, "", sizeof(a.grid_from));
	g_strlcpy(a.grid, "ZZ99", sizeof(a.grid));
	qrz_answer_details(&a, "W1AW", "", &d);
	expect(d.grid[0] == 0, "nor is ZZ99");
	g_strlcpy(a.first_name, "José|", sizeof(a.first_name));
	g_strlcpy(a.last_name, "  Müller\n Ł", sizeof(a.last_name));
	qrz_answer_details(&a, "W1AW", "", &d);
	expect(!strcmp(d.name, "Jose Muller L"), "names are in plain letters");
	g_strlcpy(a.first_name, "", sizeof(a.first_name));
	g_strlcpy(a.last_name, "山田", sizeof(a.last_name));
	qrz_answer_details(&a, "W1AW", "", &d);
	expect(d.name[0] == 0, "one that cannot be is left out");
	memset(longest, 'x', sizeof(longest));
	longest[sizeof(longest) - 1] = 0;
	g_strlcpy(a.town, longest, sizeof(a.town));
	qrz_answer_details(&a, "W1AW", "", &d);
	expect(strlen(d.qth) == QRZ_DETAIL_ROOM - 1, "a long one is cut to what the radio takes");
	expect(reads(ANSWER("", "<Error>Not found: X1X</Error><SubExp>non-subscriber</SubExp>"),
		&a) && a.key[0] == 0 && !strcmp(a.error, "Not found: X1X")
		&& !qrz_answer_is_subscribed(&a), "an error is read, and that there is no subscription");
	expect(reads("<QRZDatabase><Callsign><name>M\xFCller</name></Callsign></QRZDatabase>", &a)
		&& !strcmp(a.last_name, "Müller"), "older letters are understood");
	expect(!reads("<html><body>Busy</body></html>", &a) && !reads("", &a)
		&& !reads("<QRZDatabase><Session>", &a), "what is no answer is told");
	expect(is_home("W1AW", "W1AW") && is_home("W1AW/4", "W1AW") && is_home("DL/W1AW/P", "W1AW")
		&& is_home("VP2E/W1AW", "W1AW") && is_home("<...>", "") && is_home("", "")
		&& is_home("CQ", ""), "the callsign at home is found");
}

/* the asking */

static void on_done(enum qrz_result result, const struct qrz_answer *answer, const char *said,
		void *data) {
	(void)data;
	last_result = result;
	last_answer = *answer;
	g_strlcpy(last_said, said, sizeof(last_said));
	answers++;
}

static void on_login_changed(void) {
	logins_changed++;
}

static void look_up(const char *callsign) {
	gint64 until = g_get_monotonic_time() + PATIENCE_MS * 1000;
	int before = answers;

	last_said[0] = 0;
	drop("asked");
	qrz_look_up(callsign, on_done, NULL);
	while (answers == before && g_get_monotonic_time() < until)
		g_main_context_iteration(NULL, TRUE);
}

static void test_asking(const char *settings) {
	qrz_begin(settings, on_login_changed);
	look_up("W1AW");
	expect(last_result == QRZ_NO_LOGIN && was("asked", ""), "without a login nothing is asked");
	put("login", ANSWER("", WITH_KEY));
	put("answer_W1AW", ANSWER(W1AW, WITH_KEY));
	put("answer_X1X", ANSWER("", WITH_KEY "<Error>Not found: X1X</Error>"));
	expect(qrz_set_login(USER, PASSWORD) && logins_changed == 1, "a login is given");
	look_up("W1AW");
	expect(last_result == QRZ_FOUND && !strcmp(last_answer.call, "W1AW")
		&& was("asked", "login\nW1AW\n"), "it logs in, and then asks");
	expect(!has("args", USER) && !has("args", "pass") && !has("args", KEY)
		&& !has("args", "W1AW"), "nothing of it is on the command line");
	expect(has("args", "--proto =https") && has("given", "url = \"https://"),
		"it is asked over https alone");
	expect(has("given", "\"password=p\\\"a\\\\s s=&%'#;@\""), "the password is quoted for curl");
	look_up("X1X");
	expect(last_result == QRZ_NOT_FOUND && was("asked", "X1X\n"),
		"the key is used again, and an unknown callsign told");
	put("once_W1AW", ANSWER("", "<Error>Session Timeout</Error>"));
	look_up("W1AW");
	expect(last_result == QRZ_FOUND && was("asked", "W1AW\nlogin\nW1AW\n"),
		"a key that has run out is renewed");
	put("answer_K1K", ANSWER("", "<Error>Invalid session key</Error>"));
	look_up("K1K");
	expect(last_result == QRZ_FAILED && was("asked", "K1K\nlogin\nK1K\n")
		&& strstr(last_said, "Invalid session key") != NULL, "but once only");
	put("answer_K1K", "<html>");
	look_up("K1K");
	expect(last_result == QRZ_FAILED, "an answer that is none is told");
	put("broken", "");
	look_up("W1AW");
	expect(last_result == QRZ_FAILED && !strcmp(last_said, "QRZ could not be reached"),
		"and that QRZ cannot be reached");
	drop("broken");
	look_up("W1AW");
	expect(last_result == QRZ_FOUND, "and then it can be again");
	put("login", ANSWER("", "<Error>Username/password incorrect</Error>"));
	qrz_set_login(USER, "wrong");
	look_up("W1AW");
	expect(last_result == QRZ_REFUSED && was("asked", "login\n")
		&& strstr(last_said, "Username/password incorrect") != NULL, "a refusal is told");
	look_up("W1AW");
	expect(last_result == QRZ_REFUSED && was("asked", ""), "and not tried again");
	put("login", ANSWER("", WITH_KEY));
	qrz_set_login("other", NULL);
	drop("given");
	look_up("W1AW");
	expect(last_result == QRZ_FOUND && has("given", "username=other")
		&& has("given", "password=wrong"), "until there is another login");
	expect(qrz_forget_login() && !g_file_test(settings, G_FILE_TEST_EXISTS)
		&& !qrz_has_login(), "it is forgotten");
}

/* what FT8 logged */

static void send(const char *word, const char *rest) {
	g_string_append_printf(sent, "%s %s\n", word, rest);
}

// waits until so many entries are done with, and a little for what should not be
static int sends(const char *wanted) {
	gint64 until = g_get_monotonic_time() + PATIENCE_MS * 1000;
	int is_so;

	while (strcmp(sent->str, wanted) != 0 && g_get_monotonic_time() < until)
		wait_ms(20);
	wait_ms(QUIET_MS);
	is_so = !strcmp(sent->str, wanted);
	if (!is_so)
		printf("          sent: %s\n", sent->str);
	g_string_truncate(sent, 0);
	return is_so;
}

static void test_ft8(const char *settings) {
	sent = g_string_new(NULL);
	qrz_begin(settings, qrz_ft8_ask_the_radio);
	qrz_ft8_begin(send);
	qrz_ft8_ask_the_radio();
	expect(sends(""), "without a login the radio is not asked what it wants");
	qrz_set_login(USER, PASSWORD);
	expect(sends("logwants \n"), "with one it is");
	qrz_ft8_took("LOG_WANT", "5 W1AW FN31");
	qrz_ft8_took("LOG_WANT", "5 W1AW FN31");
	qrz_ft8_took("LOG_WANT", "6 W1AW EM34");
	expect(sends("logfill 5 GRID FN31pr\nlogfill 5 STATE CT\nlogfill 5 QTH Newington\n"
		"logfill 5 NAME Hiram P Maxim & Co\nlogdone 5\n"
		"logfill 6 NAME Hiram P Maxim & Co\nlogdone 6\n"), "two are filled in, each once");
	qrz_ft8_took("LOG_WANT", "7 X1X");
	qrz_ft8_took("LOG_WANT", "8 <...> FN31");
	expect(sends("logdone 7\nlogdone 8\n"), "those nobody knows are done with");
	expect(qrz_ft8_took("ERROR", "logfill the entry is not one to be looked up")
		&& !qrz_ft8_took("ERROR", "LOGGER CALL is needed") && !qrz_ft8_took("CALL", "W1AW"),
		"only its own refusals are kept from the operator");
	put("broken", "");
	drop("asked");
	qrz_ft8_took("LOG_WANT", "9 W1AW/4");
	wait_ms(UNTIL_ASKED_MS);
	expect(sends("") && qrz_ft8_waiting() == 1 && was("asked", ""), "without the internet it waits");
	drop("broken");
	expect(sends("logfill 9 NAME Hiram P Maxim & Co\nlogdone 9\n") && qrz_ft8_waiting() == 0,
		"and is filled in when there is");
	put("login", ANSWER("", "<Error>Username/password incorrect</Error>"));
	qrz_set_login(USER, "wrong");
	expect(sends("logwants \n"), "a new login asks the radio again");
	drop("asked");
	qrz_ft8_took("LOG_WANT", "10 W1AW");
	qrz_ft8_took("LOG_WANT", "11 W1AW");
	wait_ms(UNTIL_ASKED_MS);
	expect(sends("") && qrz_ft8_waiting() == 0 && was("asked", "login\n"),
		"one that is refused is tried once, and all is dropped");
	g_string_free(sent, TRUE);
}

static void remove_folder(const char *path) {
	GDir *dir = g_dir_open(path, 0, NULL);
	const char *name;
	char *inside;

	while (dir != NULL && (name = g_dir_read_name(dir)) != NULL) {
		inside = g_build_filename(path, name, NULL);
		if (g_file_test(inside, G_FILE_TEST_IS_DIR))
			remove_folder(inside);
		else
			g_unlink(inside);
		g_free(inside);
	}
	if (dir != NULL)
		g_dir_close(dir);
	g_rmdir(path);
}

int main(void) {
	char *curl;
	char *settings;
	char *places;

	folder = g_dir_make_tmp("zbitxre_qrz_XXXXXX", NULL);
	curl = g_build_filename(folder, "curl", NULL);
	settings = g_build_filename(folder, "qrz.ini", NULL);
	places = g_strconcat(folder, ":", g_getenv("PATH"), NULL);
	put("curl", stand_in);
	g_chmod(curl, 0700);
	g_setenv("PATH", places, TRUE);

	printf("qrz:\n");
	test_settings();
	test_answers();
	test_asking(settings);
	test_ft8(settings);
	remove_folder(folder);
	g_free(curl);
	g_free(settings);
	g_free(places);
	g_free(folder);
	if (checks_failed > 0) {
		printf("%d checks FAILED\n", checks_failed);
		return 1;
	}
	printf("all checks passed\n");
	return 0;
}
