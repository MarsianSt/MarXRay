#pragma once

#include "../bgfx_capi.h"

namespace bgfxHDR
{
    // View ids. bgfx renders the views in the order the remap table in
    // bgfxRenderDeviceRender::Begin gives it, i.e. the order[] array, not the
    // numeric id: bgfx_set_viewOrder copies the table verbatim into
    // m_viewRemap[0..count-1] (bgfx_p.h:7197 setViewOrder), so entry k is the
    // view that occupies slot k and every id in [0, count) has to appear
    // exactly once - a missing id leaves two views sharing a sort bucket and the
    // second one renders with the first one's framebuffer and rect.
    //
    // The ids are numbered in reference frame order and order[] is the identity,
    // so ascending id IS the frame order and the table below reads as the phase
    // list. Reference order, phase by phase:
    //
    //   casters -> level/lods/Details -> world dynamics -> wallmarks -> rain ->
    //   SSAO -> accum (sun + emissive + point/spot) -> high -> sky + clouds ->
    //   bloom bright pass -> luminance -> gauss H/V -> combine_1 -> forward ->
    //   SMAA -> backbuffer -> gbuf inspector -> UI.
    //
    //   r4_R_render.cpp:392-397 (level, lods, Details), :633 (render_forward's
    //   render_main / r_dsgraph_render_graph(1)) and :538/:546
    //   (r_dsgraph_render_emissive), :472 (phase_wallmarks), :505
    //   (render_rain), :509-521 (sun cascades + accum_direct_blend), :526-547
    //   (phase_accumulator + r_dsgraph_render_emissive), :553-557
    //   (phase_accumulator + render_lights), :574 (phase_combine); inside
    //   r4_rendertarget_accum_direct.cpp:685 the accum family writes
    //   rt_Accumulator, a target of its own; and inside
    //   r4_rendertarget_phase_combine.cpp:143-145 phase_combine clears
    //   rt_Generic_0/1 and binds them, :153-154 CULL_NONE and no stencil,
    //   :166/:170 RenderSky / RenderClouds, :178 the stencil >= 1 mask that keeps
    //   combine_1 to geometry, :299-316 combine_1, :374-388 forward rendering
    //   (RImplementation.render_forward at :386), :393 volumetric, :406
    //   phase_bloom; then r4_rendertarget_phase_bloom.cpp:74-127 (bright pass),
    //   :131 (phase_luminance), :237/:317 (the two gauss passes),
    //   r4_rendertarget_phase_combine.cpp:470-473 (SMAA), :557-657 (combine_2
    //   into the backbuffer) and :678 (the rt_LUM_pool swap).
    //
    // Four placements are the port's rather than the reference's, each forced by
    // the reference's own data flow:
    //   * SSAO has no phase of its own in R4 (r4_rendertarget.h:399-480 lists the
    //     phases and it is not among them) and its factor is applied inside
    //     combine_1 (combine_1.ps:183). It reads the G-buffer, so it sits between
    //     the last G-buffer writer and the resolve.
//   * The resolve stands in for the whole accum family - accum_direct_blend
//     (r4_rendertarget_accum_direct.cpp:685, rt_Accumulator), the emissive
//     pass and the point / spot lights, which the reference sums in
//     combine_1.ps:114-166. It is three passes here (accumulator, ambient,
//     resolve) and it writes its own target, s_hdrLit, so it cannot be the
//     surface phase_combine draws into: that pair is rt_Generic_0/1
//     (s_hdrGeneric0/s_hdrHigh) and combine_1 blends the sky over the lit
//     image with the reference's own blend and stencil mask.
    //   * combine_1 is one pass here and needs tm_scale and the bloom texture, so
    //     it runs after the luminance chain and the gauss passes instead of
    //     before them: the measurement is r4_rendertarget_phase_bloom.cpp:131
    //     and the swap that keeps it a frame behind is
    //     r4_rendertarget_phase_combine.cpp:678.
    //   * The forward phase is reserved and empty. Its slot (right after
    //     combine_1) is the reference's; the pass is the mixed and additive
    //     particles, which no pass here draws yet.
    const bgfx_view_id_t kSceneView = 0;
    // Sun shadow casters (AXR r2_RT_smap_depth, r4_rendertarget.cpp:636,
    // r4_R_render.cpp:509-514 render_sun_cascades; the bgfx twin of
    // r2_R_sun.cpp:722-741 phase_smap_direct, submitted as pass 0 of
    // bgfxRenderWorld). It has to be the first view of the frame so the map is
    // already there when the resolve samples it, so order[] puts it in front of
    // the scene view even though its id is above 0. The caster program
    // (shadow_vs.sc / shadow_ps.sc) reads nothing but the vertex position, so
    // nothing in the G-buffer has to exist before it.
    const bgfx_view_id_t kShadowView = 1;
    // The two extra sun-cascade caster views. r4_R_render.cpp:509-514 takes the
    // render_sun_cascades() arm - three cascades, NEAR/MIDDLE/FAR, each with its
    // own caster fit (r2_R_sun.cpp:1175 compute_caster_model_fixed) and its own
    // shadow map (r2_R_sun.cpp:1274 phase_smap_direct per cascade). The reference
    // reuses the single r2_RT_smap_depth target for all three, one caster pass per
    // cascade; bgfx binds a framebuffer per view and cannot re-clear one target
    // between sub-passes of a single world walk, so the port gives each cascade its
    // own view and its own target and fills all three from the one walk
    // (bgfxRenderCompat pass 0 submits each caster into all three) - the same three
    // maps with the same three fits, kept for the whole accumulation phase instead
    // of one at a time. Ids 73/74 sit above the highest pass in the table below
    // (kVolumetricAccumView = 72) so they cannot collide with an existing one.
    const bgfx_view_id_t kShadowMidView = 73;
    const bgfx_view_id_t kShadowFarView = 74;
    // Their accumulation views. r4_rendertarget_accum_direct.cpp:313
    // accum_direct_cascade draws each cascade's own volume (8 vertices / 16 indices,
    // :609) into rt_Accumulator under its own m_TexelAdjust and its own m_shadow
    // (:439-453, the bias is the per-cascade one r2_R_sun.cpp:1337 hands it), so the
    // three draws cannot share one view transform: three views, the same
    // rt_Accumulator target, additive, in NEAR / MIDDLE / FAR order.
    const bgfx_view_id_t kAccumNearView = 75;
    const bgfx_view_id_t kAccumMidView = 76;
    const bgfx_view_id_t kAccumFarView = 77;
    // The cascade volume geometry of accum_direct_cascade: the eight corners of
    // r4_rendertarget_accum_direct.cpp:8-13 and the twelve triangles of its :14-29.
    const u32 kSunCuboidNumVerts = 8;
    const u32 kSunCuboidNumIdx = 12 * 3;
    // 1 when the three cascade fits of this frame are ready, i.e. the caster walk has to
    // fill three maps instead of one (r2_R_sun.cpp:1023-1024). bgfxRenderCompat reads it
    // to know that the sun's shadow submit goes to kShadowMidView / kShadowFarView as
    // well - one walk, three caster passes, which is what the reference does with three
    // walks into one target.
    bool SunCascadesActive();
    // World dynamics and emissive geometry: the last writer into the G-buffer.
    // In the reference the priority-1 geometry is drawn by render_forward
    // (r4_R_render.cpp:633 render_main / r_dsgraph_render_graph(1)) and the
    // emissive pass is :538/:546; what lands in the deferred set here is
    // bgfxRenderDynamic and bgfxRenderEnvironmentFx.
    const bgfx_view_id_t kSceneFxView = 2;
    // Rain (AXR render_rain, r4_R_render.cpp:505). It draws rain and
    // thunderbolts, and the reference renders it forward with blending off
    // (dx10RainBlender.cpp:13) straight into rt_Generic_0
    // (r4_rendertarget_draw_rain.cpp), i.e. it is NOT deferred G-buffer
    // geometry. The streak pass itself is LDR forward: RenderLast runs inside
    // phase_combine between combine_1 and render_forward
    // (r4_rendertarget_phase_combine.cpp:365 before :386) into rt_Generic_0
    // with the scene depth attached (:358), so order[] puts kRainView between
    // kCombineView and kForwardView and the pass draws into
    // GetForwardFrameBuffer() (s_smaaInput + s_hdrDepth), the port's twin of
    // that rt_Generic_0 + HW.pBaseZB pair.
    const bgfx_view_id_t kRainView = 4;
    // Wallmarks (AXR CRenderTarget::phase_wallmarks,
    // r4_rendertarget_phase_combine.cpp:791-804, called from r4_R_render.cpp:472
    // right after the level / lods / Detail passes and before rain, sun,
    // accum_emissive, the lights and the combine). The phase multiplies the marks
    // into the albedo, so it still belongs to the G-buffer pass: after the last
    // G-buffer writer and before SSAO, which measures the occlusion the marks are
    // part of.
    const bgfx_view_id_t kWallmarkView = 3;
    // Screen-space ambient occlusion (AXR r2_RT_ssao_temp, r4_rendertarget.cpp:861,
    // written by CRenderTarget::phase_ssao, r4_rendertarget_phase_ssao.cpp:12-105).
    // Reads the G-buffer the scene views write and is read by the resolve, which
    // applies the factor where the reference combine does (combine_1.ps:183).
    const bgfx_view_id_t kSsaoView = 5;
    // The accum family, rt_Accumulator (AXR r2_RT_accum, r4_rendertarget.cpp:456).
    // The reference writes it with BLEND ADD from the sun cascade
    // (r4_rendertarget_accum_direct.cpp:685 u_setrt(rt_Accumulator)) and from every
    // point / spot volume (r4_R_lights.cpp:191-271), and combine_1 reads it back as
    // s_accumulator (blender_combine.cpp:34). It has to run after the sun shadow map
    // (the accumulators sample it, and kShadowView / kSpotSmapView are the first two
    // entries of order[]) and after the last G-buffer writer, and before the ambient
    // and the sum that read it. bgfx binds the framebuffer per view, so the sun draw
    // and the local-light draw share this one view and are submitted back to back -
    // exactly the two draws the reference makes into the same target.
    //
    // The ids are 36 and 37 rather than the reference's slot because the accumulator
    // phase has no id of its own in R4 (r4_rendertarget.h:399-480 lists the phases
    // and phase_accumulator is not among them - it only clears and binds), the same
    // reason SSAO has none. order[] in bgfxRenderDeviceRender::Begin places both
    // between kSsaoView and kResolveView, which is the reference's position.
    const bgfx_view_id_t kAccumView = 36;
    // r2_RT_smap_depth_minmax (r4_rendertarget.cpp:640), written by
    // CRenderTarget::create_minmax_SM (r4_rendertarget_create_minmaxSM.cpp:3-28)
    // and read only by SE_SUN_NEAR_MINMAX
    // (blender_light_direct.cpp:110/:121). The reference submits it between the
    // caster pass and accum_direct (r2_R_sun.cpp:980-984), so order[] puts it
    // right after the two shadow maps and before the scene. Id 38 is free - 20 and
    // 35 are not in this table either, but they belong to the passes that own them.
    const bgfx_view_id_t kSunMinmaxView = 38;
// Id 20 is the only free slot in the table; the film-grain pass used to take 38
// as well, which sent its draw to the sun-minmax framebuffer once both were on.
    // The ambient half, hdiffuse: what hmodel() produces (combine_1.ps:166) and what
    // the SSAO factor scales (combine_1.ps:183). In the reference this is code inside
    // combine_1, not a target; it is a target here so the ambient is a finished value
    // before the sum, which is where the reference has it - both lines run ahead of
    // the sum at :187 and of tonemap() at :213. It reads s_occ, so it has to sit
    // after kSsaoView.
    const bgfx_view_id_t kAmbientView = 37;
    // Lighting resolve. See the note at the top: it replaces the reference's
    // rt_Accumulator (r4_rendertarget_accum_direct.cpp:685) and produces the lit
    // image that combine_1 samples. It sits after the last G-buffer writer and
    // before the luminance chain, whose middle-grey measurement has to see the lit
    // image. Writes its own full-res RGBA16F target (s_hdrLit): attachment 0 cannot
    // be read and written in the same pass, and the reference has the same shape -
    // the accumulator is a target of its own there too, which is why the sky can be
    // drawn into rt_Generic_0/1 afterwards.
    //
    // The pass is combine_1.ps's pre-tonemap half (combine_1_nomsaa_ps.sc): the
    // accumulator tap, the static sun and the sum, i.e. what the reference does
    // between its G-buffer read (:83) and the fog (:192). Like the reference's
    // accumulators it is masked with the ">= 1" stencil plane, so the sky pixels it
    // never touches are simply not lit - the sky is not in the G-buffer to light.
    const bgfx_view_id_t kResolveView = 6;
    // Split-HDR high channel (AXR r2_RT_generic1, D3DFMT_A8R8G8B8,
    // r4_rendertarget.cpp:490): the /9 encoding of the pre-tonemap image that
    // tonemap() writes as its second output (common_functions.h:32, sky2.ps:60,
    // combine_1.ps:213). There is no pass of its own for it in the reference and
    // there is none here: it is the SECOND ATTACHMENT of the combine_1 view
    // (kCombineView), which writes low and high into one MRT pair - the bgfx twin
    // of u_setrt(rt_Generic_0, rt_Generic_1, 0, HW.pBaseZB)
    // (r4_rendertarget_phase_combine.cpp:143-145). Its only reader is the bloom
    // bright pass (blender_bloom_build.cpp:18 s_image = r2_RT_generic1), which is
    // why the combine has to run BEFORE the bloom chain. sky2.ps:60 is its second
    // writer, through kSkyView on the same pair.
    // combine_2_naa (AXR r4_rendertarget_phase_combine.cpp:557-657,
    // blender_combine.cpp:63-160): the LATER of the two reference combine passes and
    // the consumer of everything phase_combine produced between them. It reads the low
    // channel combine_1 left in rt_Generic_0 as s_image (:65), rt_Bloom_1 as s_bloom
    // and the distortion mask as s_distort (:125), and writes the final LDR image.
// Hence its slot: AFTER the bloom chain and AFTER the distort fill (:411-437).
    //
    // It carries id 7, the slot the separate high_pass view used to occupy before the
    // high channel became the combine_1 view's second MRT attachment. The id itself
    // carries no meaning - order[] position is the frame order, which is why this
    // pass sits after kCombineView although its id is lower. Reusing the freed id
    // also keeps the id set of order[] unchanged.
    const bgfx_view_id_t kCombine2View = 7;
    // Sky and clouds (AXR r4_rendertarget_phase_combine.cpp:166 RenderSky and
    // :170 RenderClouds, both after the clear of rt_Generic_0/1 at :143-144, with
    // CULL_NONE at :153 and no stencil at :154). They are drawn into the low and
    // high HDR targets - rt_Generic_0 / rt_Generic_1, the pair bound at :145 - and
    // combine_1 blends them over the lit image by the stencil mask at :178 and the
    // D3DBLEND_INVSRCALPHA / D3DBLEND_SRCALPHA pair of blender_combine.cpp:16, so
    // the reference slot is after the resolve and immediately before combine_1 -
    // which is id 8 below.
    //
    // order[] therefore keeps kSkyView right in front of kCombineView. The sky was
    // a G-buffer attachment-0 writer until this moved: with the combine opaque there
    // was nothing left to preserve it, and the reference's own data flow (the
    // accumulator is a target of its own, r4_rendertarget_accum_direct.cpp:685) is
    // what makes the pair + blend + mask necessary rather than optional.
    const bgfx_view_id_t kSkyView = 8;
    // Bloom bright pass (the first block of AXR phase_bloom,
    // r4_rendertarget_phase_bloom.cpp:74-127, driven by blender_bloom_build.cpp,
    // whose s_image is r2_RT_generic1, i.e. the high channel). It has to run
    // after the sky, which is a second writer of that channel, and before the
    // luminance chain, which measures the bright-pass output
    // (blender_luminance.cpp:18) and before the gauss passes overwrite
    // rt_Bloom_1.
    const bgfx_view_id_t kBloomBuildView = 9;
    // Luminance chain (AXR phase_luminance, r4_rendertarget_phase_bloom.cpp:131 ->
    // r4_rendertarget_phase_luminance.cpp:19-143: 1/64 -> 1/8 -> 1/1).
    const bgfx_view_id_t kLuminance64View = 10;
    const bgfx_view_id_t kLuminance8View = 11;
    const bgfx_view_id_t kLuminance1View = 12;
    // The two gauss passes (r4_rendertarget_phase_bloom.cpp:237 horizontal into
    // rt_Bloom_2, :317 vertical back into rt_Bloom_1). They have to run after the
    // luminance chain, which reads the bright-pass output before they overwrite
    // it, and before the combine, the consumer of rt_Bloom_1 (combine_bloom).
    const bgfx_view_id_t kBloomBlurHView = 13;
    const bgfx_view_id_t kBloomBlurVView = 14;
    // combine_1 (AXR r4_rendertarget_phase_combine.cpp:299-316,
    // blender_combine.cpp:14-61 driving combine_1_nomsaa): the light, the fog and
    // the sky blend over the lit target, and the pass writes BOTH halves of the
    // split-HDR pair (common_functions.h:23-33) - low into rt_Generic_0, high into
    // rt_Generic_1, the pair bound by :143-145. It runs BEFORE the bloom chain
    // because the bright pass reads the high attachment
    // (blender_bloom_build.cpp:18) - the reference's order, combine_1 at :316 and
    // phase_bloom at :406.
    const bgfx_view_id_t kCombineView = 15;
    // Forward rendering (AXR r4_rendertarget_phase_combine.cpp:374-388,
    // RImplementation.render_forward() at :386 -> r4_R_render.cpp:617-640): the
    // geometry that cannot be deferred - here the mixed and additive particles, plus
    // the forward BLENDED MODELS: AXR r3/model_def_lq, which
    // blender_deffer_model.cpp:59-61 sends forward whenever
    // (oBlend && oAREF < 16) || oStrictSorting, drawn by bgfxSkinDrawMesh
    // (port/bgfxRenderCompat.cpp) over the combined, tone-mapped LDR image with
    // D3DBLEND_SRCALPHA / D3DBLEND_INVSRCALPHA (blender_deffer_model.cpp:71).
    // The reference puts it after combine_1 and before the volumetric combine and
    // phase_bloom, which is this slot.
    const bgfx_view_id_t kForwardView = 16;
    // SMAA (AXR blender_smaa + rendertarget_phase_smaa.cpp, CryRay port of
    // iryoku SMAA ULTRA, color edge detection): edge -> blend weights ->
    // neighbourhood resolve. Runs on the combine LDR output and resolves into
    // the backbuffer, the last thing before the UI views
    // (r4_rendertarget_phase_combine.cpp:470-473, :557-657).
    const bgfx_view_id_t kSmaaEdgeView = 17;
    const bgfx_view_id_t kSmaaBlendView = 18;
    const bgfx_view_id_t kSmaaResolveView = 19;
    // Intro video / second-viewport playback (was the bare 1 in
    // bgfxUISequenceVideoItem.cpp:166). It draws into the backbuffer and has to
    // run after the post chain, so it does not overwrite the finished frame.
    const bgfx_view_id_t kIntroView = 21;
    // Actor hands and weapon (was the bare 3 / kHudViewId,
    // bgfxRenderCompat.cpp:2231). Its own depth clear keeps it off the world.
    const bgfx_view_id_t kHudView = 22;
    // 2D UI, the target of bgfxUISubmitView() (was the bare 4,
    // bgfxRenderDeviceRender.cpp End()).
    const bgfx_view_id_t kUiView = 23;
    // ImGui (was the bare 5, bgfxImGuiRender.cpp:141-233).
    const bgfx_view_id_t kImguiView = 24;
    // Distortion mask (AXR rt_Generic_1, D3DFMT_A8R8G8B8,
    // r4_rendertarget.cpp:490, cleared to the neutral 127,127,0,127,
    // r4_rendertarget_phase_combine.cpp:419-423, written by
    // r_dsgraph_render_distort, r__dsgraph_render.cpp:696-703, and read back
    // as s_distort by combine_2, blender_combine.cpp:125/:152).
    //
    // ORDER NOTE (deliberate, documented deviation): in the reference the mask
    // is filled AFTER combine_1, forward, volumetric and phase_bloom
    // (r4_rendertarget_phase_combine.cpp:411-437) and read by the LATER
    // combine_2 pass (:557-657). This port has no combine_2 pass at all -
    // combine_ps.sc is combine_1+bloom - so the mask is filled BEFORE the
    // combine and read inside it. The target is independent (its own texture,
    // cleared every frame, written by its own shader out of its own particle
    // textures) and is only ever read as a UV offset, so its position relative
    // to forward/volumetric/bloom changes nothing on screen; the reference
    // invariant "filled before it is read" holds. A full 1:1 would need a
    // separate combine_2 pass, which does not exist here yet.
    // o.distortion defaults to TRUE (r4.cpp:287-288, off only via -nodistort),
    // so the pass is always on, 1:1 with the default - there is no console
    // flag for it in this port.
    const bgfx_view_id_t kDistortView = 25;
    // Screen-space sunshafts (AXR CRenderTarget::phase_sunshafts,
    // r4_rendertarget_phase_ss_sunshafts.cpp, driven by blender_ss_sunshafts.cpp,
    // called from r4_rendertarget_phase_combine.cpp:450-451 after the distort
    // fill and PP-UI (:411-437) and before FXAA/SMAA (:454-473), under
    //   if (!_menu_pp) { if (ps_r_sun_shafts > 0 && !cubemap &&
    //       (mode == SCREEN_SPACE || mode == COMBINE_SUNSHAFTS)) phase_sunshafts(); }
    // The reference slot is after the forward pass and before the SMAA edge
    // pass, which is where order[] puts it - the third deliberate exception to
    // the ascending-id order (after the shadow and sky ones above).
    //
    // The reference switches the render target between every one of the five
    // passes (r4_rendertarget_phase_ss_sunshafts.cpp:37, :59, :84, :109, :136 -
    // u_setrt right before each RCache.Render()), which is per-DRAW semantics.
    // bgfx binds the framebuffer per VIEW instead and copies the view to the
    // render thread once per frame (bgfx.cpp:2951, View::m_fbh at bgfx_p.h:3038),
    // so five draws sharing one view all end up on the LAST target. Sunshafts
    // therefore need one view per target; the ping-pong blur reuses two of them.
    // 32 writes rt_sunshafts_1 (blurs 1 and 3), 33 writes rt_sunshafts_0
    // (blur 2), 34 is the blend into rt_Generic. All three sit in order[]
    // directly after kSunshaftsView, which keeps the reference pass order.
    const bgfx_view_id_t kSunshaftsView = 27;
    const bgfx_view_id_t kSunshaftsBlurAView = 32;
    const bgfx_view_id_t kSunshaftsBlurBView = 33;
    const bgfx_view_id_t kSunshaftsFinalView = 34;
    // Reserved view id for the volumetric combine
    // (r4_rendertarget_phase_combine.cpp:390-393), the one remaining pass the
    // port has not built. It IS in order[] next to kSunshaftsView because the
    // order table has to hold every id in [0, count) exactly once; it draws
    // nothing yet. Whoever builds it defines its k...View here and inserts it
    // into order[] at its reference slot.
    //
    // NOW BUILT. kReservedVolumetricView is CRenderTarget::phase_combine_volumetric
    // (r4_rendertarget_phase_combine.cpp:806-842), reached from :392-393 under
    // `if (m_bHasActiveVolumetric)`, and its slot in order[] - after kForwardView,
    // before kDistortView - is the reference's own position in phase_combine
    // (combine_1 :299-316, forward :374-388, volumetric :392-393). It writes the
    // same rt_Generic_0 / rt_Generic_1 pair combine_1 wrote, through
    // s_hdrGeneric0Fb, which is the bgfx twin of the u_setrt pair at :143-145 and
    // :816-819.
    const bgfx_view_id_t kReservedVolumetricView = 26;
    // Volumetric sun-shaft accumulation, rt_Generic_2. The reference has no view id
    // for it either: CRenderTarget::accum_direct_volumetric
    // (r4_rendertarget_accum_direct.cpp:1074-1216) is called from inside
    // accum_direct (at :673-674, from accum_direct_blend, i.e. from
    // r4_R_render.cpp:520) and switches rt_Generic_2 in and out through
    // phase_vol_accumulator (r4_rendertarget_phase_accumulator.cpp:63-88). bgfx binds
    // the framebuffer per view, so the accumulation needs a view of its own. order[]
    // puts it right after kAccumView - the reference draws it after accum_direct and
    // before render_lights (r4_R_render.cpp:520 vs :553-557), and since it reads only
    // the position G-buffer and the sun shadow map, both of which kShadowView and the
    // scene views have finished by then, the relative order of the two views changes
    // nothing: the targets are disjoint.
    const bgfx_view_id_t kVolumetricAccumView = 72;
    // Depth of field (AXR CRenderTarget::phase_dof, xrRender/
    // rendertarget_phase_dof.cpp:3-77, driven by blender_dof.cpp and reached from
    // r4_rendertarget_phase_combine.cpp:508-509 inside the R4FLAG_SSS_ADDON
    // block). The id is the reserved 28 and the order[] slot between the FXAA
    // view (41) and the rain drops (29) is already the reference's: the DOF
    // sits in the SSS block, which the reference runs after FXAA
    // (:454-460) and before the rain drops (:548-549). One view, one draw: the
    // reference's second element (blender_dof.cpp:29-37, "post_processing") is
    // the CopyResource back into rt_Generic_0 that PpPass/SMAAPass replace, so
    // the pass publishes its own target instead - see DofPass below.
    const bgfx_view_id_t kDofView = 28;

