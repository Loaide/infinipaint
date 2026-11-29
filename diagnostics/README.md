## Stage B Android test candidate verification

`sh diagnostics/run_m04_span_sqlite_host.sh` adds 9001-candidate and 4200-selected eraser oracle cases; `sh diagnostics/run_m04_global_span_catalog.sh ordered 1000` adds reverse order; `sh diagnostics/run_m04_stage_a_host.sh editor-dense` adds actual save/undo suffix and 1000-camera coalescing; `... combined-upload` adds 6000-sample combined credit parity in both modes. `IP_STAGE_B_MODES=0 IP_STAGE_A_SANITIZE=1 CXX=clang++ sh diagnostics/run_m04_stage_a_host.sh combined-upload` focused native ASan/UBSan. See [report](../reports/M04_PACKAGE1_STAGE_B_ANDROID_CANDIDATE.md) and [device procedure](../docs/M04_STAGE_B_ANDROID_TEST.md).

## M04 Stage B hardening verification

`sh diagnostics/run_m04_stage_a_host.sh closure` runs both verified coverage modes with dense optional margin fallback, derived repair, sparse 1K/10K/100K, two 38,836-stroke regions at the actual byte boundary, true overflow refusal/recovery and 30K mixed paths. `... boundary` repeats only the full-byte boundary/overflow. `IP_STAGE_B_MODES=1 ... scale 1000000` and `... replacement 1000000` test actual populated SQLite sparse scale and derived replacement. `sh diagnostics/run_m04_span_sqlite_host.sh` includes 257 shuffled linked records, targeted point-read corruption and transaction-end native wire lease failure/supersession; `run_m04_span_jni.sh` and `run_m04_streaming_pixels.sh` check wire continuation and exact geometry. ASan/UBSan native library via `IP_STAGE_A_SANITIZE=1 CXX=clang++` or `IP_SPAN_SANITIZE=1 CXX=clang++`; no whole JVM leak or Android runtime claim. See [review](../reports/M04_PACKAGE1_STAGE_B_HARDENING_REVIEW.md).

## M04 Stage B reiteration verification

`sh diagnostics/run_m04_stage_a_host.sh all` repeats connected both-mode fixtures; `... mixed 10000` extends mixed corpus, `IP_STAGE_B_MODES=1 sh diagnostics/run_m04_stage_a_host.sh scale 1000000` measures cold/warm activation, `IP_STAGE_B_MODES=1 sh diagnostics/run_m04_stage_a_host.sh replacement 1000000` exercises stale derived generation after canonical-only commit and actual 64 MiB overlap quota recovery. `run_m04_viewport_exchange.sh` includes shared 16 MiB vector allocation admission/concurrency; `run_m04_verified_source.sh` includes exact short replay oracle. Native ASan/UBSan supported via `IP_STAGE_A_SANITIZE=1`; host only. If a legacy shell script has CRLF, normalize script text when invoking without modifying baseline. See `reports/M04_PACKAGE1_STAGE_B_REITERATION_REVIEW.md`.

## M04 Package 1 Stage B connected host verification

`sh diagnostics/run_m04_stage_a_host.sh` builds the real JNI, actual Java SQLite coordinator and real EGL/GLES2 test harness, runs the live/edit lifecycle in both coverage modes, and runs the background EditorStore fixture. `sh diagnostics/run_m04_stage_a_host.sh all` additionally runs both-mode prefetch/exact fallback, derived corruption repair, sparse 1k/10k/100k SQLite scale, 4100-group overlapping dense same-camera resident oracle, 16385-group refusal/recovery and 1k mixed 990-short/10-long (4097 samples) corpus. `IP_STAGE_B_MODES=1 sh diagnostics/run_m04_stage_a_host.sh scale 1000000` runs the populated sparse million fixture (takes substantial time/disk); use `IP_STAGE_B_MODES='1 0'` for both. `IP_STAGE_A_SANITIZE=1 CXX=clang++` instruments the native library (not JVM/SQLite/Mesa; JVM leak detection disabled). `sh diagnostics/run_m04_native_page_backing.sh` exercises failure/death/quota, derived replacement and sparse/dense million native index fixtures. See exact evidence and known limits in `reports/M04_PACKAGE1_STAGE_B_REVIEW.md`. These are host tests, not Android builds or frame-presentation measurements.

