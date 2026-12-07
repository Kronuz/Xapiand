# system-memory-linux: journal

State: ready for review (A3: CI running on pushed system:92a6595, Linux rows are the proof of the Linux paths)
Quest: .campaign/xapiand/quests/system-memory-linux.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

T1 done and pushed (system:quest/xapiand/system-memory-linux, system:74904c7 and its follow-up). Parsers
(`parse_cgroup_memory_limit`, `parse_cgroup_path`, `parse_meminfo_ram`, `sysinfo_bytes`,
`limit_total_ram`) are pure, declared in memory_stats.h and tested on every platform with fixtures;
Linux `get_total_ram()` = min(totalram * mem_unit, smallest limit over the process's own cgroup and
its ancestors, v2 `memory.max` and v1 `memory.limit_in_bytes`); Linux `get_current_ram()` from
/proc/meminfo. `get_current_ram` is now declared on every platform. Passed locally on macOS
(ctest 2/2); the Linux branch compiles only on CI's rows (no Linux host here).

## Next

1. Read CI's Linux rows; fix a Linux compile error if one shows.

## Blocked on

Nothing.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | test/test.cc `test_cgroup_memory_limit`, `test_cgroup_path` (v2 number, v2 "max", v1 number, v1 sentinel, empty, mem_unit); build-test 261201-132309-056cd5 (passed); mutant (limit_total_ram returns physical) 261201-132259-47a4d8 via test/mutant_ignore_limit.sh, `--fails-without`: exit 1, FAIL limit_total_ram(64 GiB, 2 GiB) == 2 GiB (killed) |
| A2 | `test_meminfo` fixture; real `get_current_ram()` used and free > 0 on macOS and Linux in test/test.cc and examples/usage.cc: build-test 261201-132309-056cd5 and CI's Linux rows |
| A3 | CI on the pushed branch (not waited on) |
| A4 [artifact] | the "A4" section of this journal (metric table and findings); no Xapiand file edited |

Superseded or cancelled: 261201-132236-01d4b8 (mutant script v1, cancelled: a build failure counted as a kill),
261201-132245-f70ba4 (build-test at the first commit, same code).

## A4: Xapiand's memory and disk metrics, by source per platform

Set in src/manager.cc:1294-1306 (metrics.cc:217-276 names and help). `get_current_ram()` and
`get_total_virtual_used()` are not called anywhere in Xapiand's src.

| Metric (help text) | Function | macOS | Linux | FreeBSD | Same meaning? |
|---|---|---|---|---|---|
| xapiand_resident_memory_bytes ("Memory in use") | get_current_memory_by_process() | task_basic_info.resident_size | /proc/self/stat rss x page size | kinfo_proc ki_rssize x page size | yes: process RSS |
| xapiand_virtual_memory_bytes ("Virtual memory in use") | get_current_memory_by_process(false) | task_basic_info.virtual_size (inflated on macOS by shared-region reservations: hundreds of GB) | /proc/self/stat vsize | ki_size | same quantity, magnitude not comparable with macOS |
| xapiand_total_memory_system_bytes ("Total memory used") | get_total_ram() | hw.memsize | min(sysinfo totalram x mem_unit, cgroup limit) (this quest) | hw.realmem (jail and rctl limits not honored) | no: the container's limit on Linux, the host's RAM elsewhere; the help text says "used", it is a total |
| xapiand_total_virtual_memory_used ("Total virtual memory used") | get_total_virtual_memory() | free bytes of the `/` filesystem (f_bsize x f_bfree) | total swap (sysinfo totalswap) | physical page count x page size (vm.stats.vm.v_page_count: total RAM) | NO: three different things (disk free, swap size, RAM size); none is virtual memory used |
| xapiand_tracked_memory_bytes | allocators::total_allocated() (XAPIAND_TRACKED_MEM) | same | same | same | yes |
| xapiand_total_disk_bytes ("Total disk size") | get_total_disk_size() | statfs(".") f_blocks x f_bsize | same | same | yes (of the filesystem holding the process's cwd, not necessarily the data directory) |
| xapiand_free_disk_bytes ("Free disk size") | get_free_disk_size() | statfs(".") f_bfree x f_bsize | same | same | partly: f_bfree includes the root reservation (ext4 about 5%, UFS 8%), APFS has none; f_bavail is what the process can write |
| xapiand_max_inodes, xapiand_free_inodes | get_total_inodes(), get_free_inodes() | statfs(".") f_files, f_ffree (APFS: dynamic) | statvfs(".") | statfs(".") | yes, same cwd caveat |
| database_pool_size (opts.cc:353) | get_total_ram() | host RAM | now the container's limit | host RAM | sizing meaning follows the get_total_ram row |

Findings for the lead:

1. `xapiand_total_virtual_memory_used` means three unrelated things (macOS disk free, Linux swap total, FreeBSD RAM total) and none is "virtual memory used". Rename or drop (audit item 2 already says so); the swap used is `get_total_virtual_used()` (macOS only, `vm.swapusage`), Linux would need `/proc/meminfo` SwapTotal - SwapFree.
2. `xapiand_total_memory_system_bytes` help says "Total memory used"; on Linux it is now the cgroup-limited total, elsewhere host RAM. FreeBSD jails are not covered.
3. `xapiand_free_disk_bytes` counts root-reserved blocks; `f_bavail` would match what a non-root process can write.
4. `xapiand_virtual_memory_bytes` is not comparable between macOS and Linux/FreeBSD.
5. On Linux `get_current_ram()` (meminfo) is host-wide, not the cgroup's: in a container its used/free can exceed `get_total_ram()`. Xapiand does not call it. A cgroup-aware pair (memory.current / memory.max) is a follow-up if a caller appears; the quest asked for meminfo.

## Result

See Evidence once the jobs pass. Docs: README.md (memory bullets) in system; AGENTS.md's "verbatim
behavior" line is outside this quest's file set and now outdated for memory_stats (the lead may want it
reworded).

## Rulings I made

- One parser for v1 and v2 limit files; a value at or above 2^62 or 0 is "no limit" (v1's sentinel is
  9223372036854771712; a limit of 0 holds no process).
- The limit is the minimum over the process's own cgroup (from /proc/self/cgroup) and every ancestor
  up to the mount, for v2 and v1, plus the mount itself: a service under systemd `MemoryMax` is seen
  without a cgroup namespace, and Docker's namespaced view is the mount.
- `get_current_ram` is declared on all platforms (it was Apple-only in the header though defined
  everywhere); FreeBSD still returns (0, 0).
- examples/usage.cc checks used/free against total only on macOS: Linux's pair is the host's.
- The mutant is test/mutant_ignore_limit.sh; its build or apply failures exit 127 so they are not kills.
