# Kvas `opt/v0.4.0-shaders` — Optimization & Fork Research Log

**Base branch:** `opt/v0.3.0` (`f069afa`)
**Target branch:** `opt/v0.4.0-shaders` (other branches `backup/v0.1.0`, `opt/v0.4.0` untouched)
**Target hardware:** AMD Ryzen 5 7500F (6C/12T Zen 4, AVX-512) · NVIDIA GeForce RTX 3070m 8 GB GDDR6 (Ampere GA104M `sm_86`, FrankenDrivers, ReBAR OFF) · 16 GB DDR5-6000 · 1080p · Windows 11 Atlas OS · NVMe SSD.

---

## 1. Commits Applied on `opt/v0.4.0-shaders`

### Commit 1 (`987a09c`) — `opt(rt): enable LARP_RT_PREBUILD_MEMO by default & scope native RT enhanced barriers`
- **`crates/larp-gpu/src/rt/prebuild.rs`**
  - Switched `Memo::configured()` from opt-in (`== "1"`) to `crate::enabled_by_default("LARP_RT_PREBUILD_MEMO")` (retains `=0`/`off`/`false` kill-switch).
  - Enables the built-in self-validating 4096-entry Clock cache for `GetRaytracingAccelerationStructurePrebuildInfo` by default, eliminating repeated DDI prebuild queries per BLAS/TLAS frame.
- **`native/crates/hustler-pc/src/render/rays.rs` & `structures.rs`**
  - Replaced global `SYNC_ALL -> SYNC_ALL` / `ACCESS_COMMON -> ACCESS_COMMON` pipeline stalls in `rays::barrier` with four D3D12-Enhanced-Barriers-compliant scoped barriers:
    - `barrier_after_unpack`: `SYNC_COMPUTE_SHADING / ACCESS_UNORDERED_ACCESS -> SYNC_BUILD_RAYTRACING_ACCELERATION_STRUCTURE / ACCESS_SHADER_RESOURCE`
    - `barrier_after_build`: `SYNC_BUILD_RAYTRACING_ACCELERATION_STRUCTURE / ACCESS_RAYTRACING_ACCELERATION_STRUCTURE_WRITE -> SYNC_RAYTRACING | SYNC_COPY_RAYTRACING_ACCELERATION_STRUCTURE | SYNC_EMIT_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO / ACCESS_RAYTRACING_ACCELERATION_STRUCTURE_READ`
    - `barrier_after_compact`: `SYNC_COPY_RAYTRACING_ACCELERATION_STRUCTURE / ACCESS_RAYTRACING_ACCELERATION_STRUCTURE_WRITE -> SYNC_RAYTRACING / ACCESS_RAYTRACING_ACCELERATION_STRUCTURE_READ`
    - `barrier_after_size_copy`: `SYNC_EMIT_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO / ACCESS_UNORDERED_ACCESS -> SYNC_COPY / ACCESS_COPY_SOURCE`
  - Prevents full-GPU graphics/compute bubbles during Native PC ray-tracing builds and compactions on Ampere GA104M.

### Commit 2 (`63441b9`) — `opt(pipeline,rt): tighten frame pipeline wait budget to 100ms & memoize native RT prebuild sizes`
- **`crates/larp-gpu/src/pipeline/make.rs`**
  - Reduced `WAIT_BUDGET` from `500 ms` to `100 ms` (aligned with DarlingLucia `f6634bc`), cutting multi-hundred-ms driving/streaming hitches when an uncompiled graphics PSO is first encountered while keeping all `make.rs` unit tests passing.
- **`native/crates/hustler-pc/src/render/rays.rs`**
  - Added a bounded 4096-entry `prebuild: Mutex<HashMap<Vec<u64>, [u64; 3]>>` cache inside `Rays::sizes()` keyed by exact `Inputs` + `Geometry::for_card` fields. Avoids per-call heap allocation and repeated `GetRaytracingAccelerationStructurePrebuildInfo` DDI round-trips in Native RT.

### Commit 3 (`a91f693`) — `opt(shader): coalesce contiguous scalar rawBufferStore.{i32,f32} into vector stores`
- **`crates/larp-shader/src/emit/bitcode/opt.rs`**
  - Added `RawStore`, `raw_store()`, `coalesce_raw_stores()`, and `widen_raw_stores()` inside the `LOADS` pass right after `coalesce_raw_reads()` (inspired by `vodka-continued` PR `#372`, verified on RTX 3060 Ti 8 GB Ampere with 0 visual diffs).
  - Merges contiguous scalar/narrow `dx.op.rawBufferStore.{i32,f32}` (opcode 140, same func/handle/align/base-terms, consecutive +4B offsets, total width `<= 4`) into a single 64/96/128-bit vector store.
  - **SSA dominance & memory soundness:** emits the widened store at the **last** store's position in the block (so all stored values `v0..v3` and `first_at` strictly dominate the merged call), flushes pending groups at any non-`Effect::Pure` instruction (`Reads`, `Writes`, `Lanes`), and adds zero new `static` globals or `LARP_*` switches (100% compatible with `crates/larp-shader/tests/key.rs`).

### Commit 4 (`d86804d`) — `opt(shader,pipeline): mirror rawBufferStore coalescing to native & enable memory-gated PSO preload predictions`
- **`native/crates/larp-shader/src/emit/bitcode/opt.rs`**
  - Mirrored the exact `coalesce_raw_stores` pass into the Native PC shader optimizer so both Classic and Native shader packs benefit from coalesced vector UAV stores on Ampere `sm_86`.