    // Binds the shadow-map view, its sun transform and its clear, then lets the
    // caller re-walk the world with bgfxWorldShadowPass() on. Returns false when
    // the target or the program is unavailable, in which case the world walk is
    // left in its normal mode and the resolve falls back to s = 1. ShadowEnd()
    // clears the flag again and is a no-op when ShadowBegin() returned false.
    bool ShadowBegin();
    void ShadowEnd();
    // 1 between ShadowBegin() and ShadowEnd(). The world walk reads it to swap the
    // world program, the view and the state for the shadow caster ones
    // (bgfxRenderCompat.cpp, pass 0 of bgfxRenderWorld).
    bool ShadowPassActive();
    // The caster program (shadow_vs.sc / shadow_ps.sc), invalid when the shadow
    // targets or the program could not be built.
    bgfx_program_handle_t GetShadowProgram();
    // Spot shadow-map atlas: one 2048 R32F + depth target, one view (31) that
    // re-walks the world once per shadowed spot light with that light's
    // X.S.combine as the projection. The reference packs the spots into the
    // shared rt_smap_depth (r2_R_lights.cpp:77-100, phase_smap_spot); this port
    // keeps them in a separate atlas instead, because the sun pass occupies the
    // whole sun map and a shared clear would wipe it. Same texel budget, same
    // slot layout, no cross-talk.
    const bgfx_view_id_t kSpotSmapView = 31;
    // Collects the frame's shadowed spot/omnipart lights (spatial q_box +
    // isLightVisible, r2_R_lights.cpp:33-67), fits each with compute_xf_spot
    // and packs the atlas slots (descending-size first-fit, :77-100). Returns
    // the packed count; the lights stay valid until the next call.
    u32 SpotSmapCollect();
    // The packed light by index, valid between SpotSmapCollect() and the next
    // frame's collect.
    struct light* SpotSmapLight(u32 _index);
    // Binds the atlas and clears it (phase_smap_spot_clear). False when the
    // targets are unavailable - the caller then skips the caster walk.
    bool SpotSmapBegin();
    // Points the atlas view at this light's slot with its X.S.combine as the
    // projection (phase_smap_spot); the caller re-walks the world once.
    void SpotSmapSpot(struct light* L);
    void SpotSmapEnd();
    bool SpotSmapActive();

