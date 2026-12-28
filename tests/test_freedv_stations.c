// SPDX-License-Identifier: GPL-3.0-or-later
//
// test_freedv_stations.c — clients/gtk/freedv_stations.c, the stations on FreeDV
// Reporter from the server's messages, whole ones, broken ones and ones cut off
// anywhere, and freedv_calling.c, the calling frequencies. The stations are made
// up.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "freedv_calling.h"
#include "freedv_stations.h"

#define ROOM 8
#define MANY 1100

static const char everybody[] = "[\"bulk_update\", [\n"
	"[\"new_connection\",{\"sid\":\"a\",\"last_update\":\"x\",\"callsign\":\"W1AW\","
	"\"grid_square\":\"FN31\",\"rx_only\":false,\"os\":\"linux\"}],"
	"[\"freq_change\",{\"sid\":\"a\",\"freq\":14236000,\"sideband\":\"USB\"}],"
	"[\"tx_report\",{\"sid\":\"a\",\"mode\":null,\"transmitting\":false,\"last_tx\":null}],"
	"[\"message_update\",{\"sid\":\"a\",\"message\":\"\\\"]}, \\u00e9 {[\"}],"
	"[\"new_connection\",{\"sid\":\"b\",\"callsign\":\"K1XYZ\",\"grid_square\":\"FM18\"}],"
	"[\"freq_change\",{\"sid\":\"b\",\"freq\":7174000,\"sideband\":\"\"}],"
	"[\"new_connection\",{\"callsign\":\"AA1ZZ\",\"nested\":{\"sid\":\"no\",\"l\":[1,2]},"
	"\"sid\":\"c\"}],"
	"[\"freq_change\",{\"sid\":\"c\",\"freq\":14236000}],"
	"[\"new_connection\",{\"sid\":\"d\",\"callsign\":\"N0SAT\"}],"
	"[\"freq_change\",{\"sid\":\"d\",\"freq\":10489640000}],"
	"[\"new_connection\",{\"sid\":\"e\",\"callsign\":\"N0DIAL\"}],"
	"[\"freq_change\",{\"sid\":\"z\",\"freq\":14236000}]"
	"]]";

static int checks_failed;
static const struct freedv_station *list[ROOM];

static void expect(int ok, const char *what) {
	if (ok) {
		printf("  ok      %s\n", what);
		return;
	}
	printf("  FAILED  %s\n", what);
	checks_failed++;
}

static int listed(int near_hz) {
	memset(list, 0, sizeof(list));
	return freedv_stations_list(list, ROOM, near_hz, "KK4DAS");
}

static int is_order(const char *one, const char *two, const char *three) {
	return !strcmp(list[0]->callsign, one) && !strcmp(list[1]->callsign, two)
		&& !strcmp(list[2]->callsign, three);
}

static void test_stations(void) {
	char text[80];
	int count;

	printf(" the stations\n");
	freedv_stations_take(everybody);
	count = listed(14200000);
	expect(count == 3, "those the radio can tune to are listed");
	expect(count == 3 && is_order("AA1ZZ", "W1AW", "K1XYZ"),
		"the radio's own band first, then by frequency and callsign");
	expect(count == 3 && listed(7100000) == 3 && is_order("K1XYZ", "AA1ZZ", "W1AW"),
		"and otherwise when it is on another");
	expect(!strcmp(list[2]->grid, "FN31") && !strcmp(list[2]->sideband, "USB")
		&& list[2]->mode[0] == 0 && !list[2]->is_transmitting, "with what each has said");
	freedv_stations_take("[\"tx_report\",{\"sid\":\"a\",\"mode\":\"RADEV2\",\"transmitting\":true}]");
	freedv_stations_take("[\"rx_report\",{\"callsign\":\"KK4DAS\",\"snr\":-3.4,\"mode\":\"RADEV2\","
		"\"receiver_callsign\":\"K1XYZ\",\"sid\":\"b\"}]");
	listed(7100000);
	expect(list[2]->is_transmitting && !strcmp(list[2]->mode, "RADEV2"), "one transmits");
	expect(!strcmp(list[0]->heard, "KK4DAS") && list[0]->snr_db == -3 && list[0]->heard_us != 0
		&& !strcmp(list[0]->callsign, "K1XYZ"), "one hears another");
	freedv_stations_take("[\"rx_report\",{\"callsign\":\"\",\"snr\":0,\"mode\":\"\",\"sid\":\"b\"}]");
	listed(7100000);
	expect(list[0]->heard_us == 0, "and has gone elsewhere");
	freedv_stations_take("[\"new_connection\",{\"sid\":\"f\",\"callsign\":\"KK4DAS\"}]");
	freedv_stations_take("[\"freq_change\",{\"sid\":\"f\",\"freq\":14236000}]");
	expect(listed(0) == 3, "the owner's own is left out");
	freedv_stations_take("[\"remove_connection\",{\"sid\":\"a\",\"callsign\":\"W1AW\"}]");
	expect(listed(0) == 2, "one leaves");
	expect(freedv_stations_asked_to_move("[\"qsy_request\",{\"callsign\":\"W1AW\","
		"\"frequency\":14240000,\"message\":\"x\",\"sideband\":\"USB\"}]", text, sizeof(text))
		&& !strcmp(text, "W1AW asks you to come to 14.2400 MHz"), "one asks us to move");
	expect(!freedv_stations_asked_to_move(everybody, text, sizeof(text)), "and nobody else does");
	freedv_stations_clear();
	expect(listed(0) == 0, "all are forgotten");
}

