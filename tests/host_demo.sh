#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
python3 - <<'PY'
from pathlib import Path
s=Path("CMakeLists.txt").read_text()
assert '"TPCD00001"' in s and '"VDSC00001"' not in s
for name in ('src/api/discord.c','src/gateway/gateway.c','src/net_common.c','src/tls/https_get.c','src/tls/ws_client.c','src/voice/voice.c','src/voice/voice_audio.c','src/media/record.c','src/ui/camera.c','src/ui/photo.c'):
    assert name not in s,name
for p in Path('src').rglob('*'):
    if p.suffix not in ('.c','.cpp','.h'):continue
    if p.name in ('discord.c','gateway.c','net_common.c','https_get.c','ws_client.c','voice.c','voice_audio.c','record.c','camera.c','photo.c'):continue
    assert 'ux0:data/discord/' not in p.read_text(),str(p)
assert 'g_state=ST_VALIDATING' in Path('src/main.c').read_text()
print("Demo source isolation checks passed")
PY
