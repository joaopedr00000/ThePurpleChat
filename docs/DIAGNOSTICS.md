# Diagnostics / Diagnóstico

## Storage and use

Basic logs are local and enabled by default. Settings > Diagnostics offers session-only advanced logs, periodic performance logs (five-second sampling), local export and clear. The renderer/audio/network threads submit to a bounded queue; a low-priority background writer drains it. If contention, overload or I/O failure occurs, records can be dropped and the writer reports drop counts when possible. No diagnostic traffic is transmitted.

Files in `ux0:data/discord/logs/`:

- `log.txt`: current run/segment.
- `log.prev.txt`: prior run or rotated segment; no more than 2 MiB per new-format segment.
- `diagnostics.txt`: user-requested local snapshot, at most 4 MiB, excluding previous logs without the new-format marker.
- `diagnostics.tmp`: temporary export file.

Source-literal numeric logs include release, revision, Vita APP_VER, firmware/model code when available, network errors, audio counters and optional performance metrics. Textual argument values (including names, URLs, tokens, paths and exception text) are omitted, as are dynamic formats. Numeric data and event timing may still reveal activity. Old-format raw logs may contain personal data and should not be shared. Review every exported report manually; the filter is not proof of complete anonymization. Do not send account data or memory dumps.

## Before release / testing

- Check local export, clear, repeated startup and preservation of legacy app data.
- Check the report while receiving messages, using audio and reproducing a video upload failure. Verify private text is not present. Do not test by putting real secrets in logs.
- Enable performance logging and compare CPU, RAM, VRAM and audio behavior before/after. No real-device performance benchmark of this implementation yet.
- After crash, reopen once and export the previous session. The worker flushes periodically, so abrupt termination can lose recent lines. Native crash handlers/stack traces are not implemented; system-generated dumps may contain secrets and must not be shared publicly.

## Reportar problema

Em Configurações > Diagnóstico, ative o modo avançado e/ou desempenho se precisar. Reproduza o erro, exporte, confira o arquivo `ux0:data/discord/logs/diagnostics.txt` e envie apenas após revisar. Informe modelo do Vita, firmware, versão, passos, comportamento esperado e observado. Nunca envie senhas, QR, tokens, pasta de contas, mensagens particulares ou dumps de memória.