    bool CreateHDRTarget(uint16_t _width, uint16_t _height);
    void DestroyHDRTarget();
    bool RecreateOnResize(uint16_t _width, uint16_t _height);
    bool IsReady();
    // True when the G-buffer depth attachment really carries a stencil plane
    // (D24S8 / D32FS8). Every stencil state in the frame is gated on it: with a
    // plain D24 target bgfx accepts bgfx_set_stencil but nothing tests it, so an
    // unguarded D3DCMP_LESSEQUAL mask would reject the whole frame. False means
    // "keep the shader-side fallback", not "broken".
    bool HasHdrStencil();
    // The two stencil states the reference sets around the lit image, expressed on
    // the AXR calls they replace (both in CBackend, R_Backend.h):
    //   StencilWriteScene()  r4_rendertarget_phase_scene.cpp:105 -
    //       set_Stencil(TRUE, D3DCMP_ALWAYS, 0x01, 0xff, 0x7f,
    //                   D3DSTENCILOP_KEEP, D3DSTENCILOP_REPLACE, D3DSTENCILOP_KEEP)
    //   StencilMaskLit()     r4_rendertarget_phase_combine.cpp:178 -
    //       set_Stencil(TRUE, D3DCMP_LESSEQUAL, 0x01, 0xff, 0x00)  "stencil >= 1"
    // and StencilOff() for the set_Stencil(FALSE) that ends each of them. The write
    // mask is widened from 0x7f to 0xff on purpose: the reference's 0x7f leaves bit 7
    // for the light-marker IDs R4 packs into the same plane afterwards
    // (dwLightMarkerID | 0x80, r4_rendertarget_accum_direct.cpp:276), and this port
    // has no light-marker pass to make room for.
    void StencilWriteScene();
    void StencilMaskLit();
    void StencilOff();
    // SE_MASK_DIRECT - the direct-sun stencil mask (CBlender_accum_direct_mask
    // element 2, blender_light_mask.cpp:32-43, driving accum_sun_mask_nomsaa).
    // The reference draws it inside accum_direct, once per frame right before the
    // near cascade's accumulator (r4_rendertarget_accum_direct.cpp:68-123); it
    // writes no colour at all and exists only to narrow stencil bit 0 from
    // "G-buffer coverage" (StencilWriteScene) to "coverage the sun can light",
    // which is the bit the per-light markers of the reference's accumulator writes
    // (dwLightMarkerID, :276) hand out per source. Submitted from AccumPass() into
    // kAccumView, whose framebuffer carries s_hdrDepth, i.e. the same
    // `u_setrt(rt_Accumulator, NULL, NULL, HW.pBaseZB)` of
    // r4_rendertarget_phase_accumulator.cpp:10. No-op without a stencil plane
    // (HasHdrStencil()) or without the program, which leaves the plane in the state
    // the scene writers produced.
    void SunMaskPass();
    bool BindScene();
    // The two halves of the stage-2 lighting, split out of ResolvePass so the
    // driver can interleave phase_ssfx_il between them: the reference runs it
    // after the accumulator phase and before the combine
    // (r4_rendertarget_phase_combine.cpp:131-135), and hmodel_ps.sc taps its
    // result as ssfx_il between the two cube stages and s_occ.
    bool AccumPass();
    bool AmbientPass();
    // Stage-2 lighting resolve. Reads the G-buffer the scene views wrote and
    // fills the lit HDR target. Returns false (drawing nothing) when the program
    // or the target is unavailable; GetLitTexture() then hands out the raw
    // unlit attachment 0, so the frame stays intact exactly as it was before
    // this pass existed.
    bool ResolvePass();
    // Screen-space ambient occlusion, 1:1 with CRenderTarget::phase_ssao
    // (r4_rendertarget_phase_ssao.cpp:12-105) driving ssao_calc_nomsaa: the
    // half-resolution occlusion buffer, computed out of the same G-buffer the
    // resolve reads. Has to run after the scene FX view and before ResolvePass.
    // Returns false (drawing nothing) when its target, its dither texture or its
    // program is unavailable; GetSsaoTexture() then hands out a 1x1 texture
    // holding the neutral 1.0, so the frame stays intact exactly as it was
    // before this pass existed.
    bool SSAOPass();
    // combine_1: writes the low channel into rt_Generic_0 and the high channel into
    // rt_Generic_1 as the second attachment of one MRT pass
    // (common_functions.h:23-33, r4_rendertarget_phase_combine.cpp:143-145), which is
    // why it runs before the bloom chain - the bright pass reads the high attachment
    // (blender_bloom_build.cpp:18). It BLENDS over that pair rather than replacing it:
    // the reference draws the sky and the clouds into the same two targets (:166 /
    // :170) and preserves them with the ">= 1" stencil mask (:178) plus the
    // D3DBLEND_INVSRCALPHA / D3DBLEND_SRCALPHA pair of blender_combine.cpp:16-18,
    // weighted by the skyblend the shader writes into o.low.a / o.high.a
    // (combine_1.ps:204 / :214-215). Returns false (drawing nothing) when the pair or
    // the program is unavailable; GetGeneric0Texture() then hands out an invalid
    // handle, CombinePass2 draws nothing and BloomPass skips instead of reading an
    // unscaled image, so the frame stays intact.
    bool CombinePass1();
    // combine_2_naa: the later reference combine pass
    // (r4_rendertarget_phase_combine.cpp:557-657), which blends the bloom and the
    // distortion mask into the low channel and produces the final LDR image. Runs
    // after phase_bloom and after the distort fill, 1:1 with the reference.
    bool CombinePass2(uint16_t _width, uint16_t _height);
    // Publishes the luminance result of this frame: the swap of r2_RT_luminance_cur /
    // _dest (r4_rendertarget_phase_combine.cpp:678) at the end of the frame. The
    // reference swaps there, so the sky and combine_1 all read the
    // previous frame's tm_scale; this is the bgfx equivalent of that swap point.
    void EndFrameLuminance();
    // The HDR image the post chain has to sample: the lit target when the
    // resolve ran this frame, the unlit attachment 0 otherwise.
    bgfx_texture_handle_t GetLitTexture();
    bool LuminancePass();
    bool BloomPass();
    // SMAA resolve of the combine output. Returns false (drawing nothing)
    // when SMAA is unavailable; CombinePass2 then targets the backbuffer
    // directly, so the frame stays intact either way.
    bool SMAAPass(uint16_t _width, uint16_t _height);
    bgfx_texture_handle_t GetTonemapTexture();
    bgfx_texture_handle_t GetBloomTexture();
    // Position G-buffer (Anomaly gbuf position): view-space position written by
    // every world/particle/wallmark PS into attachment 1 of the scene FB.
    bgfx_texture_handle_t GetPositionTexture();
    // Packed G-buffer (Anomaly f_deffer::position, gbuffer_stage.h:7):
    // [gbuf_pack_normal(N).xy, view-space z, hemi] in attachment 2.
    bgfx_texture_handle_t GetGbufTexture();
    // The wallmark phase target: the albedo attachment plus the scene depth and
    // nothing else, i.e. the bgfx equivalent of phase_wallmarks' set_RT(NULL, 2),
    // set_RT(NULL, 1), u_setrt(rt_Color, NULL, NULL, HW.pBaseZB)
    // (r4_rendertarget_phase_combine.cpp:794-799). Invalid when the HDR target is
    // not up, in which case the wallmark pass draws nothing.
    bgfx_frame_buffer_handle_t GetWallmarkFrameBuffer();
    // Sky and clouds target: rt_Generic_0 + rt_Generic_1 + HW.pBaseZB, i.e.
    // u_setrt(rt_Generic_0, rt_Generic_1, 0, HW.pBaseZB)
    // (r4_rendertarget_phase_combine.cpp:145) - the same binding combine_1 blends
    // over. Invalid when the HDR target is not up, in which case the sky draws
    // nothing and the combine has no image to blend against.
    bgfx_frame_buffer_handle_t GetSkyFrameBuffer();
    // Distortion mask target: the full-res 8-bit target the distort pass clears
    // to the neutral 127,127,0,127 every frame
    // (r4_rendertarget_phase_combine.cpp:419-423) and the particle_distort
    // quads write with RGB only (set_ColorWriteEnable(),
    // r4_rendertarget_phase_combine.cpp:432). Invalid when the HDR target is
    // not up, in which case the distort pass draws nothing and the combine
    // reads the neutral fallback from GetDistortTexture().
    bgfx_frame_buffer_handle_t GetDistortFrameBuffer();
    // The distortion mask for the combine: the distort target when the pass ran
    // this frame, a 1x1 neutral 127,127,0,127 texture otherwise - the bgfx twin
    // of reading rt_Generic_1 after a frame with no distort geometry, where the
    // clear value is all the combine ever sees. With the neutral bound the
    // combine math (offset 0, distort.z 0) is a no-op by construction.
    bgfx_texture_handle_t GetDistortTexture();
    // Binds the distort view to the distort target with the neutral clear.
    // Returns false (drawing nothing) when the target is unavailable; the
    // particle distort queue then drops its quads for this frame instead of
    // bleeding them into the next one. The quads themselves are submitted by
    // bgfxParticles::RenderDistortPass, which runs right after this call, so
    // the view here only binds and clears - 1:1 with the u_setrt + Clear block
    // at r4_rendertarget_phase_combine.cpp:420-433.
    bool DistortPass();
    // Forward phase target: the combine LDR output plus the scene depth and
    // nothing else, i.e. the bgfx twin of
    //   u_setrt(rt_Generic_0, 0, 0, HW.pBaseZB)
    // (r4_rendertarget_phase_combine.cpp:378-380), where the forward geometry
    // lands on the already combined, tone-mapped image with the level depth still
    // bound - the same attachment pair phase_wallmarks uses
    // (r4_rendertarget_phase_combine.cpp:794-799). Invalid when the HDR target or
    // the combine output is down, in which case the forward pass draws nothing.
    bgfx_frame_buffer_handle_t GetForwardFrameBuffer();
    // Screen-space sunshafts: mask generation out of the position G-buffer, three
    // blur ping-pong passes and the final combine over the combine/forward LDR
    // image, 1:1 with CRenderTarget::phase_sunshafts
    // (r4_rendertarget_phase_ss_sunshafts.cpp:3-160). Runs only under the
    // reference gate (phase_combine.cpp:448-451): no menu PP, ps_r_sun_shafts > 0,
    // no cubemap screenshot, sunshafts mode screen-space or combine. Returns
    // false (drawing nothing) when gated off or when a target or program is
    // unavailable; the SMAA edge pass then reads the plain combine output, so
    // the frame stays intact exactly as it was before this pass existed.
    bool SunshaftsPass();
    // Volumetric sun shafts, the ray-marched half of the OGSE sun-shaft feature and
    // a different pass from SunshaftsPass above: this one accumulates into rt_Generic_2
    // while the sun cascade runs (CRenderTarget::accum_direct_volumetric,
    // r4_rendertarget_accum_direct.cpp:1074-1216) and VolumetricCombinePass() below
    // tone-maps it over rt_Generic_0 / rt_Generic_1 (CRenderTarget::
    // phase_combine_volumetric, r4_rendertarget_phase_combine.cpp:806-842).
    // Called from AccumPass(), i.e. right after the sun accumulator draw and before
    // the point / spot draws, which is where the reference makes it: accum_direct
    // calls it at :673-674 from accum_direct_blend, and accum_direct_blend is
    // r4_R_render.cpp:520 - after render_sun_cascades (:515) and before
    // render_lights (:557).
    //
    // The gate is the reference's own, conjunct by conjunct:
    //   advancedpp && ps_r_sun_shafts > 0        accum_direct.cpp:673 (the caller)
    //   need_to_render_sunshafts()               :1078, r4_rendertarget.cpp:1354-1367
    //                                             = the two above plus
    //                                             envdesc.m_fSunShaftsIntensity >= 0.0001
    //   ps_sunshafts_mode == R2SS_VOLUMETRIC ||
    //       R2SS_COMBINE_SUNSHAFTS               :1081
    // advancedpp is the port's constant: this layer has no advancedpp switch and the
    // reference default is on (r4.cpp:0 / the shipped config), so the conjunct is a
    // no-op here, exactly as for SunshaftsPass's own gate above.
    // sub_phase is SE_SUN_FAR and only SE_SUN_FAR: the single caller passes
    // SE_SUN_FAR (:673-674), so the D3DCMP_GREATER arm of the ZFunc switch (:1198-1203)
    // is unreachable and the draw runs with D3DCMP_ALWAYS, i.e. no depth test here.
    void VolumetricSunPass();
    // CRenderTarget::phase_combine_volumetric (r4_rendertarget_phase_combine.cpp:
    // 806-842), reached from :392-393 under `if (m_bHasActiveVolumetric)`. The gate is
    // that flag alone, which VolumetricSunPass() sets - so the pair is either both on
    // or both off, exactly as in the reference. Writes the split-HDR pair
    // (gl_FragData[0] low, gl_FragData[1] high) into s_hdrGeneric0Fb, the same two
    // attachments combine_1 wrote.
    //
    // ORDER NOTE (documented deviation): the reference runs this BEFORE phase_bloom
    // (:392-393 vs :406), so its bright pass sees the volumetric in the high channel.
    // This port's order[] puts the bloom chain before kReservedVolumetricView (see the
    // note on kSunshaftsView), so the bright pass does not. The mode that reaches
    // this pass - R2SS_VOLUMETRIC or R2SS_COMBINE_SUNSHAFTS - is off by default
    // (ps_sunshafts_mode = 1 = R2SS_SCREEN_SPACE, bgfxRenderCompat.cpp:55 against the
    // enum at xrRender_console.h:260-265), so nothing changes for a shipped frame; the
    // note is here so a future move of the bloom block knows what it has to carry.
    bool VolumetricCombinePass();
    // The sunshafts output for the SMAA edge pass: the final-combine target when
    // SunshaftsPass ran this frame, the plain combine output otherwise - the bgfx
    // twin of reading rt_Generic_0 after phase_sunshafts copied rt_Generic into
    // it (:159).
    bgfx_texture_handle_t GetSunshaftsOutput();
    // Screen-space rain drops on the HUD glass (AXR CRenderTarget::PhaseRainDrops,
    // xrRender/rendertarget_raindrops.cpp:3-141, driven by the raindrops blender
    // and r3/ogsr_rain_drops.ps). Runs only under the full reference gate
    // (r4_rendertarget_phase_combine.cpp:548-549:
    //   if (ps_r2_postscreen_flags.test(R2FLAG_RAIN_DROPS) && !bWinterMode)
    //       PhaseRainDrops();
    // ) - R2FLAG_RAIN_DROPS is on by default (xrRender_console.cpp:363-367) and
    // the drops are suppressed in winter mode - plus the HUD glass is up and the
    // clear-mask process is off, and the eased rain_drops_factor is above zero
    // (the ~20 s step ramp with the 1 Hz shelter raycast, :28-89). Returns false
    // (drawing nothing) otherwise; the SMAA edge pass then reads the sunshafts
    // output as before, so the frame stays intact. Reads the combine LDR and
    // writes the refracted LDR into its own target - the bgfx twin of reading
    // rt_Generic_0 and writing dest_rt (rt_Color noMSAA, :115/:134-136) before
    // the CopyResource back into rt_Generic_0 (:139). The copy-back is skipped:
    // the SMAA edge pass reads the drops target directly when the pass ran.
    // ORDER NOTE (deliberate, documented deviation): the reference runs the
    // drops ahead of combine_2 (phase_combine.cpp:548-549 vs :570-657), so they
    // refract the pre-combine_2 low. This port fused combine_1+combine_2 into a
    // single combine pass, so there is no pre-combine_2 LDR to refract - the
    // drops refract the finished combine LDR instead, ahead of SMAA.
    bool RainDropsPass(uint16_t _width, uint16_t _height);
    // The combine-chain output for the SMAA edge pass: the drops target when
    // RainDropsPass ran this frame, the sunshafts output otherwise.
    bgfx_texture_handle_t GetPostCombineSource();
    // Rain-drops view: after the sunshafts slot, before the SMAA edge view -
    // the drops refract the finished combine LDR ahead of SMAA (see above).
    const bgfx_view_id_t kRainDropsView = 29;
    // Flagged post block (AXR r4_rendertarget_phase_combine.cpp:478-541): the
    // vignette, film grain, Anomaly LUT and chromatic aberration passes. All four
    // read and rewrite the SAME combine low channel (rt_Generic_0, blender_vignette.cpp:15
    // / blender_film_grain.cpp:17 / blender_lut.cpp:16 / blender_chromatic_aberration.cpp:16)
    // as a chain, so their relative order is load-bearing and is the reference one:
    //
    //   vignette  :479-483   (R_FLAG_VIGNETTE)
    //   film grain:486-487   (R_FLAG_FILM_GRAIN)
    //   [blur :493 -> ssfx bloom :496-502 -> LUT :505-506 -> DOF :508-509]  R4FLAG_SSS_ADDON
    //   chromatic :527-528   (R_FLAG_CHROMATIC_ABERRATION, after the SSS block)
    //   nightvision :537-538
    //
    // In the port the two implemented ones keep the reference slots and each pass
    // ping-pongs through its own target, so the film grain consumes the vignetted
    // image exactly as it does in R4 (the reference does it in place via
    // CopyResource back into rt_Generic_0, RenderTargetPhaseVignette.cpp:57).
    // Four ids, one per effect, so no two passes share a view - bgfx copies the
    // view->framebuffer binding once per frame (bgfx.cpp:2951) and a shared id
    // would send the second draw to the first one's target.
    const bgfx_view_id_t kVignetteView = 35;
    const bgfx_view_id_t kFilmGrainView = 20;
    const bgfx_view_id_t kLutView = 39;
    const bgfx_view_id_t kChromaticView = 40;
    // FXAA (AXR blender_fxaa.cpp + r4_rendertarget_phase_FXAA.cpp:4-29, reached
    // from r4_rendertarget_phase_combine.cpp:454-460):
    //   if (r2_aa_mode == 2) { PIX_EVENT(FXAA); phase_fxaa(); }
    // phase_fxaa reads rt_Generic_0 (blender_fxaa.cpp:17 s_base0 = r2_RT_generic0),
    // draws the full-screen quad into rt_Generic (:11 u_setrt(rt_Generic, ...)) and
    // copies the result back into rt_Generic_0 (:28 CopyResource) - i.e. every pass
    // after it in phase_combine reads the anti-aliased image. order[] puts it right
    // after the sunshafts slot and before the rain drops, exactly where the
    // reference has it (:448-452 sunshafts, :454-460 FXAA, :548-549 rain drops).
    const bgfx_view_id_t kFxaaView = 41;
    // HUD effects block (AXR r4_rendertarget_phase_combine.cpp:512-541, driven by
    // xrRender/rendertarget_phase_hud_effects.cpp / _hud_mask.cpp /
    // _nightvision.cpp). All seven phases read rt_Generic_0 (s_image) and rewrite it
    // in place, so each needs its own view: bgfx copies the view->framebuffer binding
    // once per frame and a shared id would send the second draw to the first one's
    // target. They ping-pong here for the same reason FlaggedPostPass does.
    //   :519-521 phase_hud_blood      R_FLAG_HUD_DYN_EFFECTS && IsActorAlive
    //   :522     phase_hud_power      (stamina)
    //   :523     phase_hud_bleeding
    //   :524     phase_hud_intoxication
    //   :527-528 phase_chrom_aberration (already ported, R_FLAG_CHROMATIC_ABERRATION)
    //   :531-534 phase_hud_mask       R_FLAG_HUD_MASK && HudGlassEnabled && IsActorAlive
    //   :534     phase_hud_frost      (same gate)
    //   :537-538 phase_nightvision    IsActorAlive && NightVisionEnabled &&
    //                                   NightVisionType > 0 && ps_r__ShaderNVG == 1
    //   :540     else nightvision_lum_factor = 0
    const bgfx_view_id_t kHudBloodView = 42;
    const bgfx_view_id_t kHudPowerView = 43;
    const bgfx_view_id_t kHudBleedingView = 44;
    const bgfx_view_id_t kHudIntoxicationView = 45;
    const bgfx_view_id_t kHudMaskView = 46;
    const bgfx_view_id_t kHudFrostView = 47;
    const bgfx_view_id_t kNightVisionView = 48;
    // Cut (AXR CRenderTarget::phase_cut, r4_rendertarget_phase_cut.cpp:3-51,
    // driven by blender_cut.cpp:14 and reached from r4_R_render.cpp:344-347):
    //   if (currentViewPort == SECONDARY_WEAPON_SCOPE) Target->phase_cut();
    // It clears the depth and draws the wpn_cut alpha mask over the SVP target, so
    // it runs before the scope geometry, not in the post chain. The port draws it
    // into its own target right after combine_2 - the only place a full-screen pass
    // can still see the SVP frame - and the SVP view then samples it.
    const bgfx_view_id_t kCutView = 49;
    // ---- The three screen-space blocks whose shaders the port already ships and
    // whose C++ did not call (ssfx_il, phase_dof above, ssfx_bloom) ----
    //
    // SSFX indirect light (AXR CRenderTarget::phase_ssfx_il,
    // r4_rendertarget_phase_ssao.cpp:163-300, driven by blender_blur.cpp:264-307,
    // reached from r4_rendertarget_phase_combine.cpp:131-135). Five draws plus the
    // rt_ssfx_prevPos refresh, and ONE VIEW PER DRAW - not per target: the blur
    // ping-pong re-enters rt_ssfx_temp2 and rt_ssfx_temp3 alternately
    // (:210/:232/:253/:274/:294), so two draws that share a target sit in
    // different places of the pass order and bgfx, which binds the framebuffer per
    // view and flushes a view as one unit, would run them both at the first one's
    // slot - the second reading a target the first has not written yet. The same
    // applies to the Anomaly bloom below, whose 16 draws interleave 13 targets.
    // The ids are numbered in pass order, so order[] stays the identity.
    const bgfx_view_id_t kSsfxIlView = 50;
    const bgfx_view_id_t kSsfxIlBlur1View = 51;
    const bgfx_view_id_t kSsfxIlBlur2View = 52;
    const bgfx_view_id_t kSsfxIlBlur3View = 53;
    const bgfx_view_id_t kSsfxIlBlur4View = 54;
    // rt_ssfx_prevPos: the CopyResource of rt_Position at the end of phase_combine
    // (r4_rendertarget_phase_combine.cpp:368-369), 1:1 in slot - it sits between
    // the rain last pass (:365) and render_forward (:374-388).
    const bgfx_view_id_t kSsfxPrevPosView = 55;
    // Anomaly bloom (AXR CRenderTarget::phase_ssfx_bloom,
    // r4_rendertarget_phase_bloom.cpp:342-509, driven by blender_bloom_build.cpp:
    // the 16 stub_screen_space elements at :149, :164, :199, :212, :225, :253,
    // :262, :272, :280, :289, :298, :322, :332, :342, :352, :362). Sixteen views,
    // one per draw, in the reference's pass order.
    const bgfx_view_id_t kSsfxBloomBuildView = 56;
    const bgfx_view_id_t kSsfxBloomLensView = 57;
    const bgfx_view_id_t kSsfxBloomLensBlurAView = 58;
    const bgfx_view_id_t kSsfxBloomLensBlurBView = 59;
    const bgfx_view_id_t kSsfxBloomDown2View = 60;
    const bgfx_view_id_t kSsfxBloomDown4View = 61;
    const bgfx_view_id_t kSsfxBloomDown8View = 62;
    const bgfx_view_id_t kSsfxBloomDown16View = 63;
    const bgfx_view_id_t kSsfxBloomDown32View = 64;
    const bgfx_view_id_t kSsfxBloomDown64View = 65;
    const bgfx_view_id_t kSsfxBloomUp32View = 66;
    const bgfx_view_id_t kSsfxBloomUp16View = 67;
    const bgfx_view_id_t kSsfxBloomUp8View = 68;
    const bgfx_view_id_t kSsfxBloomUp4View = 69;
    const bgfx_view_id_t kSsfxBloomUp2View = 70;
    const bgfx_view_id_t kSsfxBloomCombineView = 71;
    // Runs the flag-gated post block above over the combine LDR, in reference
    // order, and reports the resulting texture for the pass that follows (SMAA).
    // Reads GetPostCombineSource(), writes its own ping-pong targets, so the
    // SMAA edge pass has to read GetFlaggedPostOutput() instead. Each pass is
    // gated on the same R4 flag the reference gates it on and draws nothing when
    // the flag is off, which is what keeps the frame intact for the rest.
    bool FlaggedPostPass(uint16_t _width, uint16_t _height);
    // The combine-chain output for the SMAA edge pass, after the flagged post
    // block: the last pass that actually ran, else the pre-block source.
    bgfx_texture_handle_t GetFlaggedPostOutput();
    // FXAA, 1:1 with CRenderTarget::phase_fxaa
    // (r4_rendertarget_phase_FXAA.cpp:4-29, blender_fxaa.cpp:16-18). Runs only
    // under the reference gate `r2_aa_mode == 2`
    // (r4_rendertarget_phase_combine.cpp:455-460); the other two AA modes are
    // SMAA (:470-475) and DLAA (:463-467), i.e. the switch picks ONE of them, so
    // this pass returning false is what keeps SMAAPass from running twice.
    // Writes the anti-aliased image into its own full-res RGBA8 target - the
    // bgfx twin of phase_fxaa's u_setrt(rt_Generic) + CopyResource back into
    // rt_Generic_0 (:11/:28) - and GetPostCombineSource() then hands that target
    // out as the head of the chain, so the rain drops, the flagged post block and
    // SMAA all read the anti-aliased image exactly as they read rt_Generic_0 in
    // the reference.
    bool FxaaPass(uint16_t _width, uint16_t _height);
    // HUD block (AXR r4_rendertarget_phase_combine.cpp:512-541): the blood, power,
    // bleeding and intoxication overlays, the HUD mask and the frost, and the
    // night vision, in that reference order and under its gates
    // (!_menu_pp, GetActor(), IsCamFirstEye(), R_FLAG_HUD_DYN_EFFECTS /
    // R_FLAG_HUD_MASK / HudGlassEnabled / GetActorAliveStatus() /
    // GetActorNightvision() / GetNightvisionType() / ps_r__ShaderNVG == 1), with
    // the reference's nightvision_lum_factor = 0 reset on the else branch (:540).
    // The chromatic aberration (:527-528) is the one member that is NOT here: it is
    // already inside FlaggedPostPass, which the port runs under the same block.
    // Returns false when the whole block is gated off; the pass after it then reads
    // the pre-block source, so the frame stays intact.
    bool HudPass(uint16_t _width, uint16_t _height);
    // Cut mask (AXR r4_rendertarget_phase_cut.cpp:3-51), gated on
    // `currentViewPort == SECONDARY_WEAPON_SCOPE` (r4_R_render.cpp:344-347).
    // Draws the wpn_cut alpha mask (blender_cut.cpp:14-17, cut.ps) with
    // D3DCMP_ALWAYS and the depth cleared, which is what hides the main-camera
    // image behind the scope. Returns false outside the scope viewport, where the
    // reference never calls it.
    bool CutPass(uint16_t _width, uint16_t _height);
    // LDR post-process (AXR CRenderTarget::phase_pp,
    // r4_rendertarget_phase_PP.cpp:106-160, driven by postprocess.s): s_color
    // (rt_Color) to the backbuffer - gamma/brightness/contrast, noise and the
    // E[4] color-map path. Runs always: PP_Complex is TRUE by the HOLGER-HACK
    // (phase_combine.cpp:552). Returns false (drawing nothing) when the target
    // or program is unavailable; the frame then stays at the SMAA resolve
    // output in s_color instead of the backbuffer, i.e. present breaks - so
    // the resolve and the no-SMAA combine both fall back to the backbuffer
    // when s_color is down (see below).
    bool PpPass(uint16_t _width, uint16_t _height);
    // IRender_Target set_* hooks (r4_rendertarget.h:482-498): the engine drives
    // hit blur, sleepiness and color-map LUTs through these; phase_pp reads
    // them back in PpPass.
    void SetPpBlur(float f);
    void SetPpGray(float f);
    void SetPpDualityH(float f);
    void SetPpDualityV(float f);
    void SetPpNoise(float f);
    void SetPpNoiseScale(float f);
    void SetPpNoiseFps(float f);
    void SetPpColorBase(u32 f);
    void SetPpColorGray(u32 f);
    void SetPpColorAdd(const Fvector& f);
    void SetPpCmInfluence(float f);
    void SetPpCmInterpolate(float f);
    void SetPpCmTextures(const shared_str& tex0, const shared_str& tex1);
    // Post-process view: the last post-chain slot before the G-buffer
    // inspector - the backbuffer present lands here now, not in SMAA resolve.
    const bgfx_view_id_t kPpView = 30;

