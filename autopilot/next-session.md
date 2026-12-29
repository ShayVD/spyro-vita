# Hand-over: paused on 2026-12-29, 18:50 GMT

The owner asked to stop and leave the work ready to pick up. The loop is off, no worker, build, container or
emulator of ours runs, and nothing is half written. Paths starting with `runtime/`, `build/` and `logs/` are
gitignored, on the Mac only.

## Where it stands
The scope is the release ("Aim for release", the owner, 2026-12-28). No other fix unless it blocks the release.

- **Merged into develop:** #405 (D351) and #406 (D350).
- **#404 is the last one open.** `terrain_gpu=1` and `handover=4` become the Vita's defaults. Branch
  `feat/404-terrain-gpu-1-and-handover-4-on-by`, head `7aabae46`, worktree `../spyro-vita-issue-404`, clean.
  **The branch is on this Mac only** (workers' branches are never pushed).
- **The program is tested on the real Vita** (`final2.vpk`, eboot `fc6e397b630a`, commit `42982f6e`): ten of ten runs
  meet the rules written before them, 10.5 ms less a vblank. Since that commit only docs, one comment in
  `src/game/lod.h`, the linux32 host's CMake file and the sweep's time limits changed.
- **New, after the last note: the sweep on linux32 passes.** All five rows of `build/linux32-sse` on `7aabae46`: 70 steps
  each, 0 failed, 5 of 5 in ctest, over at 14:35 GMT (`build/sse-ctest.log` in the worktree). That was a condition of the
  merge. The old x87 build's run doesn't count (its `sweep_pal_owner` was killed by us, its mutant's "Passed" is
  no pass).
- #404's worker (`a2a92bd15a71edc4b`) ended early with an API error ("can't use your Claude subscription ... plan has ended
  or a payment is past due"). What it left after its last checked commit was read by the coordinator: no commit, two small
  scripts (`build/sse-pix.sh`, never run, and `ratecmp.py`), nothing odd.

## What is left of #404, in order
`N` = `runtime/autopilot/runs/vita/issue-404-1`.

1. **The polygon comparison, a condition of the merge.** Rule: `runtime/autopilot/tmp/loop-details.md`, 12-29 07:37Z.
   Level 32 at 4x passes (`N/c6.out`). Level 23 at 4x has its first pass only (it looks good); its second pass
   (`23-4.p`) was paused and is now stopped, it has to run again. `c6.sh` refuses a folder that exists, so give it
   a new output folder, not `c6x`. Then the 62 runs listed in `N/c6u.sh` (27 at 4x, 35 at 1x), none has run. Levels 21, 22, 24, 25, 30 and 31
   at 4x aren't in that list: they have results of an earlier round in `N/c4-5.out`; check that those count for the final
   program (`N/bin/c2s`), or run them too. Three hosts at once, start only under load 20, never beside window
   grabs. Level 32 took 191 + 300 s.
2. The linux32 tests that draw the GPU's ground, with the SSE build (the last bit of a pixel may change).
   `build/sse-pix.sh` in the worktree compares x87 with SSE pictures; it needs our Docker slot.
3. Two or three of dark-hollow's pictures beside Vita3K's.
4. Finish `runtime/autopilot/reports/404-1.md` ("Outcome: TBD") and `runtime/autopilot/tmp/dec-404.md` (four
   PLACEHOLDERs). The report's `refused:` line with the owner's words must stay word for word.
5. Show that no Vita object changed against `final2`, refresh the issue cache, `runtime/autopilot/tmp/gate.sh 404`,
   merge (next free decision: D352), sync, push develop, close #404 with #340, #382, #386 and #381 judged, delete its entry,
   remove its worktree.

## Then the release
1. `runs/vita/release-1/rc.sh setup`, then `all` (under `runtime/autopilot/`), and the unsafe VPK once in Vita3K. Check the build's name.
   `cmake/version.cmake` still says 01.22: it needs 01.30 before a tag v1.3.0 (the version is the owner's choice).
2. Install the safe VPK's program on the owner's Vita when they aren't playing: save eboot and config first, READBACK
   IDENTICAL, config and saves stay. See that it starts.
3. Ask the owner for the playthrough to the credits, and offer the release PR to main.
4. Draft notes: `build/release-next/release-notes.md` (known issues #411, #412, #413 are in; delete the line "Only if #404
   is NOT in the build" after the merge).
5. **After the release #412 comes first** (stall and sound gap at respawns), then #407 to #411, #413, #414, #349.
   The phase retro is due then; lessons are in `tmp/loop-plan.md` and `tmp/loop-details.md`.

## What the owner has said, and what each answer covers
- 12-28 "you do 1 and put the build on my vita": set the defaults, build the release version, test it, install it on their Vita.
- 12-29 "Yes, both": the gates of #405 (used) and #404, and the merge into develop of each one that passes. Not the
  commands a safety check refused.
- 12-29 "vita is free for testing now": used. The Vita has their own version, config and saves back.
- 12-29 "After the release": when #412 is fixed. The two settings stay on by default.
- **No answer covers these yet:** another run on the Vita, a PR to main, a tag, a release, CI on develop, the bounty claim.

## To go on
Start the port autopilot again (`/loop /encore-playbooks:port-autopilot continue spyro-vita at phase 8, read
autopilot/next-session.md first`). Read this file, the last Notes lines of `autopilot/state.md`, and 12-29 in
`runtime/autopilot/tmp/loop-details.md`. #404 needs a new worker on the same branch and worktree.
