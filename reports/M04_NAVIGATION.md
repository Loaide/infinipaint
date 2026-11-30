# M04 Package 1 — navigation correction

Branch: `task/m04-package1-navigation`. Exact pre-edit source:
`3f2fbb11a19d1242a1127d971dc694f51d77fcf6`, parent
`f7cb48015e21f3e85d7ddb6dc1e82d8fab6b2991`. The baseline commit contains
the 119 source/evidence paths in the Stage B and Android crash-correction manifests. Their
combined LF-normalized after-hashes matched the isolated worktree except for
the authorized `.stageb.m03verify` suffix and matching seed guard, both
preserved. APKs, seeded application data, the detached test worktree and the
original feature branch are not part of this change.

**Failure evidence.** The owner observed unusable tablet navigation after the
Android crash correction. Historical diagnostic deltas over ~132 s: 1,053 camera
requests, six ordered completions, 3,156 loading and 693 held callbacks, six
ordered aborts, 2.25 ms median native render, 80.86 ms p95 callback wait
(previously 0.47 ms), no upload violations or failed rendering operations.
These are owner-supplied observations, not independently inspected raw
captures, presentation FPS, or evidence about this candidate.

**Source finding.** In `viewport_batch.hpp`, six 36-byte vertices per chord
allowed 38,836 one-chord strokes in an 8 MiB base. The fixture has 40,000
such dense strokes plus 32 sparse ones. The original margin query was limited
to 1,024 groups. When both complete queries refused, `ViewportCoordinator`
switched to ordered ranges. The resulting completed framebuffer is valid
only at its exact camera. Coalescing camera requests alone cannot turn it
into navigable vector geometry.

**Verification contract.** See [separate warm, cold and physical presentation
gates](../docs/M04_NAVIGATION_ACCEPTANCE.md). Inspect `native_bridge.cpp`,
`tablet/{span_jni,viewport_batch,viewport_exchange,viewport_gpu,v1_span_vertices}`,
the Java storage coordinator/EditorStore and the production-path JNI/EGL
fixtures. No canonical schema, backend, zoom domain, stroke filter, spline,
resource ceiling or owner gate change. Existing v1 precision limits continue
to apply. No substitution of raster content during navigation.

## Integrated host correction (2026-11-29)

**Provenance:** original GitHub feature checkpoint verified as
`f7cb48015e21f3e85d7ddb6dc1e82d8fab6b2991`; owner local baseline as above.
Reconstructed from the owner's host-baseline archive and navigation overlay.
The supplied patch identifies 19 modified tracked files; the overlay also
contains the five new untracked files. No new Git commit or Android APK was
created here. The correction package targets the exact uploaded interrupted
worktree, **not** the clean local baseline or original feature branch.

Input SHA-256:
- host baseline: `9b7e7d9a040b4e8010a05e60e9500fb843ea0aba171a56fb5b2223b67739c3c3`
- navigation overlay: `66033ca2a3d46fc8ccd7225e5f8baa91d5c6d9843710a445a4f2f0010f8acfce`
- interrupted tracked patch: `5798107aa550a3550ce126202e6f9ee714b5f8472ffc37d30d0e2f5190e87b6d`

### Root cause and implementation

The interrupted worker's indexed quad path addressed the 8 MiB base capacity
refusal, but its interpolated brush color/direct alpha arithmetic failed
exact v1 output: 1,068 RGBA channel values differed, maximum 4/255, on the
40,032-record production-path fixture. An additional texture-lookup approach
was investigated and rejected because the fallback coverage mode still differed.
No reference tolerances were changed.

- `v1_span_vertices.hpp`: 32-byte geometry-only corner, four indexed corners
  per eligible single-chord stroke (128 B instead of 216 B expanded or the
  interrupted 192 B). Integer corner and palette slot preserve the input
  descriptor; original length, direction and pressure radii retained. Shared
  indices cover up to 4,096 chords; last/short batches charge actual indices.
- `viewport_batch.hpp`: build immutable contiguous paint runs during verified
  decode; at most 64 exact RGBA brushes and 4,096 chords per run. Deduplicate
  only within a run and never reorder. Reserve and charge palette storage via
  the existing 16 MiB viewport allocator, retire with the batch.
- `viewport_gpu.hpp`: publish and retire paint metadata together with its
  geometry and coverage proof. No geometry or palette-run reconstruction on
  a covered warm frame.
- `native_bridge.cpp`: palette slot passed to fragment shader, not interpolated
  brush RGBA; select exact uniform color, preserve v1 analytic/threshold
  coverage inputs and blend in original paint order. Use a compatible RGBA8,
  non-multisampled default framebuffer and supported shader; otherwise use
  the existing exact per-stroke reference rendering path with indexed geometry.
  The fallback is not a navigation-speed pass. Split deleted-stroke holes
  without changing palette slot identity or paint order. Original expanded
  reference shader and canonical storage are retained.

