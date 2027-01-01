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

"""Check artifacts, then compare like-for-like measured rows across two runs."""
import argparse
import csv
import json
from pathlib import Path
from statistics import median

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("before", type=Path)
parser.add_argument("after", type=Path)
parser.add_argument("output", type=Path)
args = parser.parse_args()


def load(root):
    manifest = json.loads((root / "manifest.json").read_text())
    complete = json.loads((root / "complete.json").read_text())
    rounds = manifest["rounds"]
    if rounds < 3:
        raise ValueError(f"{root}: three rounds required")
    cases = {}
    for number in range(1, rounds + 1):
        seen = set()
        folder = root / f"round-{number}"
        for path in sorted(folder.glob("*/*_benchmark_raw.csv")):
            if json.loads((path.parent / "run.json").read_text())["status"] != 0:
                raise ValueError(f"{path}: incomplete execution")
            with path.open(newline="") as inp:
                rows = list(csv.DictReader(inp))
            data = json.loads(path.with_suffix(".json").read_text())
            records = data["cases"]
            if len(rows) != len(records):
                raise ValueError(f"{path}: artifact count differs")
            for row, record in zip(rows, records):
                fields = {**data["environment"], **record}
                for key, text in row.items():
                    value = fields[key]
                    valid = text == "N/A" if value is None else (
                        float(text) == value if isinstance(value, (int, float)) else text == value)
                    if not valid:
                        raise ValueError(f"{path}: inconsistent {key}")
                outcomes = ("success", "failed", "timed_out", "protocol_mismatch",
                            "content_mismatch", "status_mismatch")
                if sum(record[k] for k in outcomes) != record["requests"]:
                    raise ValueError(f"{path}: outcome count mismatch")
                if record["status"] == "warmup" and record["success"] != record["requests"]:
                    raise ValueError(f"{path}: warmup failed")
            case, = [item for item in records if item["status"] != "warmup"]
            name = case["name"]
            if case["status"] != "measured" or name in seen:
                raise ValueError(f"{path}: invalid or duplicate case")
            seen.add(name)
            google, = json.loads((path.parent / "google.json").read_text())["benchmarks"]
            if google["name"].split("/iterations:")[0] != name or google["time_unit"] != "ms":
                raise ValueError(f"{path}: name or time unit differs")
            for key in (*outcomes, "requests", "attempts_per_s", "success_per_s", "success_samples",
                        "failure_samples", "p50_us", "p95_us", "p99_us", "failure_p50_us",
                        "failure_p95_us", "failure_p99_us", "process_peak_rss_bytes",
                        "throughput_mib_per_s", "elapsed_ms"):
                other = google.get({"throughput_mib_per_s": "throughput_mib_s",
                                    "elapsed_ms": "real_time"}.get(key, key))
                value = case[key]
                if (value is None) != (other is None) or (value is not None and abs(value - other) > .000501):
                    raise ValueError(f"{path}: Google counter differs for {key}")
            cases.setdefault(name, []).append({**case, **data["environment"]})
        if len(seen) != complete["cases"]:
            raise ValueError(f"{folder}: incomplete round")
    if any(len(group) != rounds for group in cases.values()):
        raise ValueError(f"{root}: workloads differ between rounds")
    return manifest, cases


base, before = load(args.before)
final, after = load(args.after)
if base["config"] != final["config"] or before.keys() != after.keys() or base["rounds"] != final["rounds"]:
    raise ValueError("Workloads differ")
output = []
for name in sorted(before):
    a, b = before[name], after[name]
    for field in ("payload_bytes", "payload_kind", "protocol", "connection_model", "concurrency",
                  "threads", "requests", "os", "compiler", "build_type", "cxx_standard", "compression", "http3"):
        if len({item[field] for item in a + b}) != 1:
            raise ValueError(f"{name}: incompatible {field}")
    row = dict(name=name, rounds=len(a), requests_per_round=a[0]["requests"])
    for label, group in (("base", a), ("final", b)):
        for stat in ("requests", "success", "failed", "timed_out", "protocol_mismatch",
                     "content_mismatch", "status_mismatch", "verified_bytes"):
            row[label + "_" + stat] = sum(item[stat] for item in group)
        for stat in ("attempts_per_s", "success_per_s", "throughput_mib_per_s", "p50_us", "p95_us",
                     "p99_us", "failure_p50_us", "failure_p99_us", "process_peak_rss_bytes",
                     "working_set_bytes", "cpu_user_ms", "cpu_system_ms", "max_body_block_bytes"):
            values = [item[stat] for item in group if item[stat] is not None]
            for suffix, fn in (("", median), ("_min", min), ("_max", max)):
                row[label + "_" + stat + suffix] = fn(values) if values else None
    flags = []
    if row["final_requests"] != row["final_success"]:
        flags.append("final failures")
    if row["base_requests"] != row["base_success"]:
        flags.append("baseline failures")
    if min(item["success_samples"] for item in a + b) < 100:
        flags.append("sparse tails")
    for metric in ("success_per_s", "p99_us"):
        old, new = row["base_" + metric], row["final_" + metric]
        change = round(100 * (new / old - 1), 3) if old and new is not None else None
        row[metric + "_pct"] = change
        if change is not None and ((metric == "success_per_s" and change < -10) or
                                   (metric == "p99_us" and change > 20)):
            flags.append(metric)
    row["review"] = ", ".join(flags)
    if flags:
        print(name, row["review"])
    output.append(row)
with args.output.open("x", newline="") as out:
    writer = csv.DictWriter(out, fieldnames=output[0])
    writer.writeheader()
    writer.writerows(output)
