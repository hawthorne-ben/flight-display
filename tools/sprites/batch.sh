#!/bin/sh
# Every livery in fleet.json, unattended: describe -> generate -> check -> reroll
# failures (up to 3 tries) -> build and install for both boards. Idempotent: each
# step skips what's already done, so it's safe to stop and run again.
#   nohup caffeinate -is tools/sprites/batch.sh > tools/sprites/raw/batch.log 2>&1 &
cd "$(dirname "$0")/../.."
G="uv run -q --with google-genai --with pillow --with numpy --with scipy python -I tools/sprites/generate.py"
B="uv run -q --with pillow --with numpy --with scipy python -I tools/sprites/build.py"
echo "== start $(date)"
$G describe
for pass in 1 2 3; do
  echo "== pass $pass $(date)"
  $G liveries
  $G check
  $G reroll --max 3
done
$G check
echo "== build $(date)"
$B --install
uv run -q python -I - <<'PY'
import json, collections
r = json.load(open("tools/sprites/raw/checks.json"))
c = collections.Counter(v.get("verdict") for v in r.values())
print("verdicts:", dict(c))
for k, v in sorted(r.items()):
    if v.get("verdict") != "pass":
        print(f"  {k}: {v.get('verdict')}: {'; '.join(v.get('mismatches', []))[:200]}")
PY
echo "== done $(date)"
