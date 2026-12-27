// SPDX-License-Identifier: GPL-3.0-or-later
//
// test_spots.c — clients/gtk/spots.c: a cluster's lines read as spots, the
// mode each is in, which of them a filter shows, where a tap on one tunes,
// and whether it is in the log.
//
// The lines are made up, in the forms DXSpider, AR-Cluster and CC Cluster
// send. The country file is not in the repository, so a small one is
// written for the occasion, as test_countries.c does.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "countries.h"
#include "spots.h"

// 25 December 2026, 14:35:20 UTC, and ten seconds after that midnight
#define NOW 1798209320LL
#define MIDNIGHT (NOW - 14 * 3600 - 35 * 60 - 20)
#define MINUTE 60
#define HOUR 3600
#define SHOWN_MOST 10
#define LINE_MOST 200

static const char country_file[] =
	"United States:  05:  08:  NA:   37.60:    91.87:     5.0:  K:\n"
	"    AA,K,N,W,W6(3)[6];\n"
	"Japan:          25:  45:  AS:   36.40:  -138.38:    -9.0:  JA:\n"
	"    JA;\n"
	"Fed. Rep. of Germany: 14: 28: EU: 51.00: -10.00: -1.0: DL:\n"
	"    DL;\n";

static int checks_failed;
static struct spot spot;

static void expect(int ok, const char *what) {
	if (ok) {
		printf("  ok      %s\n", what);
		return;
	}
	printf("  FAILED  %s\n", what);
	checks_failed++;
}

static int reads(const char *line) {
	return spot_read(line, NOW, &spot);
}

static int is_spot(const char *dx, const char *de, int hz, const char *comment, int64_t at_s) {
	return !strcmp(spot.dx, dx) && !strcmp(spot.de, de) && spot.hz == hz
		&& !strcmp(spot.comment, comment) && spot.at_s == at_s;
}

static void check_lines(void) {
	int64_t at_1432 = MIDNIGHT + 14 * HOUR + 32 * MINUTE;

	printf(" the lines\n");
	expect(reads("DX de W3LPL-#:   14025.0  JA1ABC       CW 23 dB  25 WPM  CQ       1432Z")
			&& is_spot("JA1ABC", "W3LPL", 14025000, "CW 23 dB  25 WPM  CQ", at_1432),
		"a skimmer's, as DXSpider spaces it");
	expect(reads("DX de K1ABC:     14195.0  ZL2XX        up 5                           1432Z FN42\r\n")
			&& is_spot("ZL2XX", "K1ABC", 14195000, "up 5", at_1432),
		"with a grid after the time, and the line's end");
	expect(reads("DX de K1ABC      7012.35  F/DL1ABC/P   1432Z\a\a")
			&& is_spot("F/DL1ABC/P", "K1ABC", 7012350, "", at_1432),
		"with no colon, no observation, tenths of a kHz and bells");
	expect(reads("DX de SM7IUN-#:14025.1 JA1ABC CW 1432Z")
			&& is_spot("JA1ABC", "SM7IUN", 14025100, "CW", at_1432),
		"with no space after the colon");
	expect(reads("dx de k1abc: 14195 zl2xx tnx") && is_spot("ZL2XX", "K1ABC", 14195000, "tnx", NOW),
		"in small letters, with no time: it is now");
	expect(reads("DX de K1ABC: 14195.0 ZL2XX qrx 1500Z pse 1432Z")
			&& is_spot("ZL2XX", "K1ABC", 14195000, "qrx 1500Z pse", at_1432),
		"with a time in the observation: the last is the spot's");
	expect(reads("DX de K1ABC: 14195.0 ZL2XX caf\xc3\xa9 1432Z") && !strcmp(spot.comment, "caf"),
		"letters that are not ASCII are left out");

	expect(!reads(""), "an empty line is no spot");
	expect(!reads("Welcome to the cluster"), "nor is a greeting");
	expect(!reads("To ALL de K1ABC: 14195.0 is busy"), "nor an announcement");
	expect(!reads("DX de "), "nor a line cut short after its beginning");
	expect(!reads("DX de K1ABC:"), "nor after who heard it");
	expect(!reads("DX de K1ABC: 14195.0"), "nor after the frequency");
	expect(!reads("DX de K1ABC: high ZL2XX 1432Z"), "nor one with a word for the frequency");
	expect(!reads("DX de K1ABC: 50313.0 ZL2XX 1432Z"), "nor one on a band the radio does not have");
	expect(!reads("DX de K1ABC: 99999999999999999999.0 ZL2XX"), "nor one with an absurd frequency");
	expect(!reads("DX de K1ABC: 14195.0 ABCDEFGHIJKLMNOPQRST 1432Z"),
		"nor one with a callsign longer than any");
}

