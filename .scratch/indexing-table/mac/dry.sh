#!/bin/sh
# dry.sh: the macOS rows' smoke: ab.sh and sx.sh at 1,000 documents, 2 rounds, every mode and corpus the rows run.
set -eu
export ABX_DATA=/Users/kronuz/code/Kronuz/Xapiand-wt/xapiand/indexing-table/.scratch/indexing-table/dry-data
H=/Users/kronuz/code/Kronuz/Xapiand-wt/xapiand/indexing-table/.scratch/indexing-table/mac
for c in logs wiki; do
  sh $H/ab.sh ab $c 1000 2 19141 build-ninja/bin/xapiand build-base/bin/xapiand $H/dry
  sh $H/ab.sh aa $c 1000 2 19141 build-ninja/bin/xapiand build-ninja/bin/xapiand $H/dry
  sh $H/sx.sh $c 1000 2 19141 build-ninja/bin/xapiand $H/dry/sx
done
file build-ninja/bin/xapiand build-base/bin/xapiand
