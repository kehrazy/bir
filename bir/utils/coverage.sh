#!/usr/bin/env bash
# Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
# See https://llvm.org/LICENSE.txt for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

# Run BIR's lit and unit tests with Clang source-based coverage. Pass any
# additional arguments to bazel test, e.g. bir/utils/coverage.sh --jobs=8.
set -euo pipefail

cd "$(dirname "$0")/../../utils/bazel"
out=$(mktemp -d "${TMPDIR:-/tmp}/bir-coverage.XXXXXXXX")
echo "Writing coverage to $out"

# A lit test can invoke several instrumented tools. Let Clang merge profiles
# into a small pool per binary to limit disk use and lock contention.
bazel test --config=bir --lockfile_mode=error "$@" \
  '--per_file_copt=bir/.*[.]cpp@-fprofile-instr-generate,-fcoverage-mapping,-fcoverage-compilation-dir=.' \
  --linkopt=-fprofile-instr-generate --test_strategy=standalone \
  --test_env="LLVM_PROFILE_FILE=$out/%8m.profraw" \
  @llvm-project//bir/...

# Match the Apple Clang runtime selected by Bazel on macOS.
llvm=()
if [[ $(uname) == Darwin ]]; then
  llvm=(xcrun)
fi
"${llvm[@]}" llvm-profdata merge -sparse "$out"/*.profraw -o "$out/bir.profdata"

# Resolve relative coverage paths in the execroot, across all sandboxes.
# Limit the report to BIR sources, excluding generated files and dependencies.
bins=( "$PWD"/bazel-bin/external/*llvm-project/bir )
bin=${bins[0]}
cd -P bazel-bazel
args=("$bin/bir-opt" -object "$bin/_bir.so" -object "$bin/bir-lift" -object "$bin/bir-tblgen"
      -instr-profile="$out/bir.profdata" -compilation-dir="$PWD")
for binary in "$bin"/unittests/*_tests; do
  args+=(-object "$binary")
done
args+=(external/*llvm-project/bir/{include,lib,tools})
"${llvm[@]}" llvm-cov report "${args[@]}" | tee "$out/summary.txt"
"${llvm[@]}" llvm-cov show "${args[@]}" -format=html -output-dir="$out/html"
echo "Open $out/html/index.html"
