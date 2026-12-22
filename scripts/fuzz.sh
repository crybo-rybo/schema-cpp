#!/usr/bin/env bash

# Fuzz the JSON core with libFuzzer: build tests/fuzz/json_fuzz.cpp with clang,
# ASan, and UBSan, start from the seeds in tests/fuzz/corpus/json, and look for an
# input that crashes the core or breaks a property that file lists.
#
#   scripts/fuzz.sh                      until a failure or an interrupt
#   scripts/fuzz.sh -max_total_time=600  with libFuzzer's own arguments: here a
#                                        limit in seconds; -fork=4 for 4 processes
#   scripts/fuzz.sh <file>...            run these inputs alone, once each
#   scripts/fuzz.sh --check              the short run that CI makes: it can be
#                                        repeated where ASLR can be turned off
#
#   CLANG   the clang++ to use, 19 or newer (clang++-19 by default); clang 18
#           cannot compile libstdc++'s <expected>
#
# Everything it writes is under build/fuzz/: corpus/ gets the inputs that reach new
# code, which later runs start from too, and a failing input is crash-<hash>, in
# check/ if --check found it. The checked-in seeds are only read. To shrink a failing
# input, run it with -minimize_crash=1 -runs=100000. Once its bug is fixed, add it to
# the seeds, which every test run replays (tests/fuzz/replay_main.cpp), with the line
# that tests/json/json_fixture_tests.cpp asks for.

set -euo pipefail

cd "$(dirname "${BASH_SOURCE[0]}")/.."
readonly seeds=tests/fuzz/corpus/json
readonly out=build/fuzz
clang="${CLANG:-clang++-19}"
if ! command -v "${clang}" >/dev/null 2>&1; then
  echo "error: ${clang} is not on PATH; set CLANG to a clang++ 19 or newer" >&2
  exit 1
fi

# An input that takes 30 seconds is a hang; libFuzzer would wait 20 minutes.
fuzzer=("${out}/json_fuzz" -timeout=30)
mkdir -p "${out}/corpus"
if [[ "${1:-}" == --check ]]; then
  # A pull request must not fail for an input that has nothing to do with it. So CI
  # tries a fixed number of inputs from a fixed seed, not as many as fit in a fixed
  # time: the same code gets the same inputs, and only a change to the core can make
  # one fail. In return CI finds nothing new while the core stays the same, which
  # is for longer runs without --check.
  #
  # The seed alone does not fix the inputs. They also depend on the corpus, which
  # libFuzzer reads again every second, on the order of the seeds, which is the file
  # system's, and on addresses, which it sees compared and tries as input. Those move
  # with ASLR and with the size of the environment, which in CI holds the branch's
  # name. The runs take about a minute, at up to 2 KB an input: enough for 256 nested
  # objects, and twice as fast as the length of the longest seed.
  rm -rf "${out}/check"
  mkdir "${out}/check"
  seed_list="$(LC_ALL=C; printf '%s,' "${seeds}"/*)"
  fuzzer+=("-artifact_prefix=${out}/check/" -seed=1 -runs=1000000 -max_len=2048 -reload=0
    "-seed_inputs=${seed_list%,}" -print_final_stats=1 "${out}/check")
  if setarch -R true 2>/dev/null; then
    fuzzer=(setarch -R "${fuzzer[@]}")
  elif [[ -n "${CI:-}" ]]; then
    echo "error: setarch -R cannot turn off ASLR here, so each run would try" \
      "other inputs" >&2
    exit 1
  else
    echo "warning: setarch -R cannot turn off ASLR here, so another run will try" \
      "slightly different inputs" >&2
  fi
  fuzzer=(env -i PATH="${PATH}" "${fuzzer[@]}")
else
  fuzzer+=("-artifact_prefix=${out}/" "$@")
  corpora=("${out}/corpus" "${seeds}")
  for argument in "$@"; do
    if [[ -f "${argument}" ]]; then
      corpora=()
    fi
  done
  if [[ "${#corpora[@]}" != 0 ]]; then
    fuzzer+=("${corpora[@]}")
  fi
fi

"${clang}" -std=c++23 -O2 -g -Iinclude -Isrc \
  -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=all \
  src/json/*.cpp tests/fuzz/json_fuzz.cpp -o "${out}/json_fuzz"

status=0
"${fuzzer[@]}" || status=$?
if [[ "${1:-}" == --check ]]; then
  # The input as commands to paste, so that a CI log is enough to repeat a failure.
  while IFS= read -r -d '' input; do
    echo
    echo "To repeat this failure:"
    echo "  mkdir -p build"
    echo "  base64 -d <<<'$(base64 <"${input}" | tr -d '\n')' >build/failing-input"
    echo "  scripts/fuzz.sh build/failing-input"
  done < <(find "${out}/check" -name '*-*' -print0)
fi
exit "${status}"
