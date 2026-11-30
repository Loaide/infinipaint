# Decision register — M00 reconciliation, no new approvals

The [full historical ADRs](../references/legacy-documentation/docs/DECISIONS.md) are preserved verbatim in the extracted v0.1.0 documentation, verified byte-for-byte against its ZIP. That file controls the wording, rationale and revisit conditions. This index does not supersede it.

|Historical standing|Decisions|What M00 found|
|---|---|---|
|Approved|001 independent Android; 002 Kotlin/native Android; 005 stylus first|Independent implementation required; Java diagnostic is not approval to replace Kotlin. Live stylus/finger arbitration needs device tests.|
|Approved|003 canonical vector document; 012 defer specialized allocators/storage|Retained traces and display meshes exist, but no editable durable document. No schema selected.|
|Approved principles|004 CPU doubles / camera-relative floats; 008 spatial references separate from temporal order|Float-world GLES2 and a linear traversal are prototype limitations, not exceptions for production.|
|Provisional|006 GLES3 first renderer experiment|GLES2 mock coverage does not validate GLES3 or select a shipping backend. Revisit with driver data and identical workloads.|
|Approved|007 Tab S10 FE+ reference; 009 no fixed 10⁸× gate; 010 physical RAM only|Device configuration and usable precision/memory range still require measurement.|
|Approved|011 Git and documentation as source of truth|Local snapshot is identifiable by reference bytes but has no Git identity.|

Pre-M01 update: repository identity is verified and M00.5 compilation repair accepted (see [handoff](SESSION_HANDOFF.md)). Acceptance of the diagnostic baseline does not select a production architecture. Kotlin shell transition and JNI boundaries remain pending; later decisions require evidence before selecting a renderer, coordinate hierarchy, persistence format, UI framework, cache budgets or LOD tolerances. [Proposal](ARCHITECTURE_PROPOSAL.md); [evidence](M00_AUDIT.md).
## Approved M03 decision

[ADR-013: document edits and durable revisions](M03_PROPOSAL.md). Owner approved proposal `1b71523179ce6c66b619f07dae1ea80e5755955e` with binding additions recorded there. Android platform SQLite; implementation and device acceptance are separate gates.

## Approved M04 graphics backend — reference tablet

The owner selects native Vulkan with compact instancing on SM-X626B, superseding ADR-006's provisional experiment there. M04.3 production execution work is authorized. Keep GLES2/v1 as the correctness reference, v1 storage and ADR-013 unchanged. Selection does not approve a fidelity waiver, a production cutover, other devices or a production index. See the [selection evidence and limits](../reports/M04_BACKEND_GATE.md).

## Approved M04 production ink display policy — 2026-11-28

Owner explicitly approved spline reconstruction (including the canonical One-Euro filtering stage) as the production rendering mode. Raw, One-Euro-only and comparison display modes remain development diagnostics; retain the resident v1 renderer as an independent correctness reference. Do not silently substitute spline for another diagnostic mode. This resolves the Stage A mode-selection review, not Android acceptance, certification of LOD, or approval to ship the paged build before Stage C. The opt-in `-PipPagedStageA=true` build flag remains in force until actual acceptance. No canonical recipe, brush parameter or SQLite schema changes. Subsequent native Vulkan selection remains unchanged.

## Stage B ordered composition experiment — not approved for production

Bounded ordered paint-order ranges with terminal-only private transient FBO presentation are being evaluated under existing M04 proposal. No new approval or change to canonical/spline policy, limits, or native Vulkan selection. Strict extension-free default-FBO reference differs on a curved test; retain exact oracle, keep experimental compositor behind host diagnostic flag, no production switch until parity/lifecycle/resource gates pass. See [review](../reports/M04_PACKAGE1_STAGE_B_ORDERED_REVIEW.md).

## Stage B ordered integration review update (experimental, not accepted)

Supersedes the preceding diagnostic-only restriction *for the opt-in candidate*, not the default build or owner acceptance. Strict host fallback discrepancy resolved using original default framebuffer rasterization in bounded strips with private save/restore and terminal-only exact-camera attachment presentation. No raster reprojection, geometry simplification, changed fidelity tolerances or canonical format. Charge both attachments to the existing 32 MiB coverage lane within unchanged WorkingSet 3R ceiling; when overlap cannot fit, retire only for current ticket and display legal held vector frame or explicit loading. Exact-camera completed attachment is temporary composition output, not navigation cache. Full-size overlap, latency and dense editing limitations in [review](../reports/M04_PACKAGE1_STAGE_B_INTEGRATION_REVIEW.md). Owner-approved production One-Euro + spline and future Vulkan/LOD/residency gates remain unchanged. New implementation choices require review before default cutover.

## M04 foundation capacity correction — authorized direction, implementation checkpoint

Owner authorized revising earlier resource/implementation constraints while preserving integrity, editable source and quality. Production paged derived backing now uses available-space quota with 256 MiB reserve and checked bitmap address domain, not the historical 64 MiB global quota. Explicit quota tests retained. Durable per-record derived cache is reusable and its budget derives from supported record size; disposable cache eviction does not constrain document count. Canonical schema and full-validation-on-activation contract unchanged. Separate vector source port and 28-byte compatibility instance format added without Vulkan cutover or precision/fidelity waiver. Numerical and GPU budgets remain unverified, and no readiness/closure is claimed. See [correction report](../reports/M04_FOUNDATION_CORRECTION.md).

## M04 consolidated foundation — owner-authorized constraint and activation revision

The owner authorized revising earlier decisions where needed and froze A+B+E+minimal renderer interface. Production paged reopen accepts a matching previously validated derived catalog after linked metadata and structural/checksum audit; raw sample validation is deferred until selected consumption, not certified for offscreen unread data. Strict prepare and strict rebuild retained; canonical schema/transaction/recipe unchanged. This supersedes the preceding full-validation-on-every-activation requirement, not a waiver of source correctness. Derived files now separated by document UUID, 4096 slots/8-way cache within 520,257,536 B per-document budget and free-storage reserve. Ordered streaming uses bounded 4 MiB pages, CPU scene leases have bounded logical snapshot credit (32 MiB current policy) and native incremental curve snapshots share live page accounting. These limits do not cap total canonical document stroke count, but large working sets can still fail admission. See [consolidated report](../reports/M04_FOUNDATION_CONSOLIDATED.md) for exact integrity and resource semantics, limitations and evidence. No production Vulkan switch or device acceptance; future LOD and precision unchanged.


## M04 foundation final — owner-approved separation of foundation and backend

Supersede the complete CPU snapshot credit in the preceding consolidated decision: 32 MiB bounds the evictable CPU vector cache, not the total scene stream. Individual 4 MiB wire pages, independently retained verified backend resources and source-complete sealing preserve bounded foundation work and exact paint order. Adopt vector-only spline capture for the future backend: expanded raw/filtered/spline meshes and point streams remain reference-only; final live curves and canonical pending data are transferred at pen-up. The combined base/live frame lease owns the immutable source-complete resource and validates activation, durable revision, coverage and generation; only explicit actual backend presentation acknowledgement advances the base retirement watermark. Old GLES is not required to consume the new port. Actual device resources/synchronization/presentation are future Vulkan work; LOD and advanced precision stay separate. No new schema, fidelity waiver, physical budget certification or production cutover. See [final handoff](../reports/M04_FOUNDATION_FINAL.md).
