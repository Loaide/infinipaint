# Current M04 — foundation final handoff (host-verified contracts, no production cutover)

Owner requested the three outstanding E/interface fixes on the applied consolidated baseline. Streaming scene cache replaces whole-scene snapshot admission; vector-only capture bypasses legacy live meshes and retains sealed curves; a single combined base/live lease validates source identity, coverage, revision, resource generation and explicit presentation acknowledgement. A/B capacity and integrity improvements preserved. GLES remains a compatibility reference only; no work to migrate it to the new port. The future renderer binds the sink and selects vector-only capture before activation. No Vulkan execution, LOD, precision development or physical acceptance in this correction. [Final handoff](../reports/M04_FOUNDATION_FINAL.md) · [Host evidence](../reports/M04_FOUNDATION_FINAL_HOST_RESULTS.txt). Do not install or rerun the failed GLES tablet workload. No new milestone.

# Current M04 — consolidated A + B + E + minimal renderer boundary (host source candidate)

Frozen scope; no Vulkan execution, adaptive LOD or extreme zoom work. Supersedes earlier foundation checkpoint status below. Adaptive index capacity, metadata-validated deferred-raw activation, per-document persistent cache, paginated ordered vector port, CPU scene reuse/leases and native live-curve snapshots implemented and host-tested. The existing GLES UI renderer is not switched to the new port. End-to-end E/backend integration and physical acceptance remain unverified/incomplete; no closure or production readiness claim. [Consolidated report](../reports/M04_FOUNDATION_CONSOLIDATED.md) · [Host evidence](../reports/M04_FOUNDATION_CONSOLIDATED_HOST_RESULTS.txt). Previous Android renderer failed: no repeat stress test or install/merge.

# M04 foundation correction — review checkpoint, NOT ACCEPTED

Owner authorized revisiting historical constraints. Adaptive persistent index capacity, durable derived cache retention, selected vector packet port, and 28-byte multi-chord conversion are implemented and host tested. This does NOT complete Vulkan readiness. Full cold activation, camera-independent production residency, certified precision/LOD, live geometry and bounded Vulkan execution remain open. Previous tablet candidate failed; do not install, rerun dense tablet tests or merge. [Scope and blockers](../reports/M04_FOUNDATION_CORRECTION.md) · [host evidence](../reports/M04_FOUNDATION_HOST_RESULTS.txt).

# M04 Package 1 — Navigation correction (host-verified candidate, NOT ACCEPTED)

Task branch `task/m04-package1-navigation`, baseline `3f2fbb11a19d1242a1127d971dc694f51d77fcf6`. Apply the guarded correction to the exact owner-exported interrupted worktree, not the clean baseline. Integrated host navigation and exact-pixel tests pass both coverage modes; 120/120 current covered frames for the 40,032-record fixture and looped pen, zero warm base uploads/reads. Compact indexed geometry uses 128 B/chord plus shared indices; bounded immutable paint palettes preserve exact host reference. Varied-color fixture 625 draws/frame; cold load, multi-chord dense motion and actual 90 Hz tablet presentation remain open. [Report](../reports/M04_NAVIGATION.md) · [logs](../reports/M04_NAVIGATION_HOST_RESULTS.txt) · [device gates](M04_NAVIGATION_ACCEPTANCE.md). Android build/parity/presentation not verified; no install or merge, no milestone changes.

# M04 Package 1 — Stage C SC-01 targeted graphics correction (NOT ACCEPTED)

