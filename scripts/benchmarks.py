#!/usr/bin/env python3
"""Collect or compare Scrydantic measurements. See docs/benchmarks.md."""

import argparse
import json
import os
import platform
import shlex
import subprocess
import sys
import tempfile
import time
import xml.etree.ElementTree as ET
from pathlib import Path
from statistics import median

BUILD = Path("build/release")
PROBE_FLAGS = ["-std=c++26", "-freflection", "-Iinclude"]
FIXTURE_VERSION = 2


def output(*args, **kwargs):
    return subprocess.check_output(args, text=True, **kwargs).strip()


def machine():
    cpu = platform.processor()
    if Path("/proc/cpuinfo").exists():
        for line in Path("/proc/cpuinfo").read_text().splitlines():
            if line.startswith("model name"):
                cpu = line.partition(":")[2].strip()
                break
    return {
        "os": platform.system(),
        "arch": platform.machine(),
        "cpu": cpu,
        "cpus": os.cpu_count(),
        "affinity": sorted(os.sched_getaffinity(0)) if hasattr(os, "sched_getaffinity") else None,
    }


def build(report, compile_only):
    subprocess.run(["cmake", "--preset", "release"], stdout=sys.stderr, check=True)
    commands = json.loads((BUILD / "compile_commands.json").read_text())
    row = next((c for c in commands if c["file"].endswith("/benchmarks/benchmarks.cpp")), None)
    if row is None:
        raise ValueError("missing benchmarks target, enable SCRYDANTIC_BUILD_TESTS")
    compiler, *flags = shlex.split(row["command"])
    report["runtime_flags"] = [
        flag for flag in flags if flag.startswith(("-O", "-g", "-D", "-f", "-m", "-std="))
    ]
    report["compiler"] = output(compiler, "--version").splitlines()[0]
    if compile_only:
        return compiler
    subprocess.run(
        [
            "cmake",
            "--build",
            "--preset",
            "release",
            "--target",
            "scrydantic_benchmarks",
            "scrydantic_allocations",
        ],
        stdout=sys.stderr,
        check=True,
    )
    return compiler


def runtime(report):
    tests = BUILD / "tests"
    common = ["--order", "decl", "--rng-seed", "1"]
    counts = output(
        tests / "scrydantic_allocations",
        *common,
        "--skip-benchmarks",
        "--reporter",
        "compact::out=%stderr",
        env=dict(os.environ, SCRYDANTIC_COUNTS="1"),
    )
    cases = report["runtime"]
    for line in counts.splitlines():
        name, size, calls = line.split("\t")
        if name in cases:
            raise ValueError(f"duplicate benchmark name {name}")
        cases[name] = {
            "bytes": int(size),
            "allocations": int(calls),
            "ns": [],
            "stddev_ns": [],
            "iterations": [],
        }
    if not cases or not any(case["allocations"] for case in cases.values()):
        raise ValueError("no allocation data")
    for _ in range(report["repeats"]):
        xml = output(
            tests / "scrydantic_benchmarks",
            *common,
            "--reporter",
            "xml",
            "--benchmark-samples",
            str(report["samples"]),
            "--benchmark-resamples",
            "1000",
            "--benchmark-warmup-time",
            "25",
        )
        rows = ET.fromstring(xml).findall(".//BenchmarkResults")
        if len(rows) != len(cases) or {r.attrib["name"] for r in rows} != cases.keys():
            raise ValueError("timing and allocation cases differ")
        for row in rows:
            case = cases[row.attrib["name"]]
            stats = {child.tag: child.attrib for child in row}
            case["ns"].append(float(stats["mean"]["value"]))
            case["stddev_ns"].append(float(stats["standardDeviation"]["value"]))
            case["iterations"].append(int(row.attrib["iterations"]))


