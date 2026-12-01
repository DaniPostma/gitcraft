#!/usr/bin/env bash
set -euo pipefail

BIN="${1:-./build/gitcraft}"
REPO_PATH="${2:-}"

if [[ ! -x "$BIN" ]]; then
  echo "Binary not found or not executable: $BIN" >&2
  exit 1
fi

TMP_DIR=""
if [[ -z "$REPO_PATH" ]]; then
  TMP_DIR="$(mktemp -d /tmp/gitcraft_bench_XXXXXX)"
  REPO_PATH="$TMP_DIR/repo"
  mkdir -p "$REPO_PATH"
  echo "Generating synthetic 5,000-commit repository at $REPO_PATH..."
  git -C "$REPO_PATH" init -b main >/dev/null
  git -C "$REPO_PATH" config user.name "Bench User"
  git -C "$REPO_PATH" config user.email "bench@gitcraft.dev"
  git -C "$REPO_PATH" config commit.gpgsign false

  # Fast-import 5,000 commits cleanly in ~0.3s
  python3 - <<'PY' | git -C "$REPO_PATH" fast-import --quiet
import time
ts = 1700000000
for i in range(1, 5001):
    data = f"int module_fn_{i}(int x) {{\n  return x + {i};\n}}\n".encode()
    print("commit refs/heads/main")
    print(f"mark :{i}")
    print(f"author Bench User <bench@gitcraft.dev> {ts + i} +0000")
    print(f"committer Bench User <bench@gitcraft.dev> {ts + i} +0000")
    msg = f"feat: commit #{i}".encode()
    print(f"data {len(msg)}")
    print(msg.decode())
    if i > 1:
        print(f"from :{i-1}")
    fname = f"src/mod_{i % 50}.cpp"
    print(f"M 100644 inline {fname}")
    print(f"data {len(data)}")
    print(data.decode(), end="")
    print("")
PY
  git -C "$REPO_PATH" checkout -f main >/dev/null 2>&1
  echo "int dirty = 1;" >> "$REPO_PATH/src/mod_1.cpp"
fi

python3 - "$BIN" "$REPO_PATH" <<'PY'
import os, resource, subprocess, sys, time

bin_path = os.path.abspath(sys.argv[1])
repo_path = os.path.abspath(sys.argv[2])

def bench_cmd(label, args, runs=5):
    times_ms = []
    max_rss_kb = 0
    for _ in range(runs):
        t0 = time.perf_counter()
        p = subprocess.run([bin_path, *args], cwd=repo_path, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        t1 = time.perf_counter()
        if p.returncode != 0:
            print(f"{label}: FAILED ({p.stderr.decode()})", file=sys.stderr)
            sys.exit(1)
        times_ms.append((t1 - t0) * 1000.0)
    ru = resource.getrusage(resource.RUSAGE_CHILDREN)
    max_rss_kb = ru.ru_maxrss
    times_ms.sort()
    median = times_ms[len(times_ms) // 2]
    print(f"{label:<24} median: {median:7.2f} ms   min: {times_ms[0]:7.2f} ms   peak_child_rss: {max_rss_kb/1024:.2f} MB")

print(f"Benchmarking {bin_path} on {repo_path}")
bench_cmd("cold --version", ["--version"], runs=7)
bench_cmd("status --json", ["status", "--json"], runs=5)
bench_cmd("diff", ["diff"], runs=5)
bench_cmd("log -n 200", ["log", "-n", "200"], runs=5)
bench_cmd("snapshot", ["snapshot", "bench-checkpoint"], runs=3)
PY

if [[ -n "$TMP_DIR" ]]; then
  rm -rf "$TMP_DIR"
fi
