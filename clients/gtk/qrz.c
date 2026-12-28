// SPDX-License-Identifier: GPL-3.0-or-later
//
// qrz.c — stations looked up on QRZ.com, with the owner's own login there, as
// KK4DAS asked on 27 December 2026.
//
// QRZ answers programs at an address of its own, in XML. A program first gives
// the user's name and password and is given a key; with the key it then asks for
// one callsign after another, until QRZ gives it no key any more. QRZ asks that a
// key be used for as long as it lasts, so it is kept here, in memory only, and
// another is asked for once when it is not taken.
//
// HOW IT IS ASKED
//
// By curl, the program, run beside the window, which waits for none of it: a
// radio has curl already, and the radio's update needs no package. The login, the
// key and the callsign are given to curl on its standard input and not on its
// command line, where every program running could read them. curl is told to
// speak https and nothing else, and to look at no settings of its own.
//
// One thing is asked at a time, and the rest wait their turn.
//
// WHEN IT DOES NOT WORK
//
// A login QRZ refuses is not tried again until it is typed again: a program that
// goes on trying may be shut out. That QRZ cannot be reached is said, and the
// next to ask tries again. What QRZ itself says of an error is passed on in its
// own words, as it wishes.
//
// Nothing of the login is ever printed, or sent to the radio.

#include <gio/gio.h>
#include <string.h>

#include "qrz.h"
#include "qrz_settings.h"

#define ADDRESS "https://xmldata.qrz.com/xml/current/"
#define PROGRAM "zbitxre"
#define CONNECTS_WITHIN_S "10"
#define ANSWERS_WITHIN_S "20"
#define LARGEST_ANSWER "262144"
#define SAID_ROOM 192

struct asked {
	char callsign[QRZ_CALL_ROOM];
	qrz_done_fn done;
	void *data;
	int is_key_renewed;
	// whether what curl is asked now is for a key, and with which login
	int is_logging_in;
	int login;
};

static char *path;
static struct qrz_login login;
// counts the logins, so that an answer to the one before is told from this one's
static int login_number;
static int is_login_refused;
static void (*tell_login_changed)(void);
static char key[QRZ_TEXT_ROOM];
static char subscribed_until[QRZ_TEXT_ROOM];
static GQueue waiting = G_QUEUE_INIT;
static struct asked *being_asked;

static void ask_next(void);
static void ask(struct asked *asked);

/* the login */

static void begin_with_login(void) {
	login_number++;
	is_login_refused = 0;
	key[0] = 0;
	subscribed_until[0] = 0;
}

void qrz_begin(const char *settings_path, void (*login_changed)(void)) {
	g_free(path);
	path = g_strdup(settings_path);
	tell_login_changed = login_changed;
	qrz_settings_load(path, &login);
	begin_with_login();
}

const char *qrz_user(void) {
	return login.user;
}

int qrz_has_login(void) {
	return login.user[0] != 0;
}

// the login is used from now on; whether it could be kept as well. A password
// that is NULL is the one there was
int qrz_set_login(const char *user, const char *password) {
	int is_saved;

	g_strlcpy(login.user, user, sizeof(login.user));
	if (password != NULL)
		g_strlcpy(login.password, password, sizeof(login.password));
	begin_with_login();
	is_saved = qrz_settings_save(path, &login);
	if (tell_login_changed != NULL)
		tell_login_changed();
	return is_saved;
}

int qrz_forget_login(void) {
	int is_forgotten = qrz_settings_forget(path);

	memset(&login, 0, sizeof(login));
	begin_with_login();
	if (tell_login_changed != NULL)
		tell_login_changed();
	return is_forgotten;
}

/* the answer is given to whoever asked */

static void finish(struct asked *asked, enum qrz_result result,
		const struct qrz_answer *answer, const char *said) {
	being_asked = NULL;
	asked->done(result, answer, said, asked->data);
	g_free(asked);
	ask_next();
}

static int says(const char *text, const char *word) {
	char *small = g_ascii_strdown(text, -1);
	int is_said = strstr(small, word) != NULL;

	g_free(small);
	return is_said;
}

static void take_no_key(struct asked *asked, const struct qrz_answer *answer) {
	char said[SAID_ROOM];
	const char *why = answer->error;

	if (why[0] == 0)
		why = answer->message;
	if (why[0] == 0)
		why = "it gave no reason";
	if (!asked->is_logging_in && !asked->is_key_renewed) {
		asked->is_key_renewed = 1;
		key[0] = 0;
		ask(asked);
		return;
	}
	key[0] = 0;
	if (asked->is_logging_in && (says(why, "password") || says(why, "user"))) {
		is_login_refused = 1;
		g_snprintf(said, sizeof(said), "QRZ refused the login: %s", why);
		finish(asked, QRZ_REFUSED, answer, said);
		return;
	}
	g_snprintf(said, sizeof(said), "QRZ: %s", why);
	finish(asked, QRZ_FAILED, answer, said);
}

