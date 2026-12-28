// SPDX-License-Identifier: GPL-3.0-or-later
//
// test_qso_call.c — clients/gtk/qso_call.c, which of the callsigns heard goes into
// the log's CALL. The stations are made up.

#include <stdio.h>

#include "qso_call.h"

#define HERE 14236000
#define A_LITTLE_OFF 14236030
#define ELSEWHERE 14240000

static int checks_failed;

static void expect(int ok, const char *what) {
	if (ok) {
		printf("  ok      %s\n", what);
		return;
	}
	printf("  FAILED  %s\n", what);
	checks_failed++;
}

// as after WIPE, with nobody lately heard
static void begin(void) {
	qso_call_written("X");
	qso_call_written("");
}

int main(void) {
	printf("test_qso_call\n");
	expect(!qso_call_heard("W1AW", HERE), "nothing is put in before it is known what CALL has");
	qso_call_written("");
	expect(qso_call_heard("W1AW", HERE), "then whoever is heard");
	expect(!qso_call_heard("W1AW", HERE), "once");
	expect(qso_call_heard("K1XYZ", HERE), "and the next to be heard");

	qso_call_sent(HERE);
	expect(qso_call_heard("G4XYZ", A_LITTLE_OFF), "the one that answers");
	qso_call_sent(HERE);
	expect(!qso_call_heard("K1XYZ", HERE) && !qso_call_heard("G4XYZ", HERE)
		&& !qso_call_heard("K1XYZ", HERE), "stays, whoever else is heard");
	qso_call_written("");
	qso_call_sent(HERE);
	expect(!qso_call_heard("G4XYZ", HERE), "its goodbye, after the entry is saved, is let go");
	expect(qso_call_heard("N7AAA", HERE), "the next contact is put in");
	expect(!qso_call_heard("G4XYZ", HERE), "and stays too");
	expect(qso_call_heard("G4XYZ", ELSEWHERE), "until somebody is heard elsewhere");
	expect(qso_call_heard("N7AAA", ELSEWHERE), "where nobody has answered yet");

	begin();
	qso_call_heard("W1AW", HERE);
	qso_call_sent(HERE);
	expect(!qso_call_heard("W1AW", HERE) && !qso_call_heard("K1XYZ", HERE),
		"one that was called and answers is the one that stays");

	begin();
	qso_call_written("va3typed");
	expect(!qso_call_heard("W1AW", HERE) && !qso_call_heard("W1AW", ELSEWHERE),
		"a callsign typed is not replaced");
	qso_call_radio_lost();
	qso_call_written("VA3TYPED");
	expect(!qso_call_heard("W1AW", HERE), "nor when the radio is lost and found");

	begin();
	qso_call_heard("W1AW", HERE);
	qso_call_radio_lost();
	expect(!qso_call_heard("K1XYZ", HERE), "with the radio lost nothing is put in");
	qso_call_written("W1AW");
	expect(qso_call_heard("K1XYZ", HERE), "and one that was heard may be replaced after it");

	qso_call_chosen("N0TAP", HERE);
	expect(!qso_call_heard("N0TAP", HERE) && qso_call_heard("K1XYZ", HERE),
		"a station tapped is replaced by one heard");
	qso_call_entry_begun();
	expect(!qso_call_heard("W1AW", HERE), "but not once the entry has more in it");

	begin();
	qso_call_entry_begun();
	expect(qso_call_heard("W1AW", HERE), "a report filled in before the callsign holds nothing");

	if (checks_failed != 0) {
		printf("test_qso_call: %d FAILED\n", checks_failed);
		return 1;
	}
	printf("test_qso_call: all passed\n");
	return 0;
}
