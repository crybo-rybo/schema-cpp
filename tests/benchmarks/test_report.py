"""Regression checks for the benchmark driver. No build or timings needed."""

import unittest
from unittest.mock import patch

from scripts import benchmarks


class ReportTests(unittest.TestCase):
    def test_count_and_timing_must_match(self):
        counts = "decode\t42\t5\n"
        xml = """<Catch2TestRun>
          <BenchmarkResults name="decode" iterations="2">
            <mean value="100"/><standardDeviation value="3.5"/>
          </BenchmarkResults>
        </Catch2TestRun>"""
        report = {"repeats": 1, "samples": 10, "runtime": {}}
        with patch.object(benchmarks, "output", side_effect=[counts, xml]):
            benchmarks.runtime(report)
        row = report["runtime"]["decode"]
        self.assertEqual(row["allocations"], 5)
        self.assertEqual(row["ns"], [100])
        self.assertEqual(row["stddev_ns"], [3.5])
        self.assertEqual(row["iterations"], [2])
        with (
            patch.object(benchmarks, "output", side_effect=[counts, "<Catch2TestRun/>"]),
            self.assertRaisesRegex(ValueError, "cases differ"),
        ):
            benchmarks.runtime({**report, "runtime": {}})

    def test_partial_data_and_compiler_limits_are_never_zero_time(self):
        report = {"fixture_version": 1, "repeats": 3}
        row = {"flags": ["-fsyntax-only"], "seconds": [2, 3, 7], "peak_kib": [1, 1, 1]}

        def compare(old):
            return benchmarks.change(report, report, "compile", row, old, "seconds")

        self.assertEqual(compare({**row, "seconds": [1, 2, 4]}), "+50.0%")
        self.assertEqual(compare({**row, "seconds": [1]}), "base missing")
        self.assertEqual(compare({"status": "compiler limit"}), "base compiler limit")
        self.assertEqual(benchmarks.status({}, "runtime", 3), "missing")
        self.assertEqual(benchmarks.status({**row, "flags": []}, "compile", 3), "missing")