For the 40,000 resident dense strokes, requested compact VBO size is
5,169,152 B including 49,152 B shared indices, versus 7,729,152 B for the
interrupted compact representation. The prior expanded 8,640,000 B exceeds
8 MiB. Per-complete batch geometry limit 8 MiB, compact packet limit 40,960,
shared base VBO and native viewport limits 16 MiB each, 1 MiB per-frame vertex
upload limit and logical 100 MiB native reserve are unchanged. Palette uniforms
are submitted each draw; zero vertex uploads does **not** mean zero GPU traffic.
The distinct-color dense fixture needs 625 draws instead of the failed
interpolated-color path's 10. Identical-color runs can batch up to 4,096.
This is an explicit fidelity/performance trade-off, not a relaxed FPS gate.

### Executed checks

See `M04_NAVIGATION_HOST_RESULTS.txt` for actual command logs and exit codes.
Host: Linux, GCC/C++20, JDK 21 with Java 17 compilation, real SQLite and GLES2
Mesa 25.0.7 llvmpipe (software rendering), strict VBO guard, JNI checks.
Both coverage modes actually selected. The Mesa extension override may print
that it cannot disable the extension; the test explicitly verifies the
application's selected coverage path (`max_blend=0` or `1`).

- Full production Java/SQLite/JNI/EGL navigation fixture: 18 variable-pressure,
  looped 80-sample strokes and 40,032 records (40,000 dense + 32 sparse).
  Each scene/coverage mode passes 120 consecutive covered current renders,
  exact same-camera RGBA at cold and three moving-camera samples, no base
  buffer allocations/uploads, canonical reads/packet rebuilds, ordered
  completions/aborts or upload violations during warm movement.
- Independent EGL: 4,103 overlapping varied-color/alpha one-chord strokes
  across index boundaries, including tapered segments; dense 40,000 path
  120 warm draws, exact reference pixels; malformed multichord packet refused
  without replacing prior publication. Existing reconstruction, span, order,
  compaction, lifecycle and reference tests pass in both coverage modes.
- Integrated suite in both modes: pen -> paged owner -> SQLite -> GL, pending
  append, pin/read, eraser, undo/redo/Clear, 32-slot admission, failed switch,
  context recreation, reopen, actual EditorStore idle, dense overflow and
  return, 40,961-stroke ordered lifecycle, mixed overflow (39,000 dots and
  five curves including two 4,097-sample records), 6,000-sample combined live
  upload, 1,000 mixed records, 2880x1800 shared transient admission/retirement.
- Allocator/exchange: 50,000 containment cases, 500 supersession/cancellation
  barriers, 64 randomized palette cases, exact slots/alpha, monochrome runs,
  64 concurrent allocation races and zero outstanding allocator bytes.

- Additional final-source boundary suite, both coverage modes: 40,960 compact
  and 38,836 expanded strokes per complete view, three exact replacements
  per path; compact VBO 5,292,032 B and overlapping peak 10,584,064 B;
  expanded VBO 8,388,576 B and overlapping peak 16,777,152 B. Automatic
  40,961-group overflow recovery passes. Final-source storage suite also
  passes 64 randomized exact edit comparisons, 10,000 coalesced intents,
  bounded linked/point reads, corruption/refusal/recovery, pinned wire and
  ordered range transactions, and eraser 9,001 candidates / 4,200 removals.

### Remaining device and scalability gates — NOT ACCEPTED

Host rendering is 128x64 readback, not SurfaceFlinger presentation. Dense
cold request-to-readback approximately 3.0–3.3 s; cold opening and arbitrary
cold panning remain a performance risk. Dense readback p50 ~12–16 ms,
observed p95 ~14–23 ms, p99 ~15–28 ms in the final two runs; not a 90 Hz
certification. The 18-stroke pen fixture is an exact regression, not a dense
handwriting benchmark. Mixed overflow passes settled fidelity, not continuous
navigation at arbitrary density. Compact path is currently single-chord
only; true multi-chord curves use the expanded, coverage-reused path. Above
current capacity, exact-camera ordered fallback can still hold/recompose;
no cross-camera raster reprojection. No arbitrary zoom precision or million
visible stroke claim. Requested allocation telemetry is not physical GPU
memory. No Android SDK/NDK, device, build, install, instrumentation or
presentation evidence in this environment. The new opt-in device parity test
is supplied but has not been Android-compiled or run. Real GLES driver blend
arithmetic can differ, even when the host pixels agree. Fail the device gate
on any difference or inability to use the compact fast path; do not loosen
fidelity or substitute held images. Follow the existing acceptance thresholds.

Future certified vector LOD, bounded multi-chord residency and production
Vulkan instancing remain in the already-approved M04 roadmap, and M05
precision hardening is unchanged. Ordered vector descriptors, paint metadata,
coverage proof and admission are compatible with those components; the GLES
palette shader itself is a backend-specific implementation, not a promise of
final Vulkan throughput. No architecture/backend/schema or milestone changes.
No independent external reviewer was available in this turn; tests and
source inspection were performed directly. Package 1 remains open.
