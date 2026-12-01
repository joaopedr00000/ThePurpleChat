#!/usr/bin/env bash
set -euo pipefail
mkdir -p assets/qmr
base=https://github.com/Ibrahim778/QuickMenuReborn/releases/download/V2.5
for item in QuickMenuReborn.suprx qmr_plugin.rco; do
  curl --fail --location --retry 3 --connect-timeout 15 --max-time 90 --proto '=https' --proto-redir '=https' "$base/$item" -o "assets/qmr/$item.tmp"
  mv "assets/qmr/$item.tmp" "assets/qmr/$item"
done
python3 - <<'PY'
from pathlib import Path
p=Path("assets/qmr")
assert (p/"QuickMenuReborn.suprx").stat().st_size == 14234
assert (p/"QuickMenuReborn.suprx").read_bytes()[:4] == b"SCE\0"
assert (p/"qmr_plugin.rco").stat().st_size == 7728
PY
(cd assets/qmr && sha256sum QuickMenuReborn.suprx qmr_plugin.rco > SHA256SUMS && cat SHA256SUMS)
