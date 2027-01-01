# tsan-unit-races: journal history

Doing entries trimmed from the journal, oldest first.

- A1 cause 1 (test_linearizable_rejected, CI 52944193108): src/database/shard_group.cc:804-822 run_blocking signals
  its caller from spawn's done callback, while the loop still holds two references to the error: run_then's
  frame (`e` and the task `t`, whose promise keeps `error`; .deps task.hh:722-733, promise_base::error :601) and
  done's by-value parameter. Those drop on the loop after the caller woke (TSan stack: ~task -> frame destroy at
  shard_group.cc:891 -> exception_ptr::_M_release -> ~NotLeader -> ~Error error.h:118). The refcount itself is
  atomic acq_rel in libstdc++ (eh_ptr.cc), so no thread reads freed memory; libstdc++.so is not instrumented,
  so TSan sees no edge from the caller's read (http_utils.h:62) to the loop's free: a false positive in effect,
  caused by a cross-thread exception_ptr that the loop keeps after the handoff. The other cross-thread errors in
  shard_group.cc (:1128, :1162: catch on the loop, hop home, rethrow) hand over a single owner and are clean;
  engine::sync_wait (src/engine/sync.h) resumes on the caller and is clean.

- Fix 1 (A2, A4): run_blocking wraps `work` in a coroutine that ends `work`'s frame inside its try, moves the error
  out and signals last, so the caller wakes as the only owner and frees it. Patch under Blocked on. Test:
  tests/test_linearizable_rejected.cc test_a_ready_point_s_refusal_is_its_caller_s_alone, 300 catch_up refusals.

- Probes at master e4a6b2bbc (macOS clang TSan, 4 at once, stalled): linearizable 0/20 (075454-a4aa24),
  index_delete foreign save 0/20 (075502-b1d264), test_node ack_none 0/20 (075504-7e2acd). This host does not
  reproduce any of the three by load; hunt.md:790's 1-of-30 repro was a first run after the build.

- Cause 2 (A1, shown): the CI text "Index fs is being deleted" carries no quotes, so it is
  src/cluster/shard_map.cc:808 (placement), not search_views.cc:3103 (repr quotes). The foreign save waits on
  fs's remove gate, which the leave frees at src/database/index_delete.cc:770 (end of its gate scope) before its
  ack erases the tombstone (:774-779); a save let in between places into a tombstone that still names this node
  and answers 503. The DELETE answers 204 right at "acking" (timing probe 090011-d2e07a), so the window is
  the ack's root write, wider under TSan. Shown with the sharpened test (held at "acking"): master's leave
  fails it 4 of 4 (083521-1b1bf5, CHECK_FALSE(written) at :348, then 503); the leave acking under its gate
  passes it 8 of 8 (083522-ef98ea at probe/tsan-unit-races-ackgate2). The why-probe's sleep_for variant
  (082336-40e9d3, 083444-7e20b1) is void: task::sleep_for inside the step ends the leave (no "slept" line).

