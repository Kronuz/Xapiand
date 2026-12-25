# engine-stage-split: the load-state guard, sourced by the probe's scripts (needs here, D, X, QS, corpus, limit).
# retired-segments-linger's loadstate.sh decides: exit 1 is an uncommitted merge or a file no head names.
#   guard DIR           refuses (exit 1) unless the strata load under DIR is clean
#   load_clean BIN OUT [SUB]  loads S's arm with BIN into OUT, the server's stop ESP_STOPDELAY seconds (10) after
#                       the harness's, so the last merge commits; retries until loadstate passes on the load's data
#                       directory (SUB below it only: data/CORPUS for a binary whose meta index never settles), at
#                       most 3 loads; the whole directory's state is printed either way
rsl=$here/../retired-segments-linger
guard() {
	grc=0
	"$rsl/loadstate.sh" "$1" || grc=$?
	[ $grc -eq 0 ] || { echo "esp: the load $1 is not clean (loadstate exit $grc): refused"; exit 1; }
}
load_clean() {
	for try in 1 2 3; do
		rm -rf "$2"
		STOPDELAY_BIN=$1 STOPDELAY_S=${ESP_STOPDELAY:-10} python3 "$JOB_REF_SF/harness/closing_floor.py" run \
			--harness "$JOB_REF_CH/harness" --data "$D" --s "$rsl/stopdelay.py" --x "$X" --out "$2" --corpus "$corpus" \
			--limit "$limit" --arms S --queries "$QS" --port 18997 --rounds 91 --runs 0
		"$rsl/loadstate.sh" -v "$2/work/$corpus-S" || true
		grc=0
		"$rsl/loadstate.sh" "$2/work/$corpus-S${3:+/$3}" || grc=$?
		echo "esp: load $2 with $1, try $try: loadstate exit $grc on ${3:-the data directory}, $(du -sk "$2/work/$corpus-S" | cut -f1) KiB"
		[ $grc -eq 0 ] && return 0
	done
	echo "esp: no clean load of $1 in 3 tries"
	exit 1
}