## M04 Package 1 coverage and eraser review

`sh diagnostics/run_m04_viewport_exchange.sh` checks containment against independent long-double comparisons plus thread races. `sh diagnostics/run_m04_streaming_pixels.sh` checks contained-camera exact pixels and rejects uncovered, stale, wrong-document and wrong-context frames without drawing. `sh diagnostics/run_m04_span_sqlite_host.sh` checks the real Java Writer/SQLite and paged eraser against independent whole-record replay; `IP_SPAN_SANITIZE=1` instruments the native library with Clang ASan/UBSan (not whole JVM leak checks). Host compatibility shim, not Android instrumentation. See `reports/M04_PACKAGE1_COVERAGE_ERASER_REVIEW.md`.

## M04 Package 1 local canonical edit streaming — REVIEW ONLY / OPEN

Host bounded complete viewport continuation and local canonical Writer-to-derived index publication pass exact references, rollback, randomized edits and overflow recovery; actual EditorStore editable model/GL publication remains resident and unconnected. Android build/instrumentation unrun. No install/merge.  Run `sh diagnostics/run_m04_span_sqlite_host.sh` for actual Java Writer against host SQLite via test-only JNI shim. [Scope, results and remaining gates](../reports/M04_PACKAGE1_EDIT_STREAMING_REVIEW.md).

## M04 complete viewport continuation review

`sh diagnostics/run_m04_span_jni.sh` adds multi-page exact packet, aggregate capacity, late faults and exclusive cursor tests; `IP_SPAN_SANITIZE=1 sh diagnostics/run_m04_span_jni.sh` uses Clang ASan/UBSan (JVM leak detection disabled). `sh diagnostics/run_m04_streaming_pixels.sh` exercises multi-page exact RGBA and late corruption. Android tests not run. [Review](../reports/M04_PACKAGE1_CONTINUATION_REVIEW.md).

## M04 Package 1 streaming review

`sh diagnostics/run_m04_span_jni.sh` builds the real host JNI port, strict Java17 fixture and runs with `-Xcheck:jni`. `sh diagnostics/run_m04_streaming_pixels.sh` generates the packet/canonical fixture and feeds it to the real Mesa GLES2 review consumer after retiring the resident oracle. `IP_PIXEL_MODE=max` or `fallback` selects an independent coverage-mode rerun (default both also checks cross-mode diagonal tolerance). `run_m04_global_span_catalog.sh` adds lossless high-entropy codec and source proof mutations; `run_m04_native_page_backing.sh` adds native two-group million capacity. Android `SpanReviewTest` remains unrun. See [review](../reports/M04_PACKAGE1_STREAMING_REVIEW.md).

## M04 compact catalog capacity review

`bash diagnostics/run_m04_global_span_catalog.sh 16` now includes 1M sequential and shuffled sparse fixtures, 1M two-group safe rejection and CRC-valid semantic faults. `bash diagnostics/run_m04_native_page_backing.sh` exercises real POSIX derived sidecar rollback/process death/corruption, quota and sparse 1M. See [results and limitations](../reports/M04_PACKAGE1_CAPACITY.md). Existing native/Java resident regression recipes remain; not Android acceptance.

## M04 recovery host diagnostics (not Android acceptance)

`run_m04_verified_source.sh 64` (SQLite fixture + exact descriptor oracle), `run_m04_durable_generation.sh 16` (SQLite rollback/page faults), `run_m04_global_span_catalog.sh 16` (global spans, ordered oracle, local edits, explicit failed million capacity), `run_m04_host_pixels.sh` (real Linux Mesa EGL/GLES2 driver, local declaration-only headers, resident path). Requires C++20, SQLite development library, JDK 21 headers, Mesa EGL/GL dispatch. [Scope and remaining gates](../reports/M04_PACKAGE1_RECOVERY.md).

## M04 span access and local compaction

