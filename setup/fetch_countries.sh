#!/bin/bash
# fetch_countries.sh — fetches the country file, data/cty.dat, by which the
# DX tab knows the region and the CQ zone a callsign is in.
#
#     setup/fetch_countries.sh
#
# It is AD1C's Big CTY, of country-files.com, which logging programs share. It
# is not kept in the repository, being its author's, and changes every few
# weeks; run this again for a newer one, and then start the window again.
#
# It has no sum to be checked against, since it changes. What comes is kept
# only if it looks like the file, with some three hundred countries in it, and
# until then the one that was there stays. It needs curl.

cd "$(dirname "$0")/.." || exit 1

FROM=${1:-https://www.country-files.com/bigcty/cty.dat}
FILE=data/cty.dat
FEWEST_COUNTRIES=300

mkdir -p data
if ! curl --fail --silent --show-error --location --max-time 60 -o "$FILE.part" "$FROM"; then
	rm -f "$FILE.part"
	echo "the country file could not be fetched; nothing is changed"
	exit 1
fi
countries=$(grep -cE '^[A-Z][^:]*: +[0-9]+: +[0-9]+: +(NA|SA|EU|AF|AS|OC):' "$FILE.part")
if [ "$countries" -lt "$FEWEST_COUNTRIES" ]; then
	rm -f "$FILE.part"
	echo "what came is not the country file; nothing is changed"
	exit 1
fi
sync "$FILE.part"
mv "$FILE.part" "$FILE"
echo "$FILE has $countries countries"
