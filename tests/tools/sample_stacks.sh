#!/usr/bin/env bash
# Usage: tests/tools/sample_stacks.sh <build>/tests/Core/benchmark_view_phases <View> <delegate> [samples]
# Needs gdb and a RelWithDebInfo build; the benchmark opts in to ptrace with PR_SET_PTRACER.
# Set QML2_IMPORT_PATH=<build>/qml when running from a tree without generated qt.conf.
set -euo pipefail

if [ "$#" -lt 3 ]; then
  echo "Usage: $0 <build>/tests/Core/benchmark_view_phases <View> <delegate> [samples]" >&2
  exit 1
fi
if ! command -v gdb >/dev/null 2>&1; then
  echo "Error: gdb is required to sample stacks." >&2
  exit 1
fi

BIN="$1"
VIEW="$2"
DEL="$3"
N="${4:-40}"
if [ ! -x "$BIN" ]; then
  echo "Error: benchmark binary is not executable: $BIN" >&2
  exit 1
fi

OUT="$(mktemp "${TMPDIR:-/tmp}/qmltui_samples_${VIEW}_${DEL}_XXXXXX.txt")"
PID=""
cleanup() {
  if [ -n "$PID" ] && kill -0 "$PID" 2>/dev/null; then
    kill "$PID" 2>/dev/null || true
    wait "$PID" 2>/dev/null || true
  fi
  rm -f "$OUT"
}
trap cleanup EXIT

"$BIN" --loop "$VIEW" "$DEL" 60 >/dev/null 2>&1 &
PID="$!"
sleep 1.5
if ! kill -0 "$PID" 2>/dev/null; then
  wait "$PID" || true
  echo "Error: benchmark process exited before sampling began." >&2
  exit 1
fi

for i in $(seq 1 "$N"); do
  if ! kill -0 "$PID" 2>/dev/null; then
    break
  fi
  echo "=== sample $i" >> "$OUT"
  gdb -p "$PID" -batch -ex "bt 30" 2>/dev/null | grep '^#' >> "$OUT" || true
  sleep 0.15
done

kill "$PID" 2>/dev/null || true
wait "$PID" 2>/dev/null || true
PID=""

python3 - "$OUT" <<'PY'
import sys, re, collections
text = open(sys.argv[1]).read()
samples = [s for s in text.split('=== sample')[1:] if '#0' in s]
if not samples:
    sys.stderr.write("Error: collected 0 stack samples (check ptrace permissions and gdb).\n")
    sys.exit(1)
incl = collections.Counter()
top = collections.Counter()
for s in samples:
    funcs = []
    for line in s.splitlines():
        m = re.match(r'#\d+\s+(?:0x[0-9a-f]+ in )?(.+?) \(', line)
        if m:
            f = m.group(1).strip()
            f = re.sub(r'<.*?>', '<>', f)
            funcs.append(f)
    if not funcs:
        continue
    top[funcs[0]] += 1
    for f in set(funcs):
        incl[f] += 1
n = len(samples)
print(f"{n} samples")
print("-- inclusive (share of samples with the function on the stack)")
for f, c in incl.most_common(28):
    print(f"{100 * c / n:5.0f}%  {f[:110]}")
print("-- leaf (top of stack)")
for f, c in top.most_common(8):
    print(f"{100 * c / n:5.0f}%  {f[:110]}")
PY
