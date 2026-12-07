#!/bin/sh
# Queues the machine work xapiand's rounds need through the 2026-12-07 quota reset. Idempotent:
# verify and rerun reuse identical queued or passed jobs; a push already up to date is a no-op.
cd "$(dirname "$0")/../.." || exit 1
OUTAGE_NAME=xapiand . "$HOME/.scratch/campaign/outage/lib.sh"
export GH_TOKEN="$(gh auth token --user Kronuz)"
# The job a step's latest attempt queued (the ledger's first id).
outage_job() { tail -1 "$HOME/.scratch/campaign/outage/ledger/xapiand/$1" | python3 -c 'import json,sys; print(json.load(sys.stdin)[0])'; }

# Branches that need CI at their heads (code worktree, then the journal worktree).
for q in cluster strata-refound-build; do
	for wt in "$(campaign get "$q" worktree 2>/dev/null)" "$(campaign get "$q" journal 2>/dev/null | sed 's#/\.campaign/.*##')"; do
		[ -d "$wt" ] && git -C "$wt" push -q 2>&1 | grep -v '^remote:'
	done
done

# Each quest's checks at its head.
for q in cluster strata-refound-build; do
	step "w1202-verify-$q" -- campaign verify "$q"
done

# tls-required's build-test: each try resumes the slot's build past the 30-minute build cap.
step "w1202-tls-build-test" -- campaign job rerun 261202-105020-247711

# cluster with tls-required merged (Xapiand:516a095e1, guard fix 2e129cd76, test fix 2d0bd29a8): the whole build and suite.
step "w1202-cluster-tls-merged2" -- campaign job submit --quest cluster --commit 2d0bd29a854fadc5bacae0ac19d63748c927d86c --level light --minutes 150 \
	--long "cold build and the suite" --slot cluster-tls-merged \
	--what "cluster at the tls-required merge: build and whole suite (peers failed at the task's pre-R82 base)" \
	-- sh -c 'cmake -G Ninja -S . -B build -DFETCHCONTENT_BASE_DIR="$PWD/.deps" -DCMAKE_BUILD_TYPE=RelWithDebInfo -DBUILD_TESTS=ON -DASSERTS=ON -DLTO=OFF && cmake --build build -j4 && ctest --test-dir build --output-on-failure -j4'

# Slot-race reruns at their original commits (msg-574; hunt.md).
for j in 261121-020723-9399ae 261121-020724-73f7ef; do
	step "w1202-slotrace-$j" -- campaign job rerun --commit a131ad2b22b6bae7fbc43f6cf70522c1fb1b350c "$j"
done
for j in 261121-202633-71dbfb 261121-202637-5516f1; do
	step "w1202-slotrace-$j" -- campaign job rerun --commit b853eefa08553be226c8b187ed44d1cf78edebf1 "$j"
done
for j in 261125-033050-247c98 261125-033054-178f63 261125-033057-a58c2b 261125-033101-eb5028; do
	step "w1202-slotrace-$j" -- campaign job rerun --commit e084e32d26fcf267fbf36b9d6a50993d002b987d "$j"
done

# Raced passes that reuse returns (msg-594): forced, each built afresh in its own checkout.
for j in 261120-145950-daf23a 261120-145951-7b4aef 261123-083549-978002 261125-050959-813250 261125-051004-177d44; do
	step "w1202-raced-$j" -- python3 .campaign/xapiand/resubmit_raced.py "$j"
done
# Older commits of one command, outside the quest so none supersedes another.
for j in 261124-034544-99308a 261124-160759-d57f08 261124-160800-54a48e 261124-201451-0976b5 \
	261124-201451-d121f9 261124-231642-7dc2d2; do
	step "w1202-raced3-$j" -- python3 .campaign/xapiand/resubmit_raced.py --no-quest "$j"
done

# Backlog (msg-597): machine work with no host time so far. Pinned commits, no --quest, distinct RUN.
XM=61ae81e8e68edd28f2c916ac3f208e772248eec2
SM=f833f5ef04c2
for i in 1 2 3 4 5; do
	step "w1202-flake-master-$i" -- campaign job submit --force --commit $XM --level light --minutes 90 --long "flake hunt" \
		--priority -1 --slot hunt-master --env RUN=$i --what "flake hunt $i/5: Xapiand master suite; decides which master tests flake under load" \
		-- sh -c 'cmake -G Ninja -S . -B build -DFETCHCONTENT_BASE_DIR="$PWD/.deps" -DCMAKE_BUILD_TYPE=RelWithDebInfo -DBUILD_TESTS=ON -DASSERTS=ON -DLTO=OFF && cmake --build build -j4 && ctest --test-dir build --output-on-failure'
	step "w1202-flake-strata-$i" -- campaign job submit --force --repo /Users/kronuz/code/Kronuz/strata --commit $SM --level light --minutes 60 --long "flake hunt" \
		--priority -1 --slot hunt-strata --env RUN=$i --what "flake hunt $i/5: strata main suite; decides catalog_stress/resource_budget/manifest_log flake rates" \
		-- sh -c 'cmake -G Ninja -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build -j4 && ctest --test-dir build --output-on-failure -j4'
done
for i in 2 3; do
	step "w1202-flake-cluster2-$i" -- campaign job submit --force --commit 2d0bd29a854fadc5bacae0ac19d63748c927d86c --level light --minutes 150 --long "flake hunt" \
		--priority -1 --slot hunt-cluster2 --env RUN=$i --what "flake hunt $i/3 (1/3 is w1202-cluster-tls-merged2): cluster suite at the tls merge; names its flaky tests" \
		-- sh -c 'cmake -G Ninja -S . -B build -DFETCHCONTENT_BASE_DIR="$PWD/.deps" -DCMAKE_BUILD_TYPE=RelWithDebInfo -DBUILD_TESTS=ON -DASSERTS=ON -DLTO=OFF && cmake --build build -j4 && ctest --test-dir build --output-on-failure'
done
step "w1202-bulk-build" -- campaign job submit --commit $XM --level light --minutes 60 --long "Release build" --priority -1 \
	--slot hunt-bulk --what "bulk-load A/B: Release xapiand at master" -- bash -c 'set -e; cmake -G Ninja -S . -B build -DCMAKE_BUILD_TYPE=Release -DFETCHCONTENT_BASE_DIR="$PWD/.deps" >/dev/null; cmake --build build --target xapiand -j4 2>&1 | tail -5; build/bin/xapiand --version'
step "w1202-bulk-es-fetch" -- campaign job submit --commit $XM --level light --minutes 20 --priority -1 \
	--slot hunt-bulk --what "bulk-load A/B: ES fetch" -- harness/bench/bulk_load.sh es --fetch-only
for i in 1 2 3; do
	for arm in xapiand es; do
		step "w1202-bulk-$arm-$i" -- campaign job submit --force --commit $XM --level exclusive --minutes 10 --priority -1 \
			--slot hunt-bulk --env RUN=$i --after "$(outage_job w1202-bulk-build),$(outage_job w1202-bulk-es-fetch)" \
			--what "bulk-load $arm $i/3 at master; decides master's bulk-load ratio to ES after journal-replaces-wal" \
			-- harness/bench/bulk_load.sh $arm --trials 1
	done
done

campaign job list --queued 2>/dev/null | head -40 || true