def probes(args):
    for width in (64, 256):
        fields = "\n".join(f"  int f{i:03};" for i in reversed(range(width)))
        model = f"struct Row {{\n{fields}\n}};\n"
        yield (
            f"codec {width}",
            model
            + """
constexpr auto schema = scrydantic::schema_v<Row>;
auto write(const Row& row) { return scrydantic::encode(row); }
auto read(std::string_view text) { return scrydantic::decode<Row>(text); }
""",
            ["-fsyntax-only"],
        )
        for visitor in ["for_each_field", *args.visitor]:
            yield (
                f"{visitor} {width}",
                model
                + f"""
int sum(const Row& row) {{
  int total = 0;
  scrydantic::{visitor}(row, [&](const auto&, const auto& value) {{ total += value; }});
  return total;
}}
""",
                ["-fsyntax-only"],
            )

    model = "struct M0 { std::string text; int id; };\n"
    for depth in range(8):
        if depth:
            model += f"struct M{depth} {{ M{depth - 1} first, second; }};\n"
        if depth in (0, 1, 7):
            for option in ["", *args.schema_arg]:
                arg = f", {option}" if option else ""
                code = (
                    model
                    + f"""
#include <cstdio>
int main() {{ std::printf("%zu", scrydantic::schema_v<M{depth}{arg}>.size()); }}
"""
                )
                yield f"schema M{depth}{arg}", code, []
                if depth == 7 and not option:
                    # The inline schema exceeds GCC 16.2's default constexpr budget.
                    yield "schema M7 (90M ops)", code, ["-fconstexpr-ops-limit=90000000"]


def compile_once(command):
    # wait4 reports the peak for this compiler invocation, including cc1plus.
    # RUSAGE_CHILDREN would carry the largest earlier probe into later results.
    with tempfile.TemporaryFile() as log:
        start = time.perf_counter()
        pid = os.posix_spawnp(
            command[0],
            command,
            dict(os.environ, LC_ALL="C"),
            file_actions=[(os.POSIX_SPAWN_DUP2, log.fileno(), 2)],
        )
        _, status, usage = os.wait4(pid, 0)
        elapsed = time.perf_counter() - start
        if status:
            log.seek(0)
            message = log.read().decode(errors="replace")
            error = next((s for s in message.splitlines() if "error:" in s), message[:300])
            raise ValueError(error or f"compiler exited with status {status}")
        scale = 1024 if sys.platform == "darwin" else 1
        return elapsed, usage.ru_utime + usage.ru_stime, usage.ru_maxrss / scale


def compiler_probes(report, folder, compiler, args):
    source = folder / "probe.cpp"
    binary = folder / "probe"
    for name, code, flags in probes(args):
        print(f"Compiling {name}", file=sys.stderr)
        source.write_text("#include <scrydantic/codec.hpp>\n" + code)
        schema = "-fsyntax-only" not in flags
        target = ["-o", str(binary)] if schema else []
        case = {"flags": flags, "seconds": [], "cpu_seconds": [], "peak_kib": [], "status": "ok"}
        report["compile"][name] = case
        try:
            for _ in range(report["repeats"]):
                command = [compiler, *PROBE_FLAGS, *flags, *target, str(source)]
                seconds, cpu, peak = compile_once(command)
                case["seconds"].append(seconds)
                case["cpu_seconds"].append(cpu)
                case["peak_kib"].append(peak)
            if schema:
                case["schema_bytes"] = int(output(binary))
        except ValueError as error:
            case["error"] = str(error)
            case["status"] = "compiler limit" if "exceeds limit" in str(error) else "compile failed"
            print(f"{name} {case['status']}", file=sys.stderr)
            if case["status"] == "compile failed":
                print(error, file=sys.stderr)


def collect(args):
    report = {
        "revision": output("git", "rev-parse", "HEAD"),
        "dirty": bool(output("git", "status", "--porcelain")),
        "fixture_version": FIXTURE_VERSION,
        "machine": machine(),
        "preset": "release",
        "probe_flags": PROBE_FLAGS,
        "repeats": args.repeats,
        "samples": args.samples,
        "runtime": {},
        "compile": {},
        "status": "ok",
    }
    stage = "build"
    try:
        compiler = build(report, args.compile_only)
        if not args.compile_only:
            stage = "runtime"
            runtime(report)
        if not args.runtime_only:
            stage = "compile"
            with tempfile.TemporaryDirectory(dir=BUILD) as directory:
                folder = Path(directory)
                compiler_probes(report, folder, compiler, args)
                if any(c["status"] == "compile failed" for c in report["compile"].values()):
                    report["status"] = "compile failed"
    except (OSError, subprocess.CalledProcessError, ValueError, ET.ParseError, KeyError) as error:
        report["status"] = f"{stage} failed"
        if isinstance(error, subprocess.CalledProcessError) and error.output:
            print(error.output, file=sys.stderr)
        print(error, file=sys.stderr)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(report, indent=2) + "\n")
    print(f"Wrote {args.output}", file=sys.stderr)
    return report


