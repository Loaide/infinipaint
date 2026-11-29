# Stage B isolated Android test candidate — NOT accepted

Base: `feature/m04-scalable-renderer` / `f7cb48015e21f3e85d7ddb6dc1e82d8fab6b2991`. The cumulative overlay is not a Git commit. The actual APK identity must include the ZIP SHA-256, source manifest, build logs and APK SHA-256. No Android SDK/adb/device was available for host development; the device fixture and MainActivity changes have not been built on Android. Do not merge or replace the normal app. Keep existing data and all previous acceptance artifacts. See `docs/M03_TABLET.md` for device identity/authorization and `docs/M02_TABLET.md` for presentation capture.

## Build separately (Windows Git Bash)

Use a fresh worktree based on the exact verified baseline, not your ongoing checkout. Extract this ZIP into a separate folder and use the included `APPLY_REVIEW.py` from that folder. Replace the placeholder path with your extraction directory. Python 3 is needed. The script verifies the entire overlay and refuses divergent source before writing; it is not a merge tool.

```sh
git worktree add --detach ../InfiniPaint-stage-b-test f7cb48015e21f3e85d7ddb6dc1e82d8fab6b2991
cd ../InfiniPaint-stage-b-test
python /path/to/extracted/APPLY_REVIEW.py --check .
python /path/to/extracted/APPLY_REVIEW.py .
./gradlew -PipPagedStageA=true :app:assembleM03Verify :app:assembleM03VerifyAndroidTest
```

If Gradle needs a local SDK path, configure that worktree using the existing Android Studio SDK configuration (do not copy secrets or commit local.properties). Use SDK 35, the project's pinned NDK and JDK 17. Retain compiler/lint errors instead of bypassing them. The paged route is opt-in; without the property you test the resident reference instead. APKs: `app/build/outputs/apk/m03Verify/` and `app/build/outputs/apk/androidTest/m03Verify/`.

## Named test device only

Verify APK package IDs with `aapt dump badging`: `com.infinipaint.demo.m03verify` and `com.infinipaint.demo.m03verify.test`. The normal `com.infinipaint.demo` package must remain untouched. Check `adb devices -l`, choose a serial, and verify the test package is absent (or stop and protect its existing data). Install only on an explicitly authorized disposable verification environment. No clearing data, uninstall, `-r`, or automatic multi-device run.

```sh
adb -s SERIAL install app/build/outputs/apk/m03Verify/app-m03Verify.apk
adb -s SERIAL install app/build/outputs/apk/androidTest/m03Verify/app-m03Verify-androidTest.apk
adb -s SERIAL shell am instrument -w -r com.infinipaint.demo.m03verify.test/androidx.test.runner.AndroidJUnitRunner
```

Record all instrumentation results including skips. The optional fixture is skipped by default. Use a *fresh verification package with no existing documents-v1.sqlite or derived folder*, before launching the activity, to seed 40,000 dense dots and 32 sparse dots. The seeder checks exact package name and refuses existing data. It is a synthetic stress fixture, not handwriting.

```sh
adb -s SERIAL shell am instrument -w -r -e class com.infinipaint.storage.StageBDeviceFixtureTest -e ipSeedStageB true com.infinipaint.demo.m03verify.test/androidx.test.runner.AndroidJUnitRunner
adb -s SERIAL shell am start -n com.infinipaint.demo.m03verify/com.infinipaint.demo.MainActivity
```

If the optional fixture fails or discovers existing data, stop; do not delete databases to retry. Use another disposable emulator/profile/device only with authorization. Ordinary functional tests may instead use a new document in the verification app without the optional fixture.

## Capture and acceptance checks

Record device, Android build, 90 Hz or actual refresh mode, resolution, RAM, GPU, thermal/power state. Use `adb -s SERIAL shell dumpsys activity com.infinipaint.demo.m03verify/com.infinipaint.demo.MainActivity ip-document` for the explicit native/app memory and dense-navigation counters (foreground the verification app first). Also collect:

```sh
adb -s SERIAL shell dumpsys meminfo com.infinipaint.demo.m03verify
adb -s SERIAL shell dumpsys activity com.infinipaint.demo.m03verify/com.infinipaint.demo.MainActivity ip-frames-mark
adb -s SERIAL shell dumpsys activity com.infinipaint.demo.m03verify/com.infinipaint.demo.MainActivity ip-frames
adb -s SERIAL shell dumpsys gfxinfo com.infinipaint.demo.m03verify framestats
```

