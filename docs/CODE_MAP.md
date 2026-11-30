# M04 foundation final interface map

`VectorScenePort.java`: bounded transactional group stream, byte LRU, optional retained-resource references, source-complete Base receipt; removes former complete snapshot lease. `PagedSession.prepareVector`: source-owner integration with activation scene guard. `tablet/vector_live_port.hpp`: vector-only backend selector, VectorBaseResource/Stamp, move-only VectorFrameLease and exact suffix filtering/acknowledgement. `native_bridge.cpp`: vector-only capture, sealed curve adoption, base/live acquisition and retirement proof; reference GLES behavior remains separate. `diagnostics/m04_span_sqlite_host_test.java`: oversized actual handwriting stream, eviction, cancellation/abort and resource-reference tests. `m04_stage_a_host_test.java` / `m04_stage_a_gl_jni.cpp`: real paged source + native vector-only contract test (no GL required), existing reference regression preserved. [Final report](../reports/M04_FOUNDATION_FINAL.md).

# Current M04 — consolidated A + B + E + minimal renderer boundary (host source candidate)

Frozen scope; no Vulkan execution, adaptive LOD or extreme zoom work. Supersedes earlier foundation checkpoint status below. Adaptive index capacity, metadata-validated deferred-raw activation, per-document persistent cache, paginated ordered vector port, CPU scene reuse/leases and native live-curve snapshots implemented and host-tested. The existing GLES UI renderer is not switched to the new port. End-to-end E/backend integration and physical acceptance remain unverified/incomplete; no closure or production readiness claim. [Consolidated report](../reports/M04_FOUNDATION_CONSOLIDATED.md) · [Host evidence](../reports/M04_FOUNDATION_CONSOLIDATED_HOST_RESULTS.txt). Previous Android renderer failed: no repeat stress test or install/merge.

# M04 foundation correction — review checkpoint, NOT ACCEPTED

Owner authorized revisiting historical constraints. Adaptive persistent index capacity, durable derived cache retention, selected vector packet port, and 28-byte multi-chord conversion are implemented and host tested. This does NOT complete Vulkan readiness. Full cold activation, camera-independent production residency, certified precision/LOD, live geometry and bounded Vulkan execution remain open. Previous tablet candidate failed; do not install, rerun dense tablet tests or merge. [Scope and blockers](../reports/M04_FOUNDATION_CORRECTION.md) · [host evidence](../reports/M04_FOUNDATION_HOST_RESULTS.txt).

# M04 Package 1 — Navigation correction code map

`tablet/v1_span_vertices.hpp`: 32-byte indexed corner, 128-byte single-chord descriptor. `tablet/viewport_batch.hpp`: immutable contiguous `CompactPaintRun`, exact palette slots, bounded uniform/index windows and allocator accounting. `tablet/viewport_gpu.hpp`: active paint runs published/retired atomically with VBO. `native_bridge.cpp`: palette shader, ordered draw runs, exact unsupported-driver fallback, erase-range split; existing expanded and ordered paths preserved. `NavigationScenario.java`: shared host/device deterministic fixture; `NavigationHostTest.java` and `navigation_calls.cpp`: real production warm-render/vertex-transfer tests; `egl_ink_test.cpp`: exact compact/reference overlap and dense tests; `m04_viewport_exchange_test.cpp`: paint-run boundaries and allocation. `NavigationDeviceParityTest.java`: opt-in actual GLES scratch parity, Android unrun; `scripts/navigation_presents.py`: separate presentation analysis. Existing coordinator/span/EditorStore agent work retained. [Report](../reports/M04_NAVIGATION.md).

# M04 Stage B Android test candidate map

`global_span_catalog.hpp` reverse ordered cursor; `span_jni.cpp::selectErase`, `viewport_batch.hpp::EraserSweep`, `PagedDocument::removalSelectionCredit` bounded exposed selection; `pending_ink.hpp` dense suffix proof; `native_bridge.cpp::OrderedFrame` bounded ID filter, `deferDenseSuffix`, `stagePagedLive`, `stagePagedFinished` unified vertex credit; `live_prefix.hpp` range visits; `viewport_exchange.hpp` stable dense proof; `EditorStore` dense debounce/suffix persistence; `ViewportCoordinator` float mapping dedup; `MainActivity`/`FingerNavigation` settled navigation and OS memory dump. `StageBDeviceFixtureTest` fresh isolated opt-in seeder. [Report](../reports/M04_PACKAGE1_STAGE_B_ANDROID_CANDIDATE.md).

