# Port gap audit: puddles, sector detect, rain drops, env height-fade

Audit of four passages reported as "reserved / empty / wired to the wrong thing"
in the BGFX port, checked against the AXR R4 reference in
`E:\XRay-engine\archive_sourse`. Outcome: **two are false positives, two are
genuinely blocked by missing dependencies.** Nothing here is faked; the evidence
for each verdict is below.

Reference sources used:

| Reference | Path in `archive_sourse` |
|---|---|
| puddles data | `Layers\xrRenderPC_R4\r2_puddles.h`, `r3_puddles.cpp` |
| puddles phase | `Layers\xrRenderPC_R4\r2_rendertarget_phase_puddles.cpp` |
| puddles shaders | `shaders\r2\water_puddles.vs`, `water_puddles.ps`, `effects_puddles.s` |
| sector detect | `Layers\xrRenderPC_R4\r2_sector_detect.cpp` |
| fog volumes | `Layers\xrRenderPC_R4\r4_loader.cpp` (`Load3DFluid`) |
| rain drops (live) | `Layers\xrRender\rendertarget_raindrops.cpp` |
| rain drops (dead) | `Layers\xrRenderPC_R4\r4_rendertarget_phase_rain_drops.cpp` |
| clouds | `Layers\xrRender\dxEnvironmentRender.cpp` + `shaders\r3\clouds.vs` |

---

## A) PUDDLES - blocked, not missing by accident

**Data sources are all present.** Unlike what the task assumed, nothing is
missing on the asset side:

* code: `r2_puddles.h`, `r3_puddles.cpp` (Load/Unload), `r2_rendertarget_phase_puddles.cpp`
* mesh: `Game\gamedata\meshes\ogse_puddles.ogf`
* textures: `Game\gamedata\textures\shaders\puddles.dds`, `puddles_perlin.dds`
* terrain masks: `terrain_{jupiter,pripyat,zaton}_puddles_mask.dds`

**What is missing, and why the pass cannot be ported as-is:**

1. **No shader, and `shaders/` is read-only for this task.**
   `water_puddles.vs` / `.ps` are two-line wrappers (`#define NEED_PUDDLES` +
   `#include "water.vs"` / `"waterd.ps"`). Porting them means authoring a whole
   new `.sc` vertex+pixel pair for the water chain - it cannot be expressed by
   adapting an existing file, because **no water shader exists in the port at
   all**: `shaders/` has no `water*` entry. Without that program the phase has
   nothing to bind, so a "phase_puddles" that only loops and sets state would
   draw nothing - i.e. exactly the kind of fake this audit is meant to avoid.

2. **No `level.puddles` in any shipped level.** Verified across all five
   (`jupiter`, `jupiter_underground`, `labx8`, `pripyat`, `zaton`) in both
   `MarXRay\Game\gamedata` and `game\gamedata`: zero hits. `CPuddles::Load`
   returns immediately on `FS.exist("$level$", "level.puddles")`
   (`r3_puddles.cpp:16`), so even the data half is dead at runtime today.

**To unblock:** allow writing `SourcesAXR\Layers\xrRenderBGFX\shaders\water_puddles_{vs,ps}.sc`
(plus the `waterd` dependency chain they include), then add
`bgfxPuddles.{h,cpp}` + a view id + the phase.

**Not done here:** nothing was written. Adding an unreachable data layer with no
consumer would be dead code, so the honest result is this report.

---

## B) SECTOR DETECT / Load3DFluid - blocked, the port has no sector graph

The port is not missing *code* here; it is missing the **data structures the
code operates on**.

**Present:** `Sectors_xrc` (`port\bgfxRenderCompat.h:92`, an `xrXRC`, used by
`port\light_GI.cpp:19`) and a `level.fog_vol` reader
(`SourcesAXR\xrGame\Level_load.cpp:132`).

**Absent from the whole BGFX port:**

* `rmPortals` and `Portals` - no member, no type. The portal half of
  `detectSector` (`r2_sector_detect.cpp:44-51,70-74`) cannot be written.
* `CSector` / `CPortal` render hierarchy, so `getSector(pTri->sector)` and
  `pPortal->getSectorFacing(P)` have nothing to return. (`Portals[]` appears
  only in the *unbuilt DX11* file `Layers\xrRender\r__dsgraph_render.cpp:733`,
  which is not part of this project.)
* `dx103DFluidVolume` / `CFluidVolume` - the type `Load3DFluid` allocates and
  pushes into the sector root. Zero hits in `SourcesAXR`.

**Both R4 consumers of `detectSector` are therefore absent:**

1. sub-space portal traversal - the port renders a single frustum walk with no
   portal graph, so there is nothing to attach a volume to a sector *for*;
2. `Load3DFluid` itself (`r4_loader.cpp:473-523`) - its whole job is
   `((FHierrarhyVisual*)pSector->root())->children.push_back(pVolume)`.

**Two further reasons this is inert today:**

* `Level_load.cpp:132-153` only handles `version == 2` and **discards everything
  it reads**; R4 uses `version == 3` (`r4_loader.cpp:479`). No shipped level has
  a `level.fog_vol` either (checked all five levels in both data trees).
* there is no volumetric-fog renderer to consume a volume even if one loaded -
  the port's fog is screen-space in the combine chain.

**To unblock:** port the sector/portal graph (`CSector`, `CPortal`,
`rmPortals`, `LoadSectors`) *and* a fog-volume renderer. `detectSector` on its
own would be unreachable code.