Capture before and after activation, while drawing, after durable save/undo, during dense transitions, after context recreation, after returning to sparse coverage and after 90 seconds idle. Sample OS memory several times during work; sampling misses transient peaks and `gfxinfo` may not cover GLSurfaceView presentation. Use the existing SurfaceFlinger procedure for actual presentation evidence. `totalUploadPeak` must not exceed 1,048,576 bytes and `uploadViolations` must stay zero; these count CPU-to-GL vertex submissions, not full driver copies, strip textures or allocation time. Requested transient bytes <=32 MiB, base GPU <=16 MiB, shared native viewport allocator <=16 MiB. The existing 100 MiB logical reservation and other approved WorkingSet budgets are unchanged. Report physical PSS/native/Java stats separately, not as sums of disjoint actual allocations; no full physical GPU accounting claim. No arbitrary PSS pass threshold without owner-approved measurement protocol.

| Check | Expected evidence |
|---|---|
| Initial dense fixture | Complete current frame eventually; no incomplete geometry labelled current. Record cold/warm and settled-frame times. |
| Draw short stroke over dense area, wait save, undo | Exact visible overlay and undo; `denseSuffixDeferrals` increments when proof/admission permits, no additional ordered commit on eligible suffix. |
| Erase pre-existing visible base stroke, undo/redo | Exact pixels and revision after recomposition; held/loading explicitly allowed until complete, never labelled current. Record duration; immediate arbitrary deletion is not established. |
| Sweep across many candidates | No silent partial edit; complete durable change or explicit atomic refusal. |
| Rapid pan/zoom, release, repeat | Latest settled camera eventually current; old exact mapping not stretched; count `deferredMoves`, `settledRequests`, `orderedAborts`; record motion/settling latency and any starvation. |
| Long/coalesced stylus input during upload | No missing/duplicated settled ink; verify transfer high-water/deferrals and actual presentation delays. |
| Context loss, rotate, background/resume, switch documents | No stale/cross-document pixels, correct durable revision and recovery. |
| Idle after work | Zero new continuous render callbacks. |

**Do not call Stage B or Package 1 accepted solely because the build succeeds.** Dense sealed-base mutation may need complete recomposition; navigation coalescing is not smooth dense camera tracking; full-size physical GPU/CPU accounting and presentation are unverified. These remain explicit B1/B2/B4 limits; Stage C device evidence is needed to determine whether the connected candidate is adequate for the agreed package scope. Certified LOD, advanced residency and Vulkan are subsequent packages, not silently implemented here. If device failures appear, preserve logs and data; do not promote to default build.

## Stage C incident SC-01 — first dense activation native crash (2026-11-29)

Owner's isolated package: `com.infinipaint.demo.stageb.m03verify`; the package suffix and fixture guard were changed locally to protect the pre-existing M03 verification database. APK assembly, installation, 14 default instrumentation tests plus 2 explicitly enabled tests passed. Storage scaling took 89.785 s; seeder took 8.813 s and reported revision 1, 40,000 dense and 32 sparse strokes. First launch displayed the activity in 384 ms, then opened/activated the document at 12:03:00.946. At 12:03:01.433 the GL thread suffered SIGSEGV at 0x8 in Samsung's `GL_DrawArrays`; Android classified it as a native crash, not an observed low-memory kill. Build ID `7d24e438224367eb6074ca66b2db603538145418` matched the unstripped library; addr2line maps #05 to `OrderedFrame::resolve()` at candidate `native_bridge.cpp:1338` and #06 to `appendGpu()` at 1418.

Targeted correction SC-01: replace five client-side fullscreen triangle draws with one immutable 108-byte full-Vertex VBO per EGL context. Bind every enabled ink attribute to three valid records before the draw, including the copy and merge shaders (position index 0). Context creation forgets the previous VBO name; buffer allocation/attribute setup errors stop renderer initialization. No per-frame triangle uploads, no changed shader/coverage/paint order, no changed streaming or canonical storage, no raised resource ceiling. The fixed context allocation is separate from streamed vertex upload measurements. The strict host guard rejects zero-buffer attribute submissions and enabled attributes without live VBOs at three-vertex draws. This verifies an application-side compatibility risk; it is not proof of the exact vendor-driver internal cause or a successful Android correction.

Rebuild only the already isolated Stage C worktree. Preserve old APK, unstripped library and crash logs before rebuilding. Apply the SC-01 guarded overlay to the existing candidate (not the Git baseline); preserve local package suffix and fixture guard. Verify new APK package metadata, explicitly replace only the disposable Stage C app with `adb install -r`, retaining the seeded database. Do not reseed, clear data, change graphics driver, or fall back to resident rendering. Relaunch and observe settled ink, capture `ip-document`, `ip-frames`, `meminfo`, and crash buffer. If the app fails again, collect the new crash and symbolization from the matching build. See `reports/M04_STAGE_C_SC01_HOST_RESULTS.txt` for host evidence. Package 1 remains unaccepted pending device verification and remaining gates.