Android build/install and all 16 instrumentation tests passed; seeded 40,032 strokes. Initial dense activation crashed in Samsung GL_DrawArrays, symbolized to OrderedFrame::resolve (original line 1338). SC-01 removes all five client-side fullscreen triangles, uses an immutable complete-attribute VBO per EGL context. Strict host guard negative control rejected old host build; corrected build passed both coverage modes, 8 exact split frames, 40K lifecycle and Stage A regression. Samsung device correction remains unverified. Preserve original APK/symbols and existing fixture; isolated upgrade only. [Incident and retest](M04_STAGE_B_ANDROID_TEST.md#stage-c-incident-sc-01--first-dense-activation-native-crash-2026-11-29). [Host results](../reports/M04_STAGE_C_SC01_HOST_RESULTS.txt).

# M04 Package 1 — Stage B isolated Android test candidate (NOT ACCEPTED)

Reverse ordered eraser traversal and byte-derived selection admission (9001 candidates, 4200 actual removals), stable dense suffix undo, coalesced dense camera intent and shared 1 MiB vertex transfer verified on host. Actual 40K ordered production lifecycle and 6000-sample combined upload both modes passed. [Report](../reports/M04_PACKAGE1_STAGE_B_ANDROID_CANDIDATE.md) · [device test procedure](M04_STAGE_B_ANDROID_TEST.md). Stage B open: arbitrary dense-base editing, seamless dense motion, physical memory/latency remain unresolved. Isolated opt-in compile/test candidate only, no normal app replacement or merge.

# M04 Package 1 — Stage B ordered integration review (NOT ACCEPTED)

Exact fallback reference parity restored with bounded default-framebuffer strips; automatic bounded ordered overflow in opt-in application coordinator/frame loop, exact-camera transient attachment, shared logical 32 MiB lane. Actual 40K dense edit lifecycle, 100K range exchange, mixed over-budget and EditorStore host tests passed both coverage modes. No new ceiling or spline policy change. Dense continuity, nonappend latency, full resource evidence and Android acceptance remain. [Review](../reports/M04_PACKAGE1_STAGE_B_INTEGRATION_REVIEW.md). No install/merge.

# M04 Package 1 — Stage B ordered rendering review (NOT ACCEPTED)

Bounded ordered catalog continuation, per-range SQL transaction/native lease, terminal-only range exchange and real diagnostic GLES2 compositor now process geometry beyond 8 MiB. Strict fallback pixel parity fails for curved translucent strokes even in ordinary whole-stroke FBO rendering; production ordered cutover disabled. [Review and exact gates](../reports/M04_PACKAGE1_STAGE_B_ORDERED_REVIEW.md). Prior Stage A opt-in route, canonical SQLite, resource ceilings and owner-approved spline policy unchanged. Stage B open; no install/merge.

# M04 Package 1 — Stage B hardening review (NOT ACCEPTED)

Native complete viewport capacity is derived from actual 8 MiB vertex bytes (38,836 minimum-size packets), with compact draw descriptors and worker-owned immutable native wire, pinned SQL transaction and post-transaction publication. 128-record linked read-ahead, bounded indexed point reads, and adaptive query scratch. Final host evidence and remaining B1–B5 gates in [review](../reports/M04_PACKAGE1_STAGE_B_HARDENING_REVIEW.md). Actual >8 MiB dense requests remain explicit refusals; no false target coverage, no new ceiling, no Android acceptance. Owner-approved spline policy unchanged; opt-in `-PipPagedStageA=true`. No install/merge.

# M04 Package 1 — Stage B reiteration review

Bounded linked SQLite read-ahead, adaptive index audit, exact short inline reconstruction and shared 16 MiB native viewport capacity ledger. Connected sparse 1M cold 27.016 s/warm 15.313 s; actual 1M derived replacement at exact 64 MiB physical host quota passed. Mixed 10K and dense 4100 exact parity, over-limit refusal remains. Stage B open; [report and remaining gates](../reports/M04_PACKAGE1_STAGE_B_REITERATION_REVIEW.md). Opt-in route, no install/merge.

# M04 Package 1 — Stage B hardening review (2026-11-28)

Connected Stage A spline route hardened with guarded prefetch/exact fallback, coverage reuse, logical shared resource reserve and GPU telemetry, larger bounded short-stroke viewport, and source-verified derived replacement/repair. Owner approved production spline with resident and other modes as development references. Default build unchanged until Stage C. [Stage B evidence and remaining gates](../reports/M04_PACKAGE1_STAGE_B_REVIEW.md). No installation, merge, Android or Package 1 acceptance.

# M04 Package 1 — Stage A cutover candidate (2026-11-28)

Actual app source now has explicit opt-in paged spline activation, native accepted-ink handoff, pending append/deletion overlay, canonical writer, viewport scheduler and GL frame path; combined host tests exercise the connected route. Default resident build unchanged; Android uncompiled, not accepted. Stage B shared resource/dense coverage and failure hardening, Stage C device/independent review remain. [Evidence and scope](../reports/M04_PACKAGE1_STAGE_A_REVIEW.md).

## M04 Package 1 coverage and eraser — REVIEW ONLY / OPEN

Host complete-scene provenance/coverage guards and storage-backed eraser selection integrated with the paged owner and canonical Writer. Actual app still resident. Explicit coverage-aware hold/prefetch policy, accepted pen handoff, pending overlays and actual frame loop remain open. [Evidence and remaining gates](../reports/M04_PACKAGE1_COVERAGE_ERASER_REVIEW.md).

## M04 Package 1 paged owner and publication — REVIEW ONLY / OPEN

Host paged canonical owner and asynchronous complete-scene publication pass focused tests; production pen input/activation and frame loop remain resident. Android acceptance unrun. [Scope, evidence and blockers](../reports/M04_PACKAGE1_PAGED_PUBLICATION_REVIEW.md).

## M04 Package 1 local canonical edit streaming — REVIEW ONLY / OPEN

Host bounded complete viewport continuation and local canonical Writer-to-derived index publication pass exact references, rollback, randomized edits and overflow recovery; actual EditorStore editable model/GL publication remains resident and unconnected. Android build/instrumentation unrun. No install/merge.  [Scope, results and remaining gates](../reports/M04_PACKAGE1_EDIT_STREAMING_REVIEW.md).

## M04 Package 1 complete viewport continuation — NOT ACCEPTED

Host complete-batch continuation passes exact packet, aggregate capacity, late failure and both Mesa coverage paths. Paged editable lifecycle and async production publication still incomplete. Android acceptance pending. [Review and remaining gates](../reports/M04_PACKAGE1_CONTINUATION_REVIEW.md).

## M04 Package 1 streaming bridge review — NOT ACCEPTED

[Latest cumulative review](../reports/M04_PACKAGE1_STREAMING_REVIEW.md), base `f7cb48015e21f3e85d7ddb6dc1e82d8fab6b2991`. Synthetic 1M/two-group capacity now passes; JNI nonresident packet-to-GLES host fixture passes exact same-path pixel comparisons. Actual production app still uses resident activation/editing. Android compile/instrumentation and physical representative capacity unverified. Package 1 remains open.

## M04 Package 1 capacity review — NOT ACCEPTED

[Latest capacity and durable backing review](../reports/M04_PACKAGE1_CAPACITY.md) on `f7cb48015e21f3e85d7ddb6dc1e82d8fab6b2991`. Compact derived pages, external packing, bounded audits and private native rollback backing pass sparse synthetic 1M host fixture. Two-group 1M capacity fails safely. Android worker and resident-only activation/renderer dependencies remain open. Native backing experimental, no new approval, no install/merge.

## M04 Package 1 recovery — NOT ACCEPTED

[Review checkpoint](../reports/M04_PACKAGE1_RECOVERY.md) on recovered `f7cb48015e21f3e85d7ddb6dc1e82d8fab6b2991`. Source-only exact materialization and global span catalog/transactional native pages exercised on host. Existing production resident path remains; Android worker, nonresident renderer, immutable overlay, strict physical budget and 1M capacity not closed. No installation or merge approval.

# M04 — Integrated span access and local compaction candidate

Baseline `9db632b4662da8113273d95eb0abca6d901d9156`. [Scope, limitations and host evidence](../reports/M04_SPAN_STREAMING.md): persistent per-record derived span pages, viewport-driven exact resident vertex-range pruning and bounded coarse-tree compaction. Host candidate, Android pending. Package 1 is not complete: global span roots, persistent paired manifest and nonresident viewport retrieval remain open. No new architecture approval or backend change.

# M04 — Canonical span streaming (first slice, functionally verified)

Counted ordering checkpoint `4b0710b` is owner-accepted. [Canonical replay and targeted range reader](../reports/M04_CANONICAL_STREAM.md) functionally verified; Android and tablet acceptance passed. Production reconstruction is rolling and bounded; full viewport streaming, paired span roots, compaction, LOD and residency remain open. No budget or backend change.

## Current M04 increment — counted paint ordering (functionally verified)

Baseline `bdcc417f5b0d66716986d89833446ea4b9d82a4f`. [Production counted B+ sequence and locator](../reports/M04_COUNTED_ORDER.md) replace absolute rank pages. Valid bounded middle splices no longer force a rebuild; paired spatial overlay compaction, canonical streaming, residency and full engine gates remain open. Final host suites passed; Android build and 10/10 tablet checks passed.

## Current M04 increment — spatial access (functionally verified)

Baseline `107b6fb6c1de2535afe8eebda3d8f5d64a3b73b6` includes functionally verified M04.3-C. [First production spatial access slice](../reports/M04_SPATIAL_ACCESS.md) implements ephemeral packed pages, bounded BVH overlay and sparse paint-rank lookup in the existing planner. Host tests, Android build and 12/12 tablet checks passed. Canonical/mesh streaming, counted sequence tree, certified LOD, residency and Vulkan cutover remain open.

# Current project state — M03 accepted

- M00, M00.5, M01 and M02: accepted.
- M03: formally accepted with documented limitations.
- M04: [direction approved in principle with conditions](M04_PROPOSAL.md); HOST_02 findings accepted; [M04.2 bounded host data feasibility](../reports/M04_2_DATA_ACCESS.md) complete. Production M04.3 work in progress; [renderer isolation candidate](../reports/M04_3_RENDER_PUBLICATION.md) host and tablet functionally verified.
- M05, M06 and M07: upcoming.

M04.3-C [functionally verified scheduling implementation](../reports/M04_3_EXECUTION_SCHEDULING.md): multi-gesture admission, bounded resident planning and CPU retirement. Android build and 11/11 tablet checks passed. Exact resident fallback remains; full M04.3 and scalability gates open.

See [M03 formal acceptance](../reports/M03_ACCEPTED.md).

Backend selection closed by owner: native Vulkan + compact instances for SM-X626B. M04.3 authorized; retain GLES2/v1. Diagnostic capacity, sustained pacing and three same-backend recovery stages passed, not production certification. Landscape fidelity and physical peaks remain open.

---

## Preserved historical record

### Current state — M03 implementation, not accepted

The reviewed parked-GL/scene-switch and canceled-buffer admission defect is corrected at `d543ed4a0ab4dd0e760ae4ebdb5a616043f88a8f`. Host tests cover rollback, retirement, failed upload and context loss; physical memory peaks remain unknown. See the [report](../reports/LATEST.md).

M00.5, M01, W01 and M02 are accepted. Integrated local `main`: `8b5c24dbafbfbb78123c22ab819cd581897a2245`; tested M02 app `44f559b0d38c6ec0b194132df01569c7ee9bafec`, verified ancestor with documentation-only delta. The [accepted report](../reports/M02_ACCEPTED.md) retains physical evidence and limitations (including inconclusive dots and pressure irregularity).

The owner approved [ADR-013 and its binding clarifications](M03_PROPOSAL.md). `feature/m03-document-engine` is at the isolated Android verification gate. The prior pen-up threshold finding remains open; it was not remeasured for the P1 correction. Android storage, process recovery, actual memory and physical acceptance remain unverified. See [handoff](SESSION_HANDOFF.md) and [engineering report](../reports/LATEST.md). No M03 owner acceptance.