static void check_list(void) {
	int64_t at_1432 = MIDNIGHT + 14 * HOUR + 32 * MINUTE;

	printf(" the last spots, listed\n");
	expect(reads("  14025.0 JA1ABC      25-Dec-2026 1432Z CW 23 dB 25 WPM       <W3LPL-#>")
			&& is_spot("JA1ABC", "W3LPL", 14025000, "CW 23 dB 25 WPM", at_1432)
			&& spot.is_from_list && spot.kind == SPOT_CW, "as DXSpider writes it");
	expect(reads("14195.0  ZL2XX  24-Dec-2026 2350Z  a <b> c  <K1ABC> MA\r\n")
			&& is_spot("ZL2XX", "K1ABC", 14195000, "a <b> c", MIDNIGHT - 10 * MINUTE),
		"yesterday's, with a state after it");
	expect(reads("K1ABC de X 25-Dec 1435Z > 7012.3 F/DL1ABC 25-dec-2026 1432Z <K1ABC>")
			&& is_spot("F/DL1ABC", "K1ABC", 7012300, "", at_1432), "after a prompt");
	expect(reads("14195.0 ZL2XX 29-Feb-2024 0000Z <K1ABC>") && spot.at_s == 1709164800,
		"on a leap year's day");
	expect(!reads("14195.0 ZL2XX 29-Feb-2026 0000Z <K1ABC>"), "and not in another year");
	expect(!reads("14195.0 ZL2XX 26-Dec-2026 1432Z <K1ABC>"), "nor tomorrow's");
	expect(!reads("14195.0 ZL2XX 25-Dec-2026 1432Z up 5"), "nor with nobody who heard it");
	expect(!reads("14195.0 ZL2XX 25-Dec-2026 1432Z"), "nor one that ends at the time");
	expect(!reads("14195.0 ZL2XX 25-Dec-2026"), "nor at the date");
	expect(!reads("ZL2XX 25-Dec-2026 1432Z <K1ABC>"), "nor without a frequency");
	expect(!reads("Last login 25-Dec-2026 1432Z from <somewhere>"), "nor a greeting with a date");
}

static int writes(const char *dx, const char *khz, const char *comment, const char *wanted) {
	char line[SPOT_LINE_ROOM];
	const char *why = NULL;
	int is_written = spot_write(dx, khz, comment, line, sizeof(line), &why);

	if (wanted == NULL)
		return !is_written && why != NULL && line[0] == 0;
	return is_written && !strcmp(line, wanted);
}

static void check_writing(void) {
	printf(" one to send\n");
	expect(writes("ja1abc", "14025", " CW 599 ", "DX 14025.0 JA1ABC CW 599"), "a spot");
	expect(writes("EA8/DL1ABC", "7012.36", "", "DX 7012.4 EA8/DL1ABC"),
		"with no comment, and the frequency to a tenth");
	expect(writes("K1ABC", "14025.0", "a\r\nDX 1 b", "DX 14025.0 K1ABC aDX 1 b"),
		"a line's end in the comment is left out");
	expect(writes("K1ABC", "14025.0", "1234567890123456789012345678901234567890",
		"DX 14025.0 K1ABC 123456789012345678901234567890"), "a long comment is cut");
	expect(writes("", "14025.0", "CW", NULL), "none without a callsign");
	expect(writes("HELLO", "14025.0", "CW", NULL), "nor with a word for one");
	expect(writes("K1 ABC", "14025.0", "CW", NULL), "nor with a space in it");
	expect(writes("K1ABC", "", "CW", NULL), "nor without a frequency");
	expect(writes("K1ABC", "14.025", "CW", NULL), "nor with one in MHz");
	expect(writes("K1ABC", "14400.0", "CW", NULL), "nor with one outside the bands");
}

static void check_times(void) {
	printf(" the time\n");
	expect(reads("DX de K1ABC: 14195.0 ZL2XX 2350Z")
			&& spot.at_s == MIDNIGHT - 10 * MINUTE, "ten to midnight was yesterday");
	expect(reads("DX de K1ABC: 14195.0 ZL2XX 1438Z")
			&& spot.at_s == MIDNIGHT + 14 * HOUR + 38 * MINUTE,
		"three minutes from now is a clock that is fast, not yesterday");
	expect(spot_read("DX de K1ABC: 14195.0 ZL2XX 0002Z", MIDNIGHT - 30, &spot)
			&& spot.at_s == MIDNIGHT + 2 * MINUTE,
		"and so it is across midnight");
}

