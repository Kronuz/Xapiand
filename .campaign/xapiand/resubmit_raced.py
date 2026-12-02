#!/usr/bin/env python3
"""Resubmits a job whose pass raced another commit's build: same commit, command and level,
forced, with its build made afresh in its own checkout."""
import json, os, re, subprocess, sys

jobs = os.path.expanduser("~/.scratch/campaign/jobs/")
spec = lambda j: json.load(open(jobs + j + "/spec.json"))
# --no-quest: a quest supersedes its queued same-command jobs at older commits; hunt reruns need each commit.
noquest = "--no-quest" in sys.argv
d = spec(sys.argv[-1])
build, after = None, []
for a in d.get("after", []):
    b = spec(a)
    if build is None and "cmake" in b["cmd"]:
        # a shared dependency folder may hold another generator's cache; each rerun fetches its own
        build = re.sub(r"-DFETCHCONTENT_BASE_DIR=\S+", '-DFETCHCONTENT_BASE_DIR="$PWD/.deps"', b["cmd"])
    else:
        after.append(a)
# A non-timing job builds inside its own command: --build stops at 30 minutes, too short for a cold build under load.
inline = build is not None and d["level"] in ("none", "light")
level, minutes = ("light", max(d["minutes"], 120)) if inline else (d["level"], d["minutes"])
cmd = ["campaign", "job", "submit", "--force"] + ([] if noquest else ["--quest", d["quest"]]) + ["--commit", d["commit"],
       "--level", level, "--minutes", str(minutes), "--what", "raced rerun of %s: %s" % (sys.argv[-1], d["what"])]
cmd += ["--slot", "raced-" + sys.argv[-1][-6:]]  # its own checkout: retries resume the build, no quest job supersedes it
if inline:
    cmd += ["--long", "cold build and its check"]
if d.get("cwd"):
    cmd += ["--cwd", d["cwd"]]
for k, v in d.get("env", {}).items():
    cmd += ["--env", "%s=%s" % (k, v)]
for k, v in d.get("refs", {}).items():
    cmd += ["--ref", "%s=%s@%s" % (k, v["repo"], v["commit"])]
if build and not inline:
    cmd += ["--build", build]
if after:
    cmd += ["--after", ",".join(after)]
cmd += ["--", "sh", "-c", ("(%s) && (%s)" % (build, d["cmd"])) if inline else d["cmd"]]
sys.exit(subprocess.call(cmd))
