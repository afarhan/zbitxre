// SPDX-License-Identifier: GPL-3.0-or-later
//
// test_countries.c — clients/gtk/countries.c: where a callsign is.
//
// The country file is not in the repository, so a small one is written for
// the occasion, a few countries in the file's own form, with its line ends.
// A country file named on the command line is read as well, and what it says
// of each callsign after it is printed, to try the real one by hand:
//
//     build/test_countries data/cty.dat W1AW EA8/DL1ABC

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "countries.h"

#define FILE_ARGUMENT 1
#define COUNTRIES_IN_SAMPLE 7

static const char sample[] =
	"United States:            05:  08:  NA:   37.60:    91.87:     5.0:  K:\r\n"
	"    AA,K,N,W,=YL3IZ/MM,K4,W0(4)[7],W6(3)[6],W7(3)[6],\r\n"
	"    =W6ABC(5)[8],=KG4XYZ(4),=N9ZZZ{OC}(31);\r\n"
	"Guantanamo Bay:           08:  11:  NA:   20.00:    75.00:     5.0:  KG4:\r\n"
	"    KG4,=W1AW/KG4;\r\n"
	"Hawaii:                   31:  61:  OC:   21.12:   157.48:    10.0:  KH6:\r\n"
	"    AH6,KH6,=W1XX;\r\n"
	"Canary Islands:           33:  36:  AF:   28.32:    15.85:     0.0:  EA8:\r\n"
	"    EA8,=EA1AK/8;\r\n"
	"Spain:                    14:  37:  EU:   40.37:     4.88:    -1.0:  EA:\r\n"
	"    EA;\r\n"
	"Fed. Rep. of Germany:     14:  28:  EU:   51.00:   -10.00:    -1.0:  DL:\r\n"
	"    DA,DL;\r\n"
	"France:                   14:  27:  EU:   46.00:    -2.00:    -1.0:  F:\r\n"
	"    F;\r\n";

static int checks_failed;

static void expect(int ok, const char *what) {
	if (ok) {
		printf("  ok      %s\n", what);
		return;
	}
	printf("  FAILED  %s\n", what);
	checks_failed++;
}

static void expect_at(const char *callsign, const char *continent, int zone, const char *why) {
	struct country found;
	char what[120];
	int is_right;

	memset(&found, 0, sizeof(found));
	is_right = countries_find(callsign, &found) && !strcmp(found.continent, continent)
		&& found.cq_zone == zone;
	snprintf(what, sizeof(what), "%s is in %s, zone %d: %s", callsign, continent, zone, why);
	expect(is_right, what);
	if (!is_right)
		printf("          it said %s, zone %d\n", found.continent, found.cq_zone);
}

static void expect_nowhere(const char *callsign, const char *why) {
	struct country found;
	char what[120];

	snprintf(what, sizeof(what), "%s is in no country: %s", callsign, why);
	expect(!countries_find(callsign, &found), what);
}

static int load_text(const char *text, size_t length) {
	char path[] = "/tmp/zbitxre_countries_XXXXXX";
	int file = mkstemp(path);
	int count;

	if (file < 0)
		return -1;
	if (write(file, text, length) != (ssize_t)length)
		printf("the sample could not be written\n");
	close(file);
	count = countries_load(path);
	unlink(path);
	return count;
}

static int print_places(int count, char **words) {
	struct country found;
	int i;

	printf("%d countries\n", countries_load(words[FILE_ARGUMENT]));
	for (i = FILE_ARGUMENT + 1; i < count; i++) {
		if (countries_find(words[i], &found))
			printf("%-12s %s zone %d\n", words[i], found.continent, found.cq_zone);
		else
			printf("%-12s nowhere\n", words[i]);
	}
	return EXIT_SUCCESS;
}

int main(int count, char **words) {
	static const char zeros[317];

	if (count > FILE_ARGUMENT)
		return print_places(count, words);

	printf("countries:\n");
	expect(countries_load("/nowhere/cty.dat") < 0 && !countries_are_loaded(),
		"with no file, it says so");
	expect_nowhere("W1AW", "there is no file");

	expect(load_text(sample, strlen(sample)) == COUNTRIES_IN_SAMPLE && countries_are_loaded(),
		"every country of the sample is read");
	expect_at("W1AW", "NA", 5, "the country's own zone");
	expect_at("w1aw", "NA", 5, "small letters are the same");
	expect_at("W0ABC", "NA", 4, "a prefix with a zone of its own");
	expect_at("EA5XX", "EU", 14, "a prefix");
	expect_at("EA8XX", "AF", 33, "the longest prefix is the one");
	expect_at("W6ABC", "NA", 5, "a callsign listed with its zone, not W6's");
	expect_at("N9ZZZ", "OC", 31, "a callsign listed with a continent of its own");
	expect_at("W1XX", "OC", 31, "a callsign listed under another country");

	expect_at("W3LPL-#", "NA", 5, "a skimmer");
	expect_at("W1AW/P", "NA", 5, "portable");
	expect_at("W6ABC/QRP", "NA", 5, "listed, and at low power");
	expect_at("W1AW/6", "NA", 3, "in another call area");
	expect_at("EA8/DL1ABC", "AF", 33, "a prefix before");
	expect_at("DL1ABC/EA8/P", "AF", 33, "a prefix after, and portable");
	expect_at("F/DL1ABC", "EU", 14, "a prefix of one letter");
	expect_at("W1AW/KH6", "OC", 31, "a prefix with a figure");
	expect_at("EA1AK/8", "AF", 33, "listed whole, with its figure");
	expect_nowhere("DL1ABC/MM", "at sea");
	expect_nowhere("DL1ABC/AM", "in the air");
	expect_at("YL3IZ/MM", "NA", 5, "at sea, and listed");

	expect_at("KG4AB", "NA", 8, "Guantanamo Bay, two letters");
	expect_at("KG4ABC", "NA", 5, "the United States, three letters");
	expect_at("KG4XYZ", "NA", 4, "and one that is listed");

	expect_nowhere("QQ1ABC", "no such prefix");
	expect_nowhere("", "nothing at all");
	expect_nowhere("ABCDEFGHIJKLMNOPQRSTUVW", "longer than a callsign");

	expect(load_text(zeros, sizeof(zeros)) < 0 && !countries_are_loaded(),
		"a file left all zero bytes by a power cut is no file");
	countries_forget();

	if (checks_failed) {
		printf("countries: %d checks FAILED\n", checks_failed);
		return EXIT_FAILURE;
	}
	printf("countries: all checks passed\n");
	return EXIT_SUCCESS;
}
