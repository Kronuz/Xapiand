#!/bin/sh
# Queues the machine work xapiand's rounds need through the 2026-12-07 quota reset. Idempotent:
# verify and rerun reuse identical queued or passed jobs; a push already up to date is a no-op.
cd "$(dirname "$0")/../.." || exit 1
OUTAGE_NAME=xapiand . "$HOME/.scratch/campaign/outage/lib.sh"
export GH_TOKEN="$(gh auth token --user Kronuz)"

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

campaign job list --queued 2>/dev/null | head -40 || true
