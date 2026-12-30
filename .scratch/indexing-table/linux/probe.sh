#!/bin/sh
# probe.sh CORPUS LIMIT ARM:BATCH...: job.sh measure's VM checks, then vm/batch.sh (one arm per spec at a RESTORE
# batch size) on the VM's S and B builds; rows in out/batch-CORPUS-LIMIT. The VM is shut down on every exit.
set -eu
H=/Users/kronuz/code/Kronuz/Xapiand-wt/xapiand/indexing-table/.scratch/indexing-table/linux
D=$HOME/.scratch/vm-document-gate; V="$D/vm.sh linux"
REPO=/Users/kronuz/code/Kronuz/Xapiand
C=$(git -C "$PWD" rev-parse HEAD) B=$(git -C "${JOB_REF_BASE:?}" rev-parse HEAD)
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
for a in S B; do
  got=$($V ssh "cat ~/itab/stamp-$a" || true)
  [ "$got" = "$(want $a)$refs" ] || { echo "VM's $a is for: $got"; echo "this job wants: $(want $a)$refs"; exit 1; }
done
c=$1 l=$2; shift 2
$V ssh "sh ~/itab/batch.sh $c $l $*"
dest=$H/out/batch-$c-$l; rm -rf "$dest"; mkdir -p "$dest"
$V ssh "tar -C ~/itab/out/batch-$c -cf - --exclude=work ." | tar -xf - -C "$dest"; cat "$dest/rows.tsv"