    // ---- SSFX indirect light ----
    // CRenderTarget::phase_ssfx_il (r4_rendertarget_phase_ssao.cpp:163-300) in
    // five draws: the IL itself into rt_ssfx_temp2, then four blur passes with
    // blur_setup.y = 0.25 / 0.5 / 0.75 / 1.0 ping-ponging rt_ssfx_temp2 and
    // rt_ssfx_temp3 and ending back in rt_ssfx_temp2. Runs only under the
    // reference gate `RImplementation.o.ssfx_il && ps_ssfx_il.y > 0`
    // (r4_rendertarget_phase_combine.cpp:131-135); o.ssfx_il is the reference's
    // `FS.exist(r3\ssfx_il.ps)` test (r4.cpp:414), which the port answers with
    // the file it ships (ssfx_il_ps.sc), so the gate reduces to ps_ssfx_il.y > 0.
    // Returns false (drawing nothing) when gated off or when a target or program
    // is unavailable. The output is consumed: the reference binds it to the combine
    // as ssfx_il (blender_combine.cpp:45), and hmodel_ps.sc is where the port's
    // combine reads it - combine_1.ps:171, on the sampler stage between the two
    // cube stages and s_occ. AmbientPass() asks for it under the same gate and
    // falls back to the 1x1 black the reference's own pre-gate clear leaves in
    // rt_ssfx_temp2 (r4_rendertarget_phase_combine.cpp:122-123).
    bool SsfxIlPass();
    // rt_ssfx_prevPos = rt_Position (r4_rendertarget_phase_combine.cpp:368-369),
    // the frame of reference the ssfx_il temporal blend disoccludes against
    // (ssfx_il.ps:151/:157). The reference does it with CopyResource; bgfx has no
    // blit in this C API, so it is a full-screen copy pass (copy_ps.sc over
    // stub_screen_space_vs.sc) into a target of its own, written every frame at
    // the reference's slot. Returns false when the target, the program or the
    // position G-buffer is unavailable; ssfx_il then samples last frame's value,
    // which is the same state the reference is in on the first frame.
    bool SsfxPrevPosPass();
    // The blurred indirect light (rt_ssfx_temp2 after the fourth blur), or an
    // invalid handle when the phase did not run.
    bgfx_texture_handle_t GetSsfxIlTexture();
    // The unblurred IL of the previous frame (the reference's rt_ssfx_il), which
    // the next SsfxIlPass reads as its temporal history.
    bgfx_texture_handle_t GetSsfxIlHistory();
    // rt_ssfx_prevPos for the disocclusion test; a 1x1 zero texture when the
    // refresh pass has not run, i.e. prev_P.z == 0 and the reference's
    // abs(1 - P.z / prev_P.z) saturates - the same degenerate first frame.
    bgfx_texture_handle_t GetSsfxPrevPosTexture();