`bash diagnostics/run_m04_span_store.sh 48` checks real disk span-cache construction, direct seeks, spatial packet oracle, source identity, durable reopen, faults and scaling. `bash diagnostics/run_m04_spatial.sh stress` includes 42 seeded 1500-edit workloads plus compaction failure and scale tests. `IP_PLAN_TEST=1 NDK_HEADERS=... bash diagnostics/run_m02.sh pixels` verifies actual refined cut use and production compaction RGBA in both coverage modes. See [scope and evidence](../reports/M04_SPAN_STREAMING.md).

## M04 canonical span streaming

On Linux with C++20 and JDK (set `JAVA_HOME` if needed): `sh diagnostics/run_m04_canonical_stream.sh stress` runs strict seeded oracle, allocation-disabled scale/faults and actual host JNI tests. `run_renderer_smoke.sh` exercises production reconstruction admission failure; `egl_ink_test.cpp` includes multi-chunk replay pixel/vertex parity. Android: `:app:connectedM03VerifyAndroidTest -Pandroid.testInstrumentationRunnerArguments.class=com.infinipaint.storage.CanonicalRangeTest` tests actual SQLite/JNI. Host tests do not substitute for Android instrumentation. [Evidence and scope](../reports/M04_CANONICAL_STREAM.md).

# Diagnostics and validation

## Device input audit

Long-press **Clear** to export a CSV **without clearing**, or background the app. `IP_INPUT_AUDIT` logs its path, normally under `Android/data/com.infinipaint.demo/files/diagnostics/`. A tap on Clear clears the drawing. The audit receives historical and current MotionEvent samples, logging original coordinates/pressure/tilt, `sample_ns`, `callback_ns`, outcome, and whether a point came from history. Android API 34+ event timestamps are read at nanosecond resolution when provided; earlier APIs provide milliseconds. Same-time samples are accepted in raw/filtered form rather than artificially timed, out-of-order samples are rejected. The recorder is downstream of Android event dispatch, not hardware-level capture. Its in-memory budget is 250,000 entries per export.

## Real C++ input / spline replay (host)

```bash
bash diagnostics/run_replay.sh diagnostics/synthetic_input.csv /tmp/ip_replay.csv
bash diagnostics/run_replay.sh diagnostics/synthetic_same_timestamp.csv /tmp/ip_replay_same.csv
```

Uses production One-Euro, InputProcessor and IncrementalSplineBuilder without GLES. Replay groups by pointer in arrival order, preserves ties and compares ordered knot positions against the same raw records. These errors are not ground truth or between-knot errors. Replay parameters differ from selectable UI presets.

### M02 integrated host suite

The full run asserts the GLES MAX and extension-free paths independently. The second Mesa process hides the minmax extension and checks its reported path. `pixels` runs just these two pbuffer tests; `perf` runs the mock ownership/failure tests and scaling probes. The 2/255 tolerance is for equivalent geometry within the **same** path; MAX vs the portable quantized resolve uses its own half-step-plus-rounding criterion.

On Linux/WSL run `NDK_HEADERS=/path/to/ndk/toolchains/llvm/prebuilt/HOST/sysroot/usr/include sh diagnostics/run_m02.sh` with GCC C++20, Mesa EGL/GL dispatch and swrast. Use LF shell scripts. Outputs use disposable scratch storage. Includes deterministic geometry/input tests, CSVs, strict mock bridge, allocation-failure checks, end/append benchmarks, and a separate real GLES2 Mesa pbuffer readback. `spline_scaling` without `--check` is the short baseline probe; the checked run also exercises 131072 samples. The pbuffer is software pixels, **not** a tablet driver or timing test.

## Native bridge / renderer logic regression (host)

```bash
bash diagnostics/run_renderer_smoke.sh
```

Requires `c++` with C++20 and JDK `jni.h` (set `JAVA_HOME` when necessary). Uses a small **mock GLES 2** implementation from `diagnostics/test_support`, not real graphics. Tests: begin/sample/end; same-time distinct coordinates; incremental live buffer transfer; GPU buffer persistence per part; actual raw vs One-Euro vs spline tessellation differences; Strong vs Medium preset changes; lazy completed-geometry upload on mode switch; viewport culling; zoom without retransfers; context recreation; clear.