static void expect_mode(const char *khz, const char *comment, const char *mode,
		enum spot_kind kind, int is_guessed) {
	char line[LINE_MOST];
	char what[LINE_MOST];

	snprintf(line, sizeof(line), "DX de K1ABC: %s ZL2XX %s 1432Z", khz, comment);
	snprintf(what, sizeof(what), "%s \"%s\" is %s", khz, comment, mode);
	if (mode[0] == 0)
		snprintf(what, sizeof(what), "%s \"%s\" is digital, and not known which", khz, comment);
	expect(reads(line) && !strcmp(spot.mode, mode) && spot.kind == kind
		&& spot.is_mode_guessed == is_guessed, what);
}

static void check_modes(void) {
	printf(" the mode\n");
	expect_mode("14025.0", "CW 23 dB", "CW", SPOT_CW, 0);
	expect_mode("14025.0", "tnx ssb qso", "PHONE", SPOT_PHONE, 0);
	expect_mode("14090.0", "FT8 -12dB", "FT8", SPOT_FT8, 0);
	expect_mode("14090.0", "ft-8 f/h", "FT8", SPOT_FT8, 0);
	expect_mode("14074.0", "<FT4>", "FT4", SPOT_OTHER, 0);
	expect_mode("14085.0", "RTTY cqww", "RTTY", SPOT_OTHER, 0);
	expect_mode("14195.0", "SCWARTZ USBX", "PHONE", SPOT_PHONE, 1);
	expect_mode("14025.0", "up 2", "CW", SPOT_CW, 1);
	expect_mode("14074.0", "tnx", "FT8", SPOT_FT8, 1);
	expect_mode("14076.4", "tnx", "FT8", SPOT_FT8, 1);
	expect_mode("14085.0", "tnx", "", SPOT_OTHER, 1);
	expect_mode("14195.0", "up 5", "PHONE", SPOT_PHONE, 1);
	expect_mode("7012.0", "tnx", "CW", SPOT_CW, 1);
	expect_mode("7185.0", "tnx", "PHONE", SPOT_PHONE, 1);
	expect_mode("10149.9", "tnx", "", SPOT_OTHER, 1);
}

static void expect_tuning(const char *khz, const char *comment, int hz, const char *mode,
		int has_the_mode, const char *what) {
	struct spot_tuning tuning;
	char line[LINE_MOST];

	snprintf(line, sizeof(line), "DX de K1ABC: %s ZL2XX %s 1432Z", khz, comment);
	if (!reads(line)) {
		expect(0, what);
		return;
	}
	spot_tune(&spot, &tuning);
	expect(tuning.hz == hz && !strcmp(tuning.mode, mode)
		&& tuning.has_the_mode == has_the_mode, what);
}

static void check_tuning(void) {
	printf(" where to tune\n");
	expect_tuning("14025.0", "CW", 14025000, "CW", 1, "CW, on it");
	expect_tuning("14195.0", "SSB", 14195000, "USB", 1, "phone on 20 metres, USB");
	expect_tuning("7185.0", "SSB", 7185000, "LSB", 1, "phone on 40 metres, LSB");
	expect_tuning("5405.0", "SSB", 5405000, "USB", 1, "phone on 60 metres, USB");
	expect_tuning("14075.6", "FT8", 14074000, "FT8", 1, "FT8, on the band's own dial frequency");
	expect_tuning("14090.8", "FT8", 14090000, "FT8", 1, "an expedition's FT8, where it is");
	expect_tuning("14085.0", "RTTY", 14085000, "USB", 0, "RTTY, which the radio has not: USB");
}

static int count_shown(const struct spot_filter *filter, const char *first) {
	const struct spot *shown[SHOWN_MOST];
	int count = spots_shown(filter, NOW, shown, SHOWN_MOST);

	if (count > 0 && strcmp(shown[0]->dx, first))
		return -1;
	return count;
}

static void add(const char *line) {
	if (!reads(line)) {
		printf("  FAILED  not read: %s\n", line);
		checks_failed++;
		return;
	}
	spots_add(&spot);
}

