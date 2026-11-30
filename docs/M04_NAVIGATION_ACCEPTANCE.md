# STOP — prior tablet candidate failed

Android dense pixel parity failed and system graphics compositor watchdog reset was reported by owner. The existing candidate is not accepted. Do not execute the historical tablet stress procedure below. See [foundation correction status](../reports/M04_FOUNDATION_CORRECTION.md).

# Isolated navigation acceptance

Keep the existing seeded database and original APKs. Do not clear, reseed,
uninstall, or use the default app. If this candidate passes host integration,
verify the APK IDs/signature before any separately authorized in-place upgrade:
`com.infinipaint.demo.stageb.m03verify` and its `.test` package. See
[Android crash correction and baseline procedure](M04_STAGE_B_ANDROID_TEST.md).

Record tested SHA and both APK hashes, tablet model/build, actual active display
mode, surface dimensions, coverage path, thermal state and the document count
and revision. Preserve raw measurements. Do not infer display FPS from
`ip-frames`, native timing, completed tickets or the number of camera requests.

1. **Cold:** fresh process, preserved database. Time activation, initial request
   to first *current* dense viewport, and the first disjoint sparse and return
   requests separately. Record current/held/loading/error deltas, native and
   wait distributions, reads/replay, uploads, requested and physical memory.
   No incomplete frame labelled current; no crash, upload violation, missed
   settled target or indefinite loading.
2. **Warm:** starting at a settled dense viewport, continuously pan and pinch
   within installed coverage, then repeat on a notebook page of ordinary pen
   writing with variable lengths, pressure, crossed joins and translucent
   overlaps. Measure actual display presentation **during motion only**. For
   at least 120 consecutive covered renders: 120 current targets, no base
   reconstruction/upload, ordered restart, failed draw or loading frame.
   At verified 90 Hz target an 11.11 ms frame period; operational thresholds
   p95 ≤11.7 ms, p99 ≤22.8 ms and no gap ≥100 ms. Record rate, sample count,
   p50/p95/p99/max and longest stale-target interval separately. A smoothly
   repeated held image is not a current frame.
3. Prefer a Perfetto SurfaceFlinger FrameTimeline capture tied to the actual
   app layer, excluding dropped frames and separating cold/settle/idle. If
   unavailable, select the exact SurfaceView layer from `dumpsys SurfaceFlinger
   --list`, preserve its single `--latency` numeric dump at the end of each
   continuous-motion window, and summarize using
   `python scripts/navigation_presents.py capture.txt`. Do not concatenate
   overlapping ring dumps. Report unresolved frames, mode changes and
   truncated windows; if presentation is unavailable the timing gate is open.
4. Cross the coverage edge and reverse direction; verify eventual current
   target without stale pixels. Exercise append, delete, undo/redo, reopen,
   background/resume and context loss. Compare settled pixels with exact v1
   at matched camera/revision in both available coverage modes. Once all work
   retires, mark a 30-second idle interval: zero continuous callbacks.

Host EGL readback is a fidelity and execution-path check, not physical tablet
presentation, thermal stability or physical memory evidence.

## Build and actual driver parity (before motion acceptance)

Apply the guarded correction only to the existing navigation task worktree.
The build must remain opt-in and isolated:

```sh
./gradlew -PipPagedStageA=true :app:assembleM03Verify :app:assembleM03VerifyAndroidTest
```

Preserve prior APKs and symbols. Verify both APKs with `aapt dump badging` and
signatures with `apksigner verify --print-certs`, and record SHA-256. Use the
same authorized device/verification installation only, with its document data
protected and retained. No automatic install/uninstall, data clear or reseed.
Only after explicitly authorizing replacement of the isolated test package,
install both matching APKs in place (`adb -s SERIAL install -r ...`), never
normal `com.infinipaint.demo`. Stop the isolated verification activity/process
before the following scratch-only instrumentation (first flush any edits):

```sh
adb -s SERIAL shell am instrument -w -r -e class com.infinipaint.storage.NavigationDeviceParityTest -e ipNavigationParity true com.infinipaint.demo.stageb.m03verify.test/androidx.test.runner.AndroidJUnitRunner
```

The test creates and removes only its own unique cache database and derived
files. It does not seed or modify the existing owner fixture. Its shared
fixture matches host coverage/handwriting navigation and compares exact RGBA
on the actual default GLES pbuffer. Require PASS for both scenes and evidence
that compact draws actually ran, not just the slower exact fallback. Record
`IP_NAV_PARITY` logs, renderer, version, test output and exceptions. If Android
compile fails or actual pixels differ, stop and retain evidence. Do not change
the reference or use a software GPU to manufacture a device pass. The new
instrumentation has not been Android-built here. The pbuffer test cannot
measure real display presentation; proceed to the existing motion acceptance
only after driver fidelity is confirmed.