    // ---- Depth of field ----
    // CRenderTarget::phase_dof (xrRender/rendertarget_phase_dof.cpp:3-77,
    // depth_of_field_ps.sc) in one draw, gated exactly as the reference does:
    //   if (ps_r4_shaders_flags.test(R4FLAG_SSS_ADDON)) { ... if (ps_r2_ls_flags
    //       .test(R2FLAG_DOF)) phase_dof(); }
    // (r4_rendertarget_phase_combine.cpp:489-510). Neither flag is in the port's
    // defaults (xrRender_console.cpp:406 ships R4FLAG_ES_ADDON only), so the pass
    // is off by default, 1:1 with the reference build. Returns false when gated
    // off or when a target or program is unavailable; GetPostCombineSource() then
    // hands out the pre-DOF image and the frame stays intact.
    bool DofPass(uint16_t _width, uint16_t _height);
    // The DOF output when DofPass ran this frame, else the pre-DOF chain head.
    bgfx_texture_handle_t GetDofOutput();

    // ---- Anomaly bloom ----
    // CRenderTarget::phase_ssfx_bloom (r4_rendertarget_phase_bloom.cpp:342-509)
    // in the reference's sixteen draws: the build into rt_ssfx_bloom1, the lens
    // build plus its two blurs, the six downsamples (/2../64), the five upsamples
    // (back to /2) and the combine back into rt_ssfx_bloom1. Gated as at
    // r4_rendertarget_phase_combine.cpp:496-502:
    //   if (RImplementation.o.ssfx_bloom && RImplementation.o.dx11_ss_bloom)
    //   { if (Render->currentViewPort == MAIN_VIEWPORT) phase_ssfx_bloom(); else
    //       ClearRenderTargetView(rt_ssfx_bloom1); }
    // with o.dx11_ss_bloom = ps_r4_shaders_flags.test(R4FLAG_SS_BLOOM)
    // (r4.cpp:369) - another flag the port does not set by default - and
    // o.ssfx_bloom the FS.exist test of r4.cpp:415, which the five shipped .sc
    // files answer. Returns false when gated off or when a target, a program or
    // one of the three overlay sheets is unavailable. The output is produced but
    // not consumed yet: the reference binds it to the combine as s_ssfx_bloom
    // (blender_combine.cpp:46) and no port combine shader samples that name.
    bool SsfxBloomPass(uint16_t _width, uint16_t _height);
    // The Anomaly bloom (rt_ssfx_bloom1) when SsfxBloomPass ran this frame, else an
    // invalid handle - no pass in the port reads it yet.
    bgfx_texture_handle_t GetSsfxBloomTexture();