static void check_filters(void) {
	struct spot_filter filter;
	const struct spot *shown[SPOTS_KEPT + 1];
	char line[LINE_MOST];
	int i;

	printf(" the filters\n");
	spots_forget();
	spots_filter_none(&filter);
	expect(count_shown(&filter, "") == 0, "with no spots, none are shown");
	add("DX de K1ABC: 14025.0 JA1AA CW 1400Z");
	add("DX de W6ABC: 7185.0 DL1BB SSB 1425Z");
	add("DX de DL1ABC: 14074.0 K1CC FT8 1430Z");
	add("DX de QQ1ABC: 14195.0 QQ1DD 1434Z");
	expect(count_shown(&filter, "QQ1DD") == 4, "all four, the newest first");
	expect(reads("DX de QQ1ABC: 14195.0 QQ1DD 1434Z") && !spots_add(&spot)
			&& count_shown(&filter, "QQ1DD") == 4, "the same one again is not kept twice");

	filter.bands = SPOT_BIT(spot_band_of(7100000));
	expect(count_shown(&filter, "DL1BB") == 1, "40 metres alone");
	spots_filter_none(&filter);
	filter.kinds = SPOT_BIT(SPOT_CW) | SPOT_BIT(SPOT_FT8);
	expect(count_shown(&filter, "K1CC") == 2, "CW and FT8");
	spots_filter_none(&filter);
	filter.de_continents = SPOT_BIT(SPOT_NA);
	expect(count_shown(&filter, "DL1BB") == 2, "heard in North America; one from nowhere is not");
	filter.de_zones = SPOT_ZONE_BIT(4) | SPOT_ZONE_BIT(5);
	expect(count_shown(&filter, "JA1AA") == 1, "and in zones 4 and 5");
	spots_filter_none(&filter);
	filter.dx_continents = SPOT_BIT(SPOT_AS) | SPOT_BIT(SPOT_EU);
	expect(count_shown(&filter, "DL1BB") == 2, "the DX in Asia and Europe");
	spots_filter_none(&filter);
	filter.oldest_s = 10 * MINUTE;
	expect(count_shown(&filter, "QQ1DD") == 2, "not older than ten minutes");

	spots_filter_none(&filter);
	spots_log_begin();
	spots_log_take("<CALL:5>K1CC <BAND:3>20m <MODE:3>FT8 <EOR>");
	spots_log_take("<CALL:4>K1CC <BAND:3>20m <MODE:3>FT8 <EOR>");
	spots_log_end();
	filter.is_logged_hidden = 1;
	expect(count_shown(&filter, "QQ1DD") == 3, "those in the log on the band and mode hidden");

	countries_forget();
	spots_filter_none(&filter);
	filter.de_continents = SPOT_BIT(SPOT_NA);
	filter.de_zones = SPOT_ZONE_BIT(5);
	expect(count_shown(&filter, "QQ1DD") == 4, "with no country file, places let all through");

	spots_forget();
	spots_filter_none(&filter);
	for (i = 0; i < SPOTS_KEPT + 20; i++) {
		snprintf(line, sizeof(line), "DX de K1ABC: %d.0 ZL%dX CW 1432Z", 14000 + i % 60, i);
		add(line);
	}
	snprintf(line, sizeof(line), "ZL%dX", SPOTS_KEPT + 19);
	i = spots_shown(&filter, NOW, shown, SPOTS_KEPT + 1);
	expect(i == SPOTS_KEPT && !strcmp(shown[0]->dx, line) && !strcmp(shown[i - 1]->dx, "ZL20X"),
		"of more than are kept, the newest are");
}

static int is_order(const char *wanted) {
	const struct spot *shown[SHOWN_MOST];
	struct spot_filter filter;
	char order[LINE_MOST] = "";
	int count;
	int i;

	spots_filter_none(&filter);
	count = spots_shown(&filter, NOW, shown, SHOWN_MOST);
	for (i = 0; i < count; i++) {
		strcat(order, shown[i]->dx);
		strcat(order, " ");
	}
	return !strcmp(order, wanted);
}

static void check_order(void) {
	char line[LINE_MOST];
	int i;

	printf(" the last spots among the others\n");
	spots_forget();
	add("DX de K1ABC: 14195.0 A1LIVE 1434Z");
	add("14195.0 A2NEW 25-Dec-2026 1433Z <K1ABC>");
	add("DX de K1ABC: 14195.0 A3LIVE 1433Z");
	add("14195.0 A4SAME 25-Dec-2026 1433Z <K1ABC>");
	add("14195.0 A1LIVE 25-Dec-2026 1434Z <K1ABC>");
	add("14195.0 A5OLD 25-Dec-2026 1400Z <K1ABC>");
	expect(is_order("A3LIVE A1LIVE A2NEW A4SAME A5OLD "),
		"each is put by its time, and one that came already is not kept twice");
	for (i = 0; i < SPOTS_KEPT; i++) {
		snprintf(line, sizeof(line), "DX de K1ABC: 14195.0 ZL%dX 1434Z", i);
		add(line);
	}
	reads("14195.0 A6OLD 25-Dec-2026 1300Z <K1ABC>");
	expect(!spots_add(&spot), "with no room left, an old one is let go");
	spots_forget();
}

