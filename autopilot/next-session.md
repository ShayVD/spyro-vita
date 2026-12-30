# Spyro Vita v1.3.0 release candidate, 2026-12-29

The owner chose v1.3.0 (01.30) and approved pushing verified changes to develop and closing resolved issues. #404 merged in 6d42219c (D352) after Encore passed on c3c1d54f. The version bump is fce78312. The earlier paused-session instructions are superseded.

- The report and gate log are in runtime/autopilot/reports/404-1.md and gate-404.log. The comparison results are in runtime/autopilot/runs/vita/issue-404-1/resume-stats.txt. All 70 level and distance pairs passed. The Linux32 gate passed 271 tests with 8 skipped. Five were the opt-in sweep rows, verified separately. GTE and the two PBP tests skipped.
- Check runtime/autopilot/runs/vita/release-1/rc.sh state before resuming the candidate build. The logs are in rc/<short commit> there. Verify the safe and unsafe VPKs, their APP_VER, the unsafe startup in Vita3K, all host builds and the five sweep rows. Preserve the existing config and saves.
- The Vita-only draft in build/release-next/v1.3.0-vita.md omits unconfirmed completion and performance claims. Add the checksums of the actual CI attachments only after tagging. The original draft has the other platform options.
- A new real Vita run, PR to main, tag, publication, CI dispatch and bounty claim each need the owner's explicit approval. The playthrough to credits is outstanding. After release start with #412, then #407–411, #413, #414 and #349. The phase retro is due then.