---

## C) RAIN_DROPS - the port is 1:1 with the LIVE reference

The task pointed at `r4_rendertarget_phase_rain_drops.cpp:47-48`
(`rain_drops_params0 = rain_density, droplets_power_debug`). **That function is
dead code in R4** and must not be treated as the reference:

* `CRenderTarget::phase_rain_drops()` is declared (`r4_rendertarget.h:437`) and
  defined, but **never called** - the only call site of anything rain-drops in
  R4 is `PhaseRainDrops()` at `r4_rendertarget_phase_combine.cpp:549`.
* Its own body is self-inconsistent: it sets the constant name
  **`rain_drops_params0`**, while the shader it drives
  (`shaders\r3\ogsr_rain_drops.ps:10`) declares **`rain_drops_params`**. Nothing
  ever writes what the shader reads, so the pass would run with all-zero params
  (`rainAmount = 0` -> `staticDrops = smoothstep(-.5,4.,0)*8.` only, and
  `T = params.z * ... = 0` -> frozen). That is a reference bug, not a target.

The live reference is `xrRender/rendertarget_raindrops.cpp`, and the port matches
it line for line:

| reference (`rendertarget_raindrops.cpp`) | port (`port\bgfxHDR.cpp`) |
|---|---|
| :14 HudGlass && !ClearMaskProcess | :5550-5551 identical |
| :16-22 reset on control change | :5552-5557 identical |
| :28-74 eased `rain_drops_factor` | :5561-5599 identical (200 ms x 100 steps) |
| :76-84 1 Hz shelter raycast | :5601-5610 identical |
| :88 `fis_zero` early-out | :5612 identical |
| :106-112 half-texel `p0`/`p1` | shared fullscreen triangle layout |
| :134 `set_c("rain_drops_params", factor, ps_r2_rain_drops_intensity, ps_r2_rain_drops_speed, 0)` | :5641 `params[4]` - same four values, same order |
| :188 `smp_nofilter` | :5639-5640 point sampler |

`shaders\ogsr_rain_drops_ps.sc` is itself a faithful transliteration of
`r3\ogsr_rain_drops.ps` (same `T = params.z * (u_time.x + rainAmount*2)`,
same `staticDrops/layer1/layer2` smoothsteps, same `Drops` layers).

**One real deviation found and fixed:** the gate was missing its winter half.
The reference is

```cpp
// r4_rendertarget_phase_combine.cpp:548-549
if (ps_r2_postscreen_flags.test(R2FLAG_RAIN_DROPS) && !bWinterMode)
    PhaseRainDrops();
```

`RainDropsPass` tested only `R2FLAG_RAIN_DROPS`, so the rain-on-glass effect
also ran in the snow weather. Now `!bWinterMode` is part of the gate.

---

## D) ENV height-fade - 1:1, NOT a deviation

The report claimed the `pow(y,25)` height-fade and the CPU UV scroll are
port-invented. They are not: they are in the reference **shader**, which the
R4 C++ implicitly delegates to. `dxEnvironmentRender.cpp:352-353` only packs
`C1 = color_rgba(clouds_color.rgb*255, clouds_color.w*255)` and hands the
*local* vertices over - the rest happens in `shaders\r3\clouds.vs`:

```hlsl
// clouds.vs:28-31 - the "CPU scroll" the report attributes to the port
float2 _0 = v.p.xz * CLOUD_TILE0 + d0 * timers.z * CLOUD_SPEED0;
float2 _1 = v.p.xz * CLOUD_TILE1 + d1 * timers.z * CLOUD_SPEED1;
// clouds.vs:36 - the "extra fade" the report wants removed
o.color.w *= pow(v.p.y, 25);
```

with (`shaders\r3\shared\cloudconfig.h`) `CLOUD_TILE0 0.7`, `CLOUD_SPEED0 2*0.05`,
`CLOUD_TILE1 2.8`, `CLOUD_SPEED1 2*0.025`, and `timers.z` = time at 1/10 s
resolution. The port (`bgfxEnvironmentRender.cpp:559-573`) computes

```cpp
float t = Device.fTimeGlobal * 0.1f;              // == timers.z
pv[i].uv0.set(x*0.7f + d0.x*t*0.1f, z*0.7f + d0.y*t*0.1f);   // CLOUD_TILE0/SPEED0
pv[i].uv1.set(x*2.8f + d1.x*t*0.05f, z*2.8f + d1.y*t*0.05f); // CLOUD_TILE1/SPEED1
float fade = powf(_max(y, 0.f), 25.f);             // clouds.vs:36, hoisted to the CPU
```

which is a term-by-term match. Removing either would *break* fidelity.

Two cosmetic differences, both left alone deliberately:

* the port clamps `y` at 0 before `pow`; the reference does not. HLSL `pow` of a
  negative base with the odd exponent 25 is defined and yields a negative, the
  clamp yields 0 - identical on screen since both reach `clamp(a, 0, 255)`.
* truncation order: reference is `floor(w*255)/255 * pow(y,25)`, port is
  `floor(w*255*pow(y,25))/255` - a <= 1/255 difference in the vertex alpha.
* `u_cloudsTime` is declared (`shaders\clouds_vs.sc:5`) and set
  (`bgfxEnvironmentRender.cpp:573`) but never read by that shader. It is inert;
  removing it would need a `shaders/` edit, which this task may not make.