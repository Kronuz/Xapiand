# footprint-regression: journal history

Doing entries trimmed from the journal, oldest first.

- Bisect step (A1). Baseline e5864abe0 (= landing f50edad99 in src) and head 1aeb91c06 (master in
  b0df74f65) binaries are clone-copied from speed-floor's build-S-e586 / build-S into
  ~/.scratch/xapiand/footprint-regression/bin/. Builds: `build.sh SRC NAME` there (Release, Ninja,
  deps cloned from speed-floor's deps-S), one light job per point with `--ref P=<commit>`.
  Measurement: speed-floor's harness/bench/footprint_ab.sh at 44243826 (`--ref FL`), harness at
  ec4e6d93 (`--ref CH`), C-wiki 50000 docs, rounds rotated, under strict.

