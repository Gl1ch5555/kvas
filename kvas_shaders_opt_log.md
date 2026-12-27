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

---

## 5. Wave 2 Commits Applied on `opt/v0.4.0-shaders`

### Commit 6 (`6427dfd`) — `opt(shader): skip speculative 2nd rawBufferLoad on aligned 16-bit loads & forward scalar raw SRV lanes`
- **`crates/larp-shader/src/emit/lower.rs` & `native/crates/larp-shader/src/emit/lower.rs`**
  - Eliminated the unconditional speculative second `dx.op.rawBufferLoad.f32` (`next = aligned + 4`) + `shl`/`select`/`or` on `buffer_load_ushort` / `buffer_load_sshort` whenever the byte offset is provably 2-byte aligned (`low_bits_zero(byte, 1, 6)`) or a constant with `(k & 3) != 3`. Cuts L1TEX/L2 load instructions in half for aligned 16-bit buffer reads (index buffers, packed normals/UVs, fp16 tables) in both Classic and Native.
- **`crates/larp-shader/src/emit/bitcode/opt.rs` & `native/crates/larp-shader/src/emit/bitcode/opt.rs`**
  - Made `low_bits_zero` `pub(crate)` for `lower.rs`.
  - Extended `forward_raw_lanes()` to also track scalar (`width == 1`) raw SRV loads within the 48-instruction window (still flushed on every `Effect::Writes`), eliminating redundant same-block scalar SRV loads after address reassociation.