# M04 Package 1 — Stage B ordered integration code map

`native_bridge.cpp::OrderedFrame`: exact MAX FBO or fallback default framebuffer strip rasterization with private saved/coverage strip textures; terminal frame only; 32 MiB shared charge. `renderPagedFrame`: production opt-in range consumption, active/candidate ownership, exact-camera reuse, pending append, legal held/loading for nonappend edits. `viewport_exchange.hpp`: dense proof/conditional retirement/vector reuse; `viewport_gpu.hpp`: stale ordered failure classification. `ViewportCoordinator`: automatic capacity fallback and release-credit scheduling; `EditorStore`: explicit retry after frame failure; `MainActivity`: ordered counters. Host diagnostics `ordered-production`, `ordered-mixed-overflow`, `ordered-budget`, `EditorStoreHostTest dense`, dense proof race tests. [Review](../reports/M04_PACKAGE1_STAGE_B_INTEGRATION_REVIEW.md).

# M04 Package 1 — Stage B ordered rendering code map

`global_span_catalog.hpp::OrderedCursor/nextOrdered` generation-pinned exact paint-order continuation; bounded rank-leaf blocks and heap. `span_jni.cpp`, `SpanPort`, `DocumentDatabase.SpanReview::stageOrderedSlice`: per-range transaction/native wire lease; synchronous visitor diagnostic only. `viewport_batch.hpp::OrderedBoundary`, `ViewportExchange::stageOrdered/commitOrdered`, `ViewportGpu::advance` ordered callback: split-stroke proof, one claim, terminal-only commit and bounded VBO. `native_bridge.cpp` `IP_ORDERED_FRAME_TEST` private FBO and GL review hooks; **not production frame loop**. `diagnostics/m04_stage_b_host_test.java` ordered/ordered-exchange/ordered-split (strict fallback gate fails), catalog and coordinator diagnostics. [Review](../reports/M04_PACKAGE1_STAGE_B_ORDERED_REVIEW.md).

# M04 Package 1 — Stage B hardening code map

`tablet/viewport_batch.hpp`: actual vertex-derived packet/group maximum, compact 48-byte draw descriptors, two-pass immutable wire decode, full identity/ordinal verification, separate eraser limits. `tablet/span_jni.cpp`: adaptive bounded query scratch, single native `StagedWire` lease and prepare/finish/discard JNI; `storage/DocumentDatabase.java::SpanReview`: pinned read transaction followed by native publication; `SpanSource`: 128-record linked walk and indexed point reads with reciprocal links and exact short-chunk validation; `SpanPort`: aligned credit/wire contracts. `diagnostics/m04_stage_b_host_test.java`: full byte-boundary two-region scene replacement and 30K mixed scale; SQLite host fixtures include transaction-end supersession/rollback and point/read-ahead corruption. [Review](../reports/M04_PACKAGE1_STAGE_B_HARDENING_REVIEW.md).

# M04 Package 1 — Stage B reiteration code map

`DocumentDatabase.SpanSource`: bounded linked SQL read-ahead, short chunk inline verification and counters. `global_span_catalog.hpp::open`: adaptive charged audit window. `v1_span_vertices.hpp`, `span_jni.cpp`: fixed request-owned exact short-record packet route and quota telemetry; long records retain direct sidecar seek. `viewport_batch.hpp::ViewportAllocator`, `viewport_gpu.hpp`, `NativeBridge.pagedMetrics`: shared vector capacity accounting through retirement/context loss. `diagnostics/m04_stage_b_host_test.java`: cold/warm sparse scale, 10K mixed and 1M near-quota replacement. [Review](../reports/M04_PACKAGE1_STAGE_B_REITERATION_REVIEW.md).

# M04 Package 1 — Stage B hardening