static void take_answer(struct asked *asked, struct qrz_answer *answer) {
	char said[SAID_ROOM];

	// the login was changed while it was asked
	if (asked->login != login_number) {
		ask(asked);
		return;
	}
	if (answer->subscribed_until[0] != 0)
		g_strlcpy(subscribed_until, answer->subscribed_until, sizeof(subscribed_until));
	g_strlcpy(answer->subscribed_until, subscribed_until, sizeof(answer->subscribed_until));
	if (!asked->is_logging_in && answer->call[0] != 0) {
		g_strlcpy(key, answer->key, sizeof(key));
		finish(asked, QRZ_FOUND, answer, "");
		return;
	}
	if (!asked->is_logging_in && says(answer->error, "not found")) {
		g_strlcpy(key, answer->key, sizeof(key));
		g_snprintf(said, sizeof(said), "QRZ does not know %s", asked->callsign);
		finish(asked, QRZ_NOT_FOUND, answer, said);
		return;
	}
	if (answer->key[0] == 0) {
		take_no_key(asked, answer);
		return;
	}
	g_strlcpy(key, answer->key, sizeof(key));
	if (asked->is_logging_in) {
		ask(asked);
		return;
	}
	g_snprintf(said, sizeof(said), "QRZ: %s", answer->error);
	if (answer->error[0] == 0)
		g_snprintf(said, sizeof(said), "QRZ said nothing of %s", asked->callsign);
	finish(asked, QRZ_FAILED, answer, said);
}

/* curl */

// a line of curl's settings, name = "value", or its data with the text in it
static void add_data(GString *settings, const char *name, const char *text) {
	g_string_append_printf(settings, "data-urlencode = \"%s=", name);
	for (; *text != 0; text++) {
		if (*text == '"' || *text == '\\')
			g_string_append_c(settings, '\\');
		if (!g_ascii_iscntrl(*text))
			g_string_append_c(settings, *text);
	}
	g_string_append(settings, "\"\n");
}

static void on_curl_done(GObject *source, GAsyncResult *result, gpointer data) {
	GSubprocess *curl = G_SUBPROCESS(source);
	struct asked *asked = data;
	struct qrz_answer answer;
	GBytes *out = NULL;
	const char *text = NULL;
	gsize length = 0;
	int is_answered;

	memset(&answer, 0, sizeof(answer));
	is_answered = g_subprocess_communicate_finish(curl, result, &out, NULL, NULL)
		&& g_subprocess_get_successful(curl);
	if (is_answered && out != NULL)
		text = g_bytes_get_data(out, &length);
	if (!is_answered)
		finish(asked, QRZ_FAILED, &answer, "QRZ could not be reached");
	else if (!qrz_answer_read(text, (long)length, &answer))
		finish(asked, QRZ_FAILED, &answer, "QRZ's answer could not be read");
	else
		take_answer(asked, &answer);
	if (out != NULL)
		g_bytes_unref(out);
	g_object_unref(curl);
}

static void ask(struct asked *asked) {
	static const char *const command[] = {
		"curl", "--disable", "--silent", "--fail", "--proto", "=https",
		"--connect-timeout", CONNECTS_WITHIN_S, "--max-time", ANSWERS_WITHIN_S,
		"--max-filesize", LARGEST_ANSWER, "--config", "-", NULL,
	};
	struct qrz_answer none;
	GString *settings;
	GSubprocess *curl;
	GBytes *in;

	memset(&none, 0, sizeof(none));
	if (!qrz_has_login()) {
		finish(asked, QRZ_NO_LOGIN, &none, "there is no QRZ login; touch QRZ to give one");
		return;
	}
	if (is_login_refused) {
		finish(asked, QRZ_REFUSED, &none, "QRZ refused the login; touch QRZ to change it");
		return;
	}
	curl = g_subprocess_newv(command, G_SUBPROCESS_FLAGS_STDIN_PIPE
		| G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_SILENCE, NULL);
	if (curl == NULL) {
		finish(asked, QRZ_FAILED, &none, "QRZ is asked by curl, which is not installed");
		return;
	}
	asked->login = login_number;
	asked->is_logging_in = key[0] == 0;
	settings = g_string_new("url = \"" ADDRESS "\"\nget\n");
	if (asked->is_logging_in) {
		add_data(settings, "username", login.user);
		add_data(settings, "password", login.password);
		add_data(settings, "agent", PROGRAM);
	} else {
		add_data(settings, "s", key);
		add_data(settings, "callsign", asked->callsign);
	}
	in = g_string_free_to_bytes(settings);
	g_subprocess_communicate_async(curl, in, NULL, on_curl_done, asked);
	g_bytes_unref(in);
}

static void ask_next(void) {
	if (being_asked != NULL)
		return;
	being_asked = g_queue_pop_head(&waiting);
	if (being_asked != NULL)
		ask(being_asked);
}

static gboolean on_time_to_ask(gpointer unused) {
	(void)unused;
	ask_next();
	return G_SOURCE_REMOVE;
}

// the station is looked up, and done told of it later, never before this returns
void qrz_look_up(const char *callsign, qrz_done_fn done, void *data) {
	struct asked *asked = g_new0(struct asked, 1);

	g_strlcpy(asked->callsign, callsign, sizeof(asked->callsign));
	asked->done = done;
	asked->data = data;
	g_queue_push_tail(&waiting, asked);
	g_idle_add(on_time_to_ask, NULL);
}