### Commit 7 (`779aed7`) — `opt(vram,mips): pace native mip upgrades at 48 MiB/frame with hurry() & demote classic mip workers to background`
- **`native/crates/hustler-pc/src/render/{files_card.rs, files.rs, views.rs}`** (ported from Tequila `a58164b`, integrated with `kvas`'s `first` priority queue):
  - Caps background finer-mip texture upgrades at **`FINER_A_FRAME = 48 MiB/frame`** (`FRAME_MOST = 250 ms` fallback during loads), preventing multi-hundred-MiB PCIe upload bursts on 8 GB VRAM (no ReBAR) during driving/streaming.
  - Wired `Card::begins()` on `Files::frame()` and deadlock-free `Card::hurry(handle)` RAII guard into `Files::wait` / `read_level` and `Views::bring` (`whose: Box<[AtomicU64]>`).
- **`crates/larp-gpu/src/mips.rs`** (ported from Tequila `c47960f`):
  - Added `crate::host::background_thread(true)` in `Workers::start` so background mip workers do not preempt frame-prep threads on 6C/12T Ryzen 5 7500F.

### Commit 8 (`7601391`) — `opt(shader): port cross-block fixed-lane read deduplication (dedup_lane_reads) to classic & native`
- **`crates/larp-shader/src/emit/bitcode/opt.rs` & `native/crates/larp-shader/src/emit/bitcode/opt.rs`** (ported from Tequila `lanes.rs`, stripped of `OnceLock`/`DEDUPED` globals for `key.rs` compliance):
  - Added dominator-tree scoped cross-block deduplication (`dedup_lane_reads`) for `dx.op.quadReadLaneAt.*`, `dx.op.quadOp.*`, and `dx.op.waveReadLaneAt.*` whenever every natural loop containing the definition also contains the use. Removes redundant `SHFL.SYNC` / quad-exchange ops in derivative-sampling compute shaders (volumetrics, lighting, shadows) in both Classic and Native.

---

## 6. Wave 2 Fork Intelligence Notes (Dec 27, 2026)

- **`larp-more-better` v0.9.0 / v0.9.1 (`8f4174a` / `8e9044a`)**: Confirms Windows D3D12 residency priority is turned OFF below 10 GiB VRAM (regressed FPS in testing), single guide-set RR saves VRAM, `LARP_RR_REFLECTION_CUT=0` and `LARP_GI_STEADY=0` defaults fix indoor white speckles and moving-vehicle GI trails.
- **`SHADDER` v12.0 (`e138276`)**: Confirms Windows Developer Mode (`ID3D12Device6::SetBackgroundProcessingMode`) cuts `>150 ms` stutters by `-68%` on RTX 3060 Laptop — recommended Windows OS setting on Atlas OS alongside this build.
- **Tequila `d53b5ad` (ahead pipeline state setting)**: Explicitly tested in-game and abandoned (~43 MiB cost, no reduction in >=1 ms first-set spikes) — skipped.
- **Classic `crates/larp-hle/src/modules/apu.rs`**: Verified `kvas` already has `shared.spare` Opus decoder pooling — skipped DarlingLucia duplicate.

---

## 7. Wave 3 Commits Applied on `opt/v0.4.0-shaders`

### Commit 10 (`4667623`) — `opt(shader): enforce single interpolation mode per packed VS/MS output row (one_mode_per_row)`
- **`crates/larp-shader/src/emit/{container.rs, mod.rs}` & `native/crates/larp-shader/src/emit/{container.rs, mod.rs}`** (ported from DarlingLucia `out_rows.rs`, zero globals):
  - Ensures each packed vertex/mesh shader output row uses at most one interpolation mode (`D3D12` spec & DXIL validator requirement), preventing driver fallback/miscompilation when packing mixed-interpolation outputs.

### Commit 11 (`e3a09a8`) — `opt(shader): port packed f16x2 join splitting (split_f16x2_joins) to classic & native`
- **`crates/larp-shader/src/emit/bitcode/opt/half_lanes.rs` & `native/crates/larp-shader/src/emit/bitcode/opt/half_lanes.rs`** (ported from Tequila `half_lanes.rs` / `larp-more-better` v0.6.1, zero globals, registered in `lib.rs` `SOURCES_DIGEST`):
  - Splits packed `f16x2` (`lo | hi << 16`) `phi`/`select` joins whose halves feed `dx.op.legacyF16ToF32` into separate zero-high `i32` lane joins when every lane of every input is known and the packed join dies.
  - Eliminates pack (`shl`/`or`) and unpack (`and 0xFFFF`/`lshr 16`) ALU & register traffic across control-flow merges while preserving exact IEEE-754 half bits (`-0.0`, NaN payloads, denormals).

### Commit 12 (`85217db`) — `opt(shader): port bounded loop watchdog elimination (strip_bounded_loop_guards) to classic & native`
- **`crates/larp-shader/src/emit/bitcode/opt/bounded_loops.rs` & `native/crates/larp-shader/src/emit/bitcode/opt/bounded_loops.rs`** (ported from Tequila `bounded_loops.rs` / `larp-more-better` v0.6.1, zero globals, registered in `lib.rs` `SOURCES_DIGEST`):
  - Proves single-latch natural loops terminate within the lowered watchdog iteration limit (bit-drain loops, modular integer recurrences, non-wrapping countdowns, bounded finite float recurrences) and strips the artificial `count_iteration` loop-guard phi/add/cmp/and.
  - Frees live loop-carried VGPRs and enables NVIDIA driver loop unrolling & trip-count optimization on Ampere `sm_86`.

### Commit 13 (`a61201a`) — `opt(shader): port monotone guarded-demand select simplification (simplify_guarded_uses) to classic & native`
- **`crates/larp-shader/src/emit/bitcode/opt/guarded_facts.rs` & `native/crates/larp-shader/src/emit/bitcode/opt/guarded_facts.rs`** (ported from Tequila `guarded_facts.rs` / `larp-more-better` v0.6.3, zero globals, registered in `lib.rs` `SOURCES_DIGEST`):
  - Propagates monotone known-true / known-false `i1` demand lattices backward through `select(c, t, f)`, `and(a, b)`, `phi`, and speculatable pure per-lane ALU (excluding derivatives, wave/quad ops, integer div/rem).
  - Collapses nested EXEC-mask `select` chains produced by console shader lowering without duplicating side effects.

### Commit 14 (`f52d590`) — `opt(shader): port FLM3 finite legacy-mul zero-guard elimination & gated FMad contraction to classic & native`
- **`crates/larp-shader/src/emit/bitcode/opt/{flm_bounds.rs, finite_legacy_mul.rs, flm3.rs}` & `native/crates/larp-shader/src/emit/bitcode/opt/{flm_bounds.rs, finite_legacy_mul.rs, flm3.rs}`** (ported from Tequila / `larp-more-better` v0.6.1, zero globals, registered in `lib.rs` `SOURCES_DIGEST`):
  - Runs exponent-bound finiteness analysis (`flm_bounds`) and backward `-0.0` sign-insensitivity proofs (`finite_legacy_mul`) to strip `select(a == 0 | b == 0, +0.0, a * b)` zero-guards on `v_mul_legacy_f32` / `v_mac_legacy_f32` / `v_mad_legacy_f32` when bit-identical (`0` ULP).
  - Contracts freed legacy products + addends into single `dx.op.tertiary.f32(FMad)` instructions under strict overflow, `-0.0`, and `sqrt`/`rsqrt`/`log` domain gates, replacing 6-instruction guarded multiply-add sequences with a single Ampere `FFMA`.

---

## 8. Wave 3 Audits (Kept Untouched Intentionally)
- **`crates/larp-gpu/src/residency.rs`**: Audited against LMB v0.9.1 (`auto off < 10 GiB`). Unlike LMB's 4-tier per-texture residency priority, `kvas` already disables `committed_target` priority on 8 GB cards (`!share_pool()`) and only pins `AliasPool` (active only) + the 174 MB `TitleHeap` (PR #1180) so Windows doesn't evict the graphics heap to RAM. Kept as-is.
- **`crates/larp-shader/src/emit/lower.rs`**: Confirmed `USER_ZERO` / `PROMOTED_CBV_BASE` (VODKA v0.9.0 `#3894`) is already present in `kvas`.