`tablet/viewport_exchange.hpp` and `ViewportGpu`: authorized exact/padded query proof, 1/8 refresh guard, matching framebuffer dimensions, supersession/context invalidation and charged active/staged VBOs. `DocumentDatabase.SpanReview`, `SpanPort`, `ViewportCoordinator`, `EditorStore`: 25% optional prefetch, bounded plan credit and exact fallback, typed refusal, current/held status. `native_bridge.cpp`, `PagedSession`, `MainActivity.dump`: pre-activation logical reserve, combined requested GPU bytes, base vs total frame-upload telemetry, visible live/overlay priority, explicit live upload failure. `native_page_backing.hpp`, `span_jni.cpp`, `span_cache.hpp`: validated-source-only derived repair/replacement, bounded journal and fixed ephemeral cache directory. `diagnostics/m04_stage_b_host_test.java` and `run_m04_stage_a_host.sh`: actual Java/SQLite/JNI/GLES scale, dense, mixed and recovery fixtures. [Review](../reports/M04_PACKAGE1_STAGE_B_REVIEW.md).

# M04 Package 1 — Stage A code map

`tablet/paged_live_port.hpp`, `pending_ink.hpp`, `native_bridge.cpp`: native live reservation/seal and pending overlay, coverage-aware current/held frame, render-proof retirement. `storage/PagedSession.java`, `DocumentDatabase.PagedEditor`, `EditorStore`, `ViewportCoordinator`, `MainActivity` and `app/build.gradle`: opt-in actual app activation/commands/save/frame scheduling. `diagnostics/run_m04_stage_a_host.sh`: real native/SQLite/GLES, real EditorStore + host scheduler; no Android runtime claim. [Review](../reports/M04_PACKAGE1_STAGE_A_REVIEW.md).

## M04 Package 1 coverage and eraser review — NOT ACCEPTED

`tablet/viewport_exchange.hpp`, `viewport_gpu.hpp`, `span_jni.cpp`, `storage/SpanPort.java`, `DocumentDatabase.SpanReview`, `ViewportCoordinator`: exact query provenance, contained-camera-only complete draw, explicit coverage refusal. `span_jni.cpp::EraserSweep` / `PagedPort.erase` / `DocumentDatabase.PagedEditor.erase`: pinned, storage-backed v1 topmost sweep selection and atomic paged removal; no resident mesh requirement. `diagnostics/m04_paged_eraser_jni.cpp`: independent whole-record replay reference. Production EditorStore/GL/pen still not cut over. [Review and remaining gates](../reports/M04_PACKAGE1_COVERAGE_ERASER_REVIEW.md).

## M04 Package 1 local canonical edit streaming — REVIEW ONLY / OPEN

Host bounded complete viewport continuation and local canonical Writer-to-derived index publication pass exact references, rollback, randomized edits and overflow recovery; actual EditorStore editable model/GL publication remains resident and unconnected. Android build/instrumentation unrun. No install/merge.  [Scope, results and remaining gates](../reports/M04_PACKAGE1_EDIT_STREAMING_REVIEW.md).

## M04 Package 1 complete viewport continuation (review only)

`tablet/span_jni.cpp`, `global_span_catalog.hpp`, `viewport_batch.hpp`, `storage/SpanPort.java` and `DocumentDatabase.SpanReview`: bounded cursor continuation, single pinned snapshot/record lease, complete v2 decode and same-stroke grouping. `diagnostics/run_m04_span_jni.sh` includes strict JNI and optional ASan/UBSan. No EditorStore/production GL integration. [Review and remaining gates](../reports/M04_PACKAGE1_CONTINUATION_REVIEW.md).

## M04 Package 1 streaming bridge review (not accepted)

- `tablet/spatial_pages.hpp`, `packed_runs.hpp`, `global_span_catalog.hpp`: lossless adaptive compressed global span pages, external packing, durable audits and optional source proof.
- `tablet/span_jni.cpp`, `storage/SpanPort.java`, `storage/DocumentDatabase.java`: worker-confined revision-pinned review-only source and packet port over existing canonical tables. Not used by `EditorStore`.
- `tablet/viewport_batch.hpp`, `native_bridge.cpp` host review helper: bounded all-or-nothing packet decoding, exact v1 per-stroke coverage, no resident mesh dependency in host receiver.
- `diagnostics/run_m04_span_jni.sh`, `run_m04_streaming_pixels.sh`, `SpanReviewTest.java`: host JNI and GLES oracle, unrun Android instrumentation. See [review](../reports/M04_PACKAGE1_STREAMING_REVIEW.md).

## M04 capacity review (not enabled in app)

