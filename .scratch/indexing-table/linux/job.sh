#!/bin/sh
# job.sh build ARM | measure CORPUS LIMIT ROUND: indexing-table (A6) on document-gate's Linux VM (D105), guest dir ~/itab.
#   build S|B: syncs the arm's tree (S: the job's commit; B: $JOB_REF_BASE, the landing's first parent), speed-floor's driver
#     (SF) and the closing harness (CH) at the job's refs and the corpus samples, builds it (vm/build.sh), stamps it;
#     a tree already extracted at the same commit is kept, so a timed-out build resumes.
#   measure: checks the stamps name the same trees and memory-floor-linux's X build (~/mf/build-X, Xapiand:cfc2a5b80),
#     runs vm/measure.sh (arms S, B, X and A, S's binary again for the A/A; S B X A in odd rounds, A X B S in even)
#     and copies its rows here (out/CORPUS-rROUND). LIMIT 1000 is a dry run on the first 1,000 documents.
# The VM is shut down on every exit.
set -eu
H=/Users/kronuz/code/Kronuz/Xapiand-wt/xapiand/indexing-table/.scratch/indexing-table/linux
D=$HOME/.scratch/vm-document-gate; V="$D/vm.sh linux"
REPO=/Users/kronuz/code/Kronuz/Xapiand; DATA=$REPO/.scratch/xapiand/speed-floor/data
C=$(git -C "$PWD" rev-parse HEAD) B=$(git -C "${JOB_REF_BASE:?}" rev-parse HEAD) X=cfc2a5b80
SF=${JOB_REF_SF:?} CH=${JOB_REF_CH:?}
tree() { git -C "$REPO" rev-parse "$1:src" "$1:CMakeLists.txt" "$1:cmake" | tr '\n' ' '; }
want() { case $1 in S) echo "S $(tree "$C")";; B) echo "B $(tree "$B")";; esac; }
refs="SF $(git -C "$SF" rev-parse HEAD) CH $(git -C "$CH" rev-parse HEAD)"
if [ "$($V status)" = running ] || pgrep -f "vm-document-gate/linux/disk.qcow2" >/dev/null; then echo "the VM is in use"; exit 1; fi
trap 'exit 1' HUP INT TERM
trap '$V stop; pgrep -f vm-document-gate/linux/disk.qcow2 && echo "qemu still running" || echo "VM stopped"' EXIT
$V start
$V ssh 'mkdir -p ~/itab'
tar -C "$H/vm" -cf - . | $V ssh 'tar -xf - -C ~/itab'
case $1 in
build)
  a=$2; c=$C; [ "$a" = B ] && c=$B
  $V ssh "rm -f ~/itab/stamp-$a; test \"\$(cat ~/itab/src-$a 2>/dev/null)\" = $c" ||
    git -C "$REPO" archive --prefix=$a/ "$c" | $V ssh "rm -rf ~/itab/$a && tar -xf - -C ~/itab && echo $c > ~/itab/src-$a"
  git -C "$SF" archive --prefix=sf/ HEAD harness | $V ssh 'rm -rf ~/itab/sf && tar -xf - -C ~/itab'
  git -C "$CH" archive --prefix=ch/ HEAD harness | $V ssh 'rm -rf ~/itab/ch && tar -xf - -C ~/itab'
  $V ssh 'test -d ~/itab/data' || tar -C "$DATA" -cf - corpora/sample-50000/wiki.ndjson corpora/sample-200000/logs.ndjson queries | $V ssh 'mkdir -p ~/itab/data && tar -xf - -C ~/itab/data'
  $V ssh "sh ~/itab/build.sh $a"
  echo "$(want $a)$refs" | $V ssh "cat > ~/itab/stamp-$a"
  ;;
measure)
  for a in S B; do
    got=$($V ssh "cat ~/itab/stamp-$a" || true)
    [ "$got" = "$(want $a)$refs" ] || { echo "VM's $a is for: $got"; echo "this job wants: $(want $a)$refs"; exit 1; }
  done
  $V ssh "grep -q 'X $(tree $X)' ~/mf/stamp" || { echo "~/mf/build-X is not Xapiand:$X"; exit 1; }
  $V ssh "sh ~/itab/measure.sh $2 $3 $4"
  dest=$H/out/$2-$3-r$4; rm -rf "$dest"; mkdir -p "$dest"
  $V ssh "tar -C ~/itab/out/$2 -cf - --exclude=work ." | tar -xf - -C "$dest"; cat "$dest/rows.tsv"
  ;;
esac