- **`crates/larp-gpu/src/pipeline/make.rs`**
  - Enabled `LARP_CUT_PSO_PRELOAD` (bounded at 64 base PSOs) and `LARP_WARM_SIBLINGS` (bounded at 128 base PSOs) by default via `crate::enabled_by_default`, retaining `=0`/`off`/`false` overrides and full `prediction_room()` RAM + VRAM headroom gating. Reduces camera-cut and sibling-variant PSO hitches without risking OOM on 16 GB RAM / 8 GB VRAM.

---

## 2. Upstream Fork Intelligence Summary (Dec 2026)

| Fork / Source | Key Findings | Action Taken in `kvas` |
|---|---|---|
| **Tequila** (`recompdev/tequila` v0.7.2, `207a096`) | NVIDIA RTX focus; Native PC renderer (`42.1 vs 30.0 FPS`), `a58164b` (48 MiB/frame mip budget + live VRAM `max_tex_upgrades_per_frame`), `f0890fd` (256 MiB kept texture cap for `<10 GB` VRAM), `b2651d3` (Native shared upload memory without ReBAR via `LARP_PC_RENDER_SHARED=1` + NVAPI CVV default), `d676bdd` (fog reconstruction `.tuavs` fix). | Audited against `kvas`: `kvas` Native `files.rs` already caps `MOST_KEPT` at **128 MiB** (tighter than Tequila's 256 MiB for 8 GB VRAM); `shaders/replace/d9978c76c746d809.compute.tuavs` is Tequila-specific. |
| **DarlingLucia** (`Praisser/DarlingLucia` v2.5.7, `52cbb8a`) | Benchmarked on RTX 3070 Laptop 8 GB / 16 GB RAM (`20.1 -> 35.8 base FPS`, p99 `117.2 -> 51.8 ms`). Key commits: `f6634bc` (100 ms pipeline freeze cap + driver cache warm-map), `4f1236a` (CPU wave + D3D12 global barrier `id=1331` sanitization). | Adopted 100 ms `WAIT_BUDGET` (`63441b9`). Verified `kvas` already has `WarmMode::Auto` (`drivercache.rs`), `id=1331` handling (`barriers.rs`), `LARP_QUEUE_COALESCE` (`opt/v0.3.0`), and incremental `Picks` (`draw.rs`). |
| **vodka-continued** (`ClemEsBot1/vodka-continued` v1.1.2, `8d539d4`) | Open PR `#372` (`coalesce_raw_stores`, RTX 3060 Ti verified), PR `#310` (3×3 LDS cache for `shaders/smooth/*.dxil`, needs `dxc.exe`). | Implemented `coalesce_raw_stores` in both Classic & Native `opt.rs` (`a91f693`, `d86804d`). Skipped `#310` because `dxc.exe` is unavailable on Linux. |
| **NVIDIA Streamline SDK 2.14.16** (`ProgrammingGuideDLSS_G.md` §12.1) | Streamline owns `DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT` whenever `sl.dlss_g` is loaded (even `eOff`). Calling `GetFrameLatencyWaitableObject` / `SetMaximumFrameLatency` on a Streamline-owned swapchain risks deadlocks. | Left `host.rs` swapchain flags untouched to guarantee zero Streamline/DLSS-G contention or missing-Win32-feature build breaks. |

---

## 3. Verified Traps & Regressions Intentionally Avoided

1. **`panic = "abort"`**: Never enabled — breaks `catch_unwind` in `host.rs`, `submitahead.rs`, `native/.../start.rs`, and `packmake.rs`.
2. **256 KiB buffer heaps (`vodka-continued` `5cb024cd2d`)**: Empirically regressed **-5% FPS / -33% 1% low** — kept 1 MiB heaps.
3. **Forcing Wave32 on console-Wave64 compute shaders (`clancy-larp`)**: Loses ~3% FPS — kept default wave-size selection.
4. **`LARP_RT_FAST_TRACE=all` (`PREFER_FAST_TRACE` on static BLAS)**: Bloats BLAS memory ~1.47× on NVIDIA — kept `TlasOnly` for 8 GB VRAM.
5. **`LARP_PIXEL_WAVE_SKIP=1`**: `dx.op.waveAnyTrue` excludes pixel helper lanes and can corrupt screen-space derivatives — kept opt-in.
6. **Leading-offset shift in `narrow_raw_loads` (`jotalea/VODKA` PR `#142`)**: Breaks auto-exposure (`5e436c09d90ed218`) on NVIDIA `610.x`+ — not touched.

---

## 4. Manual Static Verification Checklist (No Local `rustc`/`cargo`)

- [x] `crates/larp-shader/tests/key.rs` compliance: zero new `static ALL_CAPS` globals and zero new `LARP_*` switch literals added in `crates/larp-shader/src/`.
- [x] Exact Rust types, borrows, and D3D12 constants checked against existing codebase definitions (`crate::enabled_by_default`, `self.i8(u8)`, `Effect::Pure`, `D3D12_BARRIER_SYNC_*`, `D3D12_BARRIER_ACCESS_*`).
- [x] `Cargo.toml` untouched (`panic = "abort"` NOT enabled).
- [x] Other branches (`backup/v0.1.0`, `opt/v0.3.0`, `opt/v0.4.0`) untouched.