`tablet/packed_runs.hpp`: bounded external merge in transactional pages. `tablet/spatial_pages.hpp` compact LE global page layout; `counted_order.hpp` compact streaming order + bounded link audit; `global_span_catalog.hpp` STR stripe packing + fixed-window coverage audit; `generation_wire.hpp` v3 derived manifest. `tablet/native_page_backing.hpp` private experimental POSIX derived rollback backing, not authoritative SQLite. `diagnostics/run_m04_native_page_backing.sh` and expanded global suite exercise sparse 1M, dense rejection, shuffled order and corruption. [Evidence and blockers](../reports/M04_PACKAGE1_CAPACITY.md).

## M04 recovery-only native ports

`tablet/v1_span_vertices.hpp` exact v1 nonresident descriptors; `tablet/global_span_catalog.hpp` packed group index, local staged edits and paired order; `tablet/generation_wire.hpp` derived manifest; `tablet/spatial_pages.hpp` optional `PageBacking`; `diagnostics/m04_sqlite_page_backing.hpp` host-only reference backend. `diagnostics/run_m04_verified_source.sh`, `run_m04_durable_generation.sh`, `run_m04_global_span_catalog.sh`, `run_m04_host_pixels.sh` host verification. These are not the production Android storage/renderer connection. [Scope](../reports/M04_PACKAGE1_RECOVERY.md).

## M04 direct span cache and local compaction candidate

`document/source_digest.hpp`: fixed-state source/mesh identity. `tablet/span_store.hpp`: explicit checked span packets and ordinal/spatial page reads; `tablet/span_cache.hpp`: bounded dirty/durable disposable cache, promotion after acknowledgement. `native_bridge.cpp::FramePlanner::refineSpans`: worker demand and compatible exact vertex ranges. `tablet/spatial_pages.hpp`: local overlay compaction and bounded write-back. `MainActivity.dump`: span and compaction telemetry. `diagnostics/run_m04_span_store.sh`, `run_m04_spatial.sh stress`, `egl_ink_test.cpp`: disk/fault/visibility/refined RGBA oracles. [Report and limitations](../reports/M04_SPAN_STREAMING.md).

## M04 canonical span streaming — first slice

`stroke/spline.*`: rolling exact v1 spline. `document/canonical_stream.hpp`: fixed-state replay; `document/canonical_range.hpp`: bounded CPS1 interval packets and conservative v1 bounds. `native_bridge.cpp::reconstructV1`: production mesh reconstruction. `storage/DocumentDatabase.java`: shared record validation and targeted durable read; `storage/StorePort.java` / `tablet/store_jni.cpp`: bounded native lease. `MainActivity.dump`: canonical telemetry. `diagnostics/run_m04_canonical_stream.sh stress` and `storage/CanonicalRangeTest.java`: host and Android verification. [Report](../reports/M04_CANONICAL_STREAM.md). Range reader not yet connected to viewport planner.

## M04 production spatial access (first slice)

`tablet/spatial_pages.hpp`: checked ephemeral packed pages, bounded page/rank caches, edit BVH, sparse ordered query and charges. `tablet/counted_order.hpp`: counted sequence, ID locator, split/borrow/merge/reclaim, prefix rank. `tablet/spatial_delta.hpp`: validates bounded arbitrary membership splices before mutations; rebuild on unsupported survivor reorder, overlay capacity or incompatible base. `native_bridge.cpp` FramePlanner: paired roots per resident scene, compatible candidate envelope and exact fallback, telemetry. `MainActivity.dump`: spatial counters/histogram. `diagnostics/run_m04_spatial.sh stress` and `egl_ink_test.cpp`: ordered oracle, faults and seam/pixel tests. [Scope and constraints](../reports/M04_SPATIAL_ACCESS.md).

# Source map — accepted Java/JNI/C++ GLES2 diagnostic

