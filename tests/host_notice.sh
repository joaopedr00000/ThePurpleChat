#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
cc -std=c99 -Wall -Wextra -Werror -fsanitize=address,undefined -Isrc src/update/notice_format.c tests/host_notice.c -o "$tmp/test"
"$tmp/test"
openssl genpkey -algorithm ED25519 -out "$tmp/key.pem"
openssl pkey -in "$tmp/key.pem" -pubout -out "$tmp/pub.pem"
python3 scripts/sign_notice.py warning --private-key "$tmp/key.pem" --output "$tmp/notice"
python3 - "$tmp" <<'PY'
import pathlib,sys
p=pathlib.Path(sys.argv[1]); raw=(p/"notice").read_bytes()
(p/"payload").write_bytes(raw[:-129])
(p/"sig").write_bytes(bytes.fromhex(raw[-129:-1].decode()))
PY
openssl pkeyutl -verify -pubin -inkey "$tmp/pub.pem" -rawin -in "$tmp/payload" -sigfile "$tmp/sig"
printf x >> "$tmp/payload"
if openssl pkeyutl -verify -pubin -inkey "$tmp/pub.pem" -rawin -in "$tmp/payload" -sigfile "$tmp/sig"; then
    echo "Tampered notice accepted"; exit 1
fi
