#!/usr/bin/env python3
"""Resubmits a job whose pass raced another commit's build: same commit, command and level,
forced, with its build made afresh (--build) in its own checkout."""
import json, os, subprocess, sys

jobs = os.path.expanduser("~/.scratch/campaign/jobs/")
spec = lambda j: json.load(open(jobs + j + "/spec.json"))
# --no-quest: a quest supersedes its queued same-command jobs at older commits; hunt reruns need each commit.
noquest = "--no-quest" in sys.argv
d = spec(sys.argv[-1])
build, after = None, []
for a in d.get("after", []):
    b = spec(a)
    if build is None and "cmake" in b["cmd"]:
        build = b["cmd"]
    else:
        after.append(a)
cmd = ["campaign", "job", "submit", "--force"] + ([] if noquest else ["--quest", d["quest"]]) + ["--commit", d["commit"],
       "--level", d["level"], "--minutes", str(d["minutes"]), "--what", "raced rerun of %s: %s" % (sys.argv[-1], d["what"])]
cmd += ["--fresh"]  # a shared slot lets a later submission supersede the queued ones
if d.get("cwd"):
    cmd += ["--cwd", d["cwd"]]
for k, v in d.get("env", {}).items():
    cmd += ["--env", "%s=%s" % (k, v)]
for k, v in d.get("refs", {}).items():
    cmd += ["--ref", "%s=%s@%s" % (k, v["repo"], v["commit"])]
if build:
    cmd += ["--build", build]
if after:
    cmd += ["--after", ",".join(after)]
cmd += ["--", "sh", "-c", d["cmd"]]
sys.exit(subprocess.call(cmd))