|Subsystem|Start here|Verification|
|---|---|---|
|Android shell, lifecycle, input routing|`app/src/main/AndroidManifest.xml`; `app/src/main/java/com/infinipaint/demo/MainActivity.java`; `NativeBridge.java` in the same package|M01 tablet checklist in [report](../reports/LATEST.md)|
|Camera and pointer-ID navigation|`demo/CanvasCamera.java`, `demo/FingerNavigation.java` under `app/src/main/java/com/infinipaint/`|Matching JVM suites under `app/src/test/java/com/infinipaint/demo/`|
|Input timestamps, filter, spline|`MainActivity.sendStylusSample`, `demo/InputAuditRecorder.java`; `app/src/main/cpp/input/{input_processor,one_euro_filter}.cpp`, `stroke/spline.cpp`|`diagnostics/replay.cpp`, two synthetic CSVs and [diagnostic recipes](../diagnostics/README.md)|
|Viewport, GL ownership, live/completed meshes and culling|`app/src/main/cpp/native_bridge.cpp`: `contextCreated`, `resizeViewport`, `render`; toolchain declarations in `app/build.gradle`, `app/src/main/cpp/CMakeLists.txt`|`diagnostics/renderer_smoke.cpp` (mock calls, not pixels); physical tablet for driver/context acceptance|
|Frame requests and callback accounting|`demo/FrameTelemetry.java`, `MainActivity.dump`|`FrameTelemetryTest.java`, [frame-capture commands](M01_FRAME_CAPTURE.md)|
|Build/CI and engineering workflow|Gradle wrapper, `.github/workflows/android.yml`, `scripts/engineering.ps1`, `opencode.json`, `.opencode/agents/`|[Workflow commands and activation](W01_WORKFLOW.md)|

The M02 baseline had no durable document store. M03 adds the store below; a production spatial index remains M04 work.

M02: `native_bridge.cpp` owns sample preflight, capture-zoom tessellation, tapered capsule shaders and completed geometry publication. `stroke/spline.{cpp,hpp}` holds the ordered attribute history, cached Hermite coefficients and interpolation-error bound. `FrameTelemetry` exposes recent timing distributions only on dump. Start validation at `diagnostics/run_m02.sh` (input/faults/scaling, mock bridge and real Mesa pbuffer); see [tablet gate](M02_TABLET.md).

Hardening: `coverageLayer` gathers one representation, accumulates into scissored window alpha and resolves in temporal order; `cacheFinished` conditionally adopts successful live VBO prefixes. `SplineFitter::coefficients` is shared by batch fitting and the fixed four-knot append workspace. `diagnostics/tessellation_probe.hpp` reports cap hits and interpolation error.
M03 (in progress): `app/src/main/cpp/document/` contains linked order/ID ownership,
reversible edit groups, save delta queue and v1 header/sample codec. `native_bridge.cpp`
contains `appendV1`, `finishV1` and `reconstructV1` (no GL calls in reconstruction).
`storage/DocumentDatabase.java` under the Java package is the worker-confined SQLite
adapter. Host core oracle: `diagnostics/run_m03.sh`; matched reconstruction pixels:
`diagnostics/run_m02.sh pixels`. Android storage fixtures are under `app/src/androidTest/`.

`tablet/{session.hpp,store_jni.cpp}` and `storage/{EditorStore,StorePort}.java` implement the staged switch and bounded worker/codec port. `document/{eraser,working_set}.hpp` implement swept ink coverage and aggregate admission. See the [v1 contract](M03_CONTRACT.md), [isolated tablet procedure](M03_TABLET.md), `diagnostics/run_m03_latency.sh` and `diagnostics/compare_m03.sh`. Only `src/m03Verify` has the test-process recovery service.

M04.3-C functionally verified: `demo/InkPipeline.java` and `InkLane.java` own ordered multi-gesture admission and explicit blocked-head resolution; `tablet/frame_scheduler.hpp` owns bounded transfer and latest plan primitives; `native_bridge.cpp` owns resident planner, stamped visibility and CPU retirement. See [report](../reports/M04_3_EXECUTION_SCHEDULING.md).

M04.3-B candidate: `tablet/live_prefix.hpp` owns append-only published page handles and immutable directories; `native_bridge.cpp` owns the publication port, live mirror/tail and GL latch. `diagnostics/run_renderer_smoke.sh` runs mock bridge, owner-credit, parked-lock and live-prefix tests; real EGL regression includes paged context rebuild. See [report](../reports/M04_3_RENDER_PUBLICATION.md).

## Package 1 review-only paged publication
- `tablet/viewport_exchange.hpp`, `tablet/viewport_gpu.hpp`: stamped candidate mailbox and staged complete GPU scene.
- `storage/ViewportCoordinator.java`: worker and wake coalescing.
- `document/paged_document.*`, `document/change_wire.hpp`, `storage/PagedPort.java`, `storage/CanonicalSave.java`, `DocumentDatabase.PagedEditor`: bounded canonical edit owner and shared save wire. Not selected by `EditorStore`.
