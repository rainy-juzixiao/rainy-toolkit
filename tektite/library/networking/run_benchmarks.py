# Copyright 2027 rainy-juzixiao
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

"""Run each loopback workload in a fresh process. Never overwrite a run."""
import argparse
import csv
import hashlib
import json
import os
from pathlib import Path
import subprocess
import time

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("bin", type=Path)
parser.add_argument("output", type=Path)
parser.add_argument("suite", choices=["http", "websocket"])
parser.add_argument("--rounds", type=int, default=3)
args = parser.parse_args()
binary = (args.bin / ("rainy-toolkit-networking-" + args.suite + "-benchmark" +
                      (".exe" if os.name == "nt" else ""))).resolve()
root = args.output.resolve()
root.mkdir(parents=True, exist_ok=False)
options = dict(TOTAL_REQUESTS=1000, WARMUP=32, WORKER_WARMUP=8,
               TIMEOUT_MS=120000, SERVER_REQUEST_TIMEOUT_MS=30000,
               DOWNLOAD_ITERATIONS=2, MICRO_OPERATIONS=200000, MICRO_SAMPLE_STRIDE=16,
               ASYNC_WINDOW=16, WINDOW_BYTES=65535, IDLE_CONNECTIONS=64, IDLE_HOLD_MS=200)
env = os.environ.copy()
env.update({"RAINY_NET_BENCH_" + key: str(value) for key, value in options.items()})
env["RAINY_NET_BENCH_DOWNLOAD_BYTES"] = str(64 << 20)
manifest = {"config": options, "binary": str(binary), "rounds": args.rounds,
            "sha256": {p.name: hashlib.sha256(p.read_bytes()).hexdigest()
                       for p in [binary, *binary.parent.glob("*.dll")]}}
(root / "manifest.json").write_text(json.dumps(manifest, indent=2))
names = subprocess.check_output([binary, "--benchmark_list_tests"], env=env, text=True).splitlines()
cases = []
for name in names:
    if "/download/" in name:
        for size in (1, 8, 64):
            cases.append((name.replace("67108864B", str(size << 20) + "B"), size))
    else:
        cases.append((name, 64))
if not cases:
    raise SystemExit("No workloads registered")
issues = []
for rnd in range(1, args.rounds + 1):
    for index, (name, size) in enumerate(cases):
        dest = root / ("round-%d" % rnd) / ("%02d" % index)
        dest.mkdir(parents=True)
        env["RAINY_NET_BENCH_OUTPUT_DIR"] = str(dest)
        env["RAINY_NET_BENCH_DOWNLOAD_BYTES"] = str(size << 20)
        cmd = [str(binary), "--benchmark_filter=^" + name + "$",
               "--benchmark_out=" + str(dest / "google.json"), "--benchmark_out_format=json"]
        print(time.strftime("%H:%M:%S"), rnd, index, name, flush=True)
        with (dest / "console.txt").open("w") as log:
            try:
                status = subprocess.run(cmd, stdout=log, stderr=subprocess.STDOUT, env=env, timeout=360).returncode
            except subprocess.TimeoutExpired:
                status = "watchdog"
        (dest / "run.json").write_text(json.dumps(dict(command=cmd, status=status, mib=size)))
        try:
            if status:
                raise ValueError(str(status))
            stem = args.suite + "_benchmark_raw"
            with (dest / (stem + ".csv")).open(newline="") as inp:
                rows = list(csv.DictReader(inp))
            records = json.loads((dest / (stem + ".json")).read_text())["cases"]
            google, = json.loads((dest / "google.json").read_text())["benchmarks"]
            if len(rows) != len(records) or google["name"] != name or not rows:
                raise ValueError("inconsistent artifacts")
            case, = [item for item in rows if item["status"] != "warmup"]
            if not name.startswith(case["name"] + "/iterations:"):
                raise ValueError("case name mismatch")
            for item in rows:
                if item["status"] not in ("warmup", "measured") or item["requests"] != item["success"]:
                    raise ValueError(str(item))
        except (OSError, ValueError, KeyError) as error:
            issues.append((rnd, index, name, str(error)))
            (root / "issues.json").write_text(json.dumps(issues, indent=2))
            print("issue", issues[-1], flush=True)
(root / "complete.json").write_text(json.dumps({"cases": len(cases), "issues": len(issues)}))
raise SystemExit(int(bool(issues)))
