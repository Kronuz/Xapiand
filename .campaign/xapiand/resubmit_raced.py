#!/usr/bin/env python3
"""Resubmits a job whose pass raced another commit's build: same commit, command and level,
forced, with its slot build made afresh (--build) before it."""
import json, os, subprocess, sys

jobs = os.path.expanduser("~/.scratch/campaign/jobs/")
spec = lambda j: json.load(open(jobs + j + "/spec.json"))
d = spec(sys.argv[1])
build, after = None, []
for a in d.get("after", []):
    b = spec(a)
    if build is None and "cmake" in b["cmd"]:
        build = b["cmd"]
    else:
        after.append(a)
cmd = ["campaign", "job", "submit", "--force", "--quest", d["quest"], "--commit", d["commit"],
       "--level", d["level"], "--minutes", str(d["minutes"]), "--what", "raced rerun of %s: %s" % (sys.argv[1], d["what"])]
if d.get("slot"):
    cmd += ["--slot", d["slot"]]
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