// what is not whole does no harm; built with the address sanitiser it says so
static void test_strange(void) {
	static const char *const strange[] = {
		"", "[", "[]", "{}", "[\"", "[\"\\", "[\"a\"", "[\"new_connection\"]",
		"[\"new_connection\",[]]", "[\"new_connection\",{\"sid\"}]",
		"[\"new_connection\",{\"sid\":}]", "[\"new_connection\",{\"sid\":5}]",
		"[\"bulk_update\",5]", "[\"bulk_update\",[[[[[[[[", "[\"bulk_update\",[[],{},[\"\"]]]",
		"[\"freq_change\",{\"sid\":\"a\",\"freq\":\"nan\"}]", "[\"x\",{\"sid\":\"\\u00\"}]", "]]]]",
	};
	char text[128];
	size_t length = strlen(everybody);
	char *cut;
	size_t i;

	printf(" what is not whole\n");
	for (i = 0; i < sizeof(strange) / sizeof(strange[0]); i++)
		freedv_stations_take(strange[i]);
	expect(listed(0) == 0, "strange messages make no station");
	for (i = 0; i < length; i++) {
		cut = g_strndup(everybody, i);
		freedv_stations_take(cut);
		g_free(cut);
	}
	freedv_stations_clear();
	freedv_stations_take("[\"new_connection\",{\"sid\":\"a\",\"callsign\":"
		"\"<b>W1AW\\n\\u0007 A VERY LONG CALLSIGN INDEED\"}]");
	freedv_stations_take("[\"freq_change\",{\"sid\":\"a\",\"freq\":nan}]");
	expect(listed(0) == 0, "a frequency that is no number is none");
	freedv_stations_take("[\"freq_change\",{\"sid\":\"a\",\"freq\":14236000}]");
	expect(listed(0) == 1 && strlen(list[0]->callsign) == FREEDV_CALLSIGN_ROOM - 1,
		"a callsign too long is cut");
	for (i = 0; i < MANY; i++) {
		g_snprintf(text, sizeof(text), "[\"new_connection\",{\"sid\":\"m%d\",\"callsign\":\"N%dA\"}]",
			(int)i, (int)i);
		freedv_stations_take(text);
		g_snprintf(text, sizeof(text), "[\"freq_change\",{\"sid\":\"m%d\",\"freq\":14236000}]", (int)i);
		freedv_stations_take(text);
	}
	expect(listed(0) == 1000, "and more than there is room for are left out");
	freedv_stations_clear();
}

static int band_of(const char *name) {
	int i;

	for (i = 0; i < freedv_calling_bands(); i++) {
		if (!strcmp(freedv_calling_band(i), name))
			return i;
	}
	return 0;
}

static void test_calling(void) {
	int twenty = band_of("20M");
	int forty = band_of("40M");
	int eighty = band_of("80M");
	int hz = 3500000;
	int i;

	printf(" the calling frequencies\n");
	expect(freedv_calling_next(twenty, 7100000, 0) == 14236000
		&& freedv_calling_shown(twenty, 7100000, 0) == 14236000, "20M goes to 14.236");
	expect(freedv_calling_next(twenty, 14236000, 0) == 14240000
		&& freedv_calling_next(twenty, 14240000, 0) == 14236000, "again, to 14.240, and back");
	expect(freedv_calling_is_on(twenty, 14240000, 0) && !freedv_calling_is_on(forty, 14240000, 0)
		&& freedv_calling_shown(twenty, 14240000, 0) == 14240000, "the one that is on is known");
	expect(freedv_calling_next(forty, 0, 0) == 7174000 && freedv_calling_next(forty, 0, 1) == 7177000,
		"40M is 7.174, and in RADE1, on the lower sideband, 7.177");
	expect(freedv_calling_next(twenty, 0, 1) == 14236000, "above 10 MHz they are the same");
	for (i = 0; i < 5; i++)
		hz = freedv_calling_next(eighty, hz, 0);
	expect(hz == 3694000 && freedv_calling_next(eighty, hz, 0) == 3800000, "80M has five");
}

int main(void) {
	printf("test_freedv_stations\n");
	test_stations();
	test_strange();
	test_calling();
	if (checks_failed != 0) {
		printf("test_freedv_stations: %d FAILED\n", checks_failed);
		return 1;
	}
	printf("test_freedv_stations: all passed\n");
	return 0;
}
