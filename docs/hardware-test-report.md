# Hardware test report — clean-start development build

Tester-reported results for the build containing the one-time legacy reset (before removal of that reset and before the new favorite icon). These are manual user reports, not independent certification. Model, firmware and exact tested commit were not supplied. 39 passed, 10 pending, none reported failed (49 checks).

| Area | Passed | Pending |
|---|---:|---:|
| Installation and accounts | 5 | 2 |
| Messaging and interaction | 7 | 1 |
| Voice calls | 9 | 1 |
| Multimedia | 7 | 1 |
| Interface and performance | 7 | 2 |
| Security and privacy | 4 | 3 |

Pending: QR login; add/switch accounts; group DM and poll creation; continuous 30-minute call; upload failure recovery; themes and customization; one-hour usage; enable/disable optional vault; signed notices when configured; automatic updater when configured.

Before distribution, retest preservation of the old Cordless directory and new session across launches, and the outlined/filled favorite star. The earlier deletion test is historical and is not a requirement for the distribution build. Confirm account isolation with a complete account-switch test despite the reported isolation pass. Video calls and live-stream viewing remain unavailable. Do not distribute the old reset build. See [release checklist](test-checklist.md).