static enum spot_logged logged(const char *khz, const char *dx, const char *comment) {
	char line[LINE_MOST];

	snprintf(line, sizeof(line), "DX de K1ABC: %s %s %s 1432Z", khz, dx, comment);
	if (!reads(line))
		return (enum spot_logged)-1;
	return spots_log_has(&spot);
}

static void check_log(void) {
	printf(" the log\n");
	spots_log_begin();
	spots_log_end();
	expect(logged("14025.0", "JA1ABC", "CW") == SPOT_NOT_LOGGED, "an empty log has nobody");
	spots_log_begin();
	spots_log_take("zbitxre logbook <ADIF_VER:5>3.1.4 <PROGRAMID:7>zbitxre <EOH>");
	spots_log_take("<CALL:6>JA1ABC <QSO_DATE:8>20260408 <TIME_ON:4>0445 <FREQ:6>14.025 "
		"<BAND:3>20m <MODE:2>CW <RST_SENT:3>599 <EOR>");
	spots_log_take("<CALL:6>JA1ABC <FREQ:5>7.185 <BAND:3>40m <MODE:3>SSB <SUBMODE:3>LSB <EOR>");
	spots_log_take("<call:5:s>ZL2XX <freq:9>28.515000 <mode:3>USB <eor>");
	spots_log_take("<CALL:7>DL1ABC/ <BAND:3>20m <MODE:4>MFSK <SUBMODE:3>FT4 <EOR>");
	spots_log_take("<COMMENT:8><CALL:3> <CALL:7>VK3AA/P <BAND:3>15m <MODE:2>AM <EOR>");
	spots_log_take("<CALL:600>TOO FAR");
	spots_log_take("<CALL");
	expect(logged("14025.0", "JA1ABC", "CW") == SPOT_NOT_LOGGED,
		"until the end, the log is what it was");
	spots_log_end();
	expect(logged("14030.0", "JA1ABC", "CW") == SPOT_LOGGED_HERE, "on this band and in this mode");
	expect(logged("14030.0", "JA1ABC", "") == SPOT_LOGGED_HERE, "and with the mode guessed");
	expect(logged("14195.0", "JA1ABC", "SSB") == SPOT_LOGGED_ELSEWHERE, "on this band in CW alone");
	expect(logged("7030.0", "JA1ABC", "CW") == SPOT_LOGGED_ELSEWHERE, "in this mode on 20 alone");
	expect(logged("7200.0", "JA1ABC", "SSB") == SPOT_LOGGED_HERE, "LSB in the log is phone");
	expect(logged("28400.0", "ZL2XX", "SSB") == SPOT_LOGGED_HERE,
		"in small letters, with a frequency and no band");
	expect(logged("21300.0", "VK3AA", "SSB") == SPOT_LOGGED_HERE,
		"portable in the log, AM, and a \"<\" in the remarks");
	expect(logged("14085.0", "JA1ABC", "") == SPOT_LOGGED_ELSEWHERE,
		"in the digital part, mode not known: not said to be worked");
	expect(logged("14025.0", "EA8/JA1ABC", "CW") == SPOT_NOT_LOGGED,
		"the same station from another country is another");
	expect(logged("14025.0", "JA1AB", "CW") == SPOT_NOT_LOGGED,
		"a callsign that is only the beginning of one is not it");
}

int main(void) {
	char path[] = "/tmp/zbitxre_countries_XXXXXX";
	int file = mkstemp(path);

	printf("spots:\n");
	if (file < 0 || write(file, country_file, strlen(country_file)) != (ssize_t)strlen(country_file)
			|| countries_load(path) < 0) {
		printf("the sample country file could not be used\n");
		return EXIT_FAILURE;
	}
	close(file);
	unlink(path);

	check_lines();
	check_list();
	check_writing();
	check_times();
	check_modes();
	check_tuning();
	check_filters();
	check_order();
	check_log();

	if (checks_failed) {
		printf("spots: %d checks FAILED\n", checks_failed);
		return EXIT_FAILURE;
	}
	printf("spots: all checks passed\n");
	return EXIT_SUCCESS;
}