    // ---- Hardware occlusion query ----
    // The GPU-side half of CRender::occq_begin / occq_end (bgfxRenderCompat.cpp), which
    // is the R_occlusion of archive_sourse/Layers/xrRender/r__occlusion.cpp behind the
    // CRender entry points r4.h:253-256 forward to it.
    //
    // The reference's occq fill is CBlender_light_occq (blender_light_occq.cpp:16,
    // r_Pass("dumb", "dumb", ...)) rasterizing s_volume against the scene depth and the
    // 0x01 coverage stencil phase_occq sets (r4_rendertarget_phase_occq.cpp:11). What
    // this port hands out is that pair of stages plus a unit cube the caller scales to
    // the volume - the port has no per-light mesh, its accumulators are per pixel
    // (accum_base_ps.sc).
    //
    // Returns false - and the caller must then report "visible" - when the scene target
    // has no stencil plane (HasHdrStencil(), i.e. the depth format is not D24S8/D32FS8:
    // the ">= 1" test would reject every fragment and cull every light), or when the
    // program or the buffers could not be built.
    bool bgfxOccqResourcesGet(bgfx_program_handle_t& _prog, bgfx_vertex_buffer_handle_t& _vb,
        bgfx_index_buffer_handle_t& _ib, bgfx_vertex_layout_handle_t& _layout);
    // Vertices / indices of that cube, so the caller can bind it without repeating the numbers.
    const float* bgfxOccqCubeVertices(u32& _numVertices);
    const u16* bgfxOccqCubeIndices(u32& _numIndices);
}