This test checks native CPU/GPU API call contracts, but a mock cannot detect actual shader compile errors, driver issues, frame pacing, or missing pixels.

## Logcat profiles

- `IP90_PROFILE`: native frame CPU time, per active-frame interval (skipping idle gaps), input age, last-sample-to-frame, GPU uploads, and draw calls, averaged across 120 render callbacks.
- `IP_PIPELINE`: native state-mutex contention, input filter time, spline append/tessellation time, and render snapshot time.
- `IP_GEOMETRY`: final raw/filtered/spline vertex counts, filtered deviation.
- `IP_GPU_INCREMENTAL`: live VBO allocations, append calls and upload bytes.
- `IP_VIEW_CULL`: total retained versus visible completed strokes on the reported frame.
- `IP_FRAME_TIMING`: recent request-to-`onDrawFrame` entry and native render duration; because rendering is event-driven, 120 callbacks may span multiple disconnected interactions.
- `IP90_INPUT`: errors in native ingestion and spline building.

`GLSurfaceView` swaps *after* `onDrawFrame`; **none of these values measure actual stylus-to-photon latency or frame presentation**. Verify the 90 Hz requirement with Perfetto FrameTimeline / SurfaceFlinger (and a high-speed camera if necessary), not only with `onDrawFrame` CPU timing.

## Project scope

The Android diagnostic test is not the production InfinitePaper/InfiniPaint engine. Its existing GLES 2 and float world-coordinate shader differ from the approved production GLES 3 provisional / camera-relative coordinate architecture. No architecture decision was changed and no GitHub code was modified by this corrective ZIP.

## M04.3-C host scheduling checks

`sh diagnostics/run_renderer_smoke.sh` runs mock bridge/ownership, planner, live prefix, scheduler and Java queue/pipeline regressions (set JAVA_HOME to host JDK 17+). `IP_PLAN_TEST=1 sh diagnostics/run_m02.sh pixels` enables exact resident/planner comparisons in both GLES2 coverage modes. NDK_HEADERS and Mesa setup remain as above. These tests are separate from Android Gradle unit tests.

## M04 production spatial access

Run `sh diagnostics/run_m04_spatial.sh stress` on a POSIX C++20 host. Default runs the ordered oracle, fault/overflow suite and fixed-visible-count scale test; stress adds 12 seeds. For production bridge and pixel integration use the existing renderer smoke and M02 pixel recipes with `IP_PLAN_TEST=1` for indexed-vs-exact comparisons. See [scope and telemetry](../reports/M04_SPATIAL_ACCESS.md).

## M04 counted paint-order tree

Run `sh diagnostics/run_m04_counted_order.sh stress` on a POSIX C++20 host (LF scripts). It exercises structural audits, arbitrary splices, partial writes, capacity, page reuse, sparse-rank scaling and seeded stress; retain existing `run_m04_spatial.sh stress`, renderer smoke and both `IP_PLAN_TEST=1` Mesa branches. See [telemetry and scope](../reports/M04_COUNTED_ORDER.md).

### M04 paged publication review
`sh diagnostics/run_m04_viewport_exchange.sh`, `sh diagnostics/run_m04_paged_document.sh` (strict C++ oracle, optional `CXX=clang++ IP_CXXFLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer -g"`), `sh diagnostics/run_m04_span_sqlite_host.sh` (actual Java writer, SQLite host shim, JNI coordinator and paged owner), `sh diagnostics/run_m04_streaming_pixels.sh` (actual Mesa coverage, staged publication). Tests are review-path evidence only.

## Stage A integrated host route

`sh diagnostics/run_m04_stage_a_host.sh` tests actual native pen callbacks, canonical SQLite writer, span pipeline, GL frame branch and actual EditorStore with a host-only scheduler. Both GLES2 coverage modes are asserted. `IP_STAGE_A_SANITIZE=1 CXX=clang++ sh diagnostics/run_m04_stage_a_host.sh` instruments native code; JVM leak detection disabled. Host shims are confined to diagnostics, never included in app source. See [Stage A review](../reports/M04_PACKAGE1_STAGE_A_REVIEW.md).