def status(case, group, repeats):
    if case.get("status", "ok") != "ok":
        return case["status"]
    if group == "runtime":
        if "allocations" not in case or "bytes" not in case:
            return "missing"
        metrics = ("ns", "stddev_ns", "iterations")
    else:
        if "-fsyntax-only" not in case.get("flags", []) and "schema_bytes" not in case:
            return "missing"
        metrics = ("seconds", "peak_kib")
    if any(len(case.get(key, [])) != repeats for key in metrics):
        return "missing"
    return "ok"


def change(report, baseline, group, case, old, metric):
    previous = status(old, group, baseline["repeats"])
    if previous != "ok":
        return f"base {previous}"
    same_fixture = report["fixture_version"] == baseline["fixture_version"]
    if not same_fixture or case.get("bytes") != old.get("bytes"):
        return "fixture changed"
    base = median(old[metric])
    if not base:
        return "—"
    return f"{100 * (median(case[metric]) / base - 1):+.1f}%"


def summary(report, baseline=None):
    revision = report["revision"][:12] + (" (dirty)" if report.get("dirty") else "")
    print(f"## Scrydantic measurements for {revision} · {report['status']}\n")
    host = report["machine"]
    print(
        f"{report.get('compiler', 'Compiler unavailable')} · {report['preset']} · "
        f"{host['os']} {host['arch']} · {host['cpu']}\n"
    )
    print(
        f"Fixture {report['fixture_version']} · {report['repeats']} × "
        f"{report['samples']} samples per runtime case\n"
    )
    if baseline:
        print(
            f"Compared with {baseline['revision'][:12]} ({baseline['status']}). "
            "Changes are informational.\n"
        )
        for key in ("fixture_version", "machine", "compiler", "runtime_flags", "probe_flags"):
            if baseline.get(key) != report.get(key):
                print(f"**Different {key}**\n")
    for group, metric, heading in (
        ("runtime", "ns", "Runtime | ns/op | Min–max | Allocations"),
        ("compile", "seconds", "Compile | Seconds | Peak MiB | Schema bytes"),
    ):
        cases = report.get(group, {})
        previous = (baseline or {}).get(group, {})
        if not cases and not previous:
            continue
        print(f"| {heading} |" + (" Δ time |" if baseline else ""))
        print("|---|---:|---:|---:|" + ("---:|" if baseline else ""))
        for name in dict.fromkeys([*cases, *previous]):
            case = cases.get(name, {})
            old = previous.get(name, {})
            state = status(case, group, report["repeats"])
            if state != "ok":
                print(f"| {name} | {state} | — | — |" + (" — |" if baseline else ""))
                continue
            values = case[metric]
            value = median(values)
            if group == "runtime":
                calls = case["allocations"]
                if "allocations" in old and old["allocations"] != calls:
                    calls = f"{old['allocations']} → {calls}"
                row = f"| {name} | {value:.1f} | {min(values):.1f}–{max(values):.1f} | {calls} |"
            else:
                rss = median(case["peak_kib"]) / 1024
                size = case.get("schema_bytes", "—")
                if "schema_bytes" in old and old["schema_bytes"] != size:
                    size = f"{old['schema_bytes']} → {size}"
                row = f"| {name} | {value:.2f} | {rss:.1f} | {size} |"
            if baseline:
                row += f" {change(report, baseline, group, case, old, metric)} |"
            print(row)
        print()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=Path("build/measurements.json"))
    parser.add_argument("--repeats", type=int, default=3)
    parser.add_argument("--samples", type=int, default=50)
    group = parser.add_mutually_exclusive_group()
    group.add_argument("--runtime-only", action="store_true")
    group.add_argument("--compile-only", action="store_true")
    group.add_argument("--compare", nargs=2, type=Path, metavar=("BASE", "CANDIDATE"))
    parser.add_argument("--visitor", action="append", default=[], help="additional visitor name")
    parser.add_argument("--schema-arg", action="append", default=[], help="schema template option")
    args = parser.parse_args()
    if args.compare:
        try:
            base, candidate = (json.loads(path.read_text()) for path in args.compare)
            summary(candidate, base)
        except (OSError, ValueError, KeyError, TypeError, AttributeError) as error:
            parser.error(f"incomplete or invalid report ({error})")
        return 0
    if args.repeats < 1 or args.samples < 2:
        parser.error("use at least one run and two samples")
    args.output = args.output.resolve()
    os.chdir(Path(__file__).resolve().parents[1])
    report = collect(args)
    summary(report)
    return int(report["status"] != "ok")


if __name__ == "__main__":
    sys.exit(main())
