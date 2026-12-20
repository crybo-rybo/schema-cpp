# Measuring performance

Run `scripts/benchmarks.py` at the repository root on Linux with Python 3.10+
and the [usual build tools](../README.md#requirements). The script configures
the optimized `release` preset, builds only the benchmark targets and their
dependencies, prints a Markdown summary and writes `build/measurements.json`.
The installed library and ordinary tests have no Python dependency.

## Comparing changes

Save two runs on the same machine. Use separate checkouts of the revisions,
each with the same benchmark fixtures. For example, from the first checkout,
then the second, run these commands in order.

```sh
scripts/benchmarks.py --output /tmp/baseline.json
scripts/benchmarks.py --output /tmp/candidate.json
scripts/benchmarks.py --compare /tmp/baseline.json /tmp/candidate.json
```

Use `--runtime-only` or `--compile-only` to shorten the loop. The usual
Catch2 filters also work, for example
`build/release/tests/scrydantic_benchmarks '[numbers]'`.

* Each runtime row reports the median and range of three independent Catch2
  means in nanoseconds per operation. Each run warms up for 25 ms and takes
  50 samples per case. Tune these counts with `--repeats` and `--samples`.
  JSON also records the sample standard deviations and iterations per sample.
* The same object code runs once in a separate executable to count successful
  calls to ordinary `operator new(std::size_t)` on the benchmark thread.
  Aligned allocations and direct `malloc` calls are outside this metric.
  Fixture setup and result checks are outside both measurements.
* The compiler rows give median wall time and peak resident memory across
  repeated compiler processes. The raw values are in seconds and KiB.
  Compare wall time to `cpu_seconds` to spot scheduling delays.
  Syntax-only probes instantiate the codec and a summing visitor separately
  on 64 and 256 reverse-declared integer members. Each schema probe compiles
  and links a small program that prints the byte count. M0 has a string and
  an integer. Every next level has two fields of the previous type.
  The optional `--visitor NAME` and `--schema-arg EXPR` add a visitor
  and a second schema template argument from the checkout under test.
  The separate 90M row raises GCC's constexpr operation limit for M7 alone.
  A compiler limit has its own label and diagnostic in the JSON.

The runtime cases cover a 100-message conversation, out-of-order keys, raw JSON,
tool arguments, 1,000 native or quoted doubles with and without constraints,
1,000 bad values hitting the issue cap, a 64-field object and a 64-value enum.
View cases reuse an existing document. The two `_into` encoders clear and
reuse a buffer reserved to the canonical conversation size. The ordinary
encoders create a fresh string. The two direct tool calls use
prebuilt text to exclude a fresh copy of the input on every invocation.
Earlier benchmarks constructed an owning `Json` during these operations.
The patch cases replace 8 bytes or 256 KiB into an empty record and edit a
scalar on a checked 256 KiB model.
The latter includes copying the validation candidate. The `bytes` field gives
the serialized fixture size or the string size for patches.

## Interpreting a run

A positive time change means slower. Repeat the baseline on an idle machine
to estimate noise, then alternate baseline and candidate. Check the spread
and related controls before attributing a difference to a change. The report
flags differences in compiler, flags and machine environment, and suppresses
timing deltas when the fixture version or input size changes. Bump
`FIXTURE_VERSION` when changing the meaning of a case.

A failed build, failed runtime check or failed compilation returns a nonzero
exit code and records the stage. Missing cases and incomplete samples are
marked `missing`. A compiler budget limit is a measurement in its own right.
No timing threshold decides whether the tests pass.

## CI results

After the release tests pass, the CI job adds both the lightweight visitor
and compact schema probes. To reproduce all its tables locally, run

```sh
scripts/benchmarks.py --visitor for_each_key_value --schema-arg scrydantic::SchemaMode::compact
```

CI includes the tables in the job summary. Download the `benchmarks-<sha>` artifact from the run,
extract `measurements.json` and compare it with a second report using
`--compare`. For pull requests the revision is GitHub's tested merge commit.
Check the CPU and compiler in both reports before comparing different runners.

A release build or test failure skips measurement and leaves a note in the
summary. The performance steps are informational, so a failure there leaves
the test outcome intact. The report checks can also run on their own with
`python3 -B -m unittest discover -s tests/benchmarks`.
