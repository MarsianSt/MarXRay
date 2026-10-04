#include "stdafx.h"
#pragma hdrstop

#include "bgfxHDR.h"
#include "bgfxSunCascades.h"
#include "Light_Render_Direct.h"
#include "SMAP_Allocator.h"
#include "../bgfxShaderCompiler.h"
#include "../bgfxUIShader.h"
#include "../bgfxRenderInterface.h"
#include "../../../xrEngine/device.h"
#include "../../../xrEngine/x_ray.h"
#include "../../../xrEngine/IGame_Persistent.h"
#include "../../../xrEngine/IGame_Level.h"
#include "../../../xrEngine/Environment.h"
#include "../bgfxEnvironmentRender.h"
#include "../bgfxLensFlareRender.h"
#include "../../../xrEngine/DiscordRichPresense.h"

#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <vector>

// ps_r__ShaderNVG, the night-vision shader switch the HUD block gates on
// (r4_rendertarget_phase_combine.cpp:537, ENGINE_API extern next to ps_ssfx_il at
// :10 of the same file). Its definition lives in xrEngine/xr_ioc_cmd.cpp:709
// (default 0, i.e. night vision off) - the engine library this project links.
extern ENGINE_API int ps_r__ShaderNVG;

// The three screen-space blocks whose .sc files the port ships and whose C++ did
// not call (phase_ssfx_il, phase_dof, phase_ssfx_bloom). Their console vectors,
// xrEngine/xr_ioc_cmd.cpp:514-515 and :522-523.
extern ENGINE_API Fvector4 ps_ssfx_il;         // Res | Int | Vibrance | Blur
extern ENGINE_API Fvector4 ps_ssfx_il_setup1;  // Distance | HUD | Flora | -
extern ENGINE_API Fvector4 ps_ssfx_bloom_1;   // Threshold | Exposure | - | Sky
extern ENGINE_API Fvector4 ps_ssfx_bloom_2;   // Blur Radius | Vibrance | Lens | Dirt

// ps_ssfx_volumetric, the OGSE volumetric shafts vector (xrRender_console.cpp:1404,
// default (0, 0, 1.0, 1.0)). accum_volumetric_sun.ps:34/:52-55 and
// combine_volumetric.ps:87/:10 read it; light.h:12 declares the same extern for the
// light classes, and the definition is in the engine library this project links.
extern ENGINE_API Fvector4 ps_ssfx_volumetric;

namespace
{
    bgfx_frame_buffer_handle_t s_hdrFb = BGFX_INVALID_HANDLE;
    // Albedo + scene depth only: CRenderTarget::phase_wallmarks binds rt_Color as
    // the single colour target and leaves slots 1 and 2 unbound
    // (r4_rendertarget_phase_combine.cpp:794-799), so the wallmark multiply must
    // not be able to reach the position and packed G-buffer.
    bgfx_frame_buffer_handle_t s_hdrAlbedoFb = BGFX_INVALID_HANDLE;
    bgfx_texture_handle_t s_hdrColor = BGFX_INVALID_HANDLE;
    bgfx_texture_handle_t s_hdrPosition = BGFX_INVALID_HANDLE;
    bgfx_texture_handle_t s_hdrGbuf = BGFX_INVALID_HANDLE;
    bgfx_texture_handle_t s_hdrDepth = BGFX_INVALID_HANDLE;
    bgfx_program_handle_t s_combineProgram = BGFX_INVALID_HANDLE;
    // combine_2_naa (AXR blender_combine.cpp:63-160, r4_rendertarget_phase_combine.cpp
    // :557-657): the LATER of the two reference combine passes. It reads the low
    // channel combine_1 wrote (s_image = rt_Generic_0), the bloom the bright pass left
    // in rt_Bloom_1 and the distortion mask, and produces the final LDR image. It is a
    // pass of its own because phase_bloom (:406) runs between the two combines.
    bgfx_program_handle_t s_combine2Program = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_hdrSampler = BGFX_INVALID_HANDLE;
    // combine_2_naa_ps.sc:9 declares SAMPLER2D(s_image, 0), NOT s_hdr - s_hdr is
    // combine_1_ps.sc:10. bgfx resolves a sampler's regIndex by NAME inside the bound
    // program, so the combine_2 input needs its own uniform handle called "s_image";
    // reusing s_hdrSampler left the slot-0 sampler register unset and the whole LDR
    // frame black (combine_2 is the last LDR pass). blender_combine.cpp:65/:94
    // confirms the reference name is s_image.
    bgfx_uniform_handle_t s_combine2ImageSampler = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_tonemapSampler = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_positionSampler = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_bloomSampler = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_distortSampler = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_exposure = BGFX_INVALID_HANDLE;
    // AXR r3 fog globals (game_unpacked/shaders/r3 -> Blender_Recorder_StandartBinding.cpp).
    // u_view is NOT here on purpose: bgfx_shader.sh already declares it as a predefined
    // per-view uniform, fed by bgfx_set_view_transform on kCombineView (it mirrors the
    // m_v2w / m_inv_V matrix that compute_height_fog and combine_1.ps:194 read).
    bgfx_uniform_handle_t s_fogParams = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_fogColor = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_lowlandFogParams = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_sunDir = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_sunColor = BGFX_INVALID_HANDLE;
    // Ldynamic_dir in the mask's own spelling - the intensity-scaled sun direction
    // accum_sun_mask_nomsaa_ps.sc reads, which is NOT the u_sunDir the accumulators
    // take. Filled by SetEnvironmentUniforms() from the same two values; see the
    // note there and SunMaskPass().
    bgfx_uniform_handle_t s_sunMaskDir = BGFX_INVALID_HANDLE;
    // o.sunstatic switch for the resolve (combine_1.ps:105-117 vs accum_sun_near).
    // Fed from the local r2_sun_static copy (default FALSE); the definition
    // lives in bgfxRenderCompat.cpp with the other unlinked console mirrors.
    bgfx_uniform_handle_t s_sunStatic = BGFX_INVALID_HANDLE;
    // L_spec for the sun, i.e. Ldynamic_color.w in the accumulators
    // (accum_point.cpp:105 / accum_spot.cpp:151, r2_types.h:160-172, defaults
    // xrRender_console.cpp:373-374). combine_1.ps:106 hands the same Ldynamic
    // colour to calc_rough through this slot (pbr_brdf.h:116), and
    // lmodel.h:116 multiplies specular by it - so a zero here silently kills
    // the sun's specular while leaving roughpow at the reference 0.5.
    bgfx_uniform_handle_t s_sunSpec = BGFX_INVALID_HANDLE;
    // combine_2 vanilla tail (combine_2_naa.ps, mblur.h, img_corrections.h):
    // motion matrices, blur scale, post-screen switches, img/cg grading,
    // r_color_drag and the grain clock.
    bgfx_uniform_handle_t s_mCurrent = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_mPrevious = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_mBlur = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_ppFlags = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_ppImg = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_ppCg = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_colorDrag = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_ppTime = BGFX_INVALID_HANDLE;

    // Sun shadow map (AXR r2_RT_smap_depth, r4_rendertarget.cpp:636: smapsize x
    // smapsize, HW_smap_FORMAT = D32F_LOCKABLE under r4.cpp:221). bgfx has no
    // comparison sampler on this backend, so the port stores the light-space depth
    // in a colour target - the reference's own non-HW branch, whose target is
    // r2_RT_smap_surf in D3DFMT_R32F (r4_rendertarget.cpp:698-699) and whose
    // writer is shadow_direct_base.ps:11 `return I.depth`. A real depth
    // attachment sits next to it so the "nearest caster wins" resolution the D32F
    // map gets from its own depth test happens here too; the resolve compares by
    // hand (accum_sun_near_ps.sc, shadow_smap_test).
    bgfx_frame_buffer_handle_t s_shadowFb = BGFX_INVALID_HANDLE;
    bgfx_texture_handle_t s_shadowDepth = BGFX_INVALID_HANDLE;
    bgfx_texture_handle_t s_shadowMap = BGFX_INVALID_HANDLE;
    // The three cascade targets. r4_R_render.cpp:509-514 takes the
    // render_sun_cascades() arm, so there are three maps per frame with three
    // different caster fits (r2_R_sun.cpp:1030 render_sun_cascade, called once per
    // cascade from :1023-1024); the reference reuses one r2_RT_smap_depth and clears
    // it per cascade, which bgfx cannot do between sub-passes of one world walk, so
    // each cascade keeps its own target and the walk fills all three at once.
    // s_shadowMap / s_shadowFb above are element 0 (NEAR) and stay the names the
    // spot atlas and the min/max reduction already use.
    bgfx_frame_buffer_handle_t s_sunSmapFb[3] =
        { BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE };
    bgfx_texture_handle_t s_sunSmapDepth[3] =
        { BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE };
    bgfx_texture_handle_t s_sunSmap[3] =
        { BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE };
    // The cascade fits themselves, r2_R_sun.cpp:1003-1014 init_cacades +
    // :1327-1357 init_cascades, and the per-frame xform of r2_R_sun.cpp:1242.
    sun::cascade s_sunCascade[3];
    bool s_sunCascadeValid[3] = { false, false, false };
    bool s_sunCascadeInitDone = false;
    // accum_direct_cascade's own geometry: r4_rendertarget_accum_direct.cpp:8-29.
    // The eight corners are the cube the cascade volume is, in cascade NDC (x/y +-1,
    // z 0.7 at the cut face and +1 at the far one), and the twelve triangles are that
    // cube's hull - which is what limits the accumulation to the cascade. The reference
    // transforms them by inv(m_sun_cascades[i].xform) (accum_direct.cpp:515-528) and
    // lets mProject * mView do the rest; here the same product is the view transform,
    // so the vertices go in untransformed and bgfx applies inverse(cull_xform) first.
    static const float s_sunCuboidVerts[bgfxHDR::kSunCuboidNumVerts * 3] =
    {
        -1.0f, -1.0f,  0.7f,    -1.0f, -1.0f,  1.0f,
        -1.0f,  1.0f,  1.0f,    -1.0f,  1.0f,  0.7f,
         1.0f,  1.0f,  1.0f,     1.0f,  1.0f,  0.7f,
         1.0f, -1.0f,  1.0f,     1.0f, -1.0f,  0.7f,
    };
    static const u16 s_sunCuboidIdx[bgfxHDR::kSunCuboidNumIdx] =
    {
        3, 2, 1,    3, 1, 0,    7, 6, 5,    5, 6, 4,
        3, 5, 2,    4, 2, 5,    1, 6, 7,    7, 0, 1,
        5, 3, 0,    7, 5, 0,    1, 4, 6,    2, 4, 1,
    };
    // The cascade accumulation pair: accumulation_sun.vs (the world-space volume stage,
    // r4_rendertarget_accum_direct.cpp:511-529) with accum_sun_near.ps. The full-screen
    // variant of the same pass is combine_1_vs.sc + accum_sun_near_ps.sc, which is what
    // the single-map arm used; this one is the volume.
    bgfx_program_handle_t s_accumSunCascadeProgram = BGFX_INVALID_HANDLE;
    bgfx_vertex_buffer_handle_t s_sunCuboidVb = BGFX_INVALID_HANDLE;
    bgfx_index_buffer_handle_t s_sunCuboidIb = BGFX_INVALID_HANDLE;
    bgfx_vertex_layout_handle_t s_sunCuboidLayout = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_texgen = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_texgenJ = BGFX_INVALID_HANDLE;
    bgfx_program_handle_t s_shadowProgram = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_smapSampler = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_shadowMat = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_shadowParams = BGFX_INVALID_HANDLE;
    // 1 between ShadowBegin() and ShadowEnd(), i.e. while the world walk is casting.
    // bgfxRenderCompat.cpp reads it to pick the shadow program and view.
    bool s_shadowPassActive = false;
    // 1 once a map has been rendered into this frame, so the resolve knows whether
    // s_smap holds anything. Reset by ShadowBegin() on the next frame.
    bool s_shadowMapValid = false;
    // Spot shadow-map atlas (kSpotSmapView): same 2048 R32F + depth layout as
    // the sun map above, own target so the sun map survives the spot clear.
    //
    // One atlas per smap_ID, not one per frame. The reference reuses the single
    // rt_smap_depth but clears it once per group and accumulates that group before the
    // next clear (r2_R_lights.cpp:125 phase_smap_spot_clear inside the
    // `while (LP.v_shadowed.size())` loop, :185 phase_accumulator + :191-271 the
    // accumulation of the very group that was just drawn). bgfx submits the whole frame
    // before any view runs, so the interleaving is not available here: each group keeps
    // its own atlas instead, which reproduces the reference's outcome (group N's maps
    // are intact when group N is accumulated) without a stencil or a clear in the
    // middle of a view.
    // r2_R_lights.cpp:77 loops smap_ID until every light is placed, so the count is a
    // function of the scene. kMaxSpotSmaps is this layer's capacity, not the
    // reference's: SpotSmapCollect() logs when a light is left without a slot.
    const u32 kMaxSpotSmaps = 4;
    bgfx_frame_buffer_handle_t s_spotSmapFb[kMaxSpotSmaps] = {};
    bgfx_texture_handle_t s_spotSmapDepth[kMaxSpotSmaps] = {};
    bgfx_texture_handle_t s_spotSmap[kMaxSpotSmaps] = {};
    // The smap_ID whose atlas kSpotSmapView is currently pointed at, i.e. the group
    // SpotSmapSpot() is filling. Reset by SpotSmapBegin() to a value no smap_ID can
    // take, so the first light of the walk opens its group's atlas.
    u16 s_spotSmapGroup = 0xffff;
    // 1 between SpotSmapBegin() and SpotSmapEnd().
    bool s_spotSmapActive = false;
    // This frame's packed shadowed spot/omnipart lights. r2_R_lights.cpp:70-100 packs
    // them in decreasing smap area (pred_area, :3-8) one atlas at a time and reverses
    // the result, so lights that share an smap_ID are contiguous - which is what lets
    // SpotSmapSpot() open a new atlas on a group change and lets the accumulators bind
    // one atlas per run. Valid between SpotSmapCollect() and the next frame's collect.
    xr_vector<light*> s_spotShadowed;
    // smap_ID per entry of s_spotShadowed (light::vis.smap_ID), kept in step so the
    // accumulators can bind the atlas of a run without walking the lights again.
    xr_vector<u16> s_spotShadowedGroup;

    // Screen-space ambient occlusion, the AXR r2_RT_ssao_temp
    // (r4_rendertarget.cpp:861, D3DFMT_R16F) written by CRenderTarget::phase_ssao
    // (r4_rendertarget_phase_ssao.cpp:12-105) through the element 0 of
    // CBlender_SSAO_noMSAA (blender_ssao.cpp:16). The reference allocates the
    // target full-res and renders into a viewport of dwWidth/2 x dwHeight/2
    // (r4_rendertarget_phase_ssao.cpp:52-55), i.e. the occlusion is computed at
    // half resolution and read back magnified 2x, which is what a half-res target
    // plus a full-res tc in the consumer is; see GetSsaoTexture().
    bgfx_frame_buffer_handle_t s_ssaoFb = BGFX_INVALID_HANDLE;
    bgfx_texture_handle_t s_ssao = BGFX_INVALID_HANDLE;
    bgfx_program_handle_t s_ssaoProgram = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_ssaoPositionSampler = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_ssaoGbufSampler = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_ssaoJitterSampler = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_ssaoNoiseTileFactor = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_ssaoKernelSize = BGFX_INVALID_HANDLE;
    bgfx_vertex_layout_t s_ssaoLayout = {};
    bool s_ssaoLayoutReady = false;
    // 1 when this frame's SSAO pass ran, so the resolve knows whether s_occ holds
    // a value or the neutral 1.0 it falls back to.
    bool s_ssaoOk = false;
    // 1x1 texture holding that neutral 1.0, handed out by GetSsaoTexture() when
    // the pass could not run this frame.
    bgfx_texture_handle_t s_ssaoFallback = BGFX_INVALID_HANDLE;
    // jitter0, the SSAO dither texture. TEX_jitter = 64 (r2_types.h:118).
    bgfx_texture_handle_t s_ssaoJitter = BGFX_INVALID_HANDLE;

    // Stage-2 lighting resolve (combine_1_nomsaa_ps.sc). Reads the three G-buffer
    // attachments and writes the lit HDR image into its own full-res target, so
    // the pass never samples the texture it renders into. s_resolveOk is the
    // per-frame switch the post chain uses to decide between the two: the
    // resolve runs at kResolveView, i.e. after every consumer has already
    // sampled, so the flag is read while the frame is still being submitted and
    // bgfx has not reached the view yet.
    bgfx_frame_buffer_handle_t s_hdrLitFb = BGFX_INVALID_HANDLE;
    bgfx_texture_handle_t s_hdrLit = BGFX_INVALID_HANDLE;
    bgfx_program_handle_t s_resolveProgram = BGFX_INVALID_HANDLE;
    // rt_Accumulator, the AXR r2_RT_accum (r4_rendertarget.cpp:456/466/471/477,
    // created as D3DFMT_A16B16G16R16F, i.e. 16F per channel with 16F alpha). The
    // reference's whole accum family adds into it with BLEND ADD and the combine
    // reads it back as s_accumulator (blender_combine.cpp:34): the sun cascade
    // (r4_rendertarget_accum_direct.cpp:685), the point / spot volumes
    // (r4_R_lights.cpp:191-271) and the indirect term. bgfx binds the framebuffer
    // per view, so the two draws that share this target share one view and are
    // submitted back to back with the additive state.
    bgfx_frame_buffer_handle_t s_hdrAccumFb = BGFX_INVALID_HANDLE;
    bgfx_texture_handle_t s_hdrAccum = BGFX_INVALID_HANDLE;
    // The ambient half, hdiffuse. A target of its own because the reference builds
    // it inside the combine and scales it by the SSAO factor there
    // (combine_1.ps:166 and :183) - it has to be finished before the sum at :187
    // and well before tonemap() at :213. Same format policy as the accumulator.
    bgfx_frame_buffer_handle_t s_hdrAmbientFb = BGFX_INVALID_HANDLE;
    bgfx_texture_handle_t s_hdrAmbient = BGFX_INVALID_HANDLE;
    // accum_sun_near_ps.sc (accum_sun_near.ps) and accum_base_ps.sc (accum_base.ps
    // over the volumes accum_point / accum_spot draw) - the reference's two
    // non-MSAA accumulator programs, blender_light_direct.cpp:24 and
    // blender_light_point.cpp:28 / blender_light_spot.cpp:28.
    bgfx_program_handle_t s_accumSunProgram = BGFX_INVALID_HANDLE;
    // The min/max flavour of the same element, i.e. blender_light_direct.cpp:110
    // "accum_sun_near_nomsaa_minmax" - which r4_rendertarget_accum_direct.cpp:41-42
    // selects for SE_SUN_NEAR whenever use_minmax_sm_this_frame() holds, i.e. when
    // ps_r3_minmax_sm is not MMSM_OFF (r4.cpp:1460, r4_rendertarget.cpp:1369-1393).
    // At the shipped ps_r3_minmax_sm = 0 the reference never selects it; see
    // UseSunMinmax().
    bgfx_program_handle_t s_accumSunMinmaxProgram = BGFX_INVALID_HANDLE;
    // SE_MASK_DIRECT, the direct-sun stencil mask: accum_sun_mask_nomsaa
    // (blender_light_mask.cpp:36, r_Pass "stub_notransform_t" /
    // "accum_sun_mask_nomsaa"). See SunMaskPass() for what it is for and why the
    // _nomsaa permutation is the one a single-sampled build compiles
    // (MSAA_OPTIMIZATION = 0, the flag the wrapper #undefines).
    bgfx_program_handle_t s_accumSunMaskProgram = BGFX_INVALID_HANDLE;
    // r2_RT_smap_depth_minmax (r4_rendertarget.cpp:640, D3DFMT_R32F at
    // ps_r2_smapsize / 4) and its producer, create_minmax_sm_ps.sc =
    // CBlender_createminmax (dx11MinMaxSMBlender.cpp:11-18).
    bgfx_frame_buffer_handle_t s_smapMinmaxFb = BGFX_INVALID_HANDLE;
    bgfx_texture_handle_t s_smapMinmax = BGFX_INVALID_HANDLE;
    bgfx_program_handle_t s_minmaxProgram = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_smapMinmaxSampler = BGFX_INVALID_HANDLE;
    bgfx_program_handle_t s_accumBaseProgram = BGFX_INVALID_HANDLE;
    // The six convex-light class programs, one per (omni/spot) x (element the
    // reference picks per light at r4_rendertarget_accum_point.cpp:92-100 and
    // r4_rendertarget_accum_spot.cpp:134-142). In R4 they are six elements of two
    // blenders - CBlender_accum_point (blender_light_point.cpp:28/:47/:75/:103)
    // and CBlender_accum_spot (blender_light_spot.cpp:28/:48/:77/:105) - and the
    // reference picks between them per light, not per frame. Each is the same
    // accum_base.ps body under a different compile-time permutation of the
    // USE_SHADOW / USE_LMAP / USE_LMAPXFORM defines (shaders_r4_dead/r3/
    // accum_omni_*.ps and accum_spot_*.ps are one- or two-line wrappers around
    // accum_base.ps), so this port keeps one program per permutation and selects
    // it exactly where the reference selects the element:
    //   POINT  (accum_point.cpp:92-100)  UNSHADOWED -> omni_unshadowed
    //                                     NORMAL     -> omni_normal
    //                                     FULLSIZE   -> omni_normal   (blender_light_point.cpp:75
    //                                                                        reuses accum_omni_normal
    //                                                                        for SE_L_FULLSIZE)
    //                                     TRANSLUENT -> omni_translucent
    //   SPOT   (accum_spot.cpp:134-142)  UNSHADOWED -> spot_unshadowed
    //                                     NORMAL     -> spot_normal
    //                                     FULLSIZE   -> spot_fullsize  (SE_L_TRANSLUENT reuses it too,
    //                                                                        blender_light_spot.cpp:105)
    //                                     TRANSLUENT -> spot_fullsize
    // s_accumBaseProgram stays the fallback and the program for SE_L_FILL's absence:
    // it is the USE_LMAP + USE_LMAPXFORM permutation (accum_spot_normal's own set).
    bgfx_program_handle_t s_accumOmniUnshadowedProgram = BGFX_INVALID_HANDLE;
    bgfx_program_handle_t s_accumOmniNormalProgram = BGFX_INVALID_HANDLE;
    bgfx_program_handle_t s_accumOmniTranslucentProgram = BGFX_INVALID_HANDLE;
    bgfx_program_handle_t s_accumSpotUnshadowedProgram = BGFX_INVALID_HANDLE;
    bgfx_program_handle_t s_accumSpotNormalProgram = BGFX_INVALID_HANDLE;
    bgfx_program_handle_t s_accumSpotFullsizeProgram = BGFX_INVALID_HANDLE;
    // The R4 element ids of r2_types.h:131-135, verbatim, as they appear in
    // RCache.set_Element(shader->E[_id]).
    enum EAccumLightElement
    {
        kAccumLElementFill = 0,
        kAccumLElementUnshadowed = 1,
        kAccumLElementNormal = 2,
        kAccumLElementFullsize = 3,
        kAccumLElementTransluent = 4,
    };
    // hmodel_ps.sc, the diffuse half of combine_1.ps:166.
    bgfx_program_handle_t s_ambientProgram = BGFX_INVALID_HANDLE;
    // The two inputs the final sum reads. They have no counterpart in the fused
    // resolve - the one pass it replaced computed every term itself - so unlike
    // every other sampler of the three programs these two uniforms are new.
    bgfx_uniform_handle_t s_accumSampler = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_ambientSampler = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_litSampler = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_litPositionSampler = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_litGbufSampler = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_litOccSampler = BGFX_INVALID_HANDLE;
    // ssfx_il, the screen-space indirect light combine_1.ps:171 samples on sampler
    // stage 5, and its ssfx_il_setup vector (combine_1.ps:59). Bound only by
    // AmbientPass(), because hmodel_ps.sc is the only one of the three lighting
    // programs that carries the term.
    bgfx_uniform_handle_t s_ssfxIlSampler = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_ssfxIlSetup = BGFX_INVALID_HANDLE;
    // The 1x1 black the IL tap falls back to while the phase is gated off, i.e.
    // the {0,0,0,1} clear r4_rendertarget_phase_combine.cpp:122-123 does on
    // rt_ssfx_temp2 ahead of the `ps_ssfx_il.y > 0` test at :131. Zero is the
    // neutral of the whole arm: combine_1.ps:174/179 turn a zero sample into
    // lerp(1, 0, 0) == 1, so hdiffuse comes out unchanged.
    bgfx_texture_handle_t s_ssfxIlFallback = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_hemiColor = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_ambientColor = BGFX_INVALID_HANDLE;
    // Anomaly ambient cube, the env_s0 / env_s1 pair of hmodel.h:14-15. Sampler
    // stages 3 and 4 (0-2 are the three G-buffer attachments) and the 0/1 switch
    // that keeps the pre-cube constant alive while neither cube is bound, i.e.
    // while the level has no <sky_texture>#small env cube at all.
    bgfx_uniform_handle_t s_envCube0 = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_envCube1 = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_cubeValid = BGFX_INVALID_HANDLE;
    bgfx_vertex_layout_t s_resolveLayout = {};
    bool s_resolveLayoutReady = false;
    bool s_resolveOk = false;
    // Dynamic point / spot accumulators (AXR accum_omni_unshadowed.ps /
    // accum_base.ps, accumulated by CRenderTarget::accum_point / accum_spot). The
    // reference draws one volume per light and adds it into rt_Accumulator; bgfx has
    // neither stencil nor a per-light pass, so the resolve reads the light list as
    // three vec4 per light and evaluates the same volumes per pixel
    // (accum_base_ps.sc).
    //
    // Two numbers, not one. accum_base_ps.sc:37 hardcodes
    // `#define MAX_DYN_LIGHTS 32`, and the shaders are read-only, so 32 is the
    // batch: SetDynamicLightUniforms/SubmitDynamicLights feed the list in
    // batches of that size, each its own additive submit into the same
    // rt_Accumulator, which sums the per-light terms - so batching is
    // arithmetically the same single accumulation, and the reference's
    // per-frame ceiling is reachable without touching the shader.
    //
    // That ceiling is 127: r4_rendertarget_accum_point.cpp:48-51, the stencil
    // mask comment - the light id IS the stencil value and 0x01 is the scene
    // mask, so ids stop fitting in a byte at 127.
    const u32 kLightBatch = 32;    // accum_base_ps.sc:37 MAX_DYN_LIGHTS
    const u32 kMaxDynamicLights = 128;   // the reference's 127-light stencil range
    bgfx_uniform_handle_t s_lightCount = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_lights = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_lightParams = BGFX_INVALID_HANDLE;
    std::vector<float> s_lightData;       // 3 * kMaxDynamicLights vec4
    std::vector<float> s_lightParamData;  // 1 * kMaxDynamicLights vec4
    // Per-light spot m_Shadow matrices (r4_rendertarget_accum_spot.cpp:89-101),
    // column-major for the u_spotShadow mat4 array. Zero for lights without a
    // shadow map; only read when the matching u_lightParams.z is 1.
    bgfx_uniform_handle_t s_spotShadowMat = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_spotSmapSampler = BGFX_INVALID_HANDLE;
    std::vector<float> s_spotShadowData;  // kMaxDynamicLights mat4
    // The R4 element each collected light accumulates through, i.e. the _id of
    // r4_rendertarget_accum_point.cpp:92-100 / accum_spot.cpp:134-142, in the same
    // uniform-array order as s_dynLightGroup below. SubmitDynamicLights() splits its
    // batches on it so a draw always carries the class the reference would have
    // picked for those lights.
    xr_vector<u8> s_dynLightElem;
    // accum_indirect_ps.sc (accum_indirect.ps), the CBlender_accum_reflected element
    // (blender_light_reflected.cpp:15). Its sources are not lights but the per-photon
    // area lights CRender::render_indirect synthesises out of light::indirect
    // (r2_R_lights.cpp:277-311), so it gets its own list and never enters u_lights.
    // Three vec4 per photon, the same interleaving as u_lights and for the same
    // reason: [0] Ldynamic_pos, [1] Ldynamic_color, [2] the shader's own `direction`
    // global (accum_indirect.ps:8, bound at r4_rendertarget_accum_reflected.cpp:48).
    // One light yields up to ps_r2_GI_photons photons, so the capacity is per light
    // times a small multiplier; ps_r2_GI_photons itself is 8..256
    // (xrRender_console.cpp:295, :1202) and only reachable with R2FLAG_GI on.
    const u32 kMaxIndirectLights = 64;
    bgfx_program_handle_t s_accumIndirectProgram = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_indirectCount = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_indirect = BGFX_INVALID_HANDLE;
    std::vector<float> s_indirectData;  // 3 * kMaxIndirectLights vec4
    // Split-HDR high channel, the /9 encoding of the pre-tonemap image
    // (common_functions.h:32). Its own full-res target for the same reason the lit
    // one has its own: the pass reads the lit image, so it cannot write into it.
    bgfx_frame_buffer_handle_t s_hdrHighFb = BGFX_INVALID_HANDLE;
    bgfx_texture_handle_t s_hdrHigh = BGFX_INVALID_HANDLE;
    // rt_Generic_0 (AXR r4_rendertarget.cpp:490, D3DFMT_A16B16G16R16F): the low half
    // of the split-HDR pair the reference holds for the whole of phase_combine under
    // u_setrt(rt_Generic_0, rt_Generic_1, 0, HW.pBaseZB)
    // (r4_rendertarget_phase_combine.cpp:143-145). combine_1 writes both halves here
    // (common_functions.h:23-33), the bright pass reads the high one, and combine_2
    // reads the low one back as s_image (blender_combine.cpp:65). It is a target of its
    // own because the combine READS the lit image (the accumulator's port twin) while
    // it writes - same reason the lit target cannot be reused here.
    bgfx_frame_buffer_handle_t s_hdrGeneric0Fb = BGFX_INVALID_HANDLE;
    bgfx_texture_handle_t s_hdrGeneric0 = BGFX_INVALID_HANDLE;
    // Distortion mask (AXR rt_Generic_1, D3DFMT_A8R8G8B8,
    // r4_rendertarget.cpp:490, cleared to the neutral 127,127,0,127,
    // r4_rendertarget_phase_combine.cpp:419-423). Full-res 8-bit, its own
    // target: the combine samples it while the distort quads write it, so it
    // cannot share the combine's target. s_distortOk is the per-frame switch:
    // 1 when this frame's distort pass bound the target, so the combine knows
    // whether s_distort holds a value or the neutral fallback.
    bgfx_frame_buffer_handle_t s_hdrDistortFb = BGFX_INVALID_HANDLE;
    bgfx_texture_handle_t s_hdrDistort = BGFX_INVALID_HANDLE;
    bool s_distortOk = false;
    // 1x1 texture holding the neutral 127,127,0,127, handed out by
    // GetDistortTexture() when the pass could not run this frame.
    bgfx_texture_handle_t s_distortFallback = BGFX_INVALID_HANDLE;
    
    bgfx_vertex_layout_t s_combineLayout = {};
    bool s_combineLayoutReady = false;
    uint16_t s_width = 0;
    uint16_t s_height = 0;
    bgfx_texture_format_t s_colorFormat = BGFX_TEXTURE_FORMAT_RGBA16F;
    bgfx_texture_format_t s_positionFormat = BGFX_TEXTURE_FORMAT_RGBA16F;
    bgfx_texture_format_t s_gbufFormat = BGFX_TEXTURE_FORMAT_RGBA16F;
    // rt_Generic_0 / rt_Generic_1 (AXR D3DFMT_A8R8G8B8, r4_rendertarget.cpp:483
    // and :490). Their own format, deliberately NOT s_colorFormat: the split-HDR
    // pair is the one place where AXR stores 8-bit, and the /9 encoding exists
    // for exactly that reason (common_functions.h:23-33). See CreateHDRTarget.
    bgfx_texture_format_t s_genericFormat = BGFX_TEXTURE_FORMAT_RGBA8;
    // The sun and spot shadow maps' depth attachment. The reference uses
    // D3DFMT_D32F_LOCKABLE (r4.cpp:221, o.HW_smap_FORMAT, read back in
    // r4_rendertarget.cpp:628 as the depth_format of every rt_smap_ZB), so the
    // port wants plain 32-bit float depth - not D24, which is 24 bits and is
    // rejected outright as a render target on the Vulkan backend
    // (bgfx_is_texture_valid(..., D24, BGFX_TEXTURE_RT) returns false, which is
    // why the first cascade map of the frame failed to create). D24S8 and D32F
    // are the fallbacks, in that order, for a backend that refuses D32F.
    bgfx_texture_format_t s_depthFormat = BGFX_TEXTURE_FORMAT_D32F;
    // The G-buffer's own depth-stencil format, and whether it really carries the
    // stencil plane. AXR's rt_DepthStencil is D24S8 (r4_R_render_target.cpp) and the
    // reference leans on that plane: the G-buffer pass stamps 0x01 per lit pixel
    // (r4_rendertarget_phase_scene.cpp:105) and the combine masks on "stencil >= 1"
    // (r4_rendertarget_phase_combine.cpp:178). s_hdrDepthFormat is separate from
    // s_depthFormat on purpose - the sun / spot shadow maps want plain depth and
    // would pay 4 bytes per texel for an unused plane.
    bgfx_texture_format_t s_hdrDepthFormat = BGFX_TEXTURE_FORMAT_D24S8;
    bool s_hdrStencilOk = false;

    bgfx_frame_buffer_handle_t s_lum64Fb = BGFX_INVALID_HANDLE;
    bgfx_frame_buffer_handle_t s_lum8Fb = BGFX_INVALID_HANDLE;
    bgfx_frame_buffer_handle_t s_lum1Fb[2] = { BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE };
    bgfx_texture_handle_t s_lum64 = BGFX_INVALID_HANDLE;
    bgfx_texture_handle_t s_lum8 = BGFX_INVALID_HANDLE;
    bgfx_texture_handle_t s_lum1[2] = { BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE };
    // Three programs, one per element of CBlender_luminance
    // (archive_sourse/Layers/xrRenderPC_R4/blender_luminance.cpp:15-38):
    //   0  stub_notransform_build  x bloom_luminance_1   rt_Bloom_1 => rt_LUM_64
    //   1  stub_notransform_filter x bloom_luminance_2   rt_LUM_64  => rt_LUM_8
    //   2  stub_notransform_filter x bloom_luminance_3   rt_LUM_8   => rt_LUM_pool
    bgfx_program_handle_t s_lumProgram1 = BGFX_INVALID_HANDLE;
    bgfx_program_handle_t s_lumProgram2 = BGFX_INVALID_HANDLE;
    bgfx_program_handle_t s_lumProgram3 = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_lumImage = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_lumPrev = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_lumMiddleGray = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_lumTexel = BGFX_INVALID_HANDLE;
    bgfx_vertex_layout_t s_lumLayout = {};
    bool s_lumLayoutReady = false;
    bool s_lumTonemapIndex = false;
    float s_luminanceAdapt = 0.5f;

    // BLOOM_size_X / BLOOM_size_Y, SourcesAXR/Layers/xrRender/r2_types.h:121-122. The R4
    // bloom chain works on a fixed square 256x256 pair (rt_Bloom_1 / rt_Bloom_2,
    // archive_sourse/Layers/xrRenderPC_R4/r4_rendertarget.cpp:788-792) and crops the
    // central BLOOM_size_X x BLOOM_size_Y region of the HDR target (phase_bloom:87-99).
    constexpr u32 kBloomSize = 256;
    // Defaults mirror SourcesAXR/Layers/xrRender/xrRender_console.cpp:281-285; xrRender is
    // not linked into BGFX. bloom_kernel_b (0.7f) only drives the FASTBLOOM variant
    // (R2FLAG_FASTBLOOM, phase_bloom:136-162) and bloom_speed (100.0f) only feeds
    // f_bloom_factor -> b_params.w, which bloom_build.ps never reads in the ported
    // (non ENCHANTED_SHADERS_ENABLED) branch.
    constexpr float kBloomThreshold = 0.00001f;
    constexpr float kBloomKernelG = 3.0f;
    constexpr float kBloomKernelScale = 0.7f;
    // The threshold is consumed in the high domain (bloom_build.ps:43 reads
    // s_image = r2_RT_generic1), so this value is AXR's ps_r2_ls_bloom_threshold
    // verbatim and needs no rescaling: the high channel carries the /9
    // (common_defines.h:11 def_hdr) in the shader, not here.

    bgfx_frame_buffer_handle_t s_bloom1Fb = BGFX_INVALID_HANDLE;
    bgfx_frame_buffer_handle_t s_bloom2Fb = BGFX_INVALID_HANDLE;
    bgfx_texture_handle_t s_bloom1 = BGFX_INVALID_HANDLE;
    bgfx_texture_handle_t s_bloom2 = BGFX_INVALID_HANDLE;
    bgfx_program_handle_t s_bloomBuildProgram = BGFX_INVALID_HANDLE;
    bgfx_program_handle_t s_bloomFilterProgram = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_bloomImage = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_bloomSource = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_bloomWeight0 = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_bloomWeight1 = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_bloomParams = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_bloomSetup = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_filterSetup = BGFX_INVALID_HANDLE;
    bgfx_vertex_layout_t s_bloomLayout = {};
    bool s_bloomLayoutReady = false;
    bgfx_texture_format_t s_bloomFormat = BGFX_TEXTURE_FORMAT_RGBA8;
    // FASTBLOOM (r4_rendertarget_phase_bloom.cpp:136-162): the R2FLAG_FASTBLOOM
    // branch replaces the two gaussian passes with a two-stage 2x2 box downsample,
    // elements 3 and 4 of CBlender_bloom_build (blender_bloom_build.cpp:37/:44,
    // "stub_notransform_build" + "bloom_filter_f"). Same two targets, same order.
    bgfx_program_handle_t s_bloomFastProgram = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_bloomFastTexel = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_bloomFastKernelB = BGFX_INVALID_HANDLE;
    // phase_bloom:120 - f_bloom_factor, the eased bloom_speed accumulator
    //   f_bloom_factor = .9f*f_bloom_factor + .1f*ps_r2_ls_bloom_speed*Device.fTimeDelta
    // fed into b_params.w (RCache.set_c at :125). The reference keeps it in
    // CRenderTarget (r4_rendertarget.h) and starts it at 0, which is what this does.
    float s_bloomFactor = 0.0f;

    // Screen-space sunshafts (AXR CRenderTarget::phase_sunshafts,
    // r4_rendertarget_phase_ss_sunshafts.cpp:3-160, driven by CBlender_sunshafts,
    // blender_ss_sunshafts.cpp). rt_sunshafts_0/1 are full-res D3DFMT_A8R8G8B8
    // (r4_rendertarget.cpp:509-510, vp_params_main_secondary); the blend pass
    // writes rt_Generic and copies it into rt_Generic_0 (:136-159), whose bgfx
    // twin is the combine output s_smaaInput - so the final pass writes its own
    // full-res RGBA8 target the SMAA edge pass reads instead.
    bgfx_frame_buffer_handle_t s_sunshafts0Fb = BGFX_INVALID_HANDLE;
    bgfx_frame_buffer_handle_t s_sunshafts1Fb = BGFX_INVALID_HANDLE;
    bgfx_frame_buffer_handle_t s_sunshaftsOutFb = BGFX_INVALID_HANDLE;
    bgfx_texture_handle_t s_sunshafts0 = BGFX_INVALID_HANDLE;
    bgfx_texture_handle_t s_sunshafts1 = BGFX_INVALID_HANDLE;
    bgfx_texture_handle_t s_sunshaftsOut = BGFX_INVALID_HANDLE;
    bgfx_program_handle_t s_sunshaftsMaskProgram = BGFX_INVALID_HANDLE;
    bgfx_program_handle_t s_sunshaftsBlurProgram = BGFX_INVALID_HANDLE;
    bgfx_program_handle_t s_sunshaftsFinalProgram = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_sunshaftsPosition = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_sunshaftsShafts = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_sunshaftsImage = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_sunshaftsJitterU0 = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_sunshaftsJitterU1 = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_sunshaftsNoiseU = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_sunshaftsParams = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_sunshaftsTexel = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_sunshaftsSunDirW = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_sunshaftsEyeDir = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_sunshaftsSunPos = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_sunshaftsSunDirE = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_sunshaftsSunColor = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_sunshaftsScreenRes = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_sunshaftsScreenParams = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_sunshaftsTime = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_sunshaftsQuality = BGFX_INVALID_HANDLE;
    bgfx_vertex_layout_t s_sunshaftsLayout = {};
    bool s_sunshaftsLayoutReady = false;
    // jitter1 and the mipped s_noise of the final element's jitter(C)
    // (blender_ss_sunshafts.cpp:51, stdafx.h:54-59): sheets 1 and the mip chain
    // out of r4_rendertarget.cpp:1036-1169, generated by generate_jitter (:270).
    // RGBA8S is the DXGI_FORMAT_R8G8B8A8_SNORM of the reference sheets verbatim.
    bgfx_texture_handle_t s_sunshaftsJitterTex0 = BGFX_INVALID_HANDLE;
    bgfx_texture_handle_t s_sunshaftsJitterTex1 = BGFX_INVALID_HANDLE;
    bgfx_texture_handle_t s_sunshaftsNoiseTex = BGFX_INVALID_HANDLE;
    uint16_t s_sunshaftsWidth = 0;
    uint16_t s_sunshaftsHeight = 0;
    bool s_sunshaftsRan = false;

    // ---- Volumetric sun shafts (AXR CRenderTarget::accum_direct_volumetric,
    // r4_rendertarget_accum_direct.cpp:1074-1216) and its consumer
    // CRenderTarget::phase_combine_volumetric (r4_rendertarget_phase_combine.cpp:
    // 806-842, reached from :392-393 under `if (m_bHasActiveVolumetric)`) ----
    //
    // Two targets and two passes, and they are NOT the screen-space sunshafts above:
    // those are the blitted mask (phase_sunshafts, ps_sunshafts_mode SCREEN_SPACE /
    // COMBINE_SUNSHAFTS), this is the ray-marched shaft the sun cascade accumulates
    // into a target of its own (rt_Generic_2) while it draws, which
    // phase_combine_volumetric then tone-maps over rt_Generic_0 / rt_Generic_1.
    // The two are selected by the same enum and are mutually exclusive per mode
    // except in COMBINE_SUNSHAFTS, where the reference runs both.
    //
    // s_volumetric is rt_Generic_2. The reference clears it to {0,0,0,0} on the FIRST
    // volumetric draw of the frame and leaves it alone after that
    // (phase_accumulator.cpp:63-83, the m_bHasActiveVolumetric branch), which is what
    // s_volumetricActive reproduces: it is set by the accumulation and read by
    // phase_combine_volumetric's own gate, and reset every frame by
    // r4_rendertarget_phase_scene.cpp:79.
    bgfx_frame_buffer_handle_t s_volumetricFb = BGFX_INVALID_HANDLE;
    bgfx_texture_handle_t s_volumetric = BGFX_INVALID_HANDLE;
    uint16_t s_volumetricWidth = 0;
    uint16_t s_volumetricHeight = 0;
    // CRenderTarget::m_bHasActiveVolumetric (r4_rendertarget.h:373). True from the
    // frame's first accum_volumetric draw until the frame ends; it is both the
    // "clear the target" latch of phase_accumulator.cpp:65-67 and the gate of
    // phase_combine.cpp:392-393.
    bool s_volumetricActive = false;
    // accum_volumetric_sun_nomsaa (r4_rendertarget.cpp:666) and its min/max element
    // (:669), plus the combine (blender-side name r4_rendertarget.cpp:894). The
    // _msaa / _msaa0.._msaa7 forms of the accumulator are not built: the reference
    // creates them under `if (RImplementation.o.dx10_msaa)` (:671-691), a state this
    // port does not have.
    bgfx_program_handle_t s_volumetricSunProgram = BGFX_INVALID_HANDLE;
    bgfx_program_handle_t s_volumetricSunMinmaxProgram = BGFX_INVALID_HANDLE;
    bgfx_program_handle_t s_combineVolumetricProgram = BGFX_INVALID_HANDLE;
    // s_smap / s_position / jitter0, the three samplers accum_volumetric_sun_nomsaa
    // declares at stages 0/1/2. jitter0 is the SSAO dither sheet (TEX_jitter,
    // r2_types.h:118) the ray march offsets by - the reference's jitter0.Sample at
    // accum_volumetric_sun.ps:61, i.e. the same texture calc_ssao reads at
    // ssao.ps:156, not the sunshafts sheets above.
    bgfx_uniform_handle_t s_volSmapSampler = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_volPositionSampler = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_volJitterSampler = BGFX_INVALID_HANDLE;
    // sun_shafts_intensity, the max_density of accum_volumetric_sun.ps:72. Bound by
    // the constant setup r4.cpp registers at :433 from envdesc.m_fSunShaftsIntensity.
    bgfx_uniform_handle_t s_volShaftsIntensity = BGFX_INVALID_HANDLE;
    // RAY_SAMPLES. accum_volumetric_sun.ps:12-21 turns SUN_SHAFTS_QUALITY into a
    // compile-time constant (15 / 25 / 30 for 1 / 2 / 3) and the file early-returns
    // zero without it (:42-43). The port's shaders read it as a uniform instead, and
    // SUN_SHAFTS_QUALITY is ps_r_sun_shafts verbatim (r4.cpp:1352-1359) - the same
    // value SunshaftsPass already feeds as u_quality.
    bgfx_uniform_handle_t s_volRaySamples = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_volScreenRes = BGFX_INVALID_HANDLE;
    // ssfx_volumetric, the uniform float4 of accum_volumetric_sun.ps:34 (unused in
    // the shipped configuration, SSFX_SHADOWS being undefined) and the divisor of
    // combine_volumetric.ps:87, `tc / u_ssfxVolumetric.w`. ps_ssfx_volumetric
    // (xrRender_console.cpp:1404) defaults to (0, 0, 1.0, 1.0), so .w = 1: the
    // ray march runs at full resolution, exactly as R4 does when
    // o.ssfx_volumetric is set but ps_ssfx_volumetric.w is 1 (accum_direct.cpp:1092-1093).
    bgfx_uniform_handle_t s_volSsfxVolumetric = BGFX_INVALID_HANDLE;
    // combine_volumetric's own samplers: s_vollight (the rt_Generic_2 the accumulator
    // wrote, stage 0), s_tonemap (stage 1, the luminance result) and s_noise
    // (stage 3, the dither the combine subtracts). s_position is stage 2 and is the
    // same s_position the accumulators bind.
    bgfx_uniform_handle_t s_vollightSampler = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_volNoiseSampler = BGFX_INVALID_HANDLE;

    // SMAA working set (AXR blender_smaa.cpp + rendertarget_phase_smaa.cpp).
    // Combine renders its LDR output into s_smaaInput; edge/blend passes run
    // on full-res RGBA8 targets; resolve writes into the backbuffer. Stencil
    // from the reference (edge ALWAYS/REPLACE, weights EQUAL) is skipped on
    // purpose: it is only a fill-rate optimisation, the weights are zero
    // outside edges either way, so the output is identical.
    bgfx_frame_buffer_handle_t s_smaaInputFb = BGFX_INVALID_HANDLE;
    // Forward phase target: s_smaaInput (the combine output) with s_hdrDepth, i.e.
    // rt_Generic_0 + the level depth of
    // r4_rendertarget_phase_combine.cpp:378-380. Built on demand by
    // GetForwardFrameBuffer().
    bgfx_frame_buffer_handle_t s_forwardFb = BGFX_INVALID_HANDLE;
    // Flagged post block (AXR r4_rendertarget_phase_combine.cpp:478-541): the
    // vignette / film grain / Anomaly LUT / chromatic aberration chain. The
    // reference rewrites rt_Generic_0 in place (one target, four passes), which
    // bgfx cannot do - a texture bound as a render target is not sampleable in
    // the same draw - so the port ping-pongs: pass k reads s_flaggedSrc and
    // writes s_flaggedDst[0] or s_flaggedDst[1], and the passes swap the two.
    // With one pass enabled that is one extra copy's worth of bandwidth, not a
    // different image: each pass reads exactly what the previous one wrote, which
    // is what the in-place CopyResource chain produced
    // (RenderTargetPhaseVignette.cpp:57).
    bgfx_frame_buffer_handle_t s_flaggedFb[2] = { BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE };
    bgfx_texture_handle_t s_flaggedDst[2] = { BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE };
    bgfx_texture_handle_t s_flaggedSrc = BGFX_INVALID_HANDLE;
    bgfx_shader_handle_t s_vignetteProgram = BGFX_INVALID_HANDLE;
    bgfx_shader_handle_t s_filmGrainProgram = BGFX_INVALID_HANDLE;
    bgfx_shader_handle_t s_lutProgram = BGFX_INVALID_HANDLE;
    bgfx_shader_handle_t s_chromaticProgram = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_flaggedImage = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_lutAtlas = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_ssfxLut = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_chromaticParams = BGFX_INVALID_HANDLE;
    // pp_lut.ps:38 reads tnmp_onoff, not the combine postscreen factor s_ppFlags -
    // a distinct uniform so the LUT pass cannot clobber the value combine_2 set.
    bgfx_uniform_handle_t s_tnmpOnOff = BGFX_INVALID_HANDLE;
    bgfx_texture_handle_t s_lutAtlasTex = BGFX_INVALID_HANDLE;
    unsigned int s_flaggedWidth = 0;
    unsigned int s_flaggedHeight = 0;
    bool s_flaggedRan = false;
    bool s_flaggedProgramsReady = false;
    bgfx_frame_buffer_handle_t s_smaaEdgesFb = BGFX_INVALID_HANDLE;
    bgfx_frame_buffer_handle_t s_smaaBlendFb = BGFX_INVALID_HANDLE;
    bgfx_texture_handle_t s_smaaInput = BGFX_INVALID_HANDLE;
    bgfx_texture_handle_t s_smaaEdges = BGFX_INVALID_HANDLE;
    bgfx_texture_handle_t s_smaaBlend = BGFX_INVALID_HANDLE;
    bgfx_texture_handle_t s_smaaAreaTex = BGFX_INVALID_HANDLE;
    bgfx_texture_handle_t s_smaaSearchTex = BGFX_INVALID_HANDLE;
    bgfx_program_handle_t s_smaaEdgeProgram = BGFX_INVALID_HANDLE;
    bgfx_program_handle_t s_smaaBlendProgram = BGFX_INVALID_HANDLE;
    bgfx_program_handle_t s_smaaResolveProgram = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_smaaImage = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_smaaEdgesU = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_smaaArea = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_smaaSearch = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_smaaBlendU = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_smaaMetrics = BGFX_INVALID_HANDLE;
    uint16_t s_smaaWidth = 0;
    uint16_t s_smaaHeight = 0;

    // Rain drops on the HUD glass (AXR xrRender/rendertarget_raindrops.cpp):
    // the s_smaaInput LDR refracted into a full-res RGBA8 sibling. Read by the
    // SMAA edge pass (GetPostCombineSource) when RainDropsPass ran this frame.
    bgfx_frame_buffer_handle_t s_rainDropsFb = BGFX_INVALID_HANDLE;
    bgfx_texture_handle_t s_rainDrops = BGFX_INVALID_HANDLE;
    bgfx_program_handle_t s_rainDropsProgram = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_rainImage = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_rainParams = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_rainTime = BGFX_INVALID_HANDLE;
    uint16_t s_rainDropsWidth = 0;
    uint16_t s_rainDropsHeight = 0;
    bool s_rainDropsRan = false;

    // FXAA (AXR CRenderTarget::phase_fxaa, r4_rendertarget_phase_FXAA.cpp:4-29,
    // blender_fxaa.cpp:16-18). The reference draws into rt_Generic and copies it back
    // into rt_Generic_0 (:11/:28) - a texture bound as a render target is not
    // sampleable in the same draw here, so the pass gets its own full-res RGBA8
    // target and GetPostCombineSource() hands it out as the new chain head, which is
    // what the copy back achieves in the reference.
    bgfx_frame_buffer_handle_t s_fxaaFb = BGFX_INVALID_HANDLE;
    bgfx_texture_handle_t s_fxaaTex = BGFX_INVALID_HANDLE;
    bgfx_program_handle_t s_fxaaProgram = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_fxaaImage = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_fxaaMetrics = BGFX_INVALID_HANDLE;
    uint16_t s_fxaaWidth = 0;
    uint16_t s_fxaaHeight = 0;
    bool s_fxaaRan = false;

    // Depth of field (AXR CRenderTarget::phase_dof). The target lives with the rest
    // of that pass at the end of this file; only the two handles GetPostCombineSource
    // needs to pick the DOF output as the new chain head are declared here, because
    // that function sits between.
    bgfx_texture_handle_t s_dofTex = BGFX_INVALID_HANDLE;
    bool s_dofRan = false;

    // HUD effects block (AXR r4_rendertarget_phase_combine.cpp:512-541). The
    // reference rewrites rt_Generic_0 in place, one phase at a time
    // (xrRender/rendertarget_phase_hud_effects.cpp:32 u_setrt(rt_Generic_0, ...)
    // plus the USE_DX11 CopyResource back at :53), so the port ping-pongs the same way
    // FlaggedPostPass does: phase k reads s_hudSrc and writes s_hudDst[slot].
    bgfx_frame_buffer_handle_t s_hudFb[2] = { BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE };
    bgfx_texture_handle_t s_hudDst[2] = { BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE };
    bgfx_texture_handle_t s_hudSrc = BGFX_INVALID_HANDLE;
    bgfx_program_handle_t s_hudBloodProgram = BGFX_INVALID_HANDLE;
    bgfx_program_handle_t s_hudPowerProgram = BGFX_INVALID_HANDLE;
    bgfx_program_handle_t s_hudBleedingProgram = BGFX_INVALID_HANDLE;
    bgfx_program_handle_t s_hudIntoxicationProgram = BGFX_INVALID_HANDLE;
    bgfx_program_handle_t s_hudMaskProgram = BGFX_INVALID_HANDLE;
    bgfx_program_handle_t s_hudFrostProgram = BGFX_INVALID_HANDLE;
    bgfx_program_handle_t s_nightVisionProgram = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_hudImage = BGFX_INVALID_HANDLE;
    // The overlay samplers. Each pixel stage declares its own at stage 1
    // (hud_blood.ps, hud_power.ps, hud_bleeding.ps, hud_intoxication.ps,
    // hud_frost.ps, and hud_mask_common.h for the gasmask sheet), and bgfx resolves
    // a sampler by NAME inside the bound program, so one handle per name.
    bgfx_uniform_handle_t s_hudBloodSampler = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_hudPowerSampler = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_hudBleedingSampler = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_hudIntoxicationSampler = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_hudMaskSampler = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_hudFrostSampler = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_hudBloodParams = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_hudPowerParams = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_hudBleedingParams = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_hudIntoxicationParams = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_hudMaskParams = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_hudFrostParams = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_nightVisionType = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_hudScreenRes = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_hudTimers = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_nightVisionDevice = BGFX_INVALID_HANDLE;
    // The overlay sheets, one texture each:
    //   shaders\hud_mask\hud_blood / hud_power / hud_bleeding / hud_intoxication
    //   (blender_hud_blood.cpp:17, blender_hud_stamina.cpp:17,
    //   blender_hud_bleeding.cpp:17, blender_hud_intoxication.cpp:17),
    //   shaders\hud_mask\hud_frost (blender_hud_frost.cpp:15) and the six gasmask
    //   sheets ui_hud_mask_d_0 .. _d_5 (blender_hud_mask.cpp, one case per element).
    bgfx_texture_handle_t s_hudBloodTex = BGFX_INVALID_HANDLE;
    bgfx_texture_handle_t s_hudPowerTex = BGFX_INVALID_HANDLE;
    bgfx_texture_handle_t s_hudBleedingTex = BGFX_INVALID_HANDLE;
    bgfx_texture_handle_t s_hudIntoxicationTex = BGFX_INVALID_HANDLE;
    bgfx_texture_handle_t s_hudMaskTex[6] = { BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE,
        BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE };
    bgfx_texture_handle_t s_hudFrostTex = BGFX_INVALID_HANDLE;
    uint16_t s_hudWidth = 0;
    uint16_t s_hudHeight = 0;
    bool s_hudRan = false;

    // Cut mask (AXR r4_rendertarget_phase_cut.cpp:3-51, blender_cut.cpp:14-17):
    // wpn\wpn_cut sampled through smp_rtlinear, SRCALPHA/INVSRCALPHA blended with
    // D3DCMP_ALWAYS (StateManager.SetDepthFunc/SetDepthEnable at :43-44) and
    // XRDX10RS_ALPHATOCOVERAGE on. The reference writes rt_temp_without_samples and
    // then draws the same quad once more per MSAA sample (:46-50); with dx10_msaa = 0
    // that second block never compiles, so one draw is the whole pass here too. The
    // reference reads that target nowhere else either - it is the SVP compositor's
    // input, outside this module - so nothing downstream samples it here either.
    bgfx_frame_buffer_handle_t s_cutFb = BGFX_INVALID_HANDLE;
    bgfx_texture_handle_t s_cutTex = BGFX_INVALID_HANDLE;
    bgfx_program_handle_t s_cutProgram = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_cutBase = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_cutScreenRes = BGFX_INVALID_HANDLE;
    uint16_t s_cutWidth = 0;
    uint16_t s_cutHeight = 0;

    // Defaults mirror SourcesAXR/Layers/xrRender/xrRender_console.cpp:276-279; xrRender is not linked into BGFX.
    constexpr float kTonemapMiddleGray = 0.95f;
    constexpr float kTonemapAdaptation = 1.0f;
    constexpr float kTonemapLowLum = 0.0035f;
    constexpr float kTonemapAmount = 0.7f;

    const float s_identity[16] =
    {
        1.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f,
    };

    void DestroyTextures()
    {
        if (bgfxIsValid(s_hdrColor))
            bgfx_destroy_texture(s_hdrColor);
        if (bgfxIsValid(s_hdrPosition))
            bgfx_destroy_texture(s_hdrPosition);
        if (bgfxIsValid(s_hdrGbuf))
            bgfx_destroy_texture(s_hdrGbuf);
        if (bgfxIsValid(s_hdrDepth))
            bgfx_destroy_texture(s_hdrDepth);
        if (bgfxIsValid(s_hdrLit))
            bgfx_destroy_texture(s_hdrLit);
        if (bgfxIsValid(s_hdrAccum))
            bgfx_destroy_texture(s_hdrAccum);
        if (bgfxIsValid(s_hdrAmbient))
            bgfx_destroy_texture(s_hdrAmbient);
        if (bgfxIsValid(s_hdrHigh))
            bgfx_destroy_texture(s_hdrHigh);
        if (bgfxIsValid(s_hdrGeneric0))
            bgfx_destroy_texture(s_hdrGeneric0);
        if (bgfxIsValid(s_hdrDistort))
            bgfx_destroy_texture(s_hdrDistort);
        s_hdrColor = BGFX_INVALID_HANDLE;
        s_hdrPosition = BGFX_INVALID_HANDLE;
        s_hdrGbuf = BGFX_INVALID_HANDLE;
        s_hdrDepth = BGFX_INVALID_HANDLE;
        s_hdrLit = BGFX_INVALID_HANDLE;
        s_hdrAccum = BGFX_INVALID_HANDLE;
        s_hdrAmbient = BGFX_INVALID_HANDLE;
        s_hdrHigh = BGFX_INVALID_HANDLE;
        s_hdrGeneric0 = BGFX_INVALID_HANDLE;
        s_hdrDistort = BGFX_INVALID_HANDLE;
        s_distortOk = false;
    }

    void DestroyLuminanceTargets()
    {
        if (bgfxIsValid(s_lum64Fb))
            bgfx_destroy_frame_buffer(s_lum64Fb);
        if (bgfxIsValid(s_lum8Fb))
            bgfx_destroy_frame_buffer(s_lum8Fb);
        for (u32 i = 0; i < 2; ++i)
            if (bgfxIsValid(s_lum1Fb[i]))
                bgfx_destroy_frame_buffer(s_lum1Fb[i]);
        s_lum64Fb = BGFX_INVALID_HANDLE;
        s_lum8Fb = BGFX_INVALID_HANDLE;
        for (u32 i = 0; i < 2; ++i)
            s_lum1Fb[i] = BGFX_INVALID_HANDLE;
        for (u32 i = 0; i < 2; ++i)
            if (bgfxIsValid(s_lum1[i]))
                bgfx_destroy_texture(s_lum1[i]);
        if (bgfxIsValid(s_lum64))
            bgfx_destroy_texture(s_lum64);
        if (bgfxIsValid(s_lum8))
            bgfx_destroy_texture(s_lum8);
        s_lum64 = BGFX_INVALID_HANDLE;
        s_lum8 = BGFX_INVALID_HANDLE;
        for (u32 i = 0; i < 2; ++i)
            s_lum1[i] = BGFX_INVALID_HANDLE;
        s_lumTonemapIndex = false;
        s_luminanceAdapt = 0.5f;
    }

    void DestroyLuminancePrograms()
    {
        if (bgfxIsValid(s_lumProgram1))
            bgfx_destroy_program(s_lumProgram1);
        if (bgfxIsValid(s_lumProgram2))
            bgfx_destroy_program(s_lumProgram2);
        if (bgfxIsValid(s_lumProgram3))
            bgfx_destroy_program(s_lumProgram3);
        if (bgfxIsValid(s_lumImage))
            bgfx_destroy_uniform(s_lumImage);
        if (bgfxIsValid(s_lumPrev))
            bgfx_destroy_uniform(s_lumPrev);
        if (bgfxIsValid(s_lumMiddleGray))
            bgfx_destroy_uniform(s_lumMiddleGray);
        if (bgfxIsValid(s_lumTexel))
            bgfx_destroy_uniform(s_lumTexel);
        s_lumProgram1 = BGFX_INVALID_HANDLE;
        s_lumProgram2 = BGFX_INVALID_HANDLE;
        s_lumProgram3 = BGFX_INVALID_HANDLE;
        s_lumImage = BGFX_INVALID_HANDLE;
        s_lumPrev = BGFX_INVALID_HANDLE;
        s_lumMiddleGray = BGFX_INVALID_HANDLE;
        s_lumTexel = BGFX_INVALID_HANDLE;
        s_lumLayoutReady = false;
    }

    void DestroyBloomTargets()
    {
        if (bgfxIsValid(s_bloom1Fb))
            bgfx_destroy_frame_buffer(s_bloom1Fb);
        if (bgfxIsValid(s_bloom2Fb))
            bgfx_destroy_frame_buffer(s_bloom2Fb);
        s_bloom1Fb = BGFX_INVALID_HANDLE;
        s_bloom2Fb = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_bloom1))
            bgfx_destroy_texture(s_bloom1);
        if (bgfxIsValid(s_bloom2))
            bgfx_destroy_texture(s_bloom2);
        s_bloom1 = BGFX_INVALID_HANDLE;
        s_bloom2 = BGFX_INVALID_HANDLE;
    }

    void DestroyBloomPrograms()
    {
        if (bgfxIsValid(s_bloomBuildProgram))
            bgfx_destroy_program(s_bloomBuildProgram);
        if (bgfxIsValid(s_bloomFilterProgram))
            bgfx_destroy_program(s_bloomFilterProgram);
        if (bgfxIsValid(s_bloomImage))
            bgfx_destroy_uniform(s_bloomImage);
        if (bgfxIsValid(s_bloomSource))
            bgfx_destroy_uniform(s_bloomSource);
        if (bgfxIsValid(s_bloomWeight0))
            bgfx_destroy_uniform(s_bloomWeight0);
        if (bgfxIsValid(s_bloomWeight1))
            bgfx_destroy_uniform(s_bloomWeight1);
        if (bgfxIsValid(s_bloomParams))
            bgfx_destroy_uniform(s_bloomParams);
        if (bgfxIsValid(s_bloomSetup))
            bgfx_destroy_uniform(s_bloomSetup);
        if (bgfxIsValid(s_filterSetup))
            bgfx_destroy_uniform(s_filterSetup);
        s_bloomBuildProgram = BGFX_INVALID_HANDLE;
        s_bloomFilterProgram = BGFX_INVALID_HANDLE;
        s_bloomImage = BGFX_INVALID_HANDLE;
        s_bloomSource = BGFX_INVALID_HANDLE;
        s_bloomWeight0 = BGFX_INVALID_HANDLE;
        s_bloomWeight1 = BGFX_INVALID_HANDLE;
        s_bloomParams = BGFX_INVALID_HANDLE;
        s_bloomSetup = BGFX_INVALID_HANDLE;
        s_filterSetup = BGFX_INVALID_HANDLE;
        // R2FLAG_FASTBLOOM pair (r4_rendertarget_phase_bloom.cpp:136-162).
        if (bgfxIsValid(s_bloomFastProgram))
            bgfx_destroy_program(s_bloomFastProgram);
        if (bgfxIsValid(s_bloomFastTexel))
            bgfx_destroy_uniform(s_bloomFastTexel);
        if (bgfxIsValid(s_bloomFastKernelB))
            bgfx_destroy_uniform(s_bloomFastKernelB);
        s_bloomFastProgram = BGFX_INVALID_HANDLE;
        s_bloomFastTexel = BGFX_INVALID_HANDLE;
        s_bloomFastKernelB = BGFX_INVALID_HANDLE;
        s_bloomLayoutReady = false;
    }

    void DestroySunshaftsTargets()
    {
        if (bgfxIsValid(s_sunshafts0Fb))
            bgfx_destroy_frame_buffer(s_sunshafts0Fb);
        if (bgfxIsValid(s_sunshafts1Fb))
            bgfx_destroy_frame_buffer(s_sunshafts1Fb);
        if (bgfxIsValid(s_sunshaftsOutFb))
            bgfx_destroy_frame_buffer(s_sunshaftsOutFb);
        if (bgfxIsValid(s_sunshafts0))
            bgfx_destroy_texture(s_sunshafts0);
        if (bgfxIsValid(s_sunshafts1))
            bgfx_destroy_texture(s_sunshafts1);
        if (bgfxIsValid(s_sunshaftsOut))
            bgfx_destroy_texture(s_sunshaftsOut);
        s_sunshafts0Fb = BGFX_INVALID_HANDLE;
        s_sunshafts1Fb = BGFX_INVALID_HANDLE;
        s_sunshaftsOutFb = BGFX_INVALID_HANDLE;
        s_sunshafts0 = BGFX_INVALID_HANDLE;
        s_sunshafts1 = BGFX_INVALID_HANDLE;
        s_sunshaftsOut = BGFX_INVALID_HANDLE;
        s_sunshaftsWidth = 0;
        s_sunshaftsHeight = 0;
        s_sunshaftsRan = false;
    }

    void DestroySunshaftsJitter()
    {
        if (bgfxIsValid(s_sunshaftsJitterTex0))
            bgfx_destroy_texture(s_sunshaftsJitterTex0);
        if (bgfxIsValid(s_sunshaftsJitterTex1))
            bgfx_destroy_texture(s_sunshaftsJitterTex1);
        if (bgfxIsValid(s_sunshaftsNoiseTex))
            bgfx_destroy_texture(s_sunshaftsNoiseTex);
        s_sunshaftsJitterTex0 = BGFX_INVALID_HANDLE;
        s_sunshaftsJitterTex1 = BGFX_INVALID_HANDLE;
        s_sunshaftsNoiseTex = BGFX_INVALID_HANDLE;
    }

    void DestroySunshaftsPrograms()
    {
        if (bgfxIsValid(s_sunshaftsMaskProgram))
            bgfx_destroy_program(s_sunshaftsMaskProgram);
        if (bgfxIsValid(s_sunshaftsBlurProgram))
            bgfx_destroy_program(s_sunshaftsBlurProgram);
        if (bgfxIsValid(s_sunshaftsFinalProgram))
            bgfx_destroy_program(s_sunshaftsFinalProgram);
        if (bgfxIsValid(s_sunshaftsPosition))
            bgfx_destroy_uniform(s_sunshaftsPosition);
        if (bgfxIsValid(s_sunshaftsShafts))
            bgfx_destroy_uniform(s_sunshaftsShafts);
        if (bgfxIsValid(s_sunshaftsImage))
            bgfx_destroy_uniform(s_sunshaftsImage);
        if (bgfxIsValid(s_sunshaftsJitterU0))
            bgfx_destroy_uniform(s_sunshaftsJitterU0);
        if (bgfxIsValid(s_sunshaftsJitterU1))
            bgfx_destroy_uniform(s_sunshaftsJitterU1);
        if (bgfxIsValid(s_sunshaftsNoiseU))
            bgfx_destroy_uniform(s_sunshaftsNoiseU);
        if (bgfxIsValid(s_sunshaftsParams))
            bgfx_destroy_uniform(s_sunshaftsParams);
        if (bgfxIsValid(s_sunshaftsTexel))
            bgfx_destroy_uniform(s_sunshaftsTexel);
        if (bgfxIsValid(s_sunshaftsSunDirW))
            bgfx_destroy_uniform(s_sunshaftsSunDirW);
        if (bgfxIsValid(s_sunshaftsEyeDir))
            bgfx_destroy_uniform(s_sunshaftsEyeDir);
        if (bgfxIsValid(s_sunshaftsSunPos))
            bgfx_destroy_uniform(s_sunshaftsSunPos);
        if (bgfxIsValid(s_sunshaftsSunDirE))
            bgfx_destroy_uniform(s_sunshaftsSunDirE);
        if (bgfxIsValid(s_sunshaftsSunColor))
            bgfx_destroy_uniform(s_sunshaftsSunColor);
        if (bgfxIsValid(s_sunshaftsScreenRes))
            bgfx_destroy_uniform(s_sunshaftsScreenRes);
        if (bgfxIsValid(s_sunshaftsScreenParams))
            bgfx_destroy_uniform(s_sunshaftsScreenParams);
        if (bgfxIsValid(s_sunshaftsTime))
            bgfx_destroy_uniform(s_sunshaftsTime);
        if (bgfxIsValid(s_sunshaftsQuality))
            bgfx_destroy_uniform(s_sunshaftsQuality);
        s_sunshaftsMaskProgram = BGFX_INVALID_HANDLE;
        s_sunshaftsBlurProgram = BGFX_INVALID_HANDLE;
        s_sunshaftsFinalProgram = BGFX_INVALID_HANDLE;
        s_sunshaftsPosition = BGFX_INVALID_HANDLE;
        s_sunshaftsShafts = BGFX_INVALID_HANDLE;
        s_sunshaftsImage = BGFX_INVALID_HANDLE;
        s_sunshaftsJitterU0 = BGFX_INVALID_HANDLE;
        s_sunshaftsJitterU1 = BGFX_INVALID_HANDLE;
        s_sunshaftsNoiseU = BGFX_INVALID_HANDLE;
        s_sunshaftsParams = BGFX_INVALID_HANDLE;
        s_sunshaftsTexel = BGFX_INVALID_HANDLE;
        s_sunshaftsSunDirW = BGFX_INVALID_HANDLE;
        s_sunshaftsEyeDir = BGFX_INVALID_HANDLE;
        s_sunshaftsSunPos = BGFX_INVALID_HANDLE;
        s_sunshaftsSunDirE = BGFX_INVALID_HANDLE;
        s_sunshaftsSunColor = BGFX_INVALID_HANDLE;
        s_sunshaftsScreenRes = BGFX_INVALID_HANDLE;
        s_sunshaftsScreenParams = BGFX_INVALID_HANDLE;
        s_sunshaftsTime = BGFX_INVALID_HANDLE;
        s_sunshaftsQuality = BGFX_INVALID_HANDLE;
        s_sunshaftsLayoutReady = false;
    }

    // Forward declarations: the bloom chain below shares the luminance/combine helpers.
    bool IsTextureSupported(bgfx_texture_format_t _format);
    bgfx_program_handle_t BuildProgram(const char* _vs, const char* _ps);

    // Gauss filtering coeffs, 1:1 with archive_sourse/Layers/xrRenderPC_R4/
    // r4_rendertarget_phase_bloom.cpp:34-66.
    // Samples:            0-central, -1, -2,..., -7, 1, 2,... 7
    void CalcGauss_k7(float* _w0, float* _w1, float _r = 3.3f, float _sOut = 1.f)
    {
        float W[8];

        float mag = 0;
        for (int i = -7; i <= 0; i++) W[-i] = expf(-float(i * i) / (2 * _r * _r));  // weight
        for (int i = 0; i < 8; i++) mag += i ? 2 * W[i] : W[i];                     // symmetrical weight
        for (int i = 0; i < 8; i++) W[i] = _sOut * W[i] / mag;

        // W[0]=0, W[7]=-7
        _w0[0] = W[1]; _w0[1] = W[2]; _w0[2] = W[3]; _w0[3] = W[4];        // -1, -2, -3, -4
        _w1[0] = W[5]; _w1[1] = W[6]; _w1[2] = W[7]; _w1[3] = W[0];        // -5, -6, -7, 0
    }

    void CalcGauss_wave(float* _w0, float* _w1, float _rBase = 3.3f, float _rDetail = 1.0f, float _sOut = 1.f)
    {
        float t0[4], t1[4];
        CalcGauss_k7(_w0, _w1, _rBase, _sOut);
        CalcGauss_k7(t0, t1, _rDetail, _sOut);
        for (int i = 0; i < 4; ++i)
        {
            _w0[i] += t0[i];
            _w1[i] += t1[i];
        }
    }

    bool EnsureBloomLayout()
    {
        if (s_bloomLayoutReady)
            return true;
        bgfx_vertex_layout_begin(&s_bloomLayout, bgfx_get_renderer_type());
        bgfx_vertex_layout_add(&s_bloomLayout, BGFX_ATTRIB_POSITION, 3, BGFX_ATTRIB_TYPE_FLOAT, false, false);
        bgfx_vertex_layout_add(&s_bloomLayout, BGFX_ATTRIB_TEXCOORD0, 2, BGFX_ATTRIB_TYPE_FLOAT, false, false);
        bgfx_vertex_layout_end(&s_bloomLayout);
        s_bloomLayoutReady = true;
        return true;
    }

    bool EnsureBloomPrograms()
    {
        if (bgfxIsValid(s_bloomBuildProgram) && bgfxIsValid(s_bloomFilterProgram) &&
            bgfxIsValid(s_bloomImage) && bgfxIsValid(s_bloomSource) && bgfxIsValid(s_bloomWeight0) &&
            bgfxIsValid(s_bloomWeight1) && bgfxIsValid(s_bloomParams) && bgfxIsValid(s_bloomSetup) &&
            bgfxIsValid(s_filterSetup))
            return EnsureBloomLayout();
        EnsureBloomLayout();
        s_bloomBuildProgram = BuildProgram("stub_screen_space_vs.sc", "bloom_build_ps.sc");
        s_bloomFilterProgram = BuildProgram("stub_screen_space_vs.sc", "bloom_filter_ps.sc");
        if (!bgfxIsValid(s_bloomBuildProgram) || !bgfxIsValid(s_bloomFilterProgram))
        {
            LogError("[BGFX] Bloom program build failed");
            DestroyBloomPrograms();
            return false;
        }
        s_bloomImage = bgfx_create_uniform("s_image", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_bloomSource = bgfx_create_uniform("s_bloom", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_bloomWeight0 = bgfx_create_uniform("u_weight0", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_bloomWeight1 = bgfx_create_uniform("u_weight1", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_bloomParams = bgfx_create_uniform("u_bloomParams", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_bloomSetup = bgfx_create_uniform("u_bloomSetup", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_filterSetup = bgfx_create_uniform("u_filterSetup", BGFX_UNIFORM_TYPE_VEC4, 1);
        if (!bgfxIsValid(s_bloomImage) || !bgfxIsValid(s_bloomSource) || !bgfxIsValid(s_bloomWeight0) ||
            !bgfxIsValid(s_bloomWeight1) || !bgfxIsValid(s_bloomParams) || !bgfxIsValid(s_bloomSetup) ||
            !bgfxIsValid(s_filterSetup))
        {
            LogError("[BGFX] Bloom uniforms create failed");
            DestroyBloomPrograms();
            return false;
        }
        LogInfo("[BGFX] Bloom programs created: build=%u filter=%u", s_bloomBuildProgram.idx, s_bloomFilterProgram.idx);
        return true;
    }

    // The R2FLAG_FASTBLOOM pair only, kept out of EnsureBloomPrograms on purpose:
    // the flag is off by default (ps_r2_ls_flags in bgfxRenderCompat.cpp does not
    // carry R2FLAG_FASTBLOOM, matching the reference default at
    // xrRender_console.cpp:247-265), so the two elements it drives must not be able
    // to fail the SLOW chain.
    bool EnsureBloomFastPrograms()
    {
        if (bgfxIsValid(s_bloomFastProgram) && bgfxIsValid(s_bloomFastTexel) &&
            bgfxIsValid(s_bloomFastKernelB))
            return true;
        // blender_bloom_build.cpp:37 r_Pass("stub_notransform_build", "bloom_filter_f"):
        // the reference pairs element 3 with the build vertex stage. That stage only
        // differs from stub_screen_space by its projection (r3/stub_notransform_build.vs
        // rebuilds the clip position from u_screenRes), and bloom_filter_f_ps.sc states
        // that it expects "the plain screen-space coordinate" in v_texcoord0 - which is
        // exactly what SubmitBloomPass's NDC triangle already hands every other bloom
        // element, so the screen-space stub is the faithful pairing here.
        s_bloomFastProgram = BuildProgram("stub_screen_space_vs.sc", "bloom_filter_f_ps.sc");
        if (!bgfxIsValid(s_bloomFastProgram))
        {
            LogError("[BGFX] FASTBLOOM program build failed");
            return false;
        }
        s_bloomFastTexel = bgfx_create_uniform("u_texel", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_bloomFastKernelB = bgfx_create_uniform("u_kernelB", BGFX_UNIFORM_TYPE_VEC4, 1);
        if (!bgfxIsValid(s_bloomFastTexel) || !bgfxIsValid(s_bloomFastKernelB))
        {
            LogError("[BGFX] FASTBLOOM uniforms create failed");
            DestroyBloomPrograms();
            return false;
        }
        LogInfo("[BGFX] FASTBLOOM program created: %u", s_bloomFastProgram.idx);
        return true;
    }

    bool CreateBloomTargets()
    {
        DestroyBloomTargets();
        // r4_rendertarget.cpp:787 gives rt_Bloom_1/rt_Bloom_2 D3DFMT_A8R8G8B8, so the R4
        // bright pass and its gaussian are 8-bit UNORM quantized. RGBA16F is only a fallback
        // for drivers that refuse the 8-bit RT.
        const uint64_t flags = BGFX_TEXTURE_RT | BGFX_TEXTURE_U_CLAMP | BGFX_TEXTURE_V_CLAMP;
        s_bloomFormat = BGFX_TEXTURE_FORMAT_RGBA8;
        if (!IsTextureSupported(s_bloomFormat))
        {
            LogInfo("[BGFX] Bloom target: RGBA8 unavailable, using RGBA16F");
            s_bloomFormat = BGFX_TEXTURE_FORMAT_RGBA16F;
            if (!IsTextureSupported(s_bloomFormat))
            {
                LogError("[BGFX] Bloom target format unavailable");
                return false;
            }
        }
        s_bloom1 = bgfx_create_texture_2d(kBloomSize, kBloomSize, false, 1, s_bloomFormat, flags, nullptr, 0);
        s_bloom2 = bgfx_create_texture_2d(kBloomSize, kBloomSize, false, 1, s_bloomFormat, flags, nullptr, 0);
        if (!bgfxIsValid(s_bloom1) || !bgfxIsValid(s_bloom2))
        {
            LogError("[BGFX] Bloom target texture create failed");
            DestroyBloomTargets();
            return false;
        }
        bgfx_texture_handle_t a1[] = { s_bloom1 };
        bgfx_texture_handle_t a2[] = { s_bloom2 };
        s_bloom1Fb = bgfx_create_frame_buffer_from_handles(1, a1, true);
        s_bloom2Fb = bgfx_create_frame_buffer_from_handles(1, a2, true);
        if (!bgfxIsValid(s_bloom1Fb) || !bgfxIsValid(s_bloom2Fb))
        {
            LogError("[BGFX] Bloom framebuffer create failed");
            DestroyBloomTargets();
            return false;
        }
        LogInfo("[BGFX] Bloom targets created: %ux%u x2 format=%d", kBloomSize, kBloomSize, (int)s_bloomFormat);
        return true;
    }

    bool EnsureBloomTargets()
    {
        if (bgfxIsValid(s_bloom1Fb) && bgfxIsValid(s_bloom2Fb) && bgfxIsValid(s_bloom1) && bgfxIsValid(s_bloom2))
            return true;
        return CreateBloomTargets();
    }

    bool EnsureSunshaftsLayout()
    {
        if (s_sunshaftsLayoutReady)
            return true;
        bgfx_vertex_layout_begin(&s_sunshaftsLayout, bgfx_get_renderer_type());
        bgfx_vertex_layout_add(&s_sunshaftsLayout, BGFX_ATTRIB_POSITION, 3, BGFX_ATTRIB_TYPE_FLOAT, false, false);
        bgfx_vertex_layout_add(&s_sunshaftsLayout, BGFX_ATTRIB_TEXCOORD0, 2, BGFX_ATTRIB_TYPE_FLOAT, false, false);
        bgfx_vertex_layout_end(&s_sunshaftsLayout);
        s_sunshaftsLayoutReady = true;
        return true;
    }

    bool EnsureSunshaftsPrograms()
    {
        if (bgfxIsValid(s_sunshaftsMaskProgram) && bgfxIsValid(s_sunshaftsBlurProgram) &&
            bgfxIsValid(s_sunshaftsFinalProgram) && bgfxIsValid(s_sunshaftsPosition) &&
            bgfxIsValid(s_sunshaftsShafts) && bgfxIsValid(s_sunshaftsImage) &&
            bgfxIsValid(s_sunshaftsJitterU0) && bgfxIsValid(s_sunshaftsJitterU1) &&
            bgfxIsValid(s_sunshaftsNoiseU) && bgfxIsValid(s_sunshaftsParams) &&
            bgfxIsValid(s_sunshaftsTexel) && bgfxIsValid(s_sunshaftsSunDirW) &&
            bgfxIsValid(s_sunshaftsEyeDir) && bgfxIsValid(s_sunshaftsSunPos) &&
            bgfxIsValid(s_sunshaftsSunDirE) &&
            bgfxIsValid(s_sunshaftsSunColor) && bgfxIsValid(s_sunshaftsScreenRes) &&
            bgfxIsValid(s_sunshaftsScreenParams) && bgfxIsValid(s_sunshaftsTime) &&
            bgfxIsValid(s_sunshaftsQuality))
            return EnsureSunshaftsLayout();
        EnsureSunshaftsLayout();
s_sunshaftsMaskProgram = BuildProgram("ogse_ssss_notransform_vs.sc", "ogse_sunshafts_mask_ps.sc");
        s_sunshaftsBlurProgram = BuildProgram("ogse_ssss_notransform_vs.sc", "ogse_sunshafts_blur_ps.sc");
        s_sunshaftsFinalProgram = BuildProgram("ogse_ssss_notransform_vs.sc", "ogse_sunshafts_final_ps.sc");
        if (!bgfxIsValid(s_sunshaftsMaskProgram) || !bgfxIsValid(s_sunshaftsBlurProgram) ||
            !bgfxIsValid(s_sunshaftsFinalProgram))
        {
            LogError("[BGFX] Sunshafts program build failed");
            DestroySunshaftsPrograms();
            return false;
        }
        s_sunshaftsPosition = bgfx_create_uniform("s_position", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_sunshaftsShafts = bgfx_create_uniform("s_sun_shafts", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_sunshaftsImage = bgfx_create_uniform("s_image", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_sunshaftsJitterU0 = bgfx_create_uniform("jitter0", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_sunshaftsJitterU1 = bgfx_create_uniform("jitter1", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_sunshaftsNoiseU = bgfx_create_uniform("s_noise", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_sunshaftsParams = bgfx_create_uniform("c_sunshafts", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_sunshaftsTexel = bgfx_create_uniform("u_texel", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_sunshaftsSunDirW = bgfx_create_uniform("u_sunDirW", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_sunshaftsEyeDir = bgfx_create_uniform("u_eyeDir", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_sunshaftsSunPos = bgfx_create_uniform("u_sunPosScreen", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_sunshaftsSunDirE = bgfx_create_uniform("u_sunDirE", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_sunshaftsSunColor = bgfx_create_uniform("u_sunColor", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_sunshaftsScreenRes = bgfx_create_uniform("u_screenRes", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_sunshaftsScreenParams = bgfx_create_uniform("u_screenParams", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_sunshaftsTime = bgfx_create_uniform("u_time", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_sunshaftsQuality = bgfx_create_uniform("u_quality", BGFX_UNIFORM_TYPE_VEC4, 1);
        if (!bgfxIsValid(s_sunshaftsPosition) || !bgfxIsValid(s_sunshaftsShafts) ||
            !bgfxIsValid(s_sunshaftsImage) || !bgfxIsValid(s_sunshaftsJitterU0) ||
            !bgfxIsValid(s_sunshaftsJitterU1) || !bgfxIsValid(s_sunshaftsNoiseU) ||
            !bgfxIsValid(s_sunshaftsParams) || !bgfxIsValid(s_sunshaftsTexel) ||
            !bgfxIsValid(s_sunshaftsSunDirW) || !bgfxIsValid(s_sunshaftsEyeDir) ||
            !bgfxIsValid(s_sunshaftsSunPos) ||
            !bgfxIsValid(s_sunshaftsSunDirE) || !bgfxIsValid(s_sunshaftsSunColor) ||
            !bgfxIsValid(s_sunshaftsScreenRes) || !bgfxIsValid(s_sunshaftsScreenParams) ||
            !bgfxIsValid(s_sunshaftsTime) || !bgfxIsValid(s_sunshaftsQuality))
        {
            LogError("[BGFX] Sunshafts uniforms create failed");
            DestroySunshaftsPrograms();
            return false;
        }
        LogInfo("[BGFX] Sunshafts programs created: mask=%u blur=%u final=%u",
            s_sunshaftsMaskProgram.idx, s_sunshaftsBlurProgram.idx, s_sunshaftsFinalProgram.idx);
        return true;
    }

    bool CreateSunshaftsTargets(uint16_t _width, uint16_t _height)
    {
        DestroySunshaftsTargets();
        if (_width == 0 || _height == 0)
            return false;
        // r4_rendertarget.cpp:509-510 gives rt_sunshafts_0/1 D3DFMT_A8R8G8B8, so the
        // mask and the blur ping-pong are 8-bit UNORM quantized, same fallback shape
        // as the bloom targets above. The final output is the port's stand-in for
        // rt_Generic copied into rt_Generic_0 (:159), likewise 8-bit.
        const uint64_t flags = BGFX_TEXTURE_RT | BGFX_TEXTURE_U_CLAMP | BGFX_TEXTURE_V_CLAMP;
        bgfx_texture_format_t format = BGFX_TEXTURE_FORMAT_RGBA8;
        if (!IsTextureSupported(format))
        {
            LogInfo("[BGFX] Sunshafts target: RGBA8 unavailable, using RGBA16F");
            format = BGFX_TEXTURE_FORMAT_RGBA16F;
            if (!IsTextureSupported(format))
            {
                LogError("[BGFX] Sunshafts target format unavailable");
                return false;
            }
        }
        s_sunshafts0 = bgfx_create_texture_2d(_width, _height, false, 1, format, flags, nullptr, 0);
        s_sunshafts1 = bgfx_create_texture_2d(_width, _height, false, 1, format, flags, nullptr, 0);
        s_sunshaftsOut = bgfx_create_texture_2d(_width, _height, false, 1, format, flags, nullptr, 0);
        if (!bgfxIsValid(s_sunshafts0) || !bgfxIsValid(s_sunshafts1) || !bgfxIsValid(s_sunshaftsOut))
        {
            LogError("[BGFX] Sunshafts target texture create failed");
            DestroySunshaftsTargets();
            return false;
        }
        bgfx_texture_handle_t a0[] = { s_sunshafts0 };
        bgfx_texture_handle_t a1[] = { s_sunshafts1 };
        bgfx_texture_handle_t aOut[] = { s_sunshaftsOut };
        s_sunshafts0Fb = bgfx_create_frame_buffer_from_handles(1, a0, true);
        s_sunshafts1Fb = bgfx_create_frame_buffer_from_handles(1, a1, true);
        s_sunshaftsOutFb = bgfx_create_frame_buffer_from_handles(1, aOut, true);
        if (!bgfxIsValid(s_sunshafts0Fb) || !bgfxIsValid(s_sunshafts1Fb) || !bgfxIsValid(s_sunshaftsOutFb))
        {
            LogError("[BGFX] Sunshafts framebuffer create failed");
            DestroySunshaftsTargets();
            return false;
        }
        s_sunshaftsWidth = _width;
        s_sunshaftsHeight = _height;
        LogInfo("[BGFX] Sunshafts targets created: %ux%u x3 format=%d", _width, _height, (int)format);
        return true;
    }

    bool EnsureSunshaftsTargets(uint16_t _width, uint16_t _height)
    {
        if (bgfxIsValid(s_sunshafts0Fb) && bgfxIsValid(s_sunshafts1Fb) && bgfxIsValid(s_sunshaftsOutFb) &&
            bgfxIsValid(s_sunshafts0) && bgfxIsValid(s_sunshafts1) && bgfxIsValid(s_sunshaftsOut) &&
            s_sunshaftsWidth == _width && s_sunshaftsHeight == _height)
            return true;
        return CreateSunshaftsTargets(_width, _height);
    }

    static u32 s_sunshaftsJitterSeed = 0x2b6a7319u;

    static u32 SunshaftsJitterRand()
    {
        // Same xorshift32 shape as the SSAO sheet above: the reference draws from
        // ::Random (r4_rendertarget.cpp:270-291), whose stream the port must not
        // shift (AI, spawns), so both ports use a private generator. Only the
        // uniform draw over [0,256) matters to generate_jitter.
        u32 x = s_sunshaftsJitterSeed;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        s_sunshaftsJitterSeed = x;
        return x;
    }

    bool EnsureSunshaftsJitter()
    {
        if (bgfxIsValid(s_sunshaftsJitterTex0) && bgfxIsValid(s_sunshaftsJitterTex1) &&
            bgfxIsValid(s_sunshaftsNoiseTex))
            return true;
        DestroySunshaftsJitter();
        if (!IsTextureSupported(BGFX_TEXTURE_FORMAT_RGBA16F))
        {
            LogError("[BGFX] Sunshafts jitter: RGBA16F unavailable");
            return false;
        }
        s_sunshaftsJitterSeed = 0x2b6a7319u;

        // TEX_jitter, r2_types.h:118.
        const u32 size = 64;
        // generate_jitter, r4_rendertarget.cpp:270-291, with elem_count = 4
        // (TEX_jitter_count - 1): eight accepted points per texel, sheet it packs
        // samples[2*it] / samples[2*it+1] via color_rgba (:289-290). Sheets 0 and 1
        // are jitter0 / jitter1; s_noise is the mipped sheet 0
        // (r4_rendertarget.cpp:1165-1178, D3DX10_FILTER_POINT downsample).
        // Same SNORM-decode container as the SSAO sheet above (byte / 127.5 - 1).
        std::vector<float> sheet0(size * size * 4, 0.0f);
        std::vector<float> sheet1(size * size * 4, 0.0f);
        for (u32 y = 0; y < size; ++y)
        {
            for (u32 x = 0; x < size; ++x)
            {
                int points[8][2] = {};
                u32 accepted = 0;
                while (accepted < 8)
                {
                    int test[2] = { (int)(SunshaftsJitterRand() & 0xff), (int)(SunshaftsJitterRand() & 0xff) };
                    bool valid = true;
                    for (u32 t = 0; t < accepted; ++t)
                    {
                        const int dist = abs(test[0] - points[t][0]) + abs(test[1] - points[t][1]);
                        if (dist < 32)
                        {
                            valid = false;
                            break;
                        }
                    }
                    if (valid)
                    {
                        points[accepted][0] = test[0];
                        points[accepted][1] = test[1];
                        ++accepted;
                    }
                }
                const int bytes0[4] = { points[0][0], points[0][1], points[1][1], points[1][0] };
                const int bytes1[4] = { points[2][0], points[2][1], points[3][1], points[3][0] };
                for (u32 c = 0; c < 4; ++c)
                {
                    sheet0[(y * size + x) * 4 + c] = (float)bytes0[c] / 127.5f - 1.0f;
                    sheet1[(y * size + x) * 4 + c] = (float)bytes1[c] / 127.5f - 1.0f;
                }
            }
        }

        // smp_jitter is point-sampled and wrapping (same helper as the SSAO sheet).
        const uint64_t jitterFlags = BGFX_TEXTURE_MIN_POINT | BGFX_TEXTURE_MAG_POINT | BGFX_TEXTURE_MIP_POINT;
        const bgfx_memory_t* mem0 = bgfx_copy(sheet0.data(), (uint32_t)(sheet0.size() * sizeof(float)));
        s_sunshaftsJitterTex0 = bgfx_create_texture_2d((uint16_t)size, (uint16_t)size, false, 1,
            BGFX_TEXTURE_FORMAT_RGBA16F, jitterFlags, mem0, 0);
        const bgfx_memory_t* mem1 = bgfx_copy(sheet1.data(), (uint32_t)(sheet1.size() * sizeof(float)));
        s_sunshaftsJitterTex1 = bgfx_create_texture_2d((uint16_t)size, (uint16_t)size, false, 1,
            BGFX_TEXTURE_FORMAT_RGBA16F, jitterFlags, mem1, 0);
        if (!bgfxIsValid(s_sunshaftsJitterTex0) || !bgfxIsValid(s_sunshaftsJitterTex1))
        {
            LogError("[BGFX] Sunshafts jitter texture create failed");
            DestroySunshaftsJitter();
            return false;
        }

        // s_noise: sheet 0 with a full POINT mip chain (D3DX10_FILTER_POINT, :1177).
        // Mip n+1 texel (x, y) is mip n texel (2x, 2y).
        std::vector<std::vector<float>> mips;
        mips.push_back(sheet0);
        u32 mw = size, mh = size;
        while (mw > 1 || mh > 1)
        {
            const u32 nw = mw > 1 ? mw / 2 : 1;
            const u32 nh = mh > 1 ? mh / 2 : 1;
            const std::vector<float>& src = mips.back();
            std::vector<float> dst(nw * nh * 4, 0.0f);
            for (u32 my = 0; my < nh; ++my)
                for (u32 mx = 0; mx < nw; ++mx)
                    for (u32 c = 0; c < 4; ++c)
                        dst[(my * nw + mx) * 4 + c] = src[(my * 2 * mw + mx * 2) * 4 + c];
            mips.push_back(std::move(dst));
            mw = nw;
            mh = nh;
        }
        const uint8_t numMips = (uint8_t)mips.size();
        // smp_linear is wrap + linear min/mag/mip (common_samplers.h:9), which is
        // the zero sampler-flag default, so no flag bits are set here.
        const uint64_t noiseFlags = 0;
        s_sunshaftsNoiseTex = bgfx_create_texture_2d((uint16_t)size, (uint16_t)size, true, numMips,
            BGFX_TEXTURE_FORMAT_RGBA16F, noiseFlags, nullptr, 0);
        if (!bgfxIsValid(s_sunshaftsNoiseTex))
        {
            LogError("[BGFX] Sunshafts noise texture create failed");
            DestroySunshaftsJitter();
            return false;
        }
        mw = size;
        mh = size;
        for (uint8_t m = 0; m < numMips; ++m)
        {
            const std::vector<float>& level = mips[m];
            const bgfx_memory_t* mem = bgfx_copy(level.data(), (uint32_t)(level.size() * sizeof(float)));
            bgfx_update_texture_2d(s_sunshaftsNoiseTex, 0, m, 0, 0, (uint16_t)mw, (uint16_t)mh, mem, UINT16_MAX);
            if (mw > 1) mw /= 2;
            if (mh > 1) mh /= 2;
        }
        LogInfo("[BGFX] Sunshafts jitter created: sheets 0/1 + mipped noise (%ux%u)", size, size);
        return true;
    }

    bool SubmitSunshafts(bgfx_view_id_t _view, bgfx_frame_buffer_handle_t _fb,
        bgfx_program_handle_t _program, uint16_t _width, uint16_t _height, uint64_t _state)
    {
        // Same fullscreen triangle as SubmitBloomPass, at full resolution: the
        // reference draws the g_KD quad over the whole target
        // (r4_rendertarget_phase_ss_sunshafts.cpp:42-47 and the four repeats).
        bgfx_set_view_frame_buffer(_view, _fb);
        bgfx_set_view_rect(_view, 0, 0, _width, _height);
        // The reference never clears the sunshafts targets (no Clear in
        // phase_sunshafts): every pass overwrites its whole target.
        bgfx_set_view_clear(_view, BGFX_CLEAR_NONE, 0, 1.0f, 0);
        bgfx_set_view_mode(_view, BGFX_VIEW_MODE_SEQUENTIAL);
        bgfx_set_view_transform(_view, s_identity, s_identity);
        bgfx_touch(_view);

        bgfx_transient_vertex_buffer_t tvb;
        bgfx_alloc_transient_vertex_buffer(&tvb, 3, &s_sunshaftsLayout);
        if (!tvb.data)
        {
            static bool s_sunshaftsVbLogged = false;
            if (!s_sunshaftsVbLogged)
            {
                s_sunshaftsVbLogged = true;
                LogError("[BGFX] SubmitSunshafts: transient vertex buffer failed, skipped");
            }
            return false;
        }
        struct Vertex
        {
            float x, y, z, u, v;
        };
        const Vertex vertices[3] =
        {
            { -1.0f, -1.0f, 0.0f, 0.0f, 1.0f },
            {  3.0f, -1.0f, 0.0f, 2.0f, 1.0f },
            { -1.0f,  3.0f, 0.0f, 0.0f, -1.0f },
        };
        std::memcpy(tvb.data, vertices, sizeof(vertices));

        bgfx_set_state(_state, 0);
        bgfx_set_transient_vertex_buffer(0, &tvb, 0, 3);
        bgfx_submit(_view, _program, 0, BGFX_DISCARD_ALL);
        return true;
    }

    bool SubmitBloomPass(bgfx_view_id_t _view, bgfx_frame_buffer_handle_t _fb,
        bgfx_program_handle_t _program, bgfx_uniform_handle_t _sampler, bgfx_texture_handle_t _source,
        uint64_t _state)
    {
        bgfx_set_view_frame_buffer(_view, _fb);
        bgfx_set_view_rect(_view, 0, 0, (uint16_t)kBloomSize, (uint16_t)kBloomSize);
        // phase_bloom:77 - "Clear - don't clear - it's stupid here :)". Nothing clears rt_Bloom_1
        // because every pass of the chain overwrites it: the bright pass has bABlend=FALSE
        // (blender_bloom_build.cpp:16) and both gaussian filters have only three bools
        // (:23/:30), i.e. no blend arguments at all.
        bgfx_set_view_clear(_view, BGFX_CLEAR_NONE, 0, 1.0f, 0);
        bgfx_set_view_mode(_view, BGFX_VIEW_MODE_SEQUENTIAL);
        bgfx_set_view_transform(_view, s_identity, s_identity);
        bgfx_touch(_view);

        bgfx_transient_vertex_buffer_t tvb;
        bgfx_alloc_transient_vertex_buffer(&tvb, 3, &s_bloomLayout);
        if (!tvb.data)
            return false;
        struct Vertex
        {
            float x, y, z, u, v;
        };
        const Vertex vertices[3] =
        {
            { -1.0f, -1.0f, 0.0f, 0.0f, 1.0f },
            {  3.0f, -1.0f, 0.0f, 2.0f, 1.0f },
            { -1.0f,  3.0f, 0.0f, 0.0f, -1.0f },
        };
        std::memcpy(tvb.data, vertices, sizeof(vertices));

        bgfx_set_state(_state, 0);
        bgfx_set_transient_vertex_buffer(0, &tvb, 0, 3);
        bgfx_set_texture(0, _sampler, _source, 0);
        bgfx_submit(_view, _program, 0, BGFX_DISCARD_ALL);
        return true;
    }

    void DestroyCombineProgram()
    {
        if (bgfxIsValid(s_combineProgram))
            bgfx_destroy_program(s_combineProgram);
        if (bgfxIsValid(s_combine2Program))
            bgfx_destroy_program(s_combine2Program);
        if (bgfxIsValid(s_hdrSampler))
            bgfx_destroy_uniform(s_hdrSampler);
        if (bgfxIsValid(s_combine2ImageSampler))
            bgfx_destroy_uniform(s_combine2ImageSampler);
        if (bgfxIsValid(s_tonemapSampler))
            bgfx_destroy_uniform(s_tonemapSampler);
        if (bgfxIsValid(s_positionSampler))
            bgfx_destroy_uniform(s_positionSampler);
        if (bgfxIsValid(s_bloomSampler))
            bgfx_destroy_uniform(s_bloomSampler);
        if (bgfxIsValid(s_distortSampler))
            bgfx_destroy_uniform(s_distortSampler);
        if (bgfxIsValid(s_exposure))
            bgfx_destroy_uniform(s_exposure);
        if (bgfxIsValid(s_fogParams))
            bgfx_destroy_uniform(s_fogParams);
        if (bgfxIsValid(s_fogColor))
            bgfx_destroy_uniform(s_fogColor);
        if (bgfxIsValid(s_lowlandFogParams))
            bgfx_destroy_uniform(s_lowlandFogParams);
        if (bgfxIsValid(s_sunDir))
            bgfx_destroy_uniform(s_sunDir);
        if (bgfxIsValid(s_sunColor))
            bgfx_destroy_uniform(s_sunColor);
        if (bgfxIsValid(s_sunStatic))
            bgfx_destroy_uniform(s_sunStatic);
        if (bgfxIsValid(s_sunSpec))
            bgfx_destroy_uniform(s_sunSpec);
        if (bgfxIsValid(s_mCurrent))
            bgfx_destroy_uniform(s_mCurrent);
        if (bgfxIsValid(s_mPrevious))
            bgfx_destroy_uniform(s_mPrevious);
        if (bgfxIsValid(s_mBlur))
            bgfx_destroy_uniform(s_mBlur);
        if (bgfxIsValid(s_ppFlags))
            bgfx_destroy_uniform(s_ppFlags);
        if (bgfxIsValid(s_ppImg))
            bgfx_destroy_uniform(s_ppImg);
        if (bgfxIsValid(s_ppCg))
            bgfx_destroy_uniform(s_ppCg);
        if (bgfxIsValid(s_colorDrag))
            bgfx_destroy_uniform(s_colorDrag);
        if (bgfxIsValid(s_ppTime))
            bgfx_destroy_uniform(s_ppTime);
        s_combineProgram = BGFX_INVALID_HANDLE;
        s_combine2Program = BGFX_INVALID_HANDLE;
s_hdrSampler = BGFX_INVALID_HANDLE;
        s_combine2ImageSampler = BGFX_INVALID_HANDLE;
        s_tonemapSampler = BGFX_INVALID_HANDLE;
        s_positionSampler = BGFX_INVALID_HANDLE;
        s_bloomSampler = BGFX_INVALID_HANDLE;
        s_distortSampler = BGFX_INVALID_HANDLE;
        s_exposure = BGFX_INVALID_HANDLE;
        s_fogParams = BGFX_INVALID_HANDLE;
        s_fogColor = BGFX_INVALID_HANDLE;
        s_lowlandFogParams = BGFX_INVALID_HANDLE;
        s_sunDir = BGFX_INVALID_HANDLE;
        s_sunColor = BGFX_INVALID_HANDLE;
        s_sunSpec = BGFX_INVALID_HANDLE;
        s_mCurrent = BGFX_INVALID_HANDLE;
        s_mPrevious = BGFX_INVALID_HANDLE;
        s_mBlur = BGFX_INVALID_HANDLE;
        s_ppFlags = BGFX_INVALID_HANDLE;
        s_ppImg = BGFX_INVALID_HANDLE;
        s_ppCg = BGFX_INVALID_HANDLE;
        s_colorDrag = BGFX_INVALID_HANDLE;
        s_ppTime = BGFX_INVALID_HANDLE;
        s_combineLayoutReady = false;
        }

    void DestroyResolveProgram()
    {
        if (bgfxIsValid(s_resolveProgram))
            bgfx_destroy_program(s_resolveProgram);
        if (bgfxIsValid(s_accumSunProgram))
            bgfx_destroy_program(s_accumSunProgram);
        if (bgfxIsValid(s_accumSunMinmaxProgram))
            bgfx_destroy_program(s_accumSunMinmaxProgram);
        if (bgfxIsValid(s_accumSunMaskProgram))
            bgfx_destroy_program(s_accumSunMaskProgram);
        if (bgfxIsValid(s_accumBaseProgram))
            bgfx_destroy_program(s_accumBaseProgram);
        if (bgfxIsValid(s_accumOmniUnshadowedProgram))
            bgfx_destroy_program(s_accumOmniUnshadowedProgram);
        if (bgfxIsValid(s_accumOmniNormalProgram))
            bgfx_destroy_program(s_accumOmniNormalProgram);
        if (bgfxIsValid(s_accumOmniTranslucentProgram))
            bgfx_destroy_program(s_accumOmniTranslucentProgram);
        if (bgfxIsValid(s_accumSpotUnshadowedProgram))
            bgfx_destroy_program(s_accumSpotUnshadowedProgram);
        if (bgfxIsValid(s_accumSpotNormalProgram))
            bgfx_destroy_program(s_accumSpotNormalProgram);
        if (bgfxIsValid(s_accumSpotFullsizeProgram))
            bgfx_destroy_program(s_accumSpotFullsizeProgram);
        if (bgfxIsValid(s_accumIndirectProgram))
            bgfx_destroy_program(s_accumIndirectProgram);
        if (bgfxIsValid(s_ambientProgram))
            bgfx_destroy_program(s_ambientProgram);
        if (bgfxIsValid(s_accumSampler))
            bgfx_destroy_uniform(s_accumSampler);
        if (bgfxIsValid(s_ambientSampler))
            bgfx_destroy_uniform(s_ambientSampler);
        if (bgfxIsValid(s_litSampler))
            bgfx_destroy_uniform(s_litSampler);
        if (bgfxIsValid(s_litPositionSampler))
            bgfx_destroy_uniform(s_litPositionSampler);
        if (bgfxIsValid(s_litGbufSampler))
            bgfx_destroy_uniform(s_litGbufSampler);
        if (bgfxIsValid(s_litOccSampler))
            bgfx_destroy_uniform(s_litOccSampler);
        if (bgfxIsValid(s_ssfxIlSampler))
            bgfx_destroy_uniform(s_ssfxIlSampler);
        if (bgfxIsValid(s_ssfxIlSetup))
            bgfx_destroy_uniform(s_ssfxIlSetup);
        if (bgfxIsValid(s_hemiColor))
            bgfx_destroy_uniform(s_hemiColor);
        if (bgfxIsValid(s_ambientColor))
            bgfx_destroy_uniform(s_ambientColor);
        if (bgfxIsValid(s_envCube0))
            bgfx_destroy_uniform(s_envCube0);
        if (bgfxIsValid(s_envCube1))
            bgfx_destroy_uniform(s_envCube1);
        if (bgfxIsValid(s_cubeValid))
            bgfx_destroy_uniform(s_cubeValid);
        if (bgfxIsValid(s_lightCount))
            bgfx_destroy_uniform(s_lightCount);
        if (bgfxIsValid(s_lights))
            bgfx_destroy_uniform(s_lights);
        if (bgfxIsValid(s_lightParams))
            bgfx_destroy_uniform(s_lightParams);
        if (bgfxIsValid(s_spotShadowMat))
            bgfx_destroy_uniform(s_spotShadowMat);
        if (bgfxIsValid(s_spotSmapSampler))
            bgfx_destroy_uniform(s_spotSmapSampler);
        if (bgfxIsValid(s_sunMaskDir))
            bgfx_destroy_uniform(s_sunMaskDir);
        if (bgfxIsValid(s_indirectCount))
            bgfx_destroy_uniform(s_indirectCount);
        if (bgfxIsValid(s_indirect))
            bgfx_destroy_uniform(s_indirect);
        s_resolveProgram = BGFX_INVALID_HANDLE;
s_accumSunProgram = BGFX_INVALID_HANDLE;
s_accumSunMinmaxProgram = BGFX_INVALID_HANDLE;
    s_accumSunMaskProgram = BGFX_INVALID_HANDLE;
        s_accumBaseProgram = BGFX_INVALID_HANDLE;
        s_accumOmniUnshadowedProgram = BGFX_INVALID_HANDLE;
        s_accumOmniNormalProgram = BGFX_INVALID_HANDLE;
        s_accumOmniTranslucentProgram = BGFX_INVALID_HANDLE;
        s_accumSpotUnshadowedProgram = BGFX_INVALID_HANDLE;
        s_accumSpotNormalProgram = BGFX_INVALID_HANDLE;
        s_accumSpotFullsizeProgram = BGFX_INVALID_HANDLE;
        s_accumIndirectProgram = BGFX_INVALID_HANDLE;
        s_ambientProgram = BGFX_INVALID_HANDLE;
        s_accumSampler = BGFX_INVALID_HANDLE;
        s_ambientSampler = BGFX_INVALID_HANDLE;
        s_litSampler = BGFX_INVALID_HANDLE;
        s_litPositionSampler = BGFX_INVALID_HANDLE;
        s_litGbufSampler = BGFX_INVALID_HANDLE;
s_litOccSampler = BGFX_INVALID_HANDLE;
        s_ssfxIlSampler = BGFX_INVALID_HANDLE;
        s_ssfxIlSetup = BGFX_INVALID_HANDLE;
        s_hemiColor = BGFX_INVALID_HANDLE;
        s_ambientColor = BGFX_INVALID_HANDLE;
        s_envCube0 = BGFX_INVALID_HANDLE;
        s_envCube1 = BGFX_INVALID_HANDLE;
        s_cubeValid = BGFX_INVALID_HANDLE;
        s_lightCount = BGFX_INVALID_HANDLE;
        s_lights = BGFX_INVALID_HANDLE;
        s_lightParams = BGFX_INVALID_HANDLE;
        s_spotShadowMat = BGFX_INVALID_HANDLE;
s_spotSmapSampler = BGFX_INVALID_HANDLE;
    s_sunMaskDir = BGFX_INVALID_HANDLE;
        s_indirectCount = BGFX_INVALID_HANDLE;
        s_indirect = BGFX_INVALID_HANDLE;
        s_lightData.clear();
        s_lightParamData.clear();
        s_spotShadowData.clear();
        s_indirectData.clear();
        s_resolveLayoutReady = false;
        s_resolveOk = false;
    }

    bool IsTextureSupported(bgfx_texture_format_t _format)
    {
        return bgfx_is_texture_valid(0, false, 1, _format,
            BGFX_TEXTURE_RT | BGFX_TEXTURE_U_CLAMP | BGFX_TEXTURE_V_CLAMP);
    }

    // =========================================================================
    // Sun shadow map
    // =========================================================================
    // Reference: archive_sourse/Layers/xrRenderPC_R4/r2_R_sun.cpp (the caster pass
    // and the sun matrix), r4_rendertarget.cpp:635-636 (the target),
    // r4_rendertarget_accum_direct.cpp:152-180 (m_shadow) and
    // Layers/xrRender/xrRender_console.cpp (the constants).
    //
    // Those console variables live in Layers/xrRender/xrRender_console.cpp, which
    // belongs to the D3D render layer. The bgfx layer replaces that layer and links
    // neither it nor its import library, so the values the reference reads at
    // runtime are repeated here verbatim instead. Consequence, and the reason this
    // is written down rather than papered over: r2_smap_size, r2_sun_tsm_proj,
    // r2_sun_tsm_bias, r2_sun_depth_far_scale and r2_sun_depth_far_bias have no
    // effect on the bgfx sun shadow until the port grows a console of its own. The
    // numbers are the reference's own defaults, not tuned values.
    const u32   kSunSmapSize          = 2048;      // ps_r2_smapsize,            xrRender_console.cpp:45
    const float kSunTsmProjection     = 0.3f;      // ps_r2_sun_tsm_projection,  xrRender_console.cpp:301
    const float kSunTsmBias           = -0.01f;    // ps_r2_sun_tsm_bias,        xrRender_console.cpp:302
    const float kSunDepthFarScale     = 1.0f;      // ps_r2_sun_depth_far_scale, xrRender_console.cpp:308
    const float kSunDepthFarBias      = -0.00002f; // ps_r2_sun_depth_far_bias,  xrRender_console.cpp:309
    const float kSunDepthNearScale    = 1.0f;      // ps_r2_sun_depth_near_scale, xrRender_console.cpp:310
    const float kSunDepthNearBias     = 0.00001f;  // ps_r2_sun_depth_near_bias,  xrRender_console.cpp:311
    // ps_r_sun_quality (xrRender_console.cpp:108) selects how many taps the PCSS
    // kernel takes, shadow.h:157-167. The reference build runs at 1, which is what
    // makes USE_ULTRA_SHADOWS off (accum_sun_near.ps:8-10) and shadow() call
    // shadow_pcss() directly (shadow.h:283-294); the shader reads the same value
    // through u_shadowParams, so the two cannot disagree.
    const u32   kSunQuality           = 1;
    // ps_r3_minmax_sm (xrRender_console.cpp:137) and ps_r_sun_shafts (:78), the two
    // values CRenderTarget::use_minmax_sm_this_frame() reads (r4_rendertarget.cpp:1369-1393).
    // Both are the shipped defaults and neither is written by a console command in this
    // layer. r4.h:47-50 numbers the modes MMSM_OFF = 0, MMSM_ON = 1, MMSM_AUTO = 2,
    // MMSM_AUTODETECT = 3, so kMinmaxSmMode = 0 is MMSM_OFF - which is what makes the
    // reduction dead code here, exactly as it is in the reference build:
    //   r4.cpp:1460-1466   USE_MINMAX_SM is not defined (the test is on
    //                      o.dx10_minmax_sm alone - NOT on ps_r_sun_quality)
    //   r4_rendertarget.cpp:638-643   rt_smap_depth_minmax and s_create_minmax_sm
    //                      are never created
    //   r4_rendertarget.cpp:668-669   accum_volumetric_sun_nomsaa_minmax likewise
    //   r4_rendertarget.cpp:1389-1390 use_minmax_sm_this_frame() falls to default and
    //                      returns false, so r4_rendertarget_accum_direct.cpp:324-325
    //                      never swaps SE_SUN_NEAR for SE_SUN_NEAR_MINMAX
    // r4.cpp:374-401 narrows this further: it only ever leaves MMSM_OFF when the mode
    // starts at MMSM_AUTODETECT and the vendor probe finds an AMD or NV board whose
    // ps_r_sun_shafts is at least 2. At MMSM_OFF that block is not entered at all.
    const u32   kMinmaxSmMode         = 0;        // ps_r3_minmax_sm,    xrRender_console.cpp:137
    // ps_r_sun_shafts is read live (it is declared for this layer), so no copy here.
    // The AUTODETECT screen-area threshold of r4.cpp:349; the per-vendor overrides of
    // r4.cpp:387 / :398 need the D3D caps this layer does not have and are unreachable
    // at MMSM_OFF.
    const float kMinmaxSmScreenArea   = 1600.f * 1200.f;
    // Spot depth range/bias, ps_r2_ls_depth_scale / ps_r2_ls_depth_bias - the fRange /
    // fBias of r4_rendertarget_accum_spot.cpp:95 and :101, i.e. the _33 and _43 rows of
    // m_TexelAdjust (the light-space Z remap and the depth offset of the spot shadow
    // projection). Read live so the r2_ls_depth_scale / r2_ls_depth_bias console
    // commands (xrRender_console.cpp:1220-1221) reach the spot atlas as they reach the
    // reference. The reference defaults are 1.00001f / -0.0003f
    // (xrRender_console.cpp:298-299) - not the 1.0f / -0.0001f quoted in
    // xrRender_console.h:121-122 and not what this port hardcoded. Defined in
    // bgfxRenderCompat.cpp; spot map size stays kSpotLsSquality-driven, see above.
    #define kSpotDepthScale       ps_r2_ls_depth_scale
    #define kSpotDepthBias        ps_r2_ls_depth_bias

    void DestroyShadow()
    {
        if (bgfxIsValid(s_shadowProgram))
            bgfx_destroy_program(s_shadowProgram);
        if (bgfxIsValid(s_smapSampler))
            bgfx_destroy_uniform(s_smapSampler);
        if (bgfxIsValid(s_shadowMat))
            bgfx_destroy_uniform(s_shadowMat);
        if (bgfxIsValid(s_shadowParams))
            bgfx_destroy_uniform(s_shadowParams);
        s_shadowProgram = BGFX_INVALID_HANDLE;
        s_smapSampler = BGFX_INVALID_HANDLE;
        s_shadowMat = BGFX_INVALID_HANDLE;
        s_shadowParams = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_shadowFb))
            bgfx_destroy_frame_buffer(s_shadowFb);
        s_shadowFb = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_shadowMap))
            bgfx_destroy_texture(s_shadowMap);
        s_shadowMap = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_shadowDepth))
            bgfx_destroy_texture(s_shadowDepth);
        s_shadowDepth = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_smapMinmax))
            bgfx_destroy_texture(s_smapMinmax);
        s_smapMinmax = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_smapMinmaxFb))
            bgfx_destroy_frame_buffer(s_smapMinmaxFb);
        s_smapMinmaxFb = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_minmaxProgram))
            bgfx_destroy_program(s_minmaxProgram);
        s_minmaxProgram = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_smapMinmaxSampler))
            bgfx_destroy_uniform(s_smapMinmaxSampler);
        s_smapMinmaxSampler = BGFX_INVALID_HANDLE;
        s_shadowPassActive = false;
        s_shadowMapValid = false;
    }

    // r2_R_sun.cpp:728-731 renders into r2_RT_smap_depth, whose size is
    // ps_r2_smapsize (r4_rendertarget.cpp:635, default 2048,
    // xrRender_console.cpp:45) and whose format is HW_smap_FORMAT
    // (r4.cpp:221 D32F_LOCKABLE). See the statics block for what the port stores
    // in its place.
    bool EnsureShadowTargets()
    {
        // Element 0 is the NEAR cascade (r2_R_sun.cpp:728-731 renders into
        // r2_RT_smap_depth, size ps_r2_smapsize, default 2048 -
        // r4_rendertarget.cpp:635 / xrRender_console.cpp:45). It keeps the names
        // s_shadowMap / s_shadowDepth / s_shadowFb; elements 1 and 2 are MIDDLE and
        // FAR in s_sunSmap[]. All three are one target each, so an early out is only
        // correct when every one of them is already live.
        bool allValid = bgfxIsValid(s_shadowFb) && bgfxIsValid(s_shadowMap) && bgfxIsValid(s_shadowDepth);
        for (u32 i = 1; i < 3 && allValid; ++i)
            allValid = allValid && bgfxIsValid(s_sunSmapFb[i]) && bgfxIsValid(s_sunSmap[i]) &&
                bgfxIsValid(s_sunSmapDepth[i]);
        if (allValid)
            return true;

        const u32 size = kSunSmapSize;
        if (!IsTextureSupported(BGFX_TEXTURE_FORMAT_R32F))
        {
            LogError("[BGFX] Shadow map: R32F unavailable");
            return false;
        }
        // Point sampled: the PCSS kernel places its taps by hand
        // (accum_sun_near_ps.sc, shadow_smap_pcss), and AXR's SampleCmpLevelZero
        // is a point compare as well (shadow.h:48).
        const uint64_t colorFlags = BGFX_TEXTURE_RT | BGFX_TEXTURE_U_CLAMP | BGFX_TEXTURE_V_CLAMP;
        if (!bgfxIsValid(s_shadowMap) || !bgfxIsValid(s_shadowDepth))
        {
            s_shadowMap = bgfx_create_texture_2d(size, size, false, 1, BGFX_TEXTURE_FORMAT_R32F, colorFlags, nullptr, 0);
            s_shadowDepth = bgfx_create_texture_2d(size, size, false, 1, s_depthFormat, BGFX_TEXTURE_RT, nullptr, 0);
            if (!bgfxIsValid(s_shadowMap) || !bgfxIsValid(s_shadowDepth))
            {
                LogError("[BGFX] Shadow map texture create failed (%ux%u) renderer=%d vendor=0x%04x device=0x%04x gpus=%d map.idx=%d depth.idx=%d r32f.ok=%d d24.ok=%d maxTex=%d maxTextures=%d",
                    size, size, (int)bgfx_get_caps()->rendererType,
                    (unsigned)bgfx_get_caps()->vendorId, (unsigned)bgfx_get_caps()->deviceId,
                    (int)bgfx_get_caps()->numGPUs, (int)s_shadowMap.idx, (int)s_shadowDepth.idx,
                    (int)bgfx_is_texture_valid(0, false, 1, BGFX_TEXTURE_FORMAT_R32F, BGFX_TEXTURE_RT),
                    (int)bgfx_is_texture_valid(0, false, 1, s_depthFormat, BGFX_TEXTURE_RT),
                    (int)bgfx_get_caps()->limits.maxTextureSize,
                    (int)bgfx_get_caps()->limits.maxTextures);
                DestroyShadow();
                return false;
            }
            bgfx_texture_handle_t attachments[2] = { s_shadowMap, s_shadowDepth };
            s_shadowFb = bgfx_create_frame_buffer_from_handles(2, attachments, true);
            if (!bgfxIsValid(s_shadowFb))
            {
                LogError("[BGFX] Shadow map framebuffer create failed (%ux%u)", size, size);
                DestroyShadow();
                return false;
            }
        }
        for (u32 i = 1; i < 3; ++i)
        {
            if (bgfxIsValid(s_sunSmapFb[i]) && bgfxIsValid(s_sunSmap[i]) && bgfxIsValid(s_sunSmapDepth[i]))
                continue;
            s_sunSmap[i] = bgfx_create_texture_2d(size, size, false, 1, BGFX_TEXTURE_FORMAT_R32F, colorFlags, nullptr, 0);
            s_sunSmapDepth[i] = bgfx_create_texture_2d(size, size, false, 1, s_depthFormat, BGFX_TEXTURE_RT, nullptr, 0);
            if (!bgfxIsValid(s_sunSmap[i]) || !bgfxIsValid(s_sunSmapDepth[i]))
            {
                LogError("[BGFX] Sun cascade %u map texture create failed (%ux%u)", i, size, size);
                return false;
            }
            bgfx_texture_handle_t attachments[2] = { s_sunSmap[i], s_sunSmapDepth[i] };
            s_sunSmapFb[i] = bgfx_create_frame_buffer_from_handles(2, attachments, true);
            if (!bgfxIsValid(s_sunSmapFb[i]))
            {
                LogError("[BGFX] Sun cascade %u map framebuffer create failed (%ux%u)", i, size, size);
                return false;
            }
        }
        LogInfo("[BGFX] Sun cascade maps created: 3 x %ux%u (AXR r2_R_sun.cpp:1274 phase_smap_direct per cascade)", size, size);
        return true;
    }

    bool EnsureShadowProgram()
    {
        if (bgfxIsValid(s_shadowProgram) && bgfxIsValid(s_smapSampler) &&
            bgfxIsValid(s_shadowMat) && bgfxIsValid(s_shadowParams))
            return true;

        s_shadowProgram = BuildProgram("shadow_vs.sc", "shadow_ps.sc");
        if (!bgfxIsValid(s_shadowProgram))
        {
            LogError("[BGFX] Shadow program build failed");
            return false;
        }
        s_smapSampler = bgfx_create_uniform("s_smap", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_shadowMat = bgfx_create_uniform("u_shadowMat", BGFX_UNIFORM_TYPE_MAT4, 1);
        s_shadowParams = bgfx_create_uniform("u_shadowParams", BGFX_UNIFORM_TYPE_VEC4, 1);
        if (!bgfxIsValid(s_smapSampler) || !bgfxIsValid(s_shadowMat) || !bgfxIsValid(s_shadowParams))
        {
            LogError("[BGFX] Shadow uniforms create failed");
            DestroyShadow();
            return false;
        }
        LogInfo("[BGFX] Shadow program created: %u", s_shadowProgram.idx);
        return true;
    }

    // r4_rendertarget.cpp:1354-1367, need_to_render_sunshafts(): the predicate
    // MMSM_AUTO and MMSM_AUTODETECT defer to.
    //   o.advancedpp && ps_r_sun_shafts && E.m_fSunShaftsIntensity >= 0.0001
    // o.advancedpp (r4.cpp:280, r2_advanced_pp) is an Engine-layer global this layer
    // does not link, so the first term is left out rather than guessed at. The branch
    // is dead at the shipped ps_r3_minmax_sm = 0 (see kMinmaxSmMode), so nothing here
    // depends on the omission.
    bool NeedRenderSunShafts()
    {
        if (!ps_r_sun_shafts)
            return false;
        CEnvDescriptorMixer* env = g_pGamePersistent
            ? g_pGamePersistent->Environment().CurrentEnv
            : nullptr;
        if (!env)
            return false;
        return env->m_fSunShaftsIntensity >= 0.0001f;
    }

    // r4_rendertarget.cpp:1369-1393, use_minmax_sm_this_frame(), verbatim in its
    // structure: the switch on o.dx10_minmax_sm (= ps_r3_minmax_sm), with MMSM_ON
    // unconditional, MMSM_AUTO deferring to need_to_render_sunshafts() and
    // MMSM_AUTODETECT adding the screen-area test. default is the reference's own
    // `default: return false` (:1389-1390).
    //
    // The gate is NOT ps_r_sun_quality. r4.cpp:1460 reads o.dx10_minmax_sm and nothing
    // else, and the sun_quality test at r4.cpp:381 belongs to the MMSM_AUTODETECT
    // vendor probe, which only runs when the mode already is MMSM_AUTODETECT.
    //
    // At the shipped ps_r3_minmax_sm = 0 this returns false, and that is not a port
    // shortcut: the reference does not create r2_RT_smap_depth_minmax, does not define
    // USE_MINMAX_SM and never selects SE_SUN_NEAR_MINMAX either. The reduction below
    // and the minmax accumulator element are therefore dead in both, and the port keeps
    // them wired so that raising kMinmaxSmMode lights up exactly the reference's path.
    bool UseSunMinmax()
    {
        switch (kMinmaxSmMode)
        {
        case 1:     // MMSM_ON
            return true;
        case 2:     // MMSM_AUTO
            return NeedRenderSunShafts();
        case 3:     // MMSM_AUTODETECT
            return (s_width * (u32)s_height) >= kMinmaxSmScreenArea && NeedRenderSunShafts();
        default:    // MMSM_OFF
            return false;
        }
    }

    // r2_RT_smap_depth_minmax (r4_rendertarget.cpp:640): D3DFMT_R32F at
    // ps_r2_smapsize / 4, i.e. 512 for the default 2048 map, written by
    // CRenderTarget::create_minmax_SM (r4_rendertarget_create_minmaxSM.cpp:3-28)
    // through element 0 of CBlender_createminmax (dx11MinMaxSMBlender.cpp:11-18,
    // r_Pass "stub_notransform_2uv" / "create_minmax_sm", s_smap = r2_RT_smap_depth,
    // PassSET_ZB all false - no depth test, no depth attachment).
    bool EnsureSunMinmax()
    {
        if (!UseSunMinmax())
            return false;
        if (bgfxIsValid(s_smapMinmaxFb) && bgfxIsValid(s_smapMinmax) &&
            bgfxIsValid(s_minmaxProgram) && bgfxIsValid(s_smapMinmaxSampler))
            return true;

        const u32 size = kSunSmapSize / 4;
        const uint64_t flags = BGFX_TEXTURE_RT | BGFX_TEXTURE_U_CLAMP | BGFX_TEXTURE_V_CLAMP;
        s_smapMinmax = bgfx_create_texture_2d(size, size, false, 1, BGFX_TEXTURE_FORMAT_R32F, flags, nullptr, 0);
        bgfx_texture_handle_t attachments[1] = { s_smapMinmax };
        s_smapMinmaxFb = bgfx_create_frame_buffer_from_handles(1, attachments, true);
        if (!bgfxIsValid(s_smapMinmax) || !bgfxIsValid(s_smapMinmaxFb))
        {
            LogError("[BGFX] Sun min/max map create failed (%ux%u)", size, size);
            if (bgfxIsValid(s_smapMinmaxFb))
                bgfx_destroy_frame_buffer(s_smapMinmaxFb);
            if (bgfxIsValid(s_smapMinmax))
                bgfx_destroy_texture(s_smapMinmax);
            s_smapMinmaxFb = BGFX_INVALID_HANDLE;
            s_smapMinmax = BGFX_INVALID_HANDLE;
            return false;
        }
        s_minmaxProgram = BuildProgram("combine_1_vs.sc", "create_minmax_sm_ps.sc");
        s_smapMinmaxSampler = bgfx_create_uniform("s_smap_minmax", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        if (!bgfxIsValid(s_minmaxProgram) || !bgfxIsValid(s_smapMinmaxSampler))
        {
            LogError("[BGFX] Sun min/max program or sampler failed");
            if (bgfxIsValid(s_minmaxProgram))
                bgfx_destroy_program(s_minmaxProgram);
            if (bgfxIsValid(s_smapMinmaxSampler))
                bgfx_destroy_uniform(s_smapMinmaxSampler);
            bgfx_destroy_frame_buffer(s_smapMinmaxFb);
            bgfx_destroy_texture(s_smapMinmax);
            s_minmaxProgram = BGFX_INVALID_HANDLE;
            s_smapMinmaxSampler = BGFX_INVALID_HANDLE;
            s_smapMinmaxFb = BGFX_INVALID_HANDLE;
            s_smapMinmax = BGFX_INVALID_HANDLE;
            return false;
        }
        LogInfo("[BGFX] Sun min/max map created: %ux%u (AXR r2_RT_smap_depth_minmax, r4_rendertarget.cpp:640)", size, size);
        return true;
    }

    // =========================================================================
    // Screen-space ambient occlusion
    // =========================================================================
    // Reference: archive_sourse/Layers/xrRenderPC_R4/r4_rendertarget_phase_ssao.cpp
    // (phase_ssao, the half-resolution pass), blender_ssao.cpp (the element that
    // runs ssao_calc_nomsaa), r4_rendertarget.cpp:270-291 (generate_jitter) and
    // :856-874 (the r2_RT_ssao_temp target), driven by game_unpacked/shaders/r3/
    // ssao.ps and ssao_calc.ps and consumed by combine_1.ps:128-159 / :183.
    //
    // Like the shadow constants above, the SSAO_QUALITY the reference reads from
    // Layers/xrRender/xrRender_console.cpp is repeated here verbatim, because the
    // bgfx layer links neither that layer nor its import library. ps_r_ssao = 3
    // (xrRender_console.cpp:96) is the shipped default, r4_rendertarget.cpp:297-298
    // caps it to 3 for every non-hdao mode, and r4.cpp:1365-1371 hands it to the
    // shader as SSAO_QUALITY, which ssao.ps:35-56 turns into RINGS 3 / DIRS 8. The
    // shader hard-codes that kernel, so this value is what selects it; it is the
    // reference's default, not a tuned value.
    const u32 kSsaoQuality = 3;

    // r2_types.h:118 TEX_jitter - the side of the jitter0 dither texture. The
    // reference allocates TEX_jitter_count = 5 of them (r2_types.h:119) and the
    // blender helper stdafx.h:54-59 binds jitter0..jitter3 plus the HBAO float
    // noise; only jitter0 is read by calc_ssao (ssao.ps:156), so this port builds
    // that one and nothing else.
    const u32 kSsaoJitterSize = 64;

    void DestroySsao()
    {
        if (bgfxIsValid(s_ssaoProgram))
            bgfx_destroy_program(s_ssaoProgram);
        if (bgfxIsValid(s_ssaoPositionSampler))
            bgfx_destroy_uniform(s_ssaoPositionSampler);
        if (bgfxIsValid(s_ssaoGbufSampler))
            bgfx_destroy_uniform(s_ssaoGbufSampler);
        if (bgfxIsValid(s_ssaoJitterSampler))
            bgfx_destroy_uniform(s_ssaoJitterSampler);
        if (bgfxIsValid(s_ssaoNoiseTileFactor))
            bgfx_destroy_uniform(s_ssaoNoiseTileFactor);
        if (bgfxIsValid(s_ssaoKernelSize))
            bgfx_destroy_uniform(s_ssaoKernelSize);
        s_ssaoProgram = BGFX_INVALID_HANDLE;
        s_ssaoPositionSampler = BGFX_INVALID_HANDLE;
        s_ssaoGbufSampler = BGFX_INVALID_HANDLE;
        s_ssaoJitterSampler = BGFX_INVALID_HANDLE;
        s_ssaoNoiseTileFactor = BGFX_INVALID_HANDLE;
        s_ssaoKernelSize = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_ssaoFb))
            bgfx_destroy_frame_buffer(s_ssaoFb);
        s_ssaoFb = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_ssao))
            bgfx_destroy_texture(s_ssao);
        s_ssao = BGFX_INVALID_HANDLE;
        s_ssaoOk = false;
        if (bgfxIsValid(s_ssaoJitter))
            bgfx_destroy_texture(s_ssaoJitter);
        s_ssaoJitter = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_ssaoFallback))
            bgfx_destroy_texture(s_ssaoFallback);
        s_ssaoFallback = BGFX_INVALID_HANDLE;
    }

    // r4_rendertarget.cpp:270-291 generate_jitter. Per texel the reference draws
    // 2 * elem_count points in [0,256)^2, rejecting a candidate whose manhattan
    // distance to an already accepted one is below 32, and writes each point pair
    // as one DXGI_FORMAT_R8G8B8A8_SNORM texel through color_rgba(x, y, z, w)
    // with (x,y) = the first pair and (z,w) = the second pair transposed
    // (r4_rendertarget.cpp:289-290, :1082-1090).
    //
    // Two things cannot be reproduced literally and are worth naming:
    //   - the values come from ::Random, the engine's global generator, which is
    //     seeded per run, so the reference's own noise differs from run to run
    //     and there is nothing to match against. The port uses its own generator
    //     with a fixed seed instead of the shared one, because drawing from
    //     ::Random would shift the game's own random stream (AI, spawns, jitter
    //     of everything else) - a behaviour change well outside this pass.
    //   - the SNORM container itself: this bgfx build has no signed-normalised
    //     format (bgfx_capi.h:75-...), so the texels are stored as the floats the
    //     SNORM decode would have produced (byte / 127.5 - 1, the DXGI SNORM
    //     mapping of R8G8B8A8_SNORM). ssao.ps then reads exactly the values it
    //     reads in the reference; only the container differs.
    // jitter0 is the first of the four SNORM sheets (r4_rendertarget.cpp:1069), so
    // its texel is the *first* point pair of the eight the function accepts.
    static u32 s_ssaoJitterSeed = 0x13579bdfu;

    static u32 SsaoJitterRand()
    {
        // xorshift32; the only property the reference relies on is a uniform
        // draw over [0,256).
        u32 x = s_ssaoJitterSeed;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        s_ssaoJitterSeed = x;
        return x;
    }

    bool EnsureSsaoJitter()
    {
        if (bgfxIsValid(s_ssaoJitter))
            return true;
        if (!IsTextureSupported(BGFX_TEXTURE_FORMAT_RGBA16F))
        {
            LogError("[BGFX] SSAO jitter: RGBA16F unavailable");
            return false;
        }
        s_ssaoJitterSeed = 0x13579bdfu;

        const u32 size = kSsaoJitterSize;
        // RGBA16F, 4 floats per texel.
        std::vector<float> texels(size * size * 4, 0.0f);
        for (u32 y = 0; y < size; ++y)
        {
            for (u32 x = 0; x < size; ++x)
            {
                // generate_jitter: samples.size() < elem_count * 2, i.e. eight
                // points, of which only the first pair reaches jitter0.
                int points[8][2] = {};
                u32 accepted = 0;
                while (accepted < 8)
                {
                    int test[2] = { (int)(SsaoJitterRand() & 0xff), (int)(SsaoJitterRand() & 0xff) };
                    bool valid = true;
                    for (u32 t = 0; t < accepted; ++t)
                    {
                        const int dist = abs(test[0] - points[t][0]) + abs(test[1] - points[t][1]);
                        if (dist < 32)
                        {
                            valid = false;
                            break;
                        }
                    }
                    if (valid)
                    {
                        points[accepted][0] = test[0];
                        points[accepted][1] = test[1];
                        ++accepted;
                    }
                }
                // color_rgba(samples[0].x, samples[0].y, samples[1].y, samples[1].x)
                // of r4_rendertarget.cpp:290, through the R8G8B8A8_SNORM decode.
                const int bytes[4] =
                {
                    points[0][0], points[0][1],
                    points[1][1], points[1][0],
                };
                for (u32 c = 0; c < 4; ++c)
                    texels[(y * size + x) * 4 + c] = (float)bytes[c] / 127.5f - 1.0f;
            }
        }

        // stdafx.h:50 (the commented DX9 line of the same helper) and :60: the
        // jitter is a point-sampled, wrapping texture. Neither clamp bit is set,
        // which in bgfx is exactly the wrap address mode, and the three point
        // bits give smp_jitter its D3DTEXF_POINT filtering.
        const uint64_t flags = BGFX_TEXTURE_MIN_POINT | BGFX_TEXTURE_MAG_POINT | BGFX_TEXTURE_MIP_POINT;
        const uint32_t bytes = (uint32_t)(texels.size() * sizeof(float));
        const bgfx_memory_t* mem = bgfx_copy(texels.data(), bytes);
        s_ssaoJitter = bgfx_create_texture_2d((uint16_t)size, (uint16_t)size, false, 1,
            BGFX_TEXTURE_FORMAT_RGBA16F, flags, mem, 0);
        if (!bgfxIsValid(s_ssaoJitter))
        {
            LogError("[BGFX] SSAO jitter texture create failed (%ux%u)", size, size);
            s_ssaoJitter = BGFX_INVALID_HANDLE;
            return false;
        }
        LogInfo("[BGFX] SSAO jitter created: %ux%u (AXR jitter0, TEX_jitter, r2_types.h:118)", size, size);
        return true;
    }

    // Half-resolution occlusion target. r4_rendertarget_phase_ssao.cpp:52-55 sets
    // the viewport to dwWidth/2 x dwHeight/2 of a full-size r2_RT_ssao_temp and
    // the consumer reads it with a full-resolution coordinate, so the value the
    // consumer sees is the half-res one magnified 2x - a half-size target sampled
    // with the full-res tc is the same value, and it does not allocate the three
    // quarters of the reference's target nobody samples. Format D3DFMT_R16F
    // (r4_rendertarget.cpp:861).
    bool EnsureSsaoTargets()
    {
        const u32 w = (u32)s_width / 2;
        const u32 h = (u32)s_height / 2;
        if (w < 1 || h < 1)
            return false;
        if (bgfxIsValid(s_ssaoFb) && bgfxIsValid(s_ssao))
            return true;
        if (!IsTextureSupported(BGFX_TEXTURE_FORMAT_R16F))
        {
            LogError("[BGFX] SSAO target: R16F unavailable");
            return false;
        }
        const uint64_t colorFlags = BGFX_TEXTURE_RT | BGFX_TEXTURE_U_CLAMP | BGFX_TEXTURE_V_CLAMP;
        s_ssao = bgfx_create_texture_2d((uint16_t)w, (uint16_t)h, false, 1,
            BGFX_TEXTURE_FORMAT_R16F, colorFlags, nullptr, 0);
        if (!bgfxIsValid(s_ssao))
        {
            LogError("[BGFX] SSAO target texture create failed (%ux%u)", w, h);
            s_ssao = BGFX_INVALID_HANDLE;
            return false;
        }
        bgfx_texture_handle_t attachments[1] = { s_ssao };
        s_ssaoFb = bgfx_create_frame_buffer_from_handles(1, attachments, false);
        if (!bgfxIsValid(s_ssaoFb))
        {
            LogError("[BGFX] SSAO target framebuffer create failed (%ux%u)", w, h);
            s_ssaoFb = BGFX_INVALID_HANDLE;
            bgfx_destroy_texture(s_ssao);
            s_ssao = BGFX_INVALID_HANDLE;
            return false;
        }
        LogInfo("[BGFX] SSAO target created: %ux%u (AXR r2_RT_ssao_temp, half-res viewport, "
            "r4_rendertarget_phase_ssao.cpp:52-55)", w, h);
        return true;
    }

    bool EnsureSsaoProgram()
    {
        if (bgfxIsValid(s_ssaoProgram) && bgfxIsValid(s_ssaoPositionSampler) &&
            bgfxIsValid(s_ssaoGbufSampler) && bgfxIsValid(s_ssaoJitterSampler) &&
            bgfxIsValid(s_ssaoNoiseTileFactor) && bgfxIsValid(s_ssaoKernelSize))
            return true;

        if (!s_ssaoLayoutReady)
        {
            bgfx_vertex_layout_begin(&s_ssaoLayout, bgfx_get_renderer_type());
            bgfx_vertex_layout_add(&s_ssaoLayout, BGFX_ATTRIB_POSITION, 3, BGFX_ATTRIB_TYPE_FLOAT, false, false);
            bgfx_vertex_layout_add(&s_ssaoLayout, BGFX_ATTRIB_TEXCOORD0, 2, BGFX_ATTRIB_TYPE_FLOAT, false, false);
            bgfx_vertex_layout_end(&s_ssaoLayout);
            s_ssaoLayoutReady = true;
        }

        // combine_vs.sc emits the same fullscreen triangle and v_texcoord0 the
        // resolve and the combine consume, and the reference's own combine
        // vertex shader (combine_1.vs) does nothing else for this pass either.
        s_ssaoProgram = BuildProgram("combine_1_vs.sc", "ssao_calc_ps.sc");
        if (!bgfxIsValid(s_ssaoProgram))
        {
            LogError("[BGFX] SSAO program build failed");
            return false;
        }

        s_ssaoPositionSampler = bgfx_create_uniform("s_position", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_ssaoGbufSampler = bgfx_create_uniform("s_gbuf", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_ssaoJitterSampler = bgfx_create_uniform("s_jitter0", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_ssaoNoiseTileFactor = bgfx_create_uniform("u_ssao_noise_tile_factor", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_ssaoKernelSize = bgfx_create_uniform("u_ssao_kernel_size", BGFX_UNIFORM_TYPE_VEC4, 1);
        if (!bgfxIsValid(s_ssaoPositionSampler) || !bgfxIsValid(s_ssaoGbufSampler) ||
            !bgfxIsValid(s_ssaoJitterSampler) || !bgfxIsValid(s_ssaoNoiseTileFactor) ||
            !bgfxIsValid(s_ssaoKernelSize))
        {
            LogError("[BGFX] SSAO uniforms create failed");
            DestroySsao();
            return false;
        }
        LogInfo("[BGFX] SSAO program created: %u (SSAO_QUALITY %u, ssao.ps:35-56)", s_ssaoProgram.idx, kSsaoQuality);
        return true;
    }

    // -------------------------------------------------------------------------
    // fuckingsun->X.D.combine, 1:1 with r2_R_sun.cpp:436-636.
    //
    // The reference builds the sun matrix out of the camera frustum and the sun
    // direction, and it does so in eye space, feeding the frustum through the
    // *view* matrix. Everything the chain needs from the caster/receiver lists is
    // the depth range (r2_R_sun.cpp:487 BuildTSMProjectionMatrix_caster_depth_bounds)
    // and the R2FLAG_SUN_FOCUS refit (r2_R_sun.cpp:639-715); both are documented
    // deviations below. What stays untouched is the part that decides where the
    // shadow map lands, i.e. everything that is a function of the camera and the
    // sun alone:
    //   lightSpaceBasis      r2_R_sun.cpp:464-477  (BuildLSPSMProjectionMatrix)
    //   lightSpaceOrtho      r2_R_sun.cpp:503-504  off-centre ortho of the AABB
    //   trapezoid_space      r2_R_sun.cpp:519-633  shear + unsqueeze + x rescale
    // and the gate that chooses between them and the R2 cull_xform,
    // r2_R_sun.cpp:446.
    // -------------------------------------------------------------------------
    // Column-major 4x4, the same layout as the D3DXMATRIX the reference casts its
    // own matrices to, so every literal below can be compared with the original
    // element for element. Fmatrix/D3DXMATRIX are row-major with m[i][j]; the
    // literals here are the same rows, and m[i] is the i-th column here.
struct SunMatrix
{
    float m[16];
};

    // SunMatrix is the flat float[16] the reference's D3DXMATRIX casts to; Fmatrix
    // keeps m[i][j]. Same sixteen numbers, so a cascade fit is handed over as-is
    // (r2_R_sun.cpp:1266 fuckingsun->X.D.combine is an Fmatrix there too).
    static SunMatrix SunFromFmatrix(const Fmatrix& _m)
    {
        SunMatrix r;
        for (int i = 0; i < 4; ++i)
            for (int j = 0; j < 4; ++j)
                r.m[i*4 + j] = _m.m[i][j];
        return r;
    }

    static void SunMul(SunMatrix& _dst, const SunMatrix& _a, const SunMatrix& _b)
    {
        // _dst = _a * _b, the D3DXMatrixMultiply(out, a, b) convention
        // (r2_R_sun.cpp:611, :622, :629, :631-633).
        SunMatrix r;
        for (int i = 0; i < 4; ++i)
        {
            for (int j = 0; j < 4; ++j)
            {
                float s = 0.0f;
                for (int k = 0; k < 4; ++k)
                    s += _a.m[k * 4 + j] * _b.m[i * 4 + k];
                r.m[i * 4 + j] = s;
            }
        }
        _dst = r;
    }

    // D3DXVec3TransformCoord: the matrix part plus the translation, w = 1.
    static void SunXformCoord(float* _out, const SunMatrix& _m, const float* _in)
    {
        _out[0] = _m.m[0] * _in[0] + _m.m[1] * _in[1] + _m.m[2] * _in[2] + _m.m[3];
        _out[1] = _m.m[4] * _in[0] + _m.m[5] * _in[1] + _m.m[6] * _in[2] + _m.m[7];
        _out[2] = _m.m[8] * _in[0] + _m.m[9] * _in[1] + _m.m[10] * _in[2] + _m.m[11];
    }

    // D3DXMatrixOrthoOffCenterLH (r2_R_sun.cpp:504).
    static SunMatrix SunOrthoOffCenterLH(float _l, float _r, float _b, float _t, float _zn, float _zf)
    {
        SunMatrix r;
        r.m[0] = 2.0f / (_r - _l);   r.m[1] = 0.0f;                r.m[2] = 0.0f;                 r.m[3] = 0.0f;
        r.m[4] = 0.0f;               r.m[5] = 2.0f / (_t - _b);   r.m[6] = 0.0f;                 r.m[7] = 0.0f;
        r.m[8] = 0.0f;               r.m[9] = 0.0f;                r.m[10] = 1.0f / (_zf - _zn);  r.m[11] = 0.0f;
        r.m[12] = -(_r + _l) / (_r - _l);
        r.m[13] = -(_t + _b) / (_t - _b);
        r.m[14] = -_zn / (_zf - _zn);
        r.m[15] = 1.0f;
        return r;
    }

    // Builds fuckingsun->X.D.combine into _out, and reports through _ok whether
    // the TSM branch was taken. _lightDir is the sun's light-travel direction in
    // world space, i.e. CEnvDescriptor::sun_dir: the resolve's u_sunDir is
    // normalize(mView * sun_dir) and the shader turns it into the surface-to-light
    // vector with -normalize (accum_sun_near_ps.sc:53-61), which is the same sign
    // convention r2_R_sun.cpp:436 assumes when it negates fuckingsun->direction.
    static bool BuildSunMatrix(SunMatrix& _out, const float* _lightDir, const Fmatrix& _view,
                               float _fovRad, float _aspect, float _far)
    {
        SunMatrix eyeSpaceView;
        std::memcpy(eyeSpaceView.m, _view.m, sizeof(eyeSpaceView.m));

        // m_lightDir in eye space, r2_R_sun.cpp:436-442. m_fCosGamma is the tilt
        // between the light and the view, and it is the gate of r2_R_sun.cpp:446.
        float mLightDir[3] = { -_lightDir[0], -_lightDir[1], -_lightDir[2] };
        float upView[3];
        SunXformCoord(upView, eyeSpaceView, mLightDir); // D3DXVec3TransformNormal
        const float m_fCosGamma = mLightDir[0] * eyeSpaceView.m[2] +   // m_View._13
                                  mLightDir[1] * eyeSpaceView.m[6] +   // m_View._23
                                  mLightDir[2] * eyeSpaceView.m[10];   // m_View._33

        // R2FLAG_SUN_TSM is on in the reference build (xrRender_console.cpp:262),
        // and ps_r2_sun_tsm_projection is 0.3 (xrRender_console.cpp:301). The mask
        // itself is not reachable from here (see kSunSmapSize above), so the gate
        // keeps the flag side - the tilt test of r2_R_sun.cpp:446 - and takes the
        // projection constant, both of which are the reference's configured values.
        if (!(_abs(m_fCosGamma) < 0.99f && true))
        {
            // r2_R_sun.cpp:634-636 takes the R2 cull_xform here. That matrix comes
            // from a caster hull (DumbConvexVolume::compute_caster_model,
            // r2_R_sun.cpp:340-401) built over main_coarse_structure, which this
            // port has no equivalent of; the frustum AABB in light space below is
            // the same shape of fit with the casters left out.
        }

        // r2_R_sun.cpp:451-457: the 8 eye-space frustum corners, far plane first.
        // Frustum::pntList is not part of the archived sources, so the corners are
        // unprojected out of the projection directly; the reference only ever uses
        // them as two four-point sets ([0..3] = far, [4..7] = near) and every step
        // below is symmetric inside a plane, so the corner order inside a set does
        // not change the result.
        float frustumPnts[8][3];
        {
            const float tanHalf = tanf(_fovRad * 0.5f);
            const float nearZ = VIEWPORT_NEAR;
            // 4 far corners then 4 near corners, x/y signs sweeping the rectangle.
            const float signs[4][2] = { { -1.0f, -1.0f }, { 1.0f, -1.0f }, { -1.0f, 1.0f }, { 1.0f, 1.0f } };
            for (int i = 0; i < 4; ++i)
            {
                frustumPnts[i][0] = signs[i][0] * tanHalf * _aspect * _far;
                frustumPnts[i][1] = signs[i][1] * tanHalf * _far;
                frustumPnts[i][2] = -_far;
                frustumPnts[i + 4][0] = signs[i][0] * tanHalf * _aspect * nearZ;
                frustumPnts[i + 4][1] = signs[i][1] * tanHalf * nearZ;
                frustumPnts[i + 4][2] = -nearZ;
            }
        }

        // r2_R_sun.cpp:464-471: upVector = normalize(m_lightDir in eye space),
        // leftVector = normalize(cross(up, (0,0,-1))), viewVector = cross(up, left).
        float leftVector[3], viewVector[3];
        {
            const float eyeVector[3] = { 0.0f, 0.0f, -1.0f };
            float l = _sqrt(upView[0] * upView[0] + upView[1] * upView[1] + upView[2] * upView[2]);
            if (l < 1e-8f)
                l = 1.0f;
            leftVector[0] = upView[1] * eyeVector[2] - upView[2] * eyeVector[1];
            leftVector[1] = upView[2] * eyeVector[0] - upView[0] * eyeVector[2];
            leftVector[2] = upView[0] * eyeVector[1] - upView[1] * eyeVector[0];
            l = _sqrt(leftVector[0] * leftVector[0] + leftVector[1] * leftVector[1] + leftVector[2] * leftVector[2]);
            if (l < 1e-8f)
                l = 1.0f;
            leftVector[0] /= l; leftVector[1] /= l; leftVector[2] /= l;
            viewVector[0] = upView[1] * leftVector[2] - upView[2] * leftVector[1];
            viewVector[1] = upView[2] * leftVector[0] - upView[0] * leftVector[2];
            viewVector[2] = upView[0] * leftVector[1] - upView[1] * leftVector[0];
        }

        // r2_R_sun.cpp:473-477, the LSPSM light space with Y and Z permuted.
        SunMatrix lightSpaceBasis;
        lightSpaceBasis.m[0] = leftVector[0];  lightSpaceBasis.m[1] = viewVector[0];  lightSpaceBasis.m[2] = -upView[0];  lightSpaceBasis.m[3] = 0.0f;
        lightSpaceBasis.m[4] = leftVector[1];  lightSpaceBasis.m[5] = viewVector[1];  lightSpaceBasis.m[6] = -upView[1];  lightSpaceBasis.m[7] = 0.0f;
        lightSpaceBasis.m[8] = leftVector[2];  lightSpaceBasis.m[9] = viewVector[2];  lightSpaceBasis.m[10] = -upView[2]; lightSpaceBasis.m[11] = 0.0f;
        lightSpaceBasis.m[12] = 0.0f;          lightSpaceBasis.m[13] = 0.0f;           lightSpaceBasis.m[14] = 0.0f;         lightSpaceBasis.m[15] = 1.0f;

        // r2_R_sun.cpp:480, rotate the eye frustum into light space.
        for (int i = 0; i < 8; ++i)
            SunXformCoord(frustumPnts[i], lightSpaceBasis, frustumPnts[i]);

        // r2_R_sun.cpp:489-501. The reference takes min/max over the frustum AABB and
        // the light-space z bounds of every shadow caster
        // (BuildTSMProjectionMatrix_caster_depth_bounds, r2_R_sun.cpp:487, driven by
        // s_casters that r_dsgraph_render_subspace fills at r2_R_sun.cpp:416). The
        // port has no caster list at matrix-build time - the walk that could produce
        // one has not run yet, and it runs with this matrix - so the depth range is
        // the frustum's. Casters outside it are clipped by the ortho box, which is
        // what fBias (below) then compensates for, exactly as it does in the
        // reference when the near plane cuts the map.
        float min_z = frustumPnts[0][2], max_z = frustumPnts[0][2];
        float min_x = frustumPnts[0][0], max_x = frustumPnts[0][0];
        float min_y = frustumPnts[0][1], max_y = frustumPnts[0][1];
        for (int i = 1; i < 8; ++i)
        {
            min_x = _min(min_x, frustumPnts[i][0]); max_x = _max(max_x, frustumPnts[i][0]);
            min_y = _min(min_y, frustumPnts[i][1]); max_y = _max(max_y, frustumPnts[i][1]);
            min_z = _min(min_z, frustumPnts[i][2]); max_z = _max(max_z, frustumPnts[i][2]);
        }
        if (min_z <= 1.0f)
        {
            // r2_R_sun.cpp:494-500: push the whole box to z >= 1.
            for (int i = 0; i < 8; ++i)
                frustumPnts[i][2] -= min_z - 1.0f;
            max_z = -min_z + max_z + 1.0f;
            min_z = 1.0f;
        }

        // r2_R_sun.cpp:503-504.
        SunMatrix lightSpaceOrtho = SunOrthoOffCenterLH(min_x, max_x, min_y, max_y, min_z, max_z);

        // r2_R_sun.cpp:507: the frustum through the ortho, which is what the
        // trapezoid fit below operates on.
        for (int i = 0; i < 8; ++i)
            SunXformCoord(frustumPnts[i], lightSpaceOrtho, frustumPnts[i]);

        // r2_R_sun.cpp:509-517: the centre of the near plane and of the far plane.
        float centerPts[2][2];
        for (int j = 0; j < 2; ++j)
        {
            const int base = j ? 0 : 4; // far plane first, near plane second
            centerPts[j][0] = 0.25f * (frustumPnts[base + 0][0] + frustumPnts[base + 1][0] +
                                       frustumPnts[base + 2][0] + frustumPnts[base + 3][0]);
            centerPts[j][1] = 0.25f * (frustumPnts[base + 0][1] + frustumPnts[base + 1][1] +
                                       frustumPnts[base + 2][1] + frustumPnts[base + 3][1]);
        }
        const float centerOrig[2] = { (centerPts[0][0] + centerPts[1][0]) * 0.5f,
                                       (centerPts[0][1] + centerPts[1][1]) * 0.5f };

        // r2_R_sun.cpp:521-543: xlate_center then rot_center, which puts the frustum's
        // centre line onto y = 0.
        SunMatrix xlate_center;
        xlate_center.m[0] = 1.0f; xlate_center.m[1] = 0.0f; xlate_center.m[2] = 0.0f; xlate_center.m[3] = 0.0f;
        xlate_center.m[4] = 0.0f; xlate_center.m[5] = 1.0f; xlate_center.m[6] = 0.0f; xlate_center.m[7] = 0.0f;
        xlate_center.m[8] = 0.0f; xlate_center.m[9] = 0.0f; xlate_center.m[10] = 1.0f; xlate_center.m[11] = 0.0f;
        xlate_center.m[12] = -centerOrig[0]; xlate_center.m[13] = -centerOrig[1]; xlate_center.m[14] = 0.0f; xlate_center.m[15] = 1.0f;

        const float x_len = centerPts[1][0] - centerOrig[0];
        const float y_len = centerPts[1][1] - centerOrig[1];
        const float half_center_len = _sqrt(x_len * x_len + y_len * y_len);
        const float cos_theta = half_center_len > 0.0f ? x_len / half_center_len : 1.0f;
        const float sin_theta = half_center_len > 0.0f ? y_len / half_center_len : 0.0f;
        SunMatrix rot_center;
        rot_center.m[0] = cos_theta; rot_center.m[1] = -sin_theta; rot_center.m[2] = 0.0f; rot_center.m[3] = 0.0f;
        rot_center.m[4] = sin_theta; rot_center.m[5] = cos_theta;  rot_center.m[6] = 0.0f; rot_center.m[7] = 0.0f;
        rot_center.m[8] = 0.0f;       rot_center.m[9] = 0.0f;       rot_center.m[10] = 1.0f; rot_center.m[11] = 0.0f;
        rot_center.m[12] = 0.0f;      rot_center.m[13] = 0.0f;      rot_center.m[14] = 0.0f; rot_center.m[15] = 1.0f;

        SunMatrix trapezoid_space;
        SunMul(trapezoid_space, xlate_center, rot_center);
        for (int i = 0; i < 8; ++i)
            SunXformCoord(frustumPnts[i], trapezoid_space, frustumPnts[i]);

        // r2_R_sun.cpp:546-566: the AABB in the rotated space, scaled so it fills
        // the unit square on both axes.
        float aabbMinX = frustumPnts[0][0], aabbMaxX = frustumPnts[0][0];
        float aabbMinY = frustumPnts[0][1], aabbMaxY = frustumPnts[0][1];
        for (int i = 1; i < 8; ++i)
        {
            aabbMinX = _min(aabbMinX, frustumPnts[i][0]); aabbMaxX = _max(aabbMaxX, frustumPnts[i][0]);
            aabbMinY = _min(aabbMinY, frustumPnts[i][1]); aabbMaxY = _max(aabbMaxY, frustumPnts[i][1]);
        }
        const float x_scale = 1.0f / _max(_abs(aabbMaxX), _abs(aabbMinX));
        const float y_scale = 1.0f / _max(_abs(aabbMaxY), _abs(aabbMinY));
        SunMatrix scale_center;
        scale_center.m[0] = x_scale; scale_center.m[1] = 0.0f;       scale_center.m[2] = 0.0f; scale_center.m[3] = 0.0f;
        scale_center.m[4] = 0.0f;     scale_center.m[5] = y_scale;   scale_center.m[6] = 0.0f; scale_center.m[7] = 0.0f;
        scale_center.m[8] = 0.0f;     scale_center.m[9] = 0.0f;       scale_center.m[10] = 1.0f; scale_center.m[11] = 0.0f;
        scale_center.m[12] = 0.0f;    scale_center.m[13] = 0.0f;      scale_center.m[14] = 0.0f; scale_center.m[15] = 1.0f;
        SunMul(trapezoid_space, trapezoid_space, scale_center);
        aabbMinX *= x_scale; aabbMaxX *= x_scale;
        aabbMinY *= y_scale; aabbMaxY *= y_scale;

        // r2_R_sun.cpp:568-574: the projection point Q, eta away from the top line.
        const float m_fTSM_Delta = kSunTsmProjection;
        const float lambda = aabbMaxX - aabbMinX;
        const float delta_proj = m_fTSM_Delta * lambda;
        const float xi = -0.6f;
        const float eta = (lambda * delta_proj * (1.0f + xi)) / (lambda * (1.0f - xi) - 2.0f * delta_proj);
        const float projectionPtQ[2] = { aabbMaxX + eta, 0.0f };

        // r2_R_sun.cpp:578-590: the projection field of view, the extreme slopes
        // from Q to the frustum points.
        float max_slope = -1e32f, min_slope = 1e32f;
        for (int i = 0; i < 8; ++i)
        {
            const float tmp_x = frustumPnts[i][0] * x_scale;
            const float tmp_y = frustumPnts[i][1] * y_scale;
            const float x_dist = tmp_x - projectionPtQ[0];
            if (!(tmp_y == 0.0f || x_dist == 0.0f))
            {
                max_slope = _max(max_slope, tmp_y / x_dist);
                min_slope = _min(min_slope, tmp_y / x_dist);
            }
        }
        const float xf = lambda + eta;   // r2_R_sun.cpp:593, xn = eta is the literal's own value

        // r2_R_sun.cpp:595-599: move Q to the origin.
        SunMatrix ptQ_xlate;
        ptQ_xlate.m[0] = -1.0f; ptQ_xlate.m[1] = 0.0f; ptQ_xlate.m[2] = 0.0f; ptQ_xlate.m[3] = 0.0f;
        ptQ_xlate.m[4] = 0.0f;  ptQ_xlate.m[5] = 1.0f; ptQ_xlate.m[6] = 0.0f; ptQ_xlate.m[7] = 0.0f;
        ptQ_xlate.m[8] = 0.0f;  ptQ_xlate.m[9] = 0.0f; ptQ_xlate.m[10] = 1.0f; ptQ_xlate.m[11] = 0.0f;
        ptQ_xlate.m[12] = projectionPtQ[0]; ptQ_xlate.m[13] = 0.0f; ptQ_xlate.m[14] = 0.0f; ptQ_xlate.m[15] = 1.0f;
        SunMul(trapezoid_space, trapezoid_space, ptQ_xlate);

        // r2_R_sun.cpp:603-611: the shear that balances the trapezoid around y = 0.
        const float shear_amt = (max_slope + _abs(min_slope)) * 0.5f - max_slope;
        max_slope += shear_amt;
        SunMatrix trapezoid_shear;
        trapezoid_shear.m[0] = 1.0f;       trapezoid_shear.m[1] = shear_amt; trapezoid_shear.m[2] = 0.0f; trapezoid_shear.m[3] = 0.0f;
        trapezoid_shear.m[4] = 0.0f;       trapezoid_shear.m[5] = 1.0f;       trapezoid_shear.m[6] = 0.0f; trapezoid_shear.m[7] = 0.0f;
        trapezoid_shear.m[8] = 0.0f;       trapezoid_shear.m[9] = 0.0f;       trapezoid_shear.m[10] = 1.0f; trapezoid_shear.m[11] = 0.0f;
        trapezoid_shear.m[12] = 0.0f;      trapezoid_shear.m[13] = 0.0f;      trapezoid_shear.m[14] = 0.0f; trapezoid_shear.m[15] = 1.0f;
        SunMul(trapezoid_space, trapezoid_space, trapezoid_shear);

        // r2_R_sun.cpp:614-622: the 2D projection that unsqueezes the top line.
        const float z_aspect = (max_z - min_z) / (aabbMaxY - aabbMinY);
        SunMatrix trapezoid_projection;
        trapezoid_projection.m[0] = xf / (xf - eta); trapezoid_projection.m[1] = 0.0f;  trapezoid_projection.m[2] = 0.0f; trapezoid_projection.m[3] = 1.0f;
        trapezoid_projection.m[4] = 0.0f;              trapezoid_projection.m[5] = 1.0f / max_slope; trapezoid_projection.m[6] = 0.0f; trapezoid_projection.m[7] = 0.0f;
        trapezoid_projection.m[8] = 0.0f;              trapezoid_projection.m[9] = 0.0f;  trapezoid_projection.m[10] = 1.0f / (z_aspect * max_slope); trapezoid_projection.m[11] = 0.0f;
        trapezoid_projection.m[12] = -eta * xf / (xf - eta); trapezoid_projection.m[13] = 0.0f; trapezoid_projection.m[14] = 0.0f; trapezoid_projection.m[15] = 0.0f;
        SunMul(trapezoid_space, trapezoid_space, trapezoid_projection);

        // r2_R_sun.cpp:625-629: x is [0,1] after the projection, expand it to [-1,1].
        SunMatrix biasedScaleX;
        biasedScaleX.m[0] = 2.0f; biasedScaleX.m[1] = 0.0f; biasedScaleX.m[2] = 0.0f; biasedScaleX.m[3] = 0.0f;
        biasedScaleX.m[4] = 0.0f; biasedScaleX.m[5] = 1.0f; biasedScaleX.m[6] = 0.0f; biasedScaleX.m[7] = 0.0f;
        biasedScaleX.m[8] = 0.0f; biasedScaleX.m[9] = 0.0f; biasedScaleX.m[10] = 1.0f; biasedScaleX.m[11] = 0.0f;
        biasedScaleX.m[12] = -1.0f; biasedScaleX.m[13] = 0.0f; biasedScaleX.m[14] = 0.0f; biasedScaleX.m[15] = 1.0f;
        SunMul(trapezoid_space, trapezoid_space, biasedScaleX);

        // r2_R_sun.cpp:631-633: m_LightViewProj = view * lightSpaceBasis * ortho * trapezoid.
        SunMatrix lightViewProj;
        SunMul(lightViewProj, eyeSpaceView, lightSpaceBasis);
        SunMul(lightViewProj, lightViewProj, lightSpaceOrtho);
        SunMul(lightViewProj, lightViewProj, trapezoid_space);

        // r2_R_sun.cpp:639-715, R2FLAG_SUN_FOCUS: the refit onto the receiver AABB.
        // The reference gets it from s_casters / s_receivers == main_coarse_structure
        // (r2_R_sun.cpp:414-417, :655-669), i.e. from the spatial database of the
        // level, which this port does not have - the port's visual list carries no
        // per-object bounds at draw time. The frustum fit above is kept instead, so
        // the shadow map keeps the whole visible frustum and its effective texel
        // density is below the reference's focused one. This is the only thing left
        // out of the matrix, and it is a fit, not a sampling rule: the sampling in
        // accum_sun_near_ps.sc is the reference's PCSS unchanged.
        _out = lightViewProj;
        return true;
    }

    bgfx_program_handle_t BuildProgram(const char* _vs, const char* _ps)
    {
        std::vector<uint8_t> vsBlob;
        std::vector<uint8_t> psBlob;
        if (!bgfxShaderCompileFile(_vs, 'v', vsBlob) || !bgfxShaderCompileFile(_ps, 'f', psBlob) ||
            vsBlob.empty() || psBlob.empty())
            return BGFX_INVALID_HANDLE;
        bgfx_shader_handle_t vsh = bgfx_create_shader(bgfx_copy(vsBlob.data(), (uint32_t)vsBlob.size()));
        bgfx_shader_handle_t fsh = bgfx_create_shader(bgfx_copy(psBlob.data(), (uint32_t)psBlob.size()));
        if (!bgfxIsValid(vsh) || !bgfxIsValid(fsh))
        {
            if (bgfxIsValid(vsh))
                bgfx_destroy_shader(vsh);
            if (bgfxIsValid(fsh))
                bgfx_destroy_shader(fsh);
            return BGFX_INVALID_HANDLE;
        }
        bgfx_program_handle_t program = bgfx_create_program(vsh, fsh, true);
        if (!bgfxIsValid(program))
        {
            bgfx_destroy_shader(vsh);
            bgfx_destroy_shader(fsh);
            return BGFX_INVALID_HANDLE;
        }
        return program;
    }

    bool EnsureLuminanceLayout()
    {
        if (s_lumLayoutReady)
            return true;
        bgfx_vertex_layout_begin(&s_lumLayout, bgfx_get_renderer_type());
        bgfx_vertex_layout_add(&s_lumLayout, BGFX_ATTRIB_POSITION, 3, BGFX_ATTRIB_TYPE_FLOAT, false, false);
        bgfx_vertex_layout_add(&s_lumLayout, BGFX_ATTRIB_TEXCOORD0, 2, BGFX_ATTRIB_TYPE_FLOAT, false, false);
        bgfx_vertex_layout_end(&s_lumLayout);
        s_lumLayoutReady = true;
        return true;
    }

    bool EnsureLuminancePrograms()
    {
        if (bgfxIsValid(s_lumProgram1) && bgfxIsValid(s_lumProgram2) && bgfxIsValid(s_lumProgram3) &&
            bgfxIsValid(s_lumImage) && bgfxIsValid(s_lumPrev) &&
            bgfxIsValid(s_lumMiddleGray) && bgfxIsValid(s_lumTexel))
            return EnsureLuminanceLayout();
        EnsureLuminanceLayout();
        // blender_luminance.cpp:16/:23/:30 - three elements, each a separate
        // shader:begin pair. The port keeps one program per element instead of
        // selecting the pass from a uniform, which is what the reference does by
        // having three shaders in the first place.
        s_lumProgram1 = BuildProgram("stub_notransform_build_vs.sc", "bloom_luminance_1_ps.sc");
        s_lumProgram2 = BuildProgram("stub_notransform_filter_vs.sc", "bloom_luminance_2_ps.sc");
        s_lumProgram3 = BuildProgram("stub_notransform_filter_vs.sc", "bloom_luminance_3_ps.sc");
        if (!bgfxIsValid(s_lumProgram1) || !bgfxIsValid(s_lumProgram2) || !bgfxIsValid(s_lumProgram3))
        {
            LogError("[BGFX] Luminance program build failed");
            DestroyLuminancePrograms();
            return false;
        }
        s_lumImage = bgfx_create_uniform("s_image", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_lumPrev = bgfx_create_uniform("s_prev", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_lumMiddleGray = bgfx_create_uniform("u_middleGray", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_lumTexel = bgfx_create_uniform("u_texel", BGFX_UNIFORM_TYPE_VEC4, 1);
        if (!bgfxIsValid(s_lumImage) || !bgfxIsValid(s_lumPrev) || !bgfxIsValid(s_lumMiddleGray) ||
            !bgfxIsValid(s_lumTexel))
        {
            LogError("[BGFX] Luminance uniforms create failed");
            DestroyLuminancePrograms();
            return false;
        }
        LogInfo("[BGFX] Luminance programs created: %u/%u/%u", s_lumProgram1.idx, s_lumProgram2.idx,
            s_lumProgram3.idx);
        return true;
    }

    bool CreateLuminanceTargets()
    {
        DestroyLuminanceTargets();
        const uint64_t flags = BGFX_TEXTURE_RT | BGFX_TEXTURE_U_CLAMP | BGFX_TEXTURE_V_CLAMP;
        bgfx_texture_format_t format = BGFX_TEXTURE_FORMAT_RGBA16F;
        if (!IsTextureSupported(format))
            format = BGFX_TEXTURE_FORMAT_RGBA32F;
        if (!IsTextureSupported(format))
        {
            LogError("[BGFX] Luminance target format unavailable");
            return false;
        }
        const bgfx_texture_format_t oneFormat = IsTextureSupported(BGFX_TEXTURE_FORMAT_R32F)
            ? BGFX_TEXTURE_FORMAT_R32F : format;

        s_lum64 = bgfx_create_texture_2d(64, 64, false, 1, format, flags, nullptr, 0);
        s_lum8 = bgfx_create_texture_2d(8, 8, false, 1, format, flags, nullptr, 0);
        if (oneFormat == BGFX_TEXTURE_FORMAT_R32F)
        {
            const float initial = 127.0f / 255.0f;
            for (u32 i = 0; i < 2; ++i)
                s_lum1[i] = bgfx_create_texture_2d(1, 1, false, 1, oneFormat, flags,
                    bgfx_copy(&initial, sizeof(initial)), 0);
        }
        else
        {
            const float initial[4] = { 127.0f / 255.0f, 0.0f, 0.0f, 1.0f };
            for (u32 i = 0; i < 2; ++i)
                s_lum1[i] = bgfx_create_texture_2d(1, 1, false, 1, oneFormat, flags,
                    bgfx_copy(initial, sizeof(initial)), 0);
        }
        if (!bgfxIsValid(s_lum64) || !bgfxIsValid(s_lum8) || !bgfxIsValid(s_lum1[0]) || !bgfxIsValid(s_lum1[1]))
        {
            LogError("[BGFX] Luminance target texture create failed");
            DestroyLuminanceTargets();
            return false;
        }
        bgfx_texture_handle_t a64[] = { s_lum64 };
        bgfx_texture_handle_t a8[] = { s_lum8 };
        bgfx_texture_handle_t a1[] = { s_lum1[0] };
        bgfx_texture_handle_t a2[] = { s_lum1[1] };
        s_lum64Fb = bgfx_create_frame_buffer_from_handles(1, a64, true);
        s_lum8Fb = bgfx_create_frame_buffer_from_handles(1, a8, true);
        s_lum1Fb[0] = bgfx_create_frame_buffer_from_handles(1, a1, true);
        s_lum1Fb[1] = bgfx_create_frame_buffer_from_handles(1, a2, true);
        if (!bgfxIsValid(s_lum64Fb) || !bgfxIsValid(s_lum8Fb) || !bgfxIsValid(s_lum1Fb[0]) || !bgfxIsValid(s_lum1Fb[1]))
        {
            LogError("[BGFX] Luminance framebuffer create failed");
            DestroyLuminanceTargets();
            return false;
        }
        s_lumTonemapIndex = false;
        s_luminanceAdapt = 0.5f;
        LogInfo("[BGFX] Luminance targets created: 64x64 -> 8x8 -> 1x1 format=%d one=%d", (int)format, (int)oneFormat);
        return true;
    }

    bool EnsureLuminanceTargets()
    {
        if (bgfxIsValid(s_lum64Fb) && bgfxIsValid(s_lum8Fb) && bgfxIsValid(s_lum1Fb[0]) &&
            bgfxIsValid(s_lum1Fb[1]) && bgfxIsValid(s_lum64) && bgfxIsValid(s_lum8) &&
            bgfxIsValid(s_lum1[0]) && bgfxIsValid(s_lum1[1]))
            return true;
        return CreateLuminanceTargets();
    }

    // combine_1 (AXR blender_combine.cpp:14-61, combine_1_nomsaa): the pass that
    // owns BOTH halves of the split-HDR pair (common_functions.h:23-33), so its
    // framebuffer is the two-attachment rt_Generic_0 / rt_Generic_1 of
    // u_setrt(rt_Generic_0, rt_Generic_1, 0, HW.pBaseZB)
    // (r4_rendertarget_phase_combine.cpp:143-145) and combine_1_ps.sc writes
    // gl_FragData[0] (low) and gl_FragData[1] (high).
    bool EnsureCombineProgram()
    {
    if (bgfxIsValid(s_combineProgram) && bgfxIsValid(s_hdrSampler) && bgfxIsValid(s_tonemapSampler) &&
        bgfxIsValid(s_positionSampler) && bgfxIsValid(s_bloomSampler) && bgfxIsValid(s_distortSampler) &&
        bgfxIsValid(s_exposure) &&
            bgfxIsValid(s_fogParams) && bgfxIsValid(s_fogColor) && bgfxIsValid(s_lowlandFogParams) &&
            bgfxIsValid(s_sunDir) && bgfxIsValid(s_sunColor) && bgfxIsValid(s_sunSpec) &&
            bgfxIsValid(s_mCurrent) && bgfxIsValid(s_mPrevious) && bgfxIsValid(s_mBlur) &&
            bgfxIsValid(s_ppFlags) && bgfxIsValid(s_ppImg) && bgfxIsValid(s_ppCg) &&
            bgfxIsValid(s_colorDrag) && bgfxIsValid(s_ppTime))
            return true;

        if (!s_combineLayoutReady)
        {
            bgfx_vertex_layout_begin(&s_combineLayout, bgfx_get_renderer_type());
            bgfx_vertex_layout_add(&s_combineLayout, BGFX_ATTRIB_POSITION, 3, BGFX_ATTRIB_TYPE_FLOAT, false, false);
            bgfx_vertex_layout_add(&s_combineLayout, BGFX_ATTRIB_TEXCOORD0, 2, BGFX_ATTRIB_TYPE_FLOAT, false, false);
            bgfx_vertex_layout_end(&s_combineLayout);
            s_combineLayoutReady = true;
        }

        std::vector<uint8_t> vsBlob;
        std::vector<uint8_t> psBlob;
        if (!bgfxShaderCompileFile("combine_1_vs.sc", 'v', vsBlob) ||
            !bgfxShaderCompileFile("combine_1_ps.sc", 'f', psBlob) ||
            vsBlob.empty() || psBlob.empty())
        {
            LogError("[BGFX] Combine program build failed");
            return false;
        }

        bgfx_shader_handle_t vsh = bgfx_create_shader(bgfx_copy(vsBlob.data(), (uint32_t)vsBlob.size()));
        bgfx_shader_handle_t fsh = bgfx_create_shader(bgfx_copy(psBlob.data(), (uint32_t)psBlob.size()));
        if (!bgfxIsValid(vsh) || !bgfxIsValid(fsh))
        {
            if (bgfxIsValid(vsh))
                bgfx_destroy_shader(vsh);
            if (bgfxIsValid(fsh))
                bgfx_destroy_shader(fsh);
            LogError("[BGFX] Combine shader create failed");
            return false;
        }

        s_combineProgram = bgfx_create_program(vsh, fsh, true);
        if (!bgfxIsValid(s_combineProgram))
        {
            bgfx_destroy_shader(vsh);
            bgfx_destroy_shader(fsh);
            LogError("[BGFX] Combine program create failed");
            return false;
        }

        s_hdrSampler = bgfx_create_uniform("s_hdr", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_tonemapSampler = bgfx_create_uniform("s_tonemap", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_positionSampler = bgfx_create_uniform("s_position", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_bloomSampler = bgfx_create_uniform("s_bloom", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_distortSampler = bgfx_create_uniform("s_distort", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_exposure = bgfx_create_uniform("u_exposure", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_fogParams = bgfx_create_uniform("u_fogParams", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_fogColor = bgfx_create_uniform("u_fogColor", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_lowlandFogParams = bgfx_create_uniform("u_lowlandFogParams", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_sunDir = bgfx_create_uniform("u_sunDir", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_sunColor = bgfx_create_uniform("u_sunColor", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_sunStatic = bgfx_create_uniform("u_sunStatic", BGFX_UNIFORM_TYPE_VEC4, 1);
    s_sunSpec = bgfx_create_uniform("u_sunSpec", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_mCurrent = bgfx_create_uniform("u_mCurrent", BGFX_UNIFORM_TYPE_MAT4, 1);
        s_mPrevious = bgfx_create_uniform("u_mPrevious", BGFX_UNIFORM_TYPE_MAT4, 1);
        s_mBlur = bgfx_create_uniform("u_mBlur", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_ppFlags = bgfx_create_uniform("u_ppFlags", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_ppImg = bgfx_create_uniform("u_ppImg", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_ppCg = bgfx_create_uniform("u_ppCg", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_colorDrag = bgfx_create_uniform("u_colorDrag", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_ppTime = bgfx_create_uniform("u_ppTime", BGFX_UNIFORM_TYPE_VEC4, 1);
        if (!bgfxIsValid(s_hdrSampler) || !bgfxIsValid(s_tonemapSampler) || !bgfxIsValid(s_positionSampler) ||
            !bgfxIsValid(s_bloomSampler) || !bgfxIsValid(s_distortSampler) ||
            !bgfxIsValid(s_exposure) || !bgfxIsValid(s_fogParams) || !bgfxIsValid(s_fogColor) ||
    !bgfxIsValid(s_lowlandFogParams) || !bgfxIsValid(s_sunDir) || !bgfxIsValid(s_sunColor) ||
    !bgfxIsValid(s_sunSpec) || !bgfxIsValid(s_mCurrent) || !bgfxIsValid(s_mPrevious) ||
    !bgfxIsValid(s_mBlur) || !bgfxIsValid(s_ppFlags) || !bgfxIsValid(s_ppImg) ||
    !bgfxIsValid(s_ppCg) || !bgfxIsValid(s_colorDrag) || !bgfxIsValid(s_ppTime))
    {
        LogError("[BGFX] Combine uniforms create failed");
            DestroyCombineProgram();
            return false;
        }

        LogInfo("[BGFX] Combine program created: %u", s_combineProgram.idx);
        return true;
    }

    // combine_2_naa (AXR blender_combine.cpp:63-160, driven from
    // r4_rendertarget_phase_combine.cpp:557-657). Its own program because the
    // reference's two combine passes are two different shaders - the split here is
    // exactly the reference's, not a fusion undone.
    bool EnsureCombine2Program()
    {
        if (bgfxIsValid(s_combine2Program))
            return true;

        s_combine2Program = BuildProgram("combine_1_vs.sc", "combine_2_naa_ps.sc");
        if (!bgfxIsValid(s_combine2Program))
        {
            LogError("[BGFX] Combine_2_naa program build failed");
            return false;
        }
        if (!bgfxIsValid(s_combine2ImageSampler))
            s_combine2ImageSampler = bgfx_create_uniform("s_image", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        if (!bgfxIsValid(s_combine2ImageSampler))
        {
            LogError("[BGFX] Combine_2_naa s_image sampler create failed");
            return false;
        }
        LogInfo("[BGFX] Combine_2_naa program created: %u", s_combine2Program.idx);
        return true;
    }

    bool EnsureResolveProgram()
    {
        if (bgfxIsValid(s_resolveProgram) && bgfxIsValid(s_litSampler) &&
            bgfxIsValid(s_litPositionSampler) && bgfxIsValid(s_litGbufSampler) &&
            bgfxIsValid(s_hemiColor) && bgfxIsValid(s_ambientColor) &&
            bgfxIsValid(s_envCube0) && bgfxIsValid(s_envCube1) && bgfxIsValid(s_cubeValid) &&
            bgfxIsValid(s_lightCount) && bgfxIsValid(s_lights) && bgfxIsValid(s_lightParams) &&
            bgfxIsValid(s_accumSunProgram) && bgfxIsValid(s_accumBaseProgram) &&
            (!UseSunMinmax() || bgfxIsValid(s_accumSunMinmaxProgram)) &&
            bgfxIsValid(s_ambientProgram) && bgfxIsValid(s_accumSampler) &&
            bgfxIsValid(s_ambientSampler))
            return true;

        if (!s_resolveLayoutReady)
        {
            bgfx_vertex_layout_begin(&s_resolveLayout, bgfx_get_renderer_type());
            bgfx_vertex_layout_add(&s_resolveLayout, BGFX_ATTRIB_POSITION, 3, BGFX_ATTRIB_TYPE_FLOAT, false, false);
            bgfx_vertex_layout_add(&s_resolveLayout, BGFX_ATTRIB_TEXCOORD0, 2, BGFX_ATTRIB_TYPE_FLOAT, false, false);
            bgfx_vertex_layout_end(&s_resolveLayout);
            s_resolveLayoutReady = true;
        }

        // combine_vs.sc emits the same fullscreen triangle and v_texcoord0 the
        // other post passes consume.
        //
        // The three accumulator programs, all on the same fullscreen VS. The
        // reference's own pairs are ("accum_sun", "accum_sun_near_nomsaa")
        // (blender_light_direct.cpp:24) and ("accum_volume",
        // "accum_omni_unshadowed_nomsaa") / ("accum_volume",
        // "accum_spot_unshadowed_nomsaa") (blender_light_point.cpp:28,
        // blender_light_spot.cpp:28) - its accumulator VS is the light volume, and
        // the per-pixel volume test of accum_base_ps.sc replaces both the geometry
        // and the per-draw cbuffer rebind, as the file's own header records. The
        // final sum is combine_1.ps's pre-tonemap half, so it takes the
        // non-MSAA name R4 compiles for a build without MSAA_OPTIMIZATION
        // (blender_combine.cpp:16).
        s_accumSunProgram = BuildProgram("combine_1_vs.sc", "accum_sun_near_ps.sc");
        // SE_SUN_NEAR_MINMAX, blender_light_direct.cpp:110 - the element
        // r4_rendertarget_accum_direct.cpp:41-42 substitutes for SE_SUN_NEAR when
        // use_minmax_sm_this_frame() holds. Same VS, same base file; the only
        // difference is USE_MINMAX_SM, i.e. cheap_reject() in front of the PCSS
        // kernel (shadow.h:263-277). The element exists only when
        // use_minmax_sm_this_frame() holds, i.e. when ps_r3_minmax_sm asks for it -
        // the sun quality is not the gate (r4.cpp:1460 reads o.dx10_minmax_sm alone).
        // At the shipped ps_r3_minmax_sm = 0 neither the reference nor this port builds
        // it, so the pair is wired and idle rather than missing.
        if (UseSunMinmax())
            s_accumSunMinmaxProgram = BuildProgram("combine_1_vs.sc", "accum_sun_near_nomsaa_minmax_ps.sc");
        // SE_MASK_DIRECT, the direct-sun stencil mask, blender_light_mask.cpp:36.
        // It runs before the sun accumulator and writes NOTHING into the colour
        // target - C.r_ColorWriteEnable(false, false, false, false) at
        // blender_light_mask.cpp:42 - so it is the one accumulator-side program
        // with no lighting terms in it, and the only thing its draw changes is
        // the stencil plane. Optional: a missing program costs the plane
        // refinement and nothing else (the plane keeps the G-buffer coverage
        // StencilWriteScene stamped), which is exactly the state the port was in
        // before this program existed, so it must not take the resolve down.
        s_accumSunMaskProgram = BuildProgram("stub_screen_space_vs.sc", "accum_sun_mask_nomsaa_ps.sc");
        if (!bgfxIsValid(s_accumSunMaskProgram))
            LogInfo("[BGFX] accum_sun_mask_nomsaa_ps.sc unavailable, sun stencil mask off");
        s_sunMaskDir = bgfx_create_uniform("u_Ldynamic_dir", BGFX_UNIFORM_TYPE_VEC4, 1);
        if (!bgfxIsValid(s_sunMaskDir))
            LogInfo("[BGFX] u_Ldynamic_dir unavailable, sun stencil mask off");
        s_accumBaseProgram = BuildProgram("combine_1_vs.sc", "accum_base_ps.sc");
        // The six convex-light class programs (see the s_accumOmniUnshadowedProgram
        // declaration). One BuildProgram per class, exactly the six elements R4
        // compiles between CBlender_accum_point (blender_light_point.cpp:19-130) and
        // CBlender_accum_spot (blender_light_spot.cpp:18-129) - the reference takes
        // them from the element index _id its own loop computes per light, this port
        // from the same index recorded per light in CollectDynamicLights.
        //
        // The _nomsaa names, not the bare ones and not the _msaa ones: R4's
        // CBlender_accum_point / CBlender_accum_spot are the non-MSAA elements and
        // name "accum_omni_unshadowed_nomsaa" etc. (blender_light_point.cpp:28/:47/
        // :75/:103, blender_light_spot.cpp:28/:48/:77/:105); the bare and _msaa forms
        // belong to CBlender_accum_point_msaa / CBlender_accum_spot_msaa, which the
        // reference only reaches under dx10_msaa - a state this port does not have.
        // Same rule the sun accumulator above follows.
        //
        // A failure here is NOT fatal: the reference's own set is a superset of what
        // one frame needs (a frame with no translucent shadow caster never touches
        // accum_omni_translucent), so each missing program falls back to
        // s_accumBaseProgram - the same accum_base.ps body under the
        // USE_LMAP + USE_LMAPXFORM permutation accum_spot_normal carries.
        s_accumOmniUnshadowedProgram = BuildProgram("combine_1_vs.sc", "accum_omni_unshadowed_nomsaa_ps.sc");
        s_accumOmniNormalProgram = BuildProgram("combine_1_vs.sc", "accum_omni_normal_nomsaa_ps.sc");
        s_accumOmniTranslucentProgram = BuildProgram("combine_1_vs.sc", "accum_omni_transluent_nomsaa_ps.sc");
        s_accumSpotUnshadowedProgram = BuildProgram("combine_1_vs.sc", "accum_spot_unshadowed_nomsaa_ps.sc");
        s_accumSpotNormalProgram = BuildProgram("combine_1_vs.sc", "accum_spot_normal_nomsaa_ps.sc");
        s_accumSpotFullsizeProgram = BuildProgram("combine_1_vs.sc", "accum_spot_fullsize_nomsaa_ps.sc");
        // The reflected/indirect element, the fourth accumulator of the reference:
        // blender_light_reflected.cpp:15 pairs it with the same "accum_volume" VS
        // (accum_volume.vs, which is accum_sun.vs byte for byte - accum_sun_vs.sc is
        // its twin in this port and accumulate_1_vs.sc supplies the fullscreen texcoord).
        // Unlike the three above, a failure here does NOT take the resolve down: the
        // element is unreachable unless R2FLAG_GI is set, which it is not in this
        // build (xrRender_console.cpp:247-264 vs :204), so a missing program costs
        // nothing that the reference itself does not already cost.
        s_accumIndirectProgram = BuildProgram("combine_1_vs.sc", "accum_indirect_ps.sc");
        if (!bgfxIsValid(s_accumIndirectProgram))
            LogInfo("[BGFX] accum_indirect_ps.sc unavailable, indirect accumulation off (R2FLAG_GI is 0 anyway)");
        s_ambientProgram = BuildProgram("combine_1_vs.sc", "hmodel_ps.sc");
        s_resolveProgram = BuildProgram("combine_1_vs.sc", "combine_1_nomsaa_ps.sc");
        if (!bgfxIsValid(s_resolveProgram) || !bgfxIsValid(s_accumSunProgram) ||
            !bgfxIsValid(s_accumBaseProgram) || !bgfxIsValid(s_ambientProgram))
        {
            LogError("[BGFX] Lighting program build failed: resolve=%u sun=%u base=%u hmodel=%u",
                s_resolveProgram.idx, s_accumSunProgram.idx, s_accumBaseProgram.idx,
                s_ambientProgram.idx);
            return false;
        }

        s_litSampler = bgfx_create_uniform("s_diffuse", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_litPositionSampler = bgfx_create_uniform("s_position", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_litGbufSampler = bgfx_create_uniform("s_gbuf", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        // s_occ, the half-resolution occlusion buffer phase_ssao writes
        // (blender_combine.cpp:42 binds the same name in the combine pass).
        s_litOccSampler = bgfx_create_uniform("s_occ", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        // ssfx_il, the indirect light combine_1.ps:171 samples on stage 5 (blender_
        // combine.cpp:45 binds the same name to r2_RT_ssfx_temp2), and the setup
        // vector of combine_1.ps:59 - the reference's ps_ssfx_il itself.
        s_ssfxIlSampler = bgfx_create_uniform("ssfx_il", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_ssfxIlSetup = bgfx_create_uniform("u_ssfx_il_setup", BGFX_UNIFORM_TYPE_VEC4, 1);
        // s_accumulator, the reference's own name for the rt_Accumulator tap
        // (common_samplers.h:55-65, blender_combine.cpp:34), and s_ambient, the
        // hdiffuse hmodel_ps.sc produced. These two are the only samplers of the
        // four programs without a counterpart in the fused resolve they replace:
        // the single pass it stood in for computed every term itself and sampled
        // neither target, so there was nothing to carry over.
        s_accumSampler = bgfx_create_uniform("s_accumulator", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_ambientSampler = bgfx_create_uniform("s_ambient", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_hemiColor = bgfx_create_uniform("u_hemiColor", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_ambientColor = bgfx_create_uniform("u_ambient", BGFX_UNIFORM_TYPE_VEC4, 1);
        // env_s0 / env_s1, hmodel.h:14-15, and the 0/1 switch that lets
        // hmodel_ps.sc fall back to the cube-less constant while the
        // level has no env cube bound.
        s_envCube0 = bgfx_create_uniform("s_env0", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_envCube1 = bgfx_create_uniform("s_env1", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_cubeValid = bgfx_create_uniform("u_cubeValid", BGFX_UNIFORM_TYPE_VEC4, 1);
        // The dynamic light list the accumulators read (accum_base_ps.sc).
        s_lightCount = bgfx_create_uniform("u_lightCount", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_lights = bgfx_create_uniform("u_lights", BGFX_UNIFORM_TYPE_VEC4, 3 * kMaxDynamicLights);
        s_lightParams = bgfx_create_uniform("u_lightParams", BGFX_UNIFORM_TYPE_VEC4, kMaxDynamicLights);
        s_spotShadowMat = bgfx_create_uniform("u_spotShadow", BGFX_UNIFORM_TYPE_MAT4, kMaxDynamicLights);
        s_spotSmapSampler = bgfx_create_uniform("s_spotSmap", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_indirectCount = bgfx_create_uniform("u_indirectCount", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_indirect = bgfx_create_uniform("u_indirect", BGFX_UNIFORM_TYPE_VEC4, 3 * kMaxIndirectLights);
        if (!bgfxIsValid(s_litSampler) || !bgfxIsValid(s_litPositionSampler) ||
            !bgfxIsValid(s_litGbufSampler) || !bgfxIsValid(s_litOccSampler) ||
            !bgfxIsValid(s_ssfxIlSampler) || !bgfxIsValid(s_ssfxIlSetup) ||
            !bgfxIsValid(s_accumSampler) || !bgfxIsValid(s_ambientSampler) ||
            !bgfxIsValid(s_hemiColor) ||
            !bgfxIsValid(s_ambientColor) || !bgfxIsValid(s_envCube0) ||
            !bgfxIsValid(s_envCube1) || !bgfxIsValid(s_cubeValid) ||
            !bgfxIsValid(s_lightCount) || !bgfxIsValid(s_lights) || !bgfxIsValid(s_lightParams) ||
            !bgfxIsValid(s_spotShadowMat) || !bgfxIsValid(s_spotSmapSampler))
        {
            LogError("[BGFX] Lighting resolve uniforms create failed");
            DestroyResolveProgram();
            return false;
        }

        LogInfo("[BGFX] Lighting programs created: resolve=%u sun=%u base=%u hmodel=%u omniU=%u omniN=%u omniT=%u spotU=%u spotN=%u spotF=%u",
            s_resolveProgram.idx, s_accumSunProgram.idx, s_accumBaseProgram.idx,
            s_ambientProgram.idx, s_accumOmniUnshadowedProgram.idx,
            s_accumOmniNormalProgram.idx, s_accumOmniTranslucentProgram.idx,
            s_accumSpotUnshadowedProgram.idx, s_accumSpotNormalProgram.idx,
            s_accumSpotFullsizeProgram.idx);
        return true;
    }

    bool SubmitLuminancePass(bgfx_view_id_t _view, bgfx_frame_buffer_handle_t _fb,
        uint16_t _width, uint16_t _height, bgfx_program_handle_t _program,
        bgfx_texture_handle_t _source, bgfx_texture_handle_t _previous,
        float _sourceWidth, float _sourceHeight, const float _middleGray[4])
    {
        bgfx_set_view_frame_buffer(_view, _fb);
        bgfx_set_view_rect(_view, 0, 0, _width, _height);
        bgfx_set_view_clear(_view, BGFX_CLEAR_NONE, 0, 1.0f, 0);
        bgfx_set_view_mode(_view, BGFX_VIEW_MODE_SEQUENTIAL);
        bgfx_set_view_transform(_view, s_identity, s_identity);
        bgfx_touch(_view);

        bgfx_transient_vertex_buffer_t tvb;
        bgfx_alloc_transient_vertex_buffer(&tvb, 3, &s_lumLayout);
        if (!tvb.data)
            return false;
        struct Vertex
        {
            float x, y, z, u, v;
        };
        const Vertex vertices[3] =
        {
            { -1.0f, -1.0f, 0.0f, 0.0f, 1.0f },
            {  3.0f, -1.0f, 0.0f, 2.0f, 1.0f },
            { -1.0f,  3.0f, 0.0f, 0.0f, -1.0f },
        };
        std::memcpy(tvb.data, vertices, sizeof(vertices));

        // The reference hands each element its kernel corners in the vertex buffer
        // (r4_rendertarget_phase_luminance.cpp:39-44 / :70-75 / :111-117); the port's
        // screen-space triangle carries one uv, so u_texel of the SOURCE replaces them.
        const float texel[4] = { 1.0f / _sourceWidth, 1.0f / _sourceHeight, 0.0f, 0.0f };
        bgfx_set_state(BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A, 0);
        bgfx_set_transient_vertex_buffer(0, &tvb, 0, 3);
        bgfx_set_texture(0, s_lumImage, _source, 0);
        bgfx_set_texture(1, s_lumPrev, _previous, 0);
        bgfx_set_uniform(s_lumTexel, texel, 1);
        bgfx_set_uniform(s_lumMiddleGray, _middleGray, 1);
        bgfx_submit(_view, _program, 0, BGFX_DISCARD_ALL);
        return true;
    }

    // Anomaly r3 fog globals, 1:1 with the R_constant_setup binders in
    // SourcesAXR/Layers/xrRender/Blender_Recorder_StandartBinding.cpp:
    //   fog_params         cl_fog_params         :170-181  (-n*r, n, f, r)
    //   fog_color          cl_fog_color          :184-194  (rgb, density)
    //   lowland_fog_params cl_lowland_fog_params :198-208  (height, density, base height, 0)
    // u_sunDir / u_sunColor stay bound: combine_1.ps:204 only needs them through
    // the SSFX branch we dropped, but the lighting resolve (combine_1_nomsaa_ps.sc)
    // and the sky both read the descriptor sun through them.
    //   u_sunDir     = normalize(Device.mView * CEnvDescriptor::sun_dir), already
    //                  view space, which is the space accum_sun.ps works in
    //                  (Ldynamic_dir); u_sunColor = CEnvDescriptor::sun_color
    //   u_hemiColor  = env_color, i.e. L_hemi_color, the source
    //                  calc_model_hemi_r1() reads (common_functions.h:99-101); the
    //                  writers' G-buffer hemi is the bare up factor max(0, Nw.y)
    //                  that this colour scales (gbuf_pack.h). It is NOT the raw
    //                  descriptor hemi: r4_rendertarget_phase_combine.cpp:222-231
    //                  builds env_color as (sky|hemi)_color*2 + EPS and then scales
    //                  x/y/z by 2*sun_lumscale_hemi, i.e. the descriptor value times
    //                  4*sun_lumscale_hemi, with EPS keeping it off zero.
    //   u_ambient    = L_ambient (hmodel.h:129), also NOT the raw descriptor ambient:
    //                  phase_combine.cpp:218-220 builds it as max(ambient*2, 0.001)
    //                  scaled by sun_lumscale_amb + nightvision_lum_factor. Its
    //                  .w = CEnvDescriptorMixer::weight, i.e. the env_color.w of
    //                  hmodel.h:105 - the factor the two ambient cubes are
    //                  lerped with, the same slot
    //                  Blender_Recorder_StandartBinding.cpp:390 feeds L_ambient.w
    // CurrentEnv is a CEnvDescriptorMixer, which derives from CEnvDescriptor
    // (Environment.h:258), so all four live there.
    // Defined further down, with the reference walkthrough: r2_types.h:160-172
    float u_diffuse2s(float _x, float _y, float _z);

    void SetEnvironmentUniforms()
    {
        float params[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        float fogColor[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        float lowland[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        float sunDir[4] = { 0.0f, -1.0f, 0.0f, 0.0f };
    float sunColor[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    // Ldynamic_color.w of the sun: r4_rendertarget_phase_combine.cpp:247-252 fills
    // L_spec = u_diffuse2s(L_dir.L_clr) into the same slot the colour goes to
    // (:306 binds the sun there), and lmodel.h:116 multiplies spec by it, while
    // calc_rough (pbr_brdf.h:116) needs 1-L_spec ~ 0.999 instead of the 0 that
    // an unbound uniform would give.
    float sunSpec[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    float hemiColor[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        float ambient[4] = { 0.0f, 0.0f, 0.0f, 0.0f };

        CEnvDescriptorMixer* env = g_pGamePersistent
            ? g_pGamePersistent->Environment().CurrentEnv
            : nullptr;
        if (env)
        {
            // r4_rendertarget_phase_combine.cpp:207-216, the two lumscale accumulators.
            // ps_r2_sun_lumscale_amb / ps_r2_sun_lumscale_hemi are xrRender console
            // variables (xrRender_console.cpp:313-314) that this layer does not link
            // (the same reason ps_r2_gloss_min above is spelled out); their reference
            // defaults - the advanced_settings "start_settings" entries no shipped
            // config overrides - are used instead. bWeatherSunLumscale is
            // ENGINE_API (x_ray.h:79, x_ray.cpp:91) and links, and the weather half of
            // the sum is the mixer's own field (Environment.h:209-210), exactly the
            // envdesc.sun_lumscale_amb / ._hemi the reference adds here.
            const float kSunLumscaleAmb = 1.0f;   // ps_r2_sun_lumscale_amb
            const float kSunLumscaleHemi = 1.0f;  // ps_r2_sun_lumscale_hemi
            float sun_lumscale_amb = kSunLumscaleAmb;
            float sun_lumscale_hemi = kSunLumscaleHemi;
            if (bWeatherSunLumscale)
            {
                sun_lumscale_amb += env->sun_lumscale_amb;
                sun_lumscale_hemi += env->sun_lumscale_hemi;
            }

            float n = env->fog_near;
            float f = env->fog_far;
            float r = 0.0f;
            if (f - n <= 0.001f)
            {
                n = 0.0f;
                f = 0.0f;
            }
            else
                r = 1.0f / (f - n);
            params[0] = -n * r;
            params[1] = n;
            params[2] = f;
            params[3] = r;

            fogColor[0] = env->fog_color.x;
            fogColor[1] = env->fog_color.y;
            fogColor[2] = env->fog_color.z;
            fogColor[3] = env->fog_density;

            lowland[0] = env->lowland_fog_height;
            lowland[1] = env->lowland_fog_density;
            lowland[2] = g_discord.LowlandFogBaseHeight;
            lowland[3] = 0.0f;

            // CLight_DB::Update, SourcesAXR/Layers/xrRender/Light_DB.cpp:259-303 -
            // the sun_adapted object every accumulator and the combine read
            // (r4_rendertarget_accum_direct.cpp:46, :60-63 and
            // r4_rendertarget_phase_combine.cpp:245-253).
            //
            // Direction. `sun_adapted->set_rotation` gets OD (OD = normalize(E.sun_dir))
            // when the sun is dynamic, and AD when it is static; AD is OD itself unless
            // the static/SoC branch tilts it, "for some reason E.sun_dir can point-up"
            // (Light_DB.cpp:263-279): AD = (0,-0.75,0) + E.sun_dir, normalized, retried
            // while it degenerates. accum_direct reads fuckingsun->direction, i.e. that
            // same field, so the two arms have to be told apart here.
            Fvector OD, AD;
            OD.set(env->sun_dir).normalize();
            if (!::r2_sun_static && !ShadowOfChernobylMode)
                AD.set(env->sun_dir).normalize();
            else
            {
                AD.set(0.0f, -0.75f, 0.0f).add(env->sun_dir);
                u32 counter = 0;
                while (AD.magnitude() < 0.001f && counter < 10)
                {
                    AD.add(env->sun_dir);
                    ++counter;
                }
                AD.normalize();
            }
            const Fvector& sun_adapted_dir = ::r2_sun_static ? AD : OD;

            Fvector vd;
            Device.mView.transform_dir(vd, sun_adapted_dir);
            vd.normalize();
            sunDir[0] = vd.x;
            sunDir[1] = vd.y;
            sunDir[2] = vd.z;
            sunDir[3] = 0.0f;

            // Colour. Light_DB.cpp:281-296:
            //     sun_lumscale  = ps_r2_sun_lumscale;
            //     if (bWeatherSunLumscale) sun_lumscale += current_env->sun_lumscale;
            //     sun_adapted->set_color(E.sun_color * sun_lumscale);
            // ps_r2_sun_lumscale is an xrRender console variable
            // (xrRender_console.cpp:312, default 1.0f, r2_sun_lumscale in
            // :1190) and is defined by this layer in bgfxRenderCompat.cpp, so it is
            // read here - the same reason kSunLumscaleAmb above is not.
            float sun_lumscale = ps_r2_sun_lumscale;
            if (bWeatherSunLumscale)
                sun_lumscale += env->sun_lumscale;
            // Fcolor(float,float,float) is not a ctor of _color<float> (xrCore/_color.h:
            // it takes four floats or a u32), so the adapted colour is spelled out as
            // the three components Light_DB.cpp:296 passes to set_color.
            const float sun_adapted_r = env->sun_color.x * sun_lumscale;
            const float sun_adapted_g = env->sun_color.y * sun_lumscale;
            const float sun_adapted_b = env->sun_color.z * sun_lumscale;

            sunColor[0] = sun_adapted_r;
            sunColor[1] = sun_adapted_g;
            sunColor[2] = sun_adapted_b;
            sunColor[3] = 0.0f;

    // u_diffuse2s(L_clr) on the SAME adapted colour, r4_rendertarget_phase_combine.cpp:247-248
    // and r4_rendertarget_accum_direct.cpp:60-61 - L_spec is derived after the
    // lumscale, not from the raw descriptor value.
    sunSpec[0] = u_diffuse2s(sun_adapted_r, sun_adapted_g, sun_adapted_b);
    sunSpec[1] = 0.0f;
    sunSpec[2] = 0.0f;
    sunSpec[3] = 0.0f;

            // env_color, r4_rendertarget_phase_combine.cpp:222-231: the SoC weather
            // path takes sky_color, everything else hemi_color, both scaled by *2 + EPS
            // (EPS = 0.00001f, xrCore/vector.h:53) and then by 2*sun_lumscale_hemi -
            // so the descriptor colour reaches the shader times 4*sun_lumscale_hemi.
            // Handing the raw descriptor value over instead puts both ambient halves at
            // a quarter of the reference's brightness, which is exactly the "ambient is
            // 4x darker" reading. .w is not touched: the reference scales x/y/z only
            // (:229-231), env_color.w carries the cube lerp factor (hmodel.h:105).
            Fvector3 envColor;
            envColor.set(env->hemi_color.x, env->hemi_color.y, env->hemi_color.z);
            if (g_pGamePersistent->Environment().used_soc_weather)
                envColor.set(env->sky_color.x, env->sky_color.y, env->sky_color.z);
            const float envK = 2.f * sun_lumscale_hemi;
            hemiColor[0] = (envColor.x * 2.f + EPS) * envK;
            hemiColor[1] = (envColor.y * 2.f + EPS) * envK;
            hemiColor[2] = (envColor.z * 2.f + EPS) * envK;
            hemiColor[3] = 0.0f;

            // L_ambient, r4_rendertarget_phase_combine.cpp:218-220:
            // max(ambient*2, minamb) * (sun_lumscale_amb + nightvision_lum_factor),
            // i.e. the descriptor ambient doubled, floored at 0.001 so a black
            // descriptor still leaves a trace, then scaled by the ambient lumscale.
            const float minamb = 0.001f;
            const float ambK = sun_lumscale_amb
                + g_pGamePersistent->devices_shader_data.nightvision_lum_factor;
            ambient[0] = _max(env->ambient.x * 2.f, minamb) * ambK;
            ambient[1] = _max(env->ambient.y * 2.f, minamb) * ambK;
            ambient[2] = _max(env->ambient.z * 2.f, minamb) * ambK;
            // .w = CEnvDescriptorMixer::weight, i.e. the env_color.w of hmodel.h:105 -
            // the factor the two ambient cubes are lerped with, the same slot
            // Blender_Recorder_StandartBinding.cpp:389-390 feeds L_ambient.w. The
            // reference's L_ambient.w starts at 0 (:219) and ambclr.mul() (:220) cannot
            // lift it, so nothing here scales the weight.
            ambient[3] = env->weight;
        }

        if (bgfxIsValid(s_fogParams))
            bgfx_set_uniform(s_fogParams, params, 1);
        if (bgfxIsValid(s_fogColor))
            bgfx_set_uniform(s_fogColor, fogColor, 1);
        if (bgfxIsValid(s_lowlandFogParams))
            bgfx_set_uniform(s_lowlandFogParams, lowland, 1);
        if (bgfxIsValid(s_sunDir))
            bgfx_set_uniform(s_sunDir, sunDir, 1);
        if (bgfxIsValid(s_sunColor))
    bgfx_set_uniform(s_sunColor, sunColor, 1);
    // o.sunstatic (r4.cpp:279): static vs accumulator sun in the resolve.
    // Reads the global mirror defined in bgfxRenderCompat.cpp (default FALSE,
    // like the engine's); declared in bgfxRenderInterface.h.
    if (bgfxIsValid(s_sunStatic))
    {
        const float sunStatic[4] = { ::r2_sun_static ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f };
        bgfx_set_uniform(s_sunStatic, sunStatic, 1);
    }
    if (bgfxIsValid(s_sunSpec))
        bgfx_set_uniform(s_sunSpec, sunSpec, 1);
        // u_Ldynamic_dir, the sun mask's own vector -
        // r4_rendertarget_accum_direct.cpp:81-85 (and the sunfilter twin at
        // :802-806):
        //     intensity = 0.3f*c.r + 0.48f*c.g + 0.22f*c.b   (c = sun_adapted colour)
        //     dir       = L_dir.normalize().mul(-_sqrt(intensity + EPS))
        //     RCache.set_c("Ldynamic_dir", dir.x, dir.y, dir.z, 0)
        // L_dir is already normalised at :62-63, so the second normalize() is a
        // no-op and the vector is u_sunDir times that negative scale - which is why
        // it is NOT the u_sunDir the accumulators read: accum_sun_mask_nomsaa_ps.sc
        // multiplies it into the hemi * N.L term, so its magnitude carries the sun
        // intensity and decides the 1/255 clip threshold. .w stays the 0 :85 writes.
        // Filled here, next to the two values it is derived from, because the
        // reference sets it in the same breath (one set_c between the two).
        {
            const float intensity = 0.3f * sunColor[0] + 0.48f * sunColor[1] + 0.22f * sunColor[2];
            const float scale = -_sqrt(intensity + EPS);
            const float maskDir[4] = { sunDir[0] * scale, sunDir[1] * scale, sunDir[2] * scale, 0.0f };
            if (bgfxIsValid(s_sunMaskDir))
                bgfx_set_uniform(s_sunMaskDir, maskDir, 1);
        }
    if (bgfxIsValid(s_hemiColor))
            bgfx_set_uniform(s_hemiColor, hemiColor, 1);
        if (bgfxIsValid(s_ambientColor))
            bgfx_set_uniform(s_ambientColor, ambient, 1);
    }

    // The ambient cube pair itself. env_s0 / env_s1 (hmodel.h:14-15) are
    // CEnvDescriptor::sky_texture_env of the two descriptors the weather mixer
    // blends, published as bgfxEnvDescriptorMixerRender::sky_env_a / sky_env_b
    // and read back through bgfxGetAmbientCube(). Sampler stages 3 and 4, right
    // after the three G-buffer attachments.
    // The 0/1 switch is what keeps a cube-less level on the previous constant:
    // a sampler with no texture behind it is not a defined value, so the shader
    // must be told to ignore it (hmodel_ps.sc, u_cubeValid).
    void BindAmbientCube()
    {
        if (!bgfxIsValid(s_envCube0) || !bgfxIsValid(s_envCube1) || !bgfxIsValid(s_cubeValid))
            return;

        bgfx_texture_handle_t envA = BGFX_INVALID_HANDLE;
        bgfx_texture_handle_t envB = BGFX_INVALID_HANDLE;
        bool hasCube = false;
        if (g_pGamePersistent)
            hasCube = bgfxGetAmbientCube(g_pGamePersistent->Environment(), envA, envB);

        if (hasCube)
        {
            bgfx_set_texture(3, s_envCube0, envA, 0);
            bgfx_set_texture(4, s_envCube1, envB, 0);
        }
        const float valid[4] = { hasCube ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f };
        bgfx_set_uniform(s_cubeValid, valid, 1);
    }

    // u_diffuse2s, archive_sourse/Layers/xrRenderPC_R4/r2_types.h:160-172: the
    // specular weight every accumulator binds into Ldynamic_color.w
    // (r4_rendertarget_accum_point.cpp:37 / :105, r4_rendertarget_accum_spot.cpp:125 /
    // :151), which lmodel.h:116 then multiplies the gloss channel with. The selector is
    // ps_ssfx_gloss_method, and only its method-0 arm runs in this build: the variable
    // (xr_ioc_cmd.cpp:500, initialised to 0) is bound to no console command anywhere in
    // this tree, so no reachable configuration can make it differ from that, and xrEngine
    // is an LTCG static library that internalises a variable nothing inside it reads - so
    // this layer cannot link it and does not pretend to. Method 0's own two inputs are the
    // R2 console variables ps_r2_gloss_min / ps_r2_gloss_factor, which this layer does not
    // link either; their reference defaults (xrRender_console.cpp:373-374, the
    // advanced_settings start_settings entries no shipped config overrides) are spelled
    // out below, and the method-1 arm is left in place with the two ps_ssfx values it does
    // read, so the expression can be diffed against the reference line by line.
    float u_diffuse2s(float _x, float _y, float _z)
    {
        const float kGlossMin = 0.0f;      // ps_r2_gloss_min
        const float kGlossFactor = 0.001f;  // ps_r2_gloss_factor
        // r2_types.h:170, the method-1 arm: "remove sun from the equation and clamp".
        const float span = ps_ssfx_gloss_minmax.y - ps_ssfx_gloss_minmax.x;
        const float clamped = span < 0.f ? 0.f : (span > 1.f ? 1.f : span);
        const float method1 = ps_ssfx_gloss_minmax.x + clamped * ps_ssfx_gloss_factor;

        const float v = (_x + _y + _z) / 3.f;
        const float method0 = kGlossMin + kGlossFactor * ((v < 1.f) ? powf(v, 2.f / 3.f) : v);

        return method0 + (method1 - method0) * 0.f;   // ps_ssfx_gloss_method == 0
    }

    // The dynamic point / spot light list for this frame, 1:1 with the reference's own
    // pre-pass:
    //   r2_R_calculate.cpp:58-73   every STYPE_LIGHTSOURCE spatial -> Lights.add_light
    //   Light_DB.cpp:219-227        add_light -> L->export_to(package[getVP()])
    //   light.cpp:362-367            export_to, the unshadowed branch, is the switch
    //                                between package.v_point and package.v_spot
    //   r2_R_lights.cpp:33-48        isLightVisible(): the distance / behind-camera test
    //   r2_R_lights.cpp:191-271      accum_point / accum_spot over those two vectors
    // The lamp set comes from the spatial DB through RImplementation.lstSpatial,
    // refilled here every frame by g_SpatialSpace->q_box (r2_R_calculate.cpp:58-73
    // pattern): every light set_active() registers (light.cpp:113-137) is visible
    // to it, level v_static lamps and game-created dynamics alike.
    //
    // Not carried over, all of it a per-light shadow-map feature the port does not have
    // and which is a separate stage: the bShadow split (light.cpp:305), the six omniparts
    // a shadowed point becomes (light.cpp:307-356) and get_LOD()'s distance fade
    // (light.cpp:382-388, which is 1 for an unshadowed light anyway). Every light is
    // therefore accumulated as the reference's unshadowed element does.
    //
    // The light data is ONE interleaved array, 3 vec4 per light in the order the reference's
    // own Ldynamic_* constants occupy:  [0] Ldynamic_pos (pos.xyz, att_factor),
    // [1] Ldynamic_color (L_clr.rgb, L_spec), [2] the view-space spot axis. That is the
    // layout accum_base_ps.sc:148-153 reads (u_lights[i*3+0..2]) and the layout the
    // uniform is sized for (3 * kMaxDynamicLights vec4, line 1613). Writing the three
    // values into three separate 4*kMaxDynamicLights-apart blocks instead leaves every
    // colour at zero and every axis at zero, which is invisible: a POINT lamp then
    // accumulates exactly 0 and a SPOT one is culled by the z <= 0 test.
    // Defined with the spot atlas below; the resolve-time check whether this
    // frame packed a slot for the light.
    bool SpotSmapHasSlot(light* L)
    {
        for (u32 i = 0; i < (u32)s_spotShadowed.size(); ++i)
        {
            if (s_spotShadowed[i] == L)
                return true;
        }
        return false;
    }

    // The atlas a light was packed into - light::vis.smap_ID, the index r2_R_lights.cpp:89
    // assigns per full atlas. kNoSpotSmapGroup for a light with no slot, i.e. one that
    // accumulates unshadowed and never samples s_spotSmap.
    const u16 kNoSpotSmapGroup = 0xffff;
    u16 SpotSmapGroupOf(light* L)
    {
        for (u32 i = 0; i < (u32)s_spotShadowed.size(); ++i)
        {
            if (s_spotShadowed[i] == L)
                return s_spotShadowedGroup[i];
        }
        return kNoSpotSmapGroup;
    }

    // m_Shadow of r4_rendertarget_accum_spot.cpp:82-101, as an abstract
    // matrix product (row/column storage is converted below):
    //   m_Shadow = m_TexelAdjust * X.S.project * X.S.view * inverse(mView)
    // with the slot-box TexelAdjust of :89-94. Only valid for a packed light -
    // the fit rode the world pass (SpotSmapCollect), so X.S is this frame's.
    // OMNIPART faces use the same formula: the reference accumulates them
    // through accum_spot (r2_R_lights.cpp:219), whose :82-101 block does not
    // special-case the face type.
    void SpotShadowMatrix(light* L, float* m)
    {
        const float smapsize = float(kSunSmapSize);
        const float fTexelOffs = (.5f / smapsize);
        const float view_dim = float(L->X.S.size - 2) / smapsize;
        const float view_sx = float(L->X.S.posX + 1) / smapsize;
        const float view_sy = float(L->X.S.posY + 1) / smapsize;
        Fmatrix mTexelAdjust;
        mTexelAdjust._11 = view_dim / 2.f; mTexelAdjust._12 = 0.0f;              mTexelAdjust._13 = 0.0f;             mTexelAdjust._14 = 0.0f;
        mTexelAdjust._21 = 0.0f;            mTexelAdjust._22 = -view_dim / 2.f;   mTexelAdjust._23 = 0.0f;             mTexelAdjust._24 = 0.0f;
        mTexelAdjust._31 = 0.0f;            mTexelAdjust._32 = 0.0f;              mTexelAdjust._33 = kSpotDepthScale; mTexelAdjust._34 = 0.0f;
        mTexelAdjust._41 = view_dim / 2.f + view_sx + fTexelOffs;
        mTexelAdjust._42 = view_dim / 2.f + view_sy + fTexelOffs;
        mTexelAdjust._43 = kSpotDepthBias; mTexelAdjust._44 = 1.0f;

        Fmatrix xf_world;
        xf_world.invert(Device.mView);
        Fmatrix xf_project;
        xf_project.mul(mTexelAdjust, L->X.S.project);
        Fmatrix mShadow;
        mShadow.mul(L->X.S.view, xf_world);
        mShadow.mulA_44(xf_project);
        // Fmatrix stores row-major (_rc is row r, column c); the bgfx
        // mat4 uniform wants column-major, i.e. each column in sequence.
        m[0] = mShadow._11; m[1] = mShadow._21; m[2] = mShadow._31; m[3] = mShadow._41;
        m[4] = mShadow._12; m[5] = mShadow._22; m[6] = mShadow._32; m[7] = mShadow._42;
        m[8] = mShadow._13; m[9] = mShadow._23; m[10] = mShadow._33; m[11] = mShadow._43;
        m[12] = mShadow._14; m[13] = mShadow._24; m[14] = mShadow._34; m[15] = mShadow._44;
    }

    // The atlas each dynamic light was packed into, in uniform-array order -
    // kNoSpotSmapGroup for the ones that accumulate unshadowed. SubmitDynamicLights()
    // splits its batches on it so that every draw binds the atlas of the lights it
    // carries, which is what r2_R_lights.cpp:118-180 gets for free from accumulating
    // one smap_ID group at a time off the back of the vector.
    xr_vector<u16> s_dynLightGroup;

    // The SE_L_* element r4_rendertarget_accum_point.cpp:92-100 /
    // r4_rendertarget_accum_spot.cpp:134-142 pick for a light, as a single expression
    // both call sites share. _shadowed is the port's "has a packed atlas slot" test,
    // i.e. the reference's own L->flags.bShadow guard as this port realises it (see
    // the u_lightParams.z comment in CollectDynamicLights).
    u32 AccumLightElementOf(light* L, bool _shadowed)
    {
        if (!_shadowed)
            return kAccumLElementUnshadowed;
        if (L->X.S.transluent)
            return kAccumLElementTransluent;
        if (L->X.S.size == kSunSmapSize)
            return kAccumLElementFullsize;
        return kAccumLElementNormal;
    }

    // The program the reference's CBlender_accum_point / CBlender_accum_spot element
    // _id resolves to. The mapping is the r_Pass list of the two blenders, read off
    // the four cases each:
    //   blender_light_point.cpp  SE_L_UNSHADOWED  :28  accum_omni_unshadowed_nomsaa
    //                            SE_L_NORMAL      :47  accum_omni_normal_nomsaa
    //                            SE_L_FULLSIZE    :75  accum_omni_normal_nomsaa
    //                            SE_L_TRANSLUENT  :103 accum_omni_transluent_nomsaa
    //   blender_light_spot.cpp   SE_L_UNSHADOWED  :28  accum_spot_unshadowed_nomsaa
    //                            SE_L_NORMAL      :48  accum_spot_normal_nomsaa
    //                            SE_L_FULLSIZE    :77  accum_spot_fullsize_nomsaa
    //                            SE_L_TRANSLUENT  :105 accum_spot_fullsize_nomsaa
    // (SE_L_FILL, the masking element at :21 / :21, is the projective-texture fill
    // draw_volume makes for the spot's cookie - copy_nomsaa over the map - which this
    // port has no geometry for; see the note on accum_spot_unshadowed above.)
    bgfx_program_handle_t AccumElementProgram(bool _isSpot, u32 _element)
    {
        if (_isSpot)
        {
            if (_element == kAccumLElementUnshadowed && bgfxIsValid(s_accumSpotUnshadowedProgram))
                return s_accumSpotUnshadowedProgram;
            if ((_element == kAccumLElementNormal || _element == kAccumLElementFill) &&
                bgfxIsValid(s_accumSpotNormalProgram))
                return s_accumSpotNormalProgram;
            // SE_L_TRANSLUENT shares accum_spot_fullsize_nomsaa with SE_L_FULLSIZE
            // (blender_light_spot.cpp:105 vs :77).
            if ((_element == kAccumLElementFullsize || _element == kAccumLElementTransluent) &&
                bgfxIsValid(s_accumSpotFullsizeProgram))
                return s_accumSpotFullsizeProgram;
        }
        else
        {
            if (_element == kAccumLElementUnshadowed && bgfxIsValid(s_accumOmniUnshadowedProgram))
                return s_accumOmniUnshadowedProgram;
            // SE_L_FULLSIZE shares accum_omni_normal_nomsaa with SE_L_NORMAL
            // (blender_light_point.cpp:75 vs :47).
            if ((_element == kAccumLElementNormal || _element == kAccumLElementFullsize ||
                _element == kAccumLElementFill) && bgfxIsValid(s_accumOmniNormalProgram))
                return s_accumOmniNormalProgram;
            if (_element == kAccumLElementTransluent && bgfxIsValid(s_accumOmniTranslucentProgram))
                return s_accumOmniTranslucentProgram;
        }
        return s_accumBaseProgram;
    }

    u32 CollectDynamicLights(float* _lights, float* _params, float* _shadow, u32 _capacity)
    {
        // ps_r__opt_dist, the reference's own cull distance (xrRender_console.cpp:472).
        const float kOptDist = 100.f;

        if (!g_pGameLevel || !g_SpatialSpace)
            return 0;
        const Fvector bb_size = { kOptDist, kOptDist, kOptDist };
        g_SpatialSpace->q_box(RImplementation.lstSpatial, 0, STYPE_LIGHTSOURCE, Device.vCameraPosition, bb_size);
        u32 count = 0;
        s_dynLightGroup.clear();
        s_dynLightGroup.resize(_capacity, kNoSpotSmapGroup);
        s_dynLightElem.clear();
        s_dynLightElem.resize(_capacity, (u8)kAccumLElementUnshadowed);
        u32 n_static_skip = 0;
        u32 n_type_skip = 0;
        u32 n_dist_skip = 0;
        u32 n_occq_skip = 0;
        for (u32 i = 0; i < RImplementation.lstSpatial.size(); ++i)
        {
            if (count >= _capacity)
            {
                static bool s_warned = false;
                if (!s_warned)
                {
                    s_warned = true;
                    LogInfo("[BGFX] dynamic lights: %u in the spatial query, only the first %u are accumulated",
                        (u32)RImplementation.lstSpatial.size(), _capacity);
                }
                break;
            }
            ISpatial* spatial = RImplementation.lstSpatial[i];
            if (!spatial)
                continue;
            light* L = (light*)(spatial->dcast_Light());
            if (!L)
                continue;
            // light::export_to, the unshadowed branch (light.cpp:362-367): only the
            // omni and spot types reach the accumulators; DIRECT is the sun (the two
            // CLight_DB sun objects, r2_types.h) and REFLECTED is render_indirect's
            // synthetic light (r2_R_lights.cpp:274-313, driven by ps_r2_ls_flags GI).
            if (L->flags.type != IRender_Light::POINT && L->flags.type != IRender_Light::SPOT)
            {
                ++n_type_skip;
                continue;
            }

            // r2_R_lights.cpp:193 and :204, `if (L->vis.visible)` in front of
            // accum_point / accum_spot (and :251 / :264 in the leftovers loop). The
            // state behind it is light::vis_prepare / light::vis_update
            // (port/light_vis.cpp, the R4 light_vis.cpp 1:1), driven once per light
            // per frame by light_Package::vis_prepare / vis_update from
            // r4_R_render.cpp:427 and :555 - the package walks its three vectors,
            // this loop is the merged equivalent.
            //
            // Three things come out of that call:
            //   - gi_generate (light_vis.cpp:13), the ONLY producer of light::indirect,
            //     which AccumIndirectPass / render_indirect then consume. It is not
            //     behind R2FLAG_GI: with the flag off it sets indirect_photons to 0
            //     (light_GI.cpp:14) and traces no rays, exactly as in the reference.
            //   - skiptest for an unshadowed light - R2FLAG_EXP_DONT_TEST_UNSHADOWED
            //     is in the default set (light_vis.cpp:36, :45).
            //   - the OCCQ state: the safe_area early-out when the camera is inside
            //     the volume (:45), the 1..3 frame reschedule it takes, and the query
            //     for a shadowed light that is outside it.
            L->vis_prepare();
            L->vis_update();
            if (!L->vis.visible)
            {
                ++n_occq_skip;
                continue;
            }

            // CLight_DB::add_light (Light_DB.cpp:225): static level lamps are
            // skipped unless R1LIGHTS is set - they live in the lightmaps,
            // not in the dynamic accumulation pass.
            if (L->flags.bStatic && !ps_r2_ls_flags.test(R2FLAG_R1LIGHTS))
            {
                ++n_static_skip;
                continue;
            }

            // r2_R_lights.cpp:33-48, isLightVisible.
            Fvector toLight;
            toLight.sub(L->position, Device.vCameraPosition);
            const float distance = toLight.magnitude();
            toLight.normalize();
            if (distance > kOptDist)
            {
                ++n_dist_skip;
                continue;
            }
            if (Device.vCameraDirection.dotproduct(toLight) < 0.f && distance > L->range)
            {
                ++n_dist_skip;
                continue;
            }

            // A shadowed POINT never accumulates itself: light::export_to fans
            // it out into six OMNIPART faces (light.cpp:307-355) and the faces
            // accumulate through accum_spot (r2_R_lights.cpp:214-221). The faces
            // arrive below from this frame's s_spotShadowed; taking the original
            // here too would light the scene twice.
            if (L->flags.bShadow && L->flags.type == IRender_Light::POINT)
                continue;

            // L_R = range * 0.95, the range both accumulators attenuate over
            // (r4_rendertarget_accum_point.cpp:35, r4_rendertarget_accum_spot.cpp:148).
            const float range = L->range * 0.95f;
            Fvector L_pos, L_dir;
            // accum_point.cpp:38 / accum_spot.cpp:126, the view-space position, and
            // accum_spot.cpp:127-129, the view-space axis (transform_dir, then the
            // normalize the reference spells out but never reaches - the cone lives in
            // the vertices there, so this port needs the vector itself).
            Device.mView.transform_tiny(L_pos, L->position);
            Device.mView.transform_dir(L_dir, L->direction);
            L_dir.normalize_safe();

            // accum_point.cpp:104, "Ldynamic_pos" = (L_pos.xyz, att_factor)
            // accum_spot.cpp:149-150, the same two lines for the spot path.
            float* p = _lights + count * 12;
            p[0] = L_pos.x;
            p[1] = L_pos.y;
            p[2] = L_pos.z;
            p[3] = 1.f / (range * range);   // accum_point.cpp:104 / accum_spot.cpp:149-150

            // L_clr: accum_spot.cpp:123-125 - `L_clr.set(L->color.r,g,b)` then
            // `L_clr.mul(L->get_LOD())` and only THEN `L_spec = u_diffuse2s(L_clr)`.
            // get_LOD() (light.cpp:382-389) returns 1 for an unshadowed light, so
            // accum_point.cpp:36-37, which has no get_LOD() call, sees the same
            // colour - but the SPOT arm of this merged loop does not, and the
            // distance fade ps_r2_slight_fade (r_ssaGLOD_start/end) belongs to it.
            // accum_point.cpp:105 / accum_spot.cpp:151, "Ldynamic_color" = (L_clr.rgb, L_spec)
            const float lod = L->get_LOD();
            const float spec = u_diffuse2s(L->color.r * lod, L->color.g * lod, L->color.b * lod);
            p[4] = L->color.r * lod;
            p[5] = L->color.g * lod;
            p[6] = L->color.b * lod;
            p[7] = spec;                    // L_spec = u_diffuse2s(L_clr)

            // accum_spot.cpp:126-129, the view-space axis of the cone (transform_dir +
            // normalize). The reference keeps it out of the Ldynamic_* constants because
            // the axis travels in the light's own xform there; the merged loop needs the
            // vector itself, and this is the third vec4 of the same stride.
            p[8] = L_dir.x;
            p[9] = L_dir.y;
            p[10] = L_dir.z;
            p[11] = 0.f;

            float* q = _params + count * 4;
            q[0] = (L->flags.type == IRender_Light::SPOT) ? 1.f : 0.f;
            // light.cpp:281, s = 2*range*tanf(cone/2) - the very factor the spot volume
            // is scaled with, so this is the reference's own half-angle, not a fit.
            q[1] = tanf(L->cone * 0.5f);
            // SE_L_NORMAL / SE_L_FULLSIZE vs SE_L_UNSHADOWED
            // (r4_rendertarget_accum_spot.cpp:134-142): a shadowed spot with a
            // packed atlas slot samples it, everything else runs unshadowed.
            const bool spotShadowed = L->flags.bShadow &&
                (L->flags.type == IRender_Light::SPOT || L->flags.type == IRender_Light::OMNIPART) &&
                SpotSmapHasSlot(L);
            q[2] = spotShadowed ? 1.f : 0.f;
            q[3] = 0.f;

            float* m = _shadow + count * 16;
            if (spotShadowed)
                SpotShadowMatrix(L, m);
            else
            {
                for (int k = 0; k < 16; ++k)
                    m[k] = 0.f;
            }

            s_dynLightGroup[count] = spotShadowed ? SpotSmapGroupOf(L) : kNoSpotSmapGroup;
            // The element R4's own loop would have selected for this light, verbatim:
            //   r4_rendertarget_accum_point.cpp:92-100 and
            //   r4_rendertarget_accum_spot.cpp:134-142
            //     if (!bShadow)            _id = SE_L_UNSHADOWED;
            //     else if (X.S.translucent) _id = SE_L_TRANSLUENT;
            //     else if (X.S.size == smapsize) _id = SE_L_FULLSIZE;
            //     else                      _id = SE_L_NORMAL;
            // X.S.translucent is FALSE for every light this port produces
            // (Light_Render_Direct_ComputeXFS.cpp:36 is the only writer), so the
            // translucent arm is carried, not reachable - exactly as in the reference
            // build. X.S.size is the adapted atlas extent (:33-74), and the full-size
            // test is against the same kSunSmapSize the atlas is created at.
            s_dynLightElem[count] = (u8)AccumLightElementOf(L, spotShadowed);
            ++count;
        }
        // The OMNIPART faces a shadowed POINT fanned out into (light.cpp:307-355).
        // The reference accumulates them through accum_spot (r2_R_lights.cpp:214-221)
        // with the s_point shader (accum_spot.cpp:15-22) but the spot m_Shadow
        // (:82-101, no face special-case), so here they ride the SPOT branch of
        // the merged loop: cone is PI/2 per face (export_to :319), the axis is
        // the face direction, and the colour carries get_LOD() (accum_spot.cpp:124,
        // which the unshadowed path above skips because it is 1 there).
        for (u32 i = 0; i < (u32)s_spotShadowed.size() && count < _capacity; ++i)
        {
            light* L = s_spotShadowed[i];
            if (!L || L->flags.type != IRender_Light::OMNIPART)
                continue;
            const float range = L->range * 0.95f;
            Fvector L_pos, L_dir;
            Device.mView.transform_tiny(L_pos, L->position);
            Device.mView.transform_dir(L_dir, L->direction);
            L_dir.normalize_safe();

            const float lod = L->get_LOD();
            float* p = _lights + count * 12;
            p[0] = L_pos.x;
            p[1] = L_pos.y;
            p[2] = L_pos.z;
            p[3] = 1.f / (range * range);
            const float spec = u_diffuse2s(L->color.r * lod, L->color.g * lod, L->color.b * lod);
            p[4] = L->color.r * lod;
            p[5] = L->color.g * lod;
            p[6] = L->color.b * lod;
            p[7] = spec;
            p[8] = L_dir.x;
            p[9] = L_dir.y;
            p[10] = L_dir.z;
            p[11] = 0.f;

            float* q = _params + count * 4;
            q[0] = 1.f;
            q[1] = tanf(L->cone * 0.5f);
            q[2] = 1.f;
            q[3] = 0.f;

            SpotShadowMatrix(L, _shadow + count * 16);
            s_dynLightGroup[count] = SpotSmapGroupOf(L);
            // An omnipart face rides the SPOT class (the reference accumulates it
            // through accum_spot, r2_R_lights.cpp:214-221), so its element comes
            // from the spot ladder - accum_spot.cpp:134-142 - not the point one.
            s_dynLightElem[count] = (u8)AccumLightElementOf(L, true);
            ++count;
            // r4_rendertarget_accum_spot.cpp:257-259 - the last thing accum_spot does
            // for a spot is render_flare(L), the camera-facing billboard with the
            // object-space visibility ray and the eased L->fBlend. The gate
            // (L->flags.bFlare && (HudGlassEnabled && R_FLAG_HUD_MASK && ps_r2_flares
            // == 2 || ps_r2_flares == 1)) lives inside the callee, 1:1 with the
            // reference.
            bgfxRenderLightFlare(L);
        }
        // First frames only: why the accumulators see nothing (if they do).
        static int s_accdiag = 0;
        if (s_accdiag < 5)
        {
            ++s_accdiag;
            LogInfo("[BGFX][diag] accum walk: spatial=%u count=%u skip_static=%u skip_type=%u skip_occq=%u skip_dist=%u",
                (u32)RImplementation.lstSpatial.size(), count, n_static_skip, n_type_skip, n_occq_skip, n_dist_skip);
        }
        return count;
    }

    // This frame's dynamic light count, filled by SetDynamicLightUniforms.
    u32 s_dynLightCount = 0;

    // Walks this frame's dynamic lights into the staging arrays. Called from
    // AccumPass, i.e. once per frame, right before the submits that read them.
    // The count lands in s_dynLightCount; the batched uniform feeds that follow
    // are SubmitDynamicLights(), because accum_base_ps.sc only has room for
    // kLightBatch lights at a time (see the constant).
    void SetDynamicLightUniforms()
    {
        s_dynLightCount = 0;
        if (!bgfxIsValid(s_lightCount) || !bgfxIsValid(s_lights) || !bgfxIsValid(s_lightParams))
            return;

        s_lightData.assign(4 * 3 * kMaxDynamicLights, 0.f);
        s_lightParamData.assign(4 * kMaxDynamicLights, 0.f);
        s_spotShadowData.assign(16 * kMaxDynamicLights, 0.f);
        const u32 count = CollectDynamicLights(
            s_lightData.data(),
            s_lightParamData.data(),
            s_spotShadowData.data(),
            kMaxDynamicLights);
        s_dynLightCount = count;

        // One line, the first frame that has lights: the only visible evidence that
        // the accumulators are fed, since from inside the resolve they are just a sum.
        static int s_logged = 0;
        if (count > 0 && !s_logged)
        {
            s_logged = 1;
            LogInfo("[BGFX] dynamic point/spot accumulators: %u of %u spatial lights, first = pos(%f %f %f) range=%f cone=%f",
                count, (u32)RImplementation.lstSpatial.size(),
                s_lightData[0], s_lightData[1], s_lightData[2],
                sqrtf(1.f / s_lightData[3]) / 0.95f,
                atanf(s_lightParamData[1]) * 2.f);
        }
    }

    // The accum_base draw, in kLightBatch-sized batches. accum_base.ps:88 returns
    // Ldynamic_color * light * s * lightmap and every one of those terms is added to
    // rt_Accumulator with src ONE / dst ONE, so a batch is the same sum the single
    // draw would have produced for those 32 lights - the batching is a capacity
    // mechanism, not an approximation. The reference needs none of this: it draws
    // one volume per light, capped only by the stencil id range (accum_point.cpp:48).
    //
    // A batch is further split on the smap_ID, because the spot shadow map lives in one
    // of kMaxSpotSmaps atlases (r2_R_lights.cpp:77-95 gives every full atlas the next
    // id) and s_spotSmap is one binding. The reference never has to do this: it renders
    // and accumulates one group at a time (:118-180 pops off the back while the smap_ID
    // matches), so its accum_spot draw only ever sees lights of one atlas. Here the
    // merged uniform array interleaves the groups, so a run of equal smap_ID inside the
    // batch becomes a draw of its own - the same per-light split the reference gets from
    // its loop, expressed on the batch.
    //
    // A batch is split on the accumulator CLASS as well, for the same reason one level
    // up: R4 selects the element per light (accum_point.cpp:92-100, accum_spot.cpp:
    // 134-142) and each element is a different program - the six accum_base.ps
    // permutations named by CBlender_accum_point / CBlender_accum_spot (see
    // AccumElementProgram). One submit carries one program, so a run of lights sharing
    // an element (and an atlas, and nothing else) becomes a draw. The run split is a
    // partition of the same array, so the sum over the batch is unchanged: the
    // permutations differ in USE_LMAP / USE_LMAPXFORM, i.e. in which lightmap the hemi
    // and sun-occlusion terms come from, and every light still contributes exactly its
    // own class's term exactly once.
    void SubmitDynamicLights()
    {
        if (!bgfxIsValid(s_accumBaseProgram) || !bgfxIsValid(s_lightCount))
            return;
        const u32 count = s_dynLightCount;
        for (u32 base = 0; base < count; base += kLightBatch)
        {
            const u32 n = (count - base) < kLightBatch ? (count - base) : kLightBatch;
            const u32 end = base + n;
            u32 run = base;
            while (run < end)
            {
                const u16 group = run < (u32)s_dynLightGroup.size()
                    ? s_dynLightGroup[run] : kNoSpotSmapGroup;
                const u8 elem = run < (u32)s_dynLightElem.size()
                    ? s_dynLightElem[run] : (u8)kAccumLElementUnshadowed;
                // u_lightParams.x, the omni/spot switch the shader's own volume test
                // reads (accum_base.ps / the accum_omni_* port bodies: lparam.x > 0.5),
                // which is also the class selector R4 expresses as accum_point vs
                // accum_spot.
                const bool isSpot = s_lightParamData[run * 4 + 0] > 0.5f;
                u32 run_end = run + 1;
                while (run_end < end &&
                    (run_end >= (u32)s_dynLightGroup.size() || s_dynLightGroup[run_end] == group) &&
                    (run_end >= (u32)s_dynLightElem.size() || s_dynLightElem[run_end] == elem) &&
                    ((s_lightParamData[run_end * 4 + 0] > 0.5f) == isSpot))
                    ++run_end;
                const u32 m = run_end - run;
                const float count4[4] = { (float)m, 0.f, 0.f, 0.f };
                bgfx_set_uniform(s_lightCount, count4, 1);
                bgfx_set_uniform(s_lights, &s_lightData[run * 12], 3 * m);
                bgfx_set_uniform(s_lightParams, &s_lightParamData[run * 4], m);
                if (bgfxIsValid(s_spotShadowMat))
                    bgfx_set_uniform(s_spotShadowMat, &s_spotShadowData[run * 16], m);
                // accum_base_ps.sc reads s_spotSmap only for the lights whose
                // u_lightParams.z is 1 (accum_base.ps:63-66), i.e. exactly the ones whose
                // group is a real atlas here.
                if (group < kMaxSpotSmaps && bgfxIsValid(s_spotSmap[group]))
                    bgfx_set_texture(7, s_spotSmapSampler, s_spotSmap[group], 0);
                bgfx_submit(bgfxHDR::kAccumView,
                    AccumElementProgram(isSpot, elem), 0, BGFX_DISCARD_ALL);
                run = run_end;
            }
        }
    }

    // Feeds accum_indirect_ps.sc with this frame's per-photon area lights. This is
    // CRender::render_indirect (r2_R_lights.cpp:274-313) and CRenderTarget::
    // accum_reflected (r4_rendertarget_accum_reflected.cpp) collapsed into one
    // loop, the same way CollectDynamicLights above collapsed accum_point/accum_spot:
    // the reference synthesises a whole `light LIGEN` per photon, draws a volume for
    // it and rebinds the cbuffer, and only three vectors of that object ever reach
    // the shader. Everything else (cone = PI, no shadow, xform_calc, the scissor, the
    // stencil, the per-draw blend state) is draw plumbing this port has no use for,
    // because accum_indirect_ps.sc evaluates the same term per pixel.
    //
    // Every value is the reference's own expression:
    //   LI.E       photon energy, sorted and normalised by light::gi_generate
    //              (light_GI.cpp:52-65) to sum to ps_r2_GI_refl
    //   LIE        = L->color.intensity() * LI.E - the energy clip test at
    //              ps_r2_GI_clip, and the Emax of the range solve
    //   colour     = L->color.rgb * LI.E (render_indirect's `T.set(...).mul(LI.E)`;
    //              note LI.E and not LIE - the intensity() weighting is in the range)
    //   range     = (Emax - Emin)/Emin with Emin = 1/255, the comment's own
    //              "approximate energy by linear falloff Emax/(1+x) = Emin" solve,
    //              rejected below x < 0.1
    //   position  = LI.P, the photon hit point
    //   direction = LI.D, normalized by set_rotation (light.cpp:161-166) and then
    //              transformed as a direction into view space and re-normalized
    //              (r4_rendertarget_accum_reflected.cpp:41-43). That vector is the
    //              shader's `hemi` factor - which way the photon bounced.
    u32 CollectIndirectLights(float* _indirect, u32 _capacity)
    {
        // r2_R_lights.cpp:277, the guard the whole element hangs off. R2FLAG_GI is
        // not in the ps_r2_ls_flags initialiser (bgfxRenderCompat.cpp:69-89, the
        // xrRender_console.cpp:247-264 copy), so the r2_gi console var defaults to 0
        // and this returns zero in the shipped configuration - as the reference does.
        if (!ps_r2_ls_flags.test(R2FLAG_GI))
            return 0;
        if (!g_pGameLevel || !g_SpatialSpace)
            return 0;

        // The same 100 m box the point/spot walk uses (ps_r__opt_dist): the photons
        // were generated from lights inside it and their radius is the light's own,
        // so nothing else can be visible.
        const float kOptDist = 100.f;
        const Fvector bb_size = { kOptDist, kOptDist, kOptDist };
        g_SpatialSpace->q_box(RImplementation.lstSpatial, 0, STYPE_LIGHTSOURCE, Device.vCameraPosition, bb_size);

        u32 count = 0;
        const float Emin = 1.f / 255.f;                     // r2_R_lights.cpp:305
        for (u32 i = 0; i < (u32)RImplementation.lstSpatial.size(); ++i)
        {
            if (count >= _capacity)
                break;
            ISpatial* spatial = RImplementation.lstSpatial[i];
            if (!spatial)
                continue;
            light* L = (light*)(spatial->dcast_Light());
            if (!L)
                continue;
            // render_indirect's own gate, `if (Lvec.empty()) return;` (:281-282).
            const xr_vector<light_indirect>& Lvec = L->indirect;
            if (Lvec.empty())
                continue;

            const float LE = L->color.intensity();         // r2_R_lights.cpp:283
            for (u32 it = 0; it < Lvec.size() && count < _capacity; ++it)
            {
                const light_indirect& LI = Lvec[it];

                const float LIE = LE * LI.E;                // r2_R_lights.cpp:287
                if (LIE < ps_r2_GI_clip)                   // :288
                    continue;

                // range, r2_R_lights.cpp:301-308. The reference computes this on the
                // synthetic LIGEN and accum_reflected spends it as
                // att_factor = 1/(att_R*att_R) with att_R = range (:87-88). No 0.95
                // factor here, unlike the point/spot accumulators: the q-linear form
                // of accum_indirect.ps:26 is the reference's own and :87-88 is the
                // only place the factor is built.
                const float x = (LIE - Emin) / Emin;
                if (x < 0.1f)                              // :306
                    continue;

                Fvector L_pos, L_dir;
                Device.mView.transform_tiny(L_pos, LI.P);  // accum_reflected:41
                Device.mView.transform_dir(L_dir, LI.D);   // :42
                L_dir.normalize_safe();                    // :43

                float* p = _indirect + count * 12;
                p[0] = L_pos.x;
                p[1] = L_pos.y;
                p[2] = L_pos.z;
                p[3] = 1.f / (x * x);
                // T.set(L->color.r, L->color.g, L->color.b).mul(LI.E) -> set_color,
                // r2_R_lights.cpp:290-292. The reference also binds L_spec
                // (accum_reflected:47); accum_indirect.ps has no specular term and
                // never reads the .w, so it is carried as 0 rather than as
                // u_diffuse2s(L_clr) - it cannot change the result.
                p[4] = L->color.r * LI.E;
                p[5] = L->color.g * LI.E;
                p[6] = L->color.b * LI.E;
                p[7] = 0.f;
                // `direction`, the shader's own file-scope global (accum_indirect.ps:8),
                // bound at accum_reflected:48 as the normalized view-space L_dir.
                p[8] = L_dir.x;
                p[9] = L_dir.y;
                p[10] = L_dir.z;
                p[11] = 0.f;
                ++count;
            }
        }
        return count;
    }

    void SetIndirectUniforms(u32& _count)
    {
        _count = 0;
        if (!bgfxIsValid(s_indirectCount) || !bgfxIsValid(s_indirect))
            return;
        s_indirectData.assign(4 * 3 * kMaxIndirectLights, 0.f);
        _count = CollectIndirectLights(s_indirectData.data(), kMaxIndirectLights);
        const float count4[4] = { (float)_count, 0.f, 0.f, 0.f };
        bgfx_set_uniform(s_indirectCount, count4, 1);
        bgfx_set_uniform(s_indirect, s_indirectData.data(), 3 * kMaxIndirectLights);
    }
}

namespace bgfxHDR
{
    // SMAA helpers are defined after CombinePass below (they reuse its
    // layout/uniform patterns); forward declarations for the earlier callers.
    void DestroySmaaTargets();
    void DestroySmaaPrograms();
    bool EnsureSmaaTargets(uint16_t _width, uint16_t _height);
    bool EnsureSmaaPrograms();
    bool EnsureSmaaTextures();
    bool IsSmaaReady(uint16_t _width, uint16_t _height);
    // Rain drops helpers live next to GetSunshaftsOutput below; the destroyer
    // runs from DestroyHDRTarget above.
    void DestroyRainDrops();
    // The volumetric sun-shaft target / programs (AXR CRenderTarget::
    // accum_direct_volumetric and phase_combine_volumetric) live next to
    // GetSunshaftsOutput below; the destroyer runs from DestroyHDRTarget above.
    void DestroyVolumetric();
    // Flagged post block helpers live next to GetPostCombineSource below; their
    // destroyers run from DestroyHDRTarget above.
    void DestroyFlaggedPost();
    void DestroyFlaggedPostPrograms();
    // FXAA / HUD block / cut mask helpers live next to GetFlaggedPostOutput below.
    void DestroyFxaa();
    void DestroyFxaaPrograms();
    void DestroyHud();
    void DestroyHudPrograms();
    void DestroyCut();
    void DestroyCutPrograms();
    // Post-process (phase_pp) helpers live next to GetPostCombineSource below.
    void DestroyPp();

    bool CreateHDRTarget(uint16_t _width, uint16_t _height)
    {
        if (_width == 0 || _height == 0)
            return false;

        if (bgfxIsValid(s_hdrFb) && s_width == _width && s_height == _height)
            return EnsureLuminanceTargets() && EnsureBloomTargets() && EnsureBloomPrograms() &&
                EnsureCombineProgram() && EnsureResolveProgram();

        DestroyHDRTarget();

        s_colorFormat = BGFX_TEXTURE_FORMAT_RGBA16F;
        if (!IsTextureSupported(s_colorFormat))
        {
            LogInfo("[BGFX] HDR target: RGBA16F unavailable, using RGBA32F");
            s_colorFormat = BGFX_TEXTURE_FORMAT_RGBA32F;
            if (!IsTextureSupported(s_colorFormat))
            {
                LogError("[BGFX] HDR target: no supported floating-point color format");
                return false;
            }
        }

        // rt_Generic_0 / rt_Generic_1, the split-HDR pair of
        // r4_rendertarget.cpp:483 / :490. R4 stores BOTH halves 8-bit
        // (D3DFMT_A8R8G8B8) and the reference leans on that: the high half is
        // the pre-tonemap image divided by 9 (common_functions.h:32,
        // combine_1.ps:213 writes it as its second MRT output) precisely so a
        // second dynamic range fits in 8 bits, and the bright pass threshold
        // (blender_bloom_build.cpp:18 s_image = r2_RT_generic1) is calibrated
        // against that 8-bit quantisation. Reproducing R4 means 8-bit here.
        s_genericFormat = BGFX_TEXTURE_FORMAT_RGBA8;
        if (!IsTextureSupported(s_genericFormat))
        {
            LogInfo("[BGFX] Generic LDR: RGBA8 unavailable, using s_colorFormat");
            s_genericFormat = s_colorFormat;
        }

        // The shadow maps' depth attachment, picked per backend. D32F is the
        // reference's own (D3DFMT_D32F_LOCKABLE, r4.cpp:221); the two fallbacks
        // only exist for a backend that cannot depth-render to it, and they are
        // checked with the RT flag because that is how the maps use them.
        if (!bgfx_is_texture_valid(0, false, 1, s_depthFormat, BGFX_TEXTURE_RT))
        {
            const bgfx_texture_format_t fallbacks[] = { BGFX_TEXTURE_FORMAT_D24S8, BGFX_TEXTURE_FORMAT_D32FS8 };
            for (u32 i = 0; i < 2; ++i)
            {
                if (bgfx_is_texture_valid(0, false, 1, fallbacks[i], BGFX_TEXTURE_RT))
                {
                    LogInfo("[BGFX] Shadow depth: D32F unavailable, using format %d", (int)fallbacks[i]);
                    s_depthFormat = fallbacks[i];
                    break;
                }
            }
        }

        // Position G-buffer: the AXR gbuf position pass (combine_1.ps:194-201 reads
        // P.xyz straight out of it), so the fog branch can be ported 1:1 instead of
        // being reconstructed from depth. RGBA16F with an RGBA32F fallback.
        s_positionFormat = BGFX_TEXTURE_FORMAT_RGBA16F;
        if (!IsTextureSupported(s_positionFormat))
        {
            LogInfo("[BGFX] Position target: RGBA16F unavailable, using RGBA32F");
            s_positionFormat = BGFX_TEXTURE_FORMAT_RGBA32F;
            if (!IsTextureSupported(s_positionFormat))
            {
                LogError("[BGFX] Position target: no supported floating-point color format");
                return false;
            }
        }

        s_hdrDepthFormat = BGFX_TEXTURE_FORMAT_D24S8;
        s_hdrStencilOk = IsTextureSupported(s_hdrDepthFormat);
        if (!s_hdrStencilOk)
        {
            LogInfo("[BGFX] HDR target: D24S8 unavailable, trying D32FS8");
            s_hdrDepthFormat = BGFX_TEXTURE_FORMAT_D32FS8;
            s_hdrStencilOk = IsTextureSupported(s_hdrDepthFormat);
        }
        if (!s_hdrStencilOk)
        {
            // No depth-stencil plane on this backend. Fall back to plain depth so
            // the pipeline still runs; every stencil mask below is then skipped
            // (HasHdrStencil(), the same guard the combine and the cascade split use),
            // because testing a plane that does not exist would reject everything.
            LogInfo("[BGFX] HDR target: no depth-stencil format, falling back to D24 (stencil masks disabled)");
            s_hdrDepthFormat = BGFX_TEXTURE_FORMAT_D24;
            if (!IsTextureSupported(s_hdrDepthFormat))
            {
                LogError("[BGFX] HDR target: no supported depth format");
                return false;
            }
        }
        else
        {
            LogInfo("[BGFX] HDR target: depth format %d (stencil available)", (int)s_hdrDepthFormat);
        }

        // Packed G-buffer (stage 1): AXR f_deffer::position
        // (game_unpacked/shaders/r3/gbuffer_stage.h:7) = [packed normal .xy,
        // view-space z, hemi], written by every world/terrain/skin/grass/
        // particle/wallmark PS through gbuf_pack_gbuffer() in gbuf_pack.h. Same
        // format policy as the two existing colour attachments.
        s_gbufFormat = BGFX_TEXTURE_FORMAT_RGBA16F;
        if (!IsTextureSupported(s_gbufFormat))
        {
            LogInfo("[BGFX] G-buffer target: RGBA16F unavailable, using RGBA32F");
            s_gbufFormat = BGFX_TEXTURE_FORMAT_RGBA32F;
            if (!IsTextureSupported(s_gbufFormat))
            {
                LogError("[BGFX] G-buffer target: no supported floating-point format");
                return false;
            }
        }

        const uint64_t colorFlags = BGFX_TEXTURE_RT | BGFX_TEXTURE_U_CLAMP | BGFX_TEXTURE_V_CLAMP;
        const uint64_t depthFlags = BGFX_TEXTURE_RT;
        // rt_Color / r2_RT_albedo, G-buffer attachment 0 - 8-bit, the reference's
        // D3DFMT_A8R8G8B8 (r4_rendertarget.cpp:455 mrtmixdepth, :470 dx10_gbuffer_opt,
        // :476 the no-fp-blend arm; Anomaly runs the gbuffer_opt path, which is also why
        // the normal is folded into the position target and only THREE colour
        // attachments exist - :443 Position 16F, :449 Normal 16F only when
        // !dx10_gbuffer_opt, :455 albedo 8-bit). It is plain albedo and nothing else:
        // the only reader is the lighting resolve's s_diffuse tap
        // (BindLightingTextures below, combine_1.ps:91 / s_diffuse,
        // blender_combine.cpp:33), and the lit image it used to double as went to
        // s_hdrLit when the resolve target was split out. The sky stopped writing it
        // when kSkyView moved to rt_Generic_0 / rt_Generic_1 (see GetSkyFrameBuffer).
        s_hdrColor = bgfx_create_texture_2d(_width, _height, false, 1, s_genericFormat, colorFlags, nullptr, 0);
        s_hdrPosition = bgfx_create_texture_2d(_width, _height, false, 1, s_positionFormat, colorFlags, nullptr, 0);
        s_hdrGbuf = bgfx_create_texture_2d(_width, _height, false, 1, s_gbufFormat, colorFlags, nullptr, 0);
        s_hdrDepth = bgfx_create_texture_2d(_width, _height, false, 1, s_hdrDepthFormat, depthFlags, nullptr, 0);
        // Lit HDR target (stage 2). Same size and format as attachment 0 so the
        // luminance chain and the combine can treat it as a drop-in replacement,
        // but a separate texture: the resolve samples attachment 0 / 1 / 2 and
        // must not render into any of them.
        s_hdrLit = bgfx_create_texture_2d(_width, _height, false, 1, s_colorFormat, colorFlags, nullptr, 0);
        // rt_Accumulator (r2_RT_accum) and the ambient target. Both are targets of
        // their own in the reference, which is why the accum family can add into the
        // first and the combine can read it back (blender_combine.cpp:34) without
        // the read and the write ever being the same surface. Same 16F-per-channel
        // policy as the lit target, for the D3DFMT_A16B16G16R16F of
        // r4_rendertarget.cpp:456.
        s_hdrAccum = bgfx_create_texture_2d(_width, _height, false, 1, s_colorFormat, colorFlags, nullptr, 0);
        s_hdrAmbient = bgfx_create_texture_2d(_width, _height, false, 1, s_colorFormat, colorFlags, nullptr, 0);
        // Split-HDR high channel, the AXR rt_Generic_1 (r4_rendertarget.cpp:490,
        // D3DFMT_A8R8G8B8): s_genericFormat, 8-bit, exactly as R4 stores it. The
        // /9 encoding is what makes that work and it is already in the shader
        // (combine_1_ps.sc:199 gl_FragData[1] = vec4(high, skyblend)), so nothing
        // has to be rescaled on the C++ side. The bloom bright pass is its only
        // reader, which is why the bright pass has to run before the luminance
        // chain and before the high target is reused for anything else.
        s_hdrHigh = bgfx_create_texture_2d(_width, _height, false, 1, s_genericFormat, colorFlags, nullptr, 0);
        // rt_Generic_0 (r4_rendertarget.cpp:483, D3DFMT_A8R8G8B8), the low half of
        // the same pair and the same 8-bit format. Its own texture for the reason
        // the lit target could not be reused: the combine reads the lit image and
        // writes this one in the same pass. The whole flagged-post / SMAA / PP chain
        // downstream reads it as an LDR image, which is what 8-bit is for.
        s_hdrGeneric0 = bgfx_create_texture_2d(_width, _height, false, 1, s_genericFormat, colorFlags, nullptr, 0);
        // Distortion mask (AXR rt_Generic_1, r4_rendertarget.cpp:490): full-res
        // 8-bit, 1:1 with the reference D3DFMT_A8R8G8B8 - the offset encoding
        // (127 = zero, def_distort = 0.05) is defined against 8-bit steps, so
        // this is the one target that does NOT follow the 16F colour policy.
        s_hdrDistort = bgfx_create_texture_2d(_width, _height, false, 1,
            BGFX_TEXTURE_FORMAT_RGBA8, colorFlags, nullptr, 0);
        // SSAO target: half resolution, because the reference renders
        // r2_RT_ssao_temp through a viewport of dwWidth/2 x dwHeight/2
        // (r4_rendertarget_phase_ssao.cpp:52-55) and reads the result back
        // magnified, i.e. a quarter of the reference's full-size allocation and
        // the same values. R16F, as D3DFMT_R16F (r4_rendertarget.cpp:861);
        // EnsureSsaoTargets() below builds it once the size is known.
        if (!bgfxIsValid(s_hdrColor) || !bgfxIsValid(s_hdrPosition) || !bgfxIsValid(s_hdrGbuf) ||
            !bgfxIsValid(s_hdrDepth) || !bgfxIsValid(s_hdrLit) || !bgfxIsValid(s_hdrHigh) ||
            !bgfxIsValid(s_hdrGeneric0) ||
            !bgfxIsValid(s_hdrDistort) || !bgfxIsValid(s_hdrAccum) || !bgfxIsValid(s_hdrAmbient))
        {
            LogError("[BGFX] HDR target texture create failed (%ux%u)", _width, _height);
            DestroyTextures();
            return false;
        }

        // Attachment 0 = HDR color, 1 = view-space position G-buffer,
        // 2 = packed G-buffer, 3 = depth. Every world/particle/wallmark PS writes
        // all three colour targets; the sky and the clouds only write target 0,
        // which leaves P and the packed G-buffer at the clear value 0, so the
        // fog branch below fades them out exactly like Anomaly does and the
        // unwritten attachments stay at the clear value 0.
        bgfx_texture_handle_t attachments[4] = { s_hdrColor, s_hdrPosition, s_hdrGbuf, s_hdrDepth };
        s_hdrFb = bgfx_create_frame_buffer_from_handles(4, attachments, true);
        if (!bgfxIsValid(s_hdrFb))
        {
            LogError("[BGFX] HDR target framebuffer create failed (%ux%u)", _width, _height);
            s_hdrFb = BGFX_INVALID_HANDLE;
            DestroyTextures();
            return false;
        }

        // Wallmark phase target: albedo + the scene depth, no other colour
        // attachment (r4_rendertarget_phase_combine.cpp:794-799).
        bgfx_texture_handle_t albedoAttachments[2] = { s_hdrColor, s_hdrDepth };
        s_hdrAlbedoFb = bgfx_create_frame_buffer_from_handles(2, albedoAttachments, true);
        if (!bgfxIsValid(s_hdrAlbedoFb))
        {
            LogError("[BGFX] Wallmark target framebuffer create failed (%ux%u)", _width, _height);
            s_hdrAlbedoFb = BGFX_INVALID_HANDLE;
            DestroyTextures();
            return false;
        }

        s_width = _width;
        s_height = _height;
        // Resolve target: one colour attachment plus the scene depth, which is
        // there for its stencil plane only - the pass writes no depth
        // (BGFX_STATE_WRITE_Z is absent from its state) and tests none
        // (no BGFX_STATE_DEPTH_TEST_* either); what it reads is the ">= 1"
        // coverage mask BindLightingView sets. This is the reference's own shape:
        // phase_accumulator.cpp:10 and r4_rendertarget_phase_combine.cpp:143-145
        // bind HW.pBaseZB / rt_DepthStencil to rt_Accumulator and rt_Generic_0.
        bgfx_texture_handle_t litAttachment[2] = { s_hdrLit, s_hdrDepth };
        s_hdrLitFb = bgfx_create_frame_buffer_from_handles(2, litAttachment, false);
        if (!bgfxIsValid(s_hdrLitFb))
        {
            LogError("[BGFX] Lighting resolve framebuffer create failed (%ux%u)", _width, _height);
            s_hdrLitFb = BGFX_INVALID_HANDLE;
            DestroyTextures();
            return false;
        }
        // rt_Accumulator target: one colour attachment plus the scene depth, bound for
        // its stencil plane - the reference does exactly this
        // (phase_accumulator.cpp:10 u_setrt(rt_Accumulator, NULL,NULL,HW.pBaseZB))
        // so the accumulations are confined to the pixels the G-buffer pass
        // stamped, which is the set_Stencil(TRUE, D3DCMP_LESSEQUAL, 0x01, 0xff,
        // 0x00) at :53.
        bgfx_texture_handle_t accumAttachment[2] = { s_hdrAccum, s_hdrDepth };
        s_hdrAccumFb = bgfx_create_frame_buffer_from_handles(2, accumAttachment, false);
        if (!bgfxIsValid(s_hdrAccumFb))
        {
            LogError("[BGFX] Accumulator framebuffer create failed (%ux%u)", _width, _height);
            s_hdrAccumFb = BGFX_INVALID_HANDLE;
            DestroyTextures();
            return false;
        }
        // Ambient target: same shape, written by hmodel_ps.sc and read back by the
        // final sum.
        bgfx_texture_handle_t ambientAttachment[2] = { s_hdrAmbient, s_hdrDepth };
        s_hdrAmbientFb = bgfx_create_frame_buffer_from_handles(2, ambientAttachment, false);
        if (!bgfxIsValid(s_hdrAmbientFb))
        {
            LogError("[BGFX] Ambient framebuffer create failed (%ux%u)", _width, _height);
            s_hdrAmbientFb = BGFX_INVALID_HANDLE;
            DestroyTextures();
            return false;
        }
        // High target: same shape as the resolve target, for the same reason.
        bgfx_texture_handle_t highAttachment[1] = { s_hdrHigh };
        s_hdrHighFb = bgfx_create_frame_buffer_from_handles(1, highAttachment, false);
        if (!bgfxIsValid(s_hdrHighFb))
        {
            LogError("[BGFX] Split-HDR high framebuffer create failed (%ux%u)", _width, _height);
            s_hdrHighFb = BGFX_INVALID_HANDLE;
            DestroyTextures();
            return false;
        }
        // rt_Generic_0 + rt_Generic_1 + the scene depth, i.e. the bgfx twin of
        // u_setrt(rt_Generic_0, rt_Generic_1, 0, HW.pBaseZB)
        // (r4_rendertarget_phase_combine.cpp:143-145). The reference holds that one
        // binding for the whole of the sky + combine_1 block: the sky and the clouds
        // are drawn into it at :166 / :170 and combine_1 blends over them at :299-316,
        // with pBaseZB attached for both - it is what the sky's depth test runs
        // against and what carries the ">= 1" stencil plane combine_1 is masked with
        // (:178). combine_1 writes both halves here in one MRT pass
        // (common_functions.h:23-33) and tests nothing, the bloom bright pass reads the
        // high attachment and combine_2 reads the low one.
        bgfx_texture_handle_t genericAttachments[3] = { s_hdrGeneric0, s_hdrHigh, s_hdrDepth };
        s_hdrGeneric0Fb = bgfx_create_frame_buffer_from_handles(3, genericAttachments, false);
        if (!bgfxIsValid(s_hdrGeneric0Fb))
        {
            LogError("[BGFX] Generic low/high framebuffer create failed (%ux%u)", _width, _height);
            s_hdrGeneric0Fb = BGFX_INVALID_HANDLE;
            DestroyTextures();
            return false;
        }
        // Distort target: the 8-bit mask plus the scene depth, i.e. the bgfx
        // twin of u_setrt(rt_Generic_1,0,0,HW.pBaseZB)
        // (r4_rendertarget_phase_combine.cpp:422) - the same attachment pair
        // the forward target uses (GetForwardFrameBuffer), because the distort
        // materials are `: zb (true,false)` (particles_xadd.s:23,
        // particles_xdistort.s:5): depth test on, depth write off.
        bgfx_texture_handle_t distortAttachment[2] = { s_hdrDistort, s_hdrDepth };
        s_hdrDistortFb = bgfx_create_frame_buffer_from_handles(2, distortAttachment, false);
        if (!bgfxIsValid(s_hdrDistortFb))
        {
            LogError("[BGFX] Distort framebuffer create failed (%ux%u)", _width, _height);
            s_hdrDistortFb = BGFX_INVALID_HANDLE;
            DestroyTextures();
            return false;
        }
        LogInfo("[BGFX] HDR target created: %ux%u color=%d position=%d gbuf=%d depth=%d fb=%u litfb=%u highfb=%u",
            _width, _height, (int)s_colorFormat, (int)s_positionFormat, (int)s_gbufFormat,
            (int)s_depthFormat, s_hdrFb.idx, s_hdrLitFb.idx, s_hdrHighFb.idx);

        if (!CreateLuminanceTargets() || !EnsureBloomTargets() || !EnsureBloomPrograms() ||
            !EnsureCombineProgram() || !EnsureResolveProgram() ||
            !EnsureShadowTargets() || !EnsureShadowProgram() ||
            !EnsureSsaoTargets() || !EnsureSsaoProgram() || !EnsureSsaoJitter())
        {
            DestroyHDRTarget();
            return false;
        }
        return true;
    }

    void DestroyDistort();

    // The three screen-space blocks at the end of this file own targets and programs
    // of their own; DestroyHDRTarget runs long before they are defined, so their
    // teardown is declared here.
    void DestroySsfxIl();
    void DestroySsfxIlPrograms();
    void DestroyDof();
    void DestroyDofPrograms();
    void DestroySsfxBloom();
    void DestroySsfxBloomPrograms();

    void DestroyHDRTarget()
    {
        if (bgfxIsValid(s_hdrFb))
            bgfx_destroy_frame_buffer(s_hdrFb);
        s_hdrFb = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_hdrLitFb))
            bgfx_destroy_frame_buffer(s_hdrLitFb);
        s_hdrLitFb = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_hdrAccumFb))
            bgfx_destroy_frame_buffer(s_hdrAccumFb);
        s_hdrAccumFb = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_hdrAmbientFb))
            bgfx_destroy_frame_buffer(s_hdrAmbientFb);
        s_hdrAmbientFb = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_hdrHighFb))
            bgfx_destroy_frame_buffer(s_hdrHighFb);
        s_hdrHighFb = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_hdrGeneric0Fb))
            bgfx_destroy_frame_buffer(s_hdrGeneric0Fb);
        s_hdrGeneric0Fb = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_hdrDistortFb))
            bgfx_destroy_frame_buffer(s_hdrDistortFb);
        s_hdrDistortFb = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_hdrAlbedoFb))
            bgfx_destroy_frame_buffer(s_hdrAlbedoFb);
        s_hdrAlbedoFb = BGFX_INVALID_HANDLE;
        DestroyTextures();
        s_width = 0;
        s_height = 0;
        DestroyCombineProgram();
        DestroyResolveProgram();
        DestroyDistort();
        DestroyBloomPrograms();
        DestroyBloomTargets();
        DestroyLuminancePrograms();
        DestroyLuminanceTargets();
        DestroySmaaTargets();
        DestroySmaaPrograms();
        DestroySunshaftsTargets();
        DestroySunshaftsJitter();
        DestroySunshaftsPrograms();
        DestroyRainDrops();
        // Volumetric sun shafts: rt_Generic_2 and the three programs
        // (CRenderTarget::accum_direct_volumetric / phase_combine_volumetric).
        DestroyVolumetric();
        DestroyFlaggedPost();
        DestroyFlaggedPostPrograms();
        // FXAA, the HUD block and the cut mask own full-res targets of their own.
        DestroyFxaa();
        DestroyFxaaPrograms();
        DestroyHud();
        DestroyHudPrograms();
        DestroyCut();
        DestroyCutPrograms();
        DestroyPp();
        DestroyShadow();
        DestroySsao();
        // The screen-space blocks that own targets of their own: the Anomaly
        // indirect light (with its rt_ssfx_prevPos refresh), the depth of field and
        // the Anomaly bloom.
        DestroySsfxIl();
        DestroySsfxIlPrograms();
        DestroyDof();
        DestroyDofPrograms();
        DestroySsfxBloom();
        DestroySsfxBloomPrograms();
    }

    bool RecreateOnResize(uint16_t _width, uint16_t _height)
    {
        if (bgfxIsValid(s_hdrFb) && s_width == _width && s_height == _height)
            return EnsureLuminanceTargets() && EnsureBloomTargets() && EnsureBloomPrograms() &&
                EnsureCombineProgram() && EnsureResolveProgram();
        // Full-res SMAA targets follow the window size; drop them here,
        // the passes recreate them lazily at the new size.
        DestroySmaaTargets();
        // Same for the FXAA, HUD and cut targets - all three are full-res.
        DestroyFxaa();
        DestroyHud();
        DestroyCut();
        return CreateHDRTarget(_width, _height);
    }

    bool IsReady()
    {
        return bgfxIsValid(s_hdrFb) && s_width != 0 && s_height != 0;
    }

    bool HasHdrStencil()
    {
        return s_hdrStencilOk && IsReady();
    }

    void StencilWriteScene()
    {
        if (!HasHdrStencil())
            return;
        RCache.set_Stencil(TRUE, D3DCMP_ALWAYS, 0x01, 0xff, 0xff,
            D3DSTENCILOP_KEEP, D3DSTENCILOP_REPLACE, D3DSTENCILOP_KEEP);
    }

    void StencilMaskLit()
    {
        if (!HasHdrStencil())
            return;
        RCache.set_Stencil(TRUE, D3DCMP_LESSEQUAL, 0x01, 0xff, 0x00);
    }

    void StencilOff()
    {
        RCache.set_Stencil(FALSE);
    }

    bool BindScene()
    {
        if (!IsReady())
        {
            LogError("[BGFX] BindScene: IsReady failed (fb=%d %ux%u prog=%d)",
                (int)bgfxIsValid(s_hdrFb), (unsigned)s_width, (unsigned)s_height,
                (int)bgfxIsValid(s_combineProgram));
            return false;
        }
        if (!EnsureCombineProgram())
        {
            LogError("[BGFX] BindScene: EnsureCombineProgram failed (prog=%d)", (int)bgfxIsValid(s_combineProgram));
            return false;
        }
        // The G-buffer writers take their hemi per pixel from the normal now
        // (gbuf_pack.h, gbuf_calc_hemi = max(0, Nw.y), the scalar half of
        // calc_model_hemi_r1(), common_functions.h:99-101); the descriptor's
        // hemi colour that used to scale it is applied by the resolve from
        // u_hemiColor. So there is no frame-wide hemi constant left to set here.

        bgfx_set_view_frame_buffer(kSceneView, s_hdrFb);
        bgfx_set_view_frame_buffer(kSceneFxView, s_hdrFb);
        bgfx_set_view_rect(kSceneView, 0, 0, s_width, s_height);
        // bgfx applies the view clear color to every color attachment, so the
        // position G-buffer starts at (0,0,0,1) => P = 0 for the pixels no
        // geometry wrote (sky, clouds) and the AXR fog branch leaves them alone
        // (length(P) = 0 => fog = saturate(0 * w + fog_params.x) = 0). The same
        // zero is what marks an unwritten attachment.
        bgfx_set_view_clear(kSceneView, BGFX_CLEAR_COLOR | BGFX_CLEAR_DEPTH | BGFX_CLEAR_STENCIL, 0x000000ff, 1.0f, 0);
        // The stencil argument of the clear is 0, i.e. "no G-buffer writer covered
        // this pixel yet" - the same meaning the reference gives the plane when
        // r4_R_render.cpp:220 clears rt_DepthStencil at the top of the frame. It is
        // what makes the ">= 1" mask in BindLightingView reject the sky.
        bgfx_set_view_mode(kSceneView, BGFX_VIEW_MODE_SEQUENTIAL);
        bgfx_touch(kSceneView);
        bgfx_set_view_rect(kSceneFxView, 0, 0, s_width, s_height);
        bgfx_set_view_clear(kSceneFxView, BGFX_CLEAR_NONE, 0, 1.0f, 0);
        bgfx_set_view_mode(kSceneFxView, BGFX_VIEW_MODE_SEQUENTIAL);
        bgfx_touch(kSceneFxView);
        return true;
    }

    // Stage-2 lighting resolve. The reference builds the lit image in two
    // places and this pass is the bgfx stand-in for both at once:
    //   sun   accum_sun.ps:23-35 - plight_infinity(mtl, P, N, C, Ldynamic_dir)
    //         tinted by SRGBToLinear(Ldynamic_color.rgb) and the shadow term,
    //         which this pass leaves at 1 (no shadow map is bound). Both the
    //         diffuse and the specular lobe of compute_lighting (lmodel.h:142-173)
    //         are in there, the latter gated by the G-buffer gloss channel.
    //   hemi  hmodel() - the ambient half combine_1.ps:166 adds: the diffuse
    //         SRGBToLinear(env_d) * albedo with
    //         env_d = lerp(env_s0, env_s1, env_color.w) * env_col * hemi + L_ambient
    //         (hmodel.h:105, :121, :125, :130), plus the Amb_BRDF specular term
    //         of hmodel.h:145 sampling the same two cubes along the reflection
    //         vector at the roughness mip (hmodel.h:101-102, :44).
    // Both terms read the per-pixel hemi and the packed normal out of attachment
    // 2 and modulate the gamma-space albedo of attachment 0, exactly like the
    // reference does through gbuffer_load_data() (gbuffer_stage.h:115-143).
    // Pixels nothing drew (sky, clouds) keep their attachment-0 radiance: see
    // the P == 0 branch in accum_sun_near_ps.sc / accum_base_ps.sc / hmodel_ps.sc.
    //
    // Neither specular half needs anything bound that is not already here, and
    // that is the reason this pass grew them without a single new uniform or
    // texture:
    //   gloss   the reference's G-buffer gloss channel is the compile-time
    //           literal def_gloss = 2/255 (common_defines.h:6) in every writer
    //           (deffer_base_flat.ps:51/:54, deffer_grass.ps:88,
    //           deffer_particle.ps:69, lod.ps:105), while the port's attachment
    //           0 stores the sampled texel verbatim (world_solid_ps.sc:25) and
    //           so carries no gloss at all. The shader therefore uses the
    //           literal, which is the reference value rather than a stand-in.
    //   Ldynamic_color.w  multiplies that gloss in the sun half (lmodel.h:116)
    //           and enters calc_rough (pbr_brdf.h:116) on the ambient side.
    //           CEnvDescriptor::sun_color is a Fvector3 (Environment.h:186) and
    //           the R4 constant that would carry it is never bound in this
    //           tree (R_hemi::set_material has no caller), so the shader holds
    //           it at the reference's own 1.0 - the same multiply appears
    //           commented out at lmodel.h:122, and 0.0 would zero the specular.
    //   s_material  the material LUT (common_samplers.h:69) is sampled once,
    //           at lmodel.h:133, and the result is overwritten at lmodel.h:147
    //           and :151 before it is read, so the whole non-ES_PSEUDO_PBR lobe
    //           is closed form in mat_id. No LUT texture has to be created
    //           here, and none is invented.
    // r2_R_sun.cpp:311-328 computes the frustum the sun matrix is fitted to, from
    // the same fov / aspect the projection uses, over
    //   _far_ = min(OLES_SUN_LIMIT_27_01_07, CurrentEnv->far_plane)
    // (r2_R_sun.cpp:322, :13 - the constant is 100.f). VIEWPORT_NEAR is the near
    // plane of the frustum, per the reference's own comment at r2_R_sun.cpp:325.
    static const float OLES_SUN_LIMIT_27_01_07 = 100.0f;   // r2_R_sun.cpp:13

    // The sun matrix the caster pass renders with, kept for the resolve: the
    // reference hands the accumulator the same matrix it rendered with
    // (r2_R_sun.cpp:718 and r4_rendertarget_accum_direct.cpp:170 both read
    // fuckingsun->X.D.combine), so the two halves of the pass can never disagree.
    static SunMatrix s_sunMatrix = {};
    static bool s_sunMatrixValid = false;
    // The three cascade matrices, written by ComputeSunCascade and read back by the
    // accumulator - the reference reads fuckingsun->X.D.combine, which
    // render_sun_cascade overwrites per cascade (r2_R_sun.cpp:1266/:1242) exactly the
    // same way.
    static SunMatrix s_sunCascadeMatrix[3];
    static const SunMatrix& s_sunCascadeMatrixOf(u32 _cascade)
    {
        return s_sunCascadeMatrix[_cascade < 3 ? _cascade : 2];
    }

    // =========================================================================
    // The three-cascade arm: r4_R_render.cpp:509-514 picks render_sun_cascades()
    // (r2_R_sun.cpp:1016-1028, once per cascade over m_sun_cascades), which is the
    // arm the shipped configuration takes - the other one, :517-518
    // render_sun_near() + render_sun(), needs R2FLAGEXT_SUN_OLD, and
    // ps_r2_ls_flags_ext does not set it.
    // =========================================================================

    // r2_R_sun.cpp:21-32. The two tables the fit walks. note the z of these eight
    // corners is 0 / +1 - not the accumulator volume's 0.7
    // (r4_rendertarget_accum_direct.cpp:9) - because here z selects the near plane
    // face (facetable[4] = {0,3,5,7}) against the far one (facetable[5]).
    static const Fvector3 kSunCascadeCorners[8] =
    {
        { -1, -1,  0 },    { -1, -1, +1 },
        { -1, +1, +1 },    { -1, +1,  0 },
        { +1, +1, +1 },    { +1, +1,  0 },
        { +1, -1, +1 },    { +1, -1,  0 },
    };
    static const int kSunCascadeFacetable[6][4] =
    {
        { 6, 7, 5, 4 },    { 1, 0, 7, 6 },
        { 1, 2, 3, 0 },    { 3, 2, 4, 5 },
        // near and far planes
        { 0, 3, 5, 7 },    { 1, 6, 4, 2 },
    };

    // r2_R_sun.cpp:192-203 wform: v * M with the perspective divide. Fmatrix::transform
    // is the same product, but written out so the port's numbers are visibly the
    // reference's.
    static void SunCascadeWform(Fmatrix& _m, Fvector3 const& _v, Fvector3& _out)
    {
        Fvector4 r;
        r.x = _v.x*_m._11 + _v.y*_m._21 + _v.z*_m._31 + _m._41;
        r.y = _v.x*_m._12 + _v.y*_m._22 + _v.z*_m._32 + _m._42;
        r.z = _v.x*_m._13 + _v.y*_m._23 + _v.z*_m._33 + _m._43;
        r.w = _v.x*_m._14 + _v.y*_m._24 + _v.z*_m._34 + _m._44;
        const float invW = 1.0f/r.w;
        _out.set(r.x*invW, r.y*invW, r.z*invW);
    }

    // r2_R_sun.cpp:1327-1357 init_cascades, with the else arm - the reference's other
    // arm reads ps_ssfx_shadow_cascades under R4FLAG_SSS_ADDON, and the port has no
    // ps_r4_shaders_flags. The numbers are the same ones it would read: the shipped
    // ps_ssfx_shadow_cascades default is (20, 40, 160) (xr_ioc_cmd.cpp:482), i.e. the
    // literal table of the else arm.
    static void InitSunCascades()
    {
        if (s_sunCascadeInitDone)
            return;
        s_sunCascadeInitDone = true;
        const float sizes[3] = { 20.f, 40.f, 160.f };
        const float fBias = -0.0000025f;    // r2_R_sun.cpp:1331
        for (u32 i = 0; i < 3; ++i)
        {
            s_sunCascade[i].size = sizes[i];
            s_sunCascade[i].bias = s_sunCascade[i].size*fBias;
        }
        // r2_R_sun.cpp:1347 - only the first cascade seeds the ray chain; the two
        // after it inherit rays from their predecessor (:1182-1183).
        s_sunCascade[0].reset_chain = true;
    }

    // r2_R_sun.cpp:1030-1249 render_sun_cascade, up to and including :1242 where the
    // reference stores the result in m_sun_cascades[cascade_ind].xform. What is NOT
    // here and why:
    //   * cull_sector / cull_COP (:1063-1078) and the r_dsgraph_render_subspace call
    //     (:1263). They fill the per-cascade cull frustum from the caster hull; bgfx
    //     has no per-view cull frustum to hand a walk, so the port's caster pass is
    //     the ortho box of the cascade itself - each caster view clips on its own
    //     pyramid, which is what r2_R_sun.cpp:1205-1207 builds the cull_frustum for.
    //     A caster that R4 drops as outside cull_planes but that still projects into
    //     the cascade's box reaches the map here; it can only add depth, and only for
    //     receivers the reference would have kept lit.
    //   * the Details follow-up (:1280-1284) and phase_smap_direct_tsh (:1287-1291),
    //     which belong to the graph walk, not to the matrix.
    // fuckingsun->position is Device.vCameraPosition here: the port has no adapted
    // sun light, and AXR's own infinite light is camera-anchored in the same way
    // (r4_R_rain.cpp:54 for the rain light). L_pos only offsets mdir_View along L_dir
    // and the far plane of the ortho (:1131-1136), both of which a directional light's
    // position is free to choose.
    static bool ComputeSunCascade(u32 _ind, SunMatrix& _out)
    {
        CEnvDescriptorMixer* env = g_pGamePersistent
            ? g_pGamePersistent->Environment().CurrentEnv
            : nullptr;
        if (!env)
            return false;
        InitSunCascades();
        sun::cascade& casc = s_sunCascade[_ind];

        // r2_R_sun.cpp:1037-1042, the view frustum in world space.
        Fmatrix ex_full;
        ex_full.mul(Device.mProject, Device.mView);
        Fmatrix ex_full_inverse;
        ex_full_inverse.invert(ex_full);

        // r2_R_sun.cpp:1083-1089, the light basis.
        Fvector L_pos, L_dir, L_up, L_right;
        L_pos.set(Device.vCameraPosition);
        L_dir.set(env->sun_dir);
        L_dir.normalize();
        L_right.set(1, 0, 0);
        if (_abs(L_right.dotproduct(L_dir)) > .99f)
            L_right.set(0, 0, 1);
        L_up.crossproduct(L_dir, L_right).normalize();
        L_right.crossproduct(L_up, L_dir).normalize();

        Fmatrix mdir_View;
        mdir_View.build_camera_dir(L_pos, L_dir, L_up);

        // r2_R_sun.cpp:1100-1128, the cuboid and its rays.
        FixedConvexVolume<false> light_cuboid;
        {
            if (_ind == 0 || casc.reset_chain)
            {
                Fvector3 near_p, edge_vec;
                for (int p = 0; p < 4; p++)
                {
                    SunCascadeWform(ex_full_inverse, kSunCascadeCorners[kSunCascadeFacetable[4][p]], near_p);
                    SunCascadeWform(ex_full_inverse, kSunCascadeCorners[kSunCascadeFacetable[5][p]], edge_vec);
                    edge_vec.sub(near_p);
                    edge_vec.normalize();
                    light_cuboid.view_frustum_rays.push_back(sun::ray(near_p, edge_vec));
                }
            }
            else
                light_cuboid.view_frustum_rays = casc.rays;

            light_cuboid.view_ray.P = Device.vCameraPosition;
            light_cuboid.view_ray.D = Device.vCameraDirection;
            light_cuboid.light_ray.P = L_pos;
            light_cuboid.light_ray.D = L_dir;
        }

        // r2_R_sun.cpp:1131-1136, the ortho and the plane that sets its far clip.
        Fplane light_top_plane;
        light_top_plane.build_unit_normal(L_pos, L_dir);
        const float dist = light_top_plane.classify(Device.vCameraPosition);
        const float map_size = casc.size;
        Fmatrix mdir_Project;
        {
            const SunMatrix ortho = SunOrthoOffCenterLH(-map_size*0.5f, map_size*0.5f,
                                                      -map_size*0.5f, map_size*0.5f,
                                                      0.1f, dist + /*sqrt(2)*/1.41421f*map_size);
            for (int i = 0; i < 4; ++i)
                for (int j = 0; j < 4; ++j)
                    mdir_Project.m[i][j] = ortho.m[i*4 + j];
        }

        // r2_R_sun.cpp:1143-1152, the viewport matrix the snap-to-pixel of :1209-1240
        // works in. RImplementation.o.smapsize is the port's kSunSmapSize.
        const float view_dim = float(kSunSmapSize);
        Fmatrix m_viewport;
        {
            m_viewport.m[0][0] =  view_dim/2.f;  m_viewport.m[0][1] =  0.f;          m_viewport.m[0][2] =  0.f; m_viewport.m[0][3] = 0.f;
            m_viewport.m[1][0] =  0.f;           m_viewport.m[1][1] = -view_dim/2.f; m_viewport.m[1][2] =  0.f; m_viewport.m[1][3] = 0.f;
            m_viewport.m[2][0] =  0.f;           m_viewport.m[2][1] =  0.f;          m_viewport.m[2][2] = 1.f; m_viewport.m[2][3] = 0.f;
            m_viewport.m[3][0] =  view_dim/2.f;  m_viewport.m[3][1] =  view_dim/2.f; m_viewport.m[3][2] =  0.f; m_viewport.m[3][3] = 1.f;
        }
        Fmatrix m_viewport_inv;
        m_viewport_inv.invert(m_viewport);

        // r2_R_sun.cpp:1155-1156 and :1160-1171.
        Fmatrix cull_xform;
        cull_xform.mul(mdir_Project, mdir_View);
        Fmatrix cull_xform_inv;
        cull_xform_inv.invert(cull_xform);

        for (int p = 0; p < 8; ++p)
            SunCascadeWform(cull_xform_inv, kSunCascadeCorners[p], light_cuboid.light_cuboid_points[p]);

        for (int plane = 0; plane < 4; ++plane)
            for (int pt = 0; pt < 4; ++pt)
                light_cuboid.light_cuboid_polys[plane].points[pt] = kSunCascadeFacetable[plane][pt];

        // r2_R_sun.cpp:1175, the fit itself, and :1182-1183, the ray hand-off.
        xr_vector<Fplane> cull_planes;
        Fvector3 lightXZshift;
        light_cuboid.compute_caster_model_fixed(cull_planes, lightXZshift, casc.size, casc.reset_chain);
        if (_ind < 2)
            s_sunCascade[_ind + 1].rays = light_cuboid.view_frustum_rays;

        // r2_R_sun.cpp:1193-1201, the view rebuilt around the shift.
        Fvector cam_shifted;
        cam_shifted.set(L_pos);
        cam_shifted.add(lightXZshift);
        mdir_View.identity();
        mdir_View.build_camera_dir(cam_shifted, L_dir, L_up);
        cull_xform.identity();
        cull_xform.mul(mdir_Project, mdir_View);
        cull_xform_inv.invert(cull_xform);

        // r2_R_sun.cpp:1209-1240, the aim snapped to whole texels. This is what keeps
        // the map from crawling when the camera moves, so it is not optional.
        {
            Fvector cam_proj = Device.vCameraPosition;
            const float align_aim_step_coef = 4.f;
            cam_proj.set(floorf(cam_proj.x/align_aim_step_coef)+align_aim_step_coef/2,
                         floorf(cam_proj.y/align_aim_step_coef)+align_aim_step_coef/2,
                         floorf(cam_proj.z/align_aim_step_coef)+align_aim_step_coef/2);
            cam_proj.mul(align_aim_step_coef);
            Fvector3 cam_pixel;
            SunCascadeWform(cull_xform, cam_proj, cam_pixel);
            Fvector3 cam_pixel_vp;
            SunCascadeWform(m_viewport, cam_pixel, cam_pixel_vp);
            cam_pixel = cam_pixel_vp;
            Fvector shift_proj = lightXZshift;
            cull_xform.transform_dir(shift_proj);
            m_viewport.transform_dir(shift_proj);

            const float align_granularity = 4.f;
            shift_proj.x = shift_proj.x > 0 ? align_granularity : -align_granularity;
            shift_proj.y = shift_proj.y > 0 ? align_granularity : -align_granularity;
            shift_proj.z = 0;

            cam_pixel.x = cam_pixel.x/align_granularity - floorf(cam_pixel.x/align_granularity);
            cam_pixel.y = cam_pixel.y/align_granularity - floorf(cam_pixel.y/align_granularity);
            cam_pixel.x *= align_granularity;
            cam_pixel.y *= align_granularity;
            cam_pixel.z = 0;

            cam_pixel.sub(shift_proj);

            m_viewport_inv.transform_dir(cam_pixel);
            cull_xform_inv.transform_dir(cam_pixel);
            Fvector diff = cam_pixel;
            static float sign_test = -1.f;
            diff.mul(sign_test);
            Fmatrix adjust;
            adjust.translate(diff);
            cull_xform.mulB_44(adjust);
        }

        // r2_R_sun.cpp:1242.
        casc.xform = cull_xform;
        s_sunCascadeValid[_ind] = true;
        _out = SunFromFmatrix(cull_xform);
        return true;
    }

    // Fits the three cascades and binds their caster views. The caller then re-walks
    // the world (bgfxRenderCompat.cpp, pass 0 of bgfxRenderWorld) and every mesh it
    // reaches is submitted into all three with shadow_vs.sc / shadow_ps.sc, which is
    // r2_R_sun.cpp:727-740 once per cascade (r2_R_sun.cpp:1023-1024).
    //
    // The reference renders the three maps into the one r2_RT_smap_depth, one after the
    // other, and accumulates each before the next clear. bgfx submits the whole frame
    // before any of it runs, so the port keeps the maps side by side instead: same
    // three fits, same three maps, all three survive to the accumulation.
    bool ShadowBegin()
    {
        s_shadowMapValid = false;
        s_sunMatrixValid = false;
        s_sunCascadeValid[0] = s_sunCascadeValid[1] = s_sunCascadeValid[2] = false;
        if (!EnsureShadowTargets() || !EnsureShadowProgram())
            return false;

        CEnvDescriptorMixer* env = g_pGamePersistent
            ? g_pGamePersistent->Environment().CurrentEnv
            : nullptr;
        if (!env)
            return false;

        // The three fits. r2_R_sun.cpp:1023-1024 walks the three in order and each one
        // hands its rays to the next (:1182-1183), which is why they cannot be computed
        // out of order - or in parallel.
        for (u32 i = 0; i < 3; ++i)
            if (!ComputeSunCascade(i, s_sunCascadeMatrix[i]))
                return false;

        // The view each cascade's caster pass goes into. Element 0 keeps the reference's
        // own target (s_shadowFb / s_shadowMap, NEAR).
        const bgfx_view_id_t cascadeViews[3] = { kShadowView, kShadowMidView, kShadowFarView };
        const bgfx_frame_buffer_handle_t cascadeFbs[3] =
        {
            s_shadowFb, s_sunSmapFb[1], s_sunSmapFb[2],
        };

        // r2_R_sun.cpp:729-731: xform_world = identity, xform_view = identity,
        // xform_project = fuckingsun->X.D.combine. bgfx splits view and projection,
        // so the view half is the identity and the projection half is the cascade
        // matrix - the one ComputeSunCascade just wrote into m_sun_cascades[i].xform
        // (r2_R_sun.cpp:1242) and the accumulator will read back (:1314-1319).
        static const float s_identity[16] =
        {
            1.0f, 0.0f, 0.0f, 0.0f,
            0.0f, 1.0f, 0.0f, 0.0f,
            0.0f, 0.0f, 1.0f, 0.0f,
            0.0f, 0.0f, 0.0f, 1.0f,
        };
        // r2_R_sun.cpp:744-747 closes the SMAP render with r_pmask, and
        // phase_smap_direct (r2_R_sun.cpp:728) targets r2_RT_smap_depth. The clear is
        // the far value so that everything the walk does not reach reads as "nothing
        // between it and the light", which is what the depth compare then reports.
        for (u32 i = 0; i < 3; ++i)
        {
            bgfx_set_view_frame_buffer(cascadeViews[i], cascadeFbs[i]);
            bgfx_set_view_rect(cascadeViews[i], 0, 0, (int)kSunSmapSize, (int)kSunSmapSize);
            bgfx_set_view_clear(cascadeViews[i], BGFX_CLEAR_COLOR | BGFX_CLEAR_DEPTH, 0xffffffff, 1.0f, 0);
            bgfx_set_view_mode(cascadeViews[i], BGFX_VIEW_MODE_SEQUENTIAL);
            bgfx_set_view_transform(cascadeViews[i], s_identity, s_sunCascadeMatrix[i].m);
            bgfx_touch(cascadeViews[i]);
        }
        // r2_R_sun.cpp:729 has no stencil here (phase_smap_D.cpp:45 and
        // phase_smap_S.cpp:27 both say set_Stencil(FALSE)), and the map's own
        // attachment is plain D24 - the scene plane must stay untouched, since the
        // G-buffer pass has not run yet this frame.
        StencilOff();

        s_shadowPassActive = true;
        s_sunMatrixValid = true;
        s_shadowMapValid = true;
        return true;
    }

    void ShadowEnd()
    {
        s_shadowPassActive = false;
    }

    bool ShadowPassActive()
    {
        return s_shadowPassActive;
    }

    bool SunCascadesActive()
    {
        return s_shadowPassActive && s_sunCascadeValid[0] && s_sunCascadeValid[1] &&
            s_sunCascadeValid[2];
    }

    bgfx_program_handle_t GetShadowProgram()
    {
        return s_shadowProgram;
    }

    bool EnsureSpotSmapTargets()
    {
        u32 first = kMaxSpotSmaps;
        for (u32 i = 0; i < kMaxSpotSmaps; ++i)
        {
            if (!bgfxIsValid(s_spotSmapFb[i]) || !bgfxIsValid(s_spotSmap[i]) || !bgfxIsValid(s_spotSmapDepth[i]))
            {
                first = i;
                break;
            }
        }
        if (first == kMaxSpotSmaps)
            return true;

        const u32 size = kSunSmapSize;
        if (!IsTextureSupported(BGFX_TEXTURE_FORMAT_R32F))
        {
            LogError("[BGFX] Spot smap atlas: R32F unavailable");
            return false;
        }
        const uint64_t colorFlags = BGFX_TEXTURE_RT | BGFX_TEXTURE_U_CLAMP | BGFX_TEXTURE_V_CLAMP;
        for (u32 i = first; i < kMaxSpotSmaps; ++i)
        {
            s_spotSmap[i] = bgfx_create_texture_2d(size, size, false, 1, BGFX_TEXTURE_FORMAT_R32F, colorFlags, nullptr, 0);
            s_spotSmapDepth[i] = bgfx_create_texture_2d(size, size, false, 1, s_depthFormat, BGFX_TEXTURE_RT, nullptr, 0);
            if (!bgfxIsValid(s_spotSmap[i]) || !bgfxIsValid(s_spotSmapDepth[i]))
            {
                LogError("[BGFX] Spot smap atlas texture create failed (%ux%u, atlas %u of %u)",
                    size, size, i + 1, kMaxSpotSmaps);
                if (bgfxIsValid(s_spotSmap[i]))
                    bgfx_destroy_texture(s_spotSmap[i]);
                s_spotSmap[i] = BGFX_INVALID_HANDLE;
                if (bgfxIsValid(s_spotSmapDepth[i]))
                    bgfx_destroy_texture(s_spotSmapDepth[i]);
                s_spotSmapDepth[i] = BGFX_INVALID_HANDLE;
                return false;
            }
            bgfx_texture_handle_t attachments[2] = { s_spotSmap[i], s_spotSmapDepth[i] };
            s_spotSmapFb[i] = bgfx_create_frame_buffer_from_handles(2, attachments, true);
            if (!bgfxIsValid(s_spotSmapFb[i]))
            {
                LogError("[BGFX] Spot smap atlas framebuffer create failed (%ux%u, atlas %u of %u)",
                    size, size, i + 1, kMaxSpotSmaps);
                bgfx_destroy_texture(s_spotSmap[i]);
                s_spotSmap[i] = BGFX_INVALID_HANDLE;
                bgfx_destroy_texture(s_spotSmapDepth[i]);
                s_spotSmapDepth[i] = BGFX_INVALID_HANDLE;
                return false;
            }
        }
        LogInfo("[BGFX] Spot smap atlases created: %u x %ux%u (one per smap_ID, r2_R_lights.cpp:77-95)",
            kMaxSpotSmaps, size, size);
        return true;
    }

    u32 SpotSmapCollect()
    {
        s_spotShadowed.clear();
        if (!g_pGameLevel || !g_SpatialSpace)
            return 0;

        static CLight_Compute_XFORM_and_VIS s_spotXF;
        const float kOptDist = 100.f;
        const Fvector bb_size = { kOptDist, kOptDist, kOptDist };
        g_SpatialSpace->q_box(RImplementation.lstSpatial, 0, STYPE_LIGHTSOURCE, Device.vCameraPosition, bb_size);
        // The shadowed branch of light::export_to (light.cpp:305-361): a
        // shadowed POINT fans out into its six OMNIPART faces, a shadowed SPOT
        // exports itself. Unshadowed lights never reach v_shadowed - they ride
        // the merged accumulator directly. The engine's own add_light path
        // (Light_DB.cpp:226) is dead in this layer, so the export runs here,
        // on the same spatial walk the reference's r2_R_calculate does it on.
        light_Package spotPkg;
        for (u32 i = 0; i < RImplementation.lstSpatial.size(); ++i)
        {
            ISpatial* spatial = RImplementation.lstSpatial[i];
            if (!spatial)
                continue;
            light* L = (light*)(spatial->dcast_Light());
            if (!L)
                continue;
            if (!L->flags.bShadow)
                continue;
            if (L->flags.type != IRender_Light::SPOT && L->flags.type != IRender_Light::POINT)
                continue;
            // CLight_DB::add_light (Light_DB.cpp:225): static level lamps live
            // in the lightmaps, never in the dynamic shadow path. Without this
            // the atlas fills with static spots and the merged loop lights them
            // a second time.
            if (L->flags.bStatic && !ps_r2_ls_flags.test(R2FLAG_R1LIGHTS))
                continue;
            Fvector toLight;
            toLight.sub(L->position, Device.vCameraPosition);
            const float distance = toLight.magnitude();
            toLight.normalize();
            if (distance > kOptDist)
                continue;
            if (Device.vCameraDirection.dotproduct(toLight) < 0.f && distance > L->range)
                continue;
            L->export_to(spotPkg);
        }
        for (u32 i = 0; i < (u32)spotPkg.v_shadowed.size(); ++i)
        {
            light* L = spotPkg.v_shadowed[i];
            s_spotXF.compute_xf_spot(L);
            s_spotShadowed.push_back(L);
        }

        // r2_R_lights.cpp:70-100, the packing step. The reference walks atlases in turn
        // (`for (u16 smap_ID=0; refactored.size()!=total; smap_ID++)`), re-sorting the
        // remainder by descending slot size before each pass and taking every light the
        // fresh LP_smap_pool still has room for; a light that does not fit stays in the
        // source vector and is retried against the next atlas. smap_ID is the atlas
        // index, which is what makes a group contiguous after the reverse.
        // The reference's loop is bounded only by the light count; kMaxSpotSmaps is this
        // layer's atlas budget, so the loop stops there and says so.
        xr_vector<light*> refactored;
        refactored.reserve(s_spotShadowed.size());
        const u32 total = (u32)s_spotShadowed.size();
        for (u16 smap_ID = 0; (u32)refactored.size() != total && smap_ID < kMaxSpotSmaps; ++smap_ID)
        {
            SMAP_Allocator pool;
            pool.initialize(kSunSmapSize);
            // pred_area, r2_R_lights.cpp:3-8 - descending X.S.size.
            std::sort(s_spotShadowed.begin(), s_spotShadowed.end(),
                [](light* _1, light* _2) { return _1->X.S.size > _2->X.S.size; });
            for (u32 test = 0; test < s_spotShadowed.size(); ++test)
            {
                light* L = s_spotShadowed[test];
                SMAP_Rect R{};
                if (!pool.push(R, L->X.S.size))
                    continue;
                L->X.S.posX = (u32)R.min.x;
                L->X.S.posY = (u32)R.min.y;
                L->vis.smap_ID = smap_ID;
                refactored.push_back(L);
                s_spotShadowed.erase(s_spotShadowed.begin() + test);
                --test;
            }
        }
        const u32 dropped = total - (u32)refactored.size();
        // "save (lights are popped from back)", r2_R_lights.cpp:97-99: the render loop
        // takes them off the back, so the reverse makes the first packed light the first
        // one drawn.
        std::reverse(refactored.begin(), refactored.end());
        s_spotShadowed = refactored;
        s_spotShadowedGroup.resize(s_spotShadowed.size());
        u32 atlases = 0;
        for (u32 i = 0; i < (u32)s_spotShadowed.size(); ++i)
        {
            s_spotShadowedGroup[i] = s_spotShadowed[i]->vis.smap_ID;
            atlases = (u32)s_spotShadowedGroup[i] + 1;
        }

        static int s_spotdiag = 0;
        if (s_spotdiag < 5 && !s_spotShadowed.empty())
        {
            ++s_spotdiag;
            light* L0 = s_spotShadowed[0];
            LogInfo("[BGFX][diag] spot smap: shadowed=%u packed=%u atlases=%u first size=%u at (%u,%u)",
                total, (u32)s_spotShadowed.size(), atlases, L0->X.S.size, L0->X.S.posX, L0->X.S.posY);
        }
        if (dropped)
            LogInfo("[BGFX][diag] spot smap: %u of %u shadowed lights fit in no atlas of the %u available",
                dropped, total, kMaxSpotSmaps);
        return (u32)s_spotShadowed.size();
    }

    struct light* SpotSmapLight(u32 _index)
    {
        if (_index >= (u32)s_spotShadowed.size())
            return nullptr;
        return s_spotShadowed[_index];
    }

    bool SpotSmapBegin()
    {
        s_spotSmapActive = false;
        if (!EnsureSpotSmapTargets() || !EnsureShadowProgram())
            return false;
        if (s_spotShadowed.empty())
            return false;

        // phase_smap_spot_clear, r2_R_lights.cpp:125 - the atlas clear that opens a
        // group. No atlas is bound here: r2_R_lights.cpp:125-180 pops lights off the back
        // while they share one smap_ID and clears once per group, so the framebuffer and
        // the clear belong to the group and SpotSmapSpot() below opens the one the light
        // belongs to. s_spotSmapGroup is seeded with a value no smap_ID can take so the
        // first light always opens its own atlas.
        s_spotSmapGroup = 0xffff;
        // phase_smap_S.cpp:27 - no stencil on the atlas, same reason as the sun map.
        StencilOff();

        s_spotSmapActive = true;
        return true;
    }

    void SpotSmapSpot(struct light* L)
    {
        if (!L)
            return;
        const u32 group = L->vis.smap_ID;
        if (group >= kMaxSpotSmaps)
            return;
        static const float s_identity[16] =
        {
            1.0f, 0.0f, 0.0f, 0.0f,
            0.0f, 1.0f, 0.0f, 0.0f,
            0.0f, 0.0f, 1.0f, 0.0f,
            0.0f, 0.0f, 0.0f, 1.0f,
        };
        // A new smap_ID means a new atlas, and a new atlas means the clear of
        // phase_smap_spot_clear (r4_rendertarget_phase_smap_S.cpp:11,
        // ClearDepthStencilView 1.0f) has to be re-declared against it. bgfx snapshots
        // the view state on every touch and replays the touches in submission order, so
        // rebinding the framebuffer and touching again is what makes the second group's
        // clear land on the second atlas while the first group's draws stay on the
        // first - the per-light rect/transform/touch below already relies on that.
        if (group != s_spotSmapGroup)
        {
            s_spotSmapGroup = (u16)group;
            bgfx_set_view_frame_buffer(kSpotSmapView, s_spotSmapFb[group]);
            bgfx_set_view_rect(kSpotSmapView, 0, 0, (int)kSunSmapSize, (int)kSunSmapSize);
            bgfx_set_view_clear(kSpotSmapView, BGFX_CLEAR_COLOR | BGFX_CLEAR_DEPTH, 0xffffffff, 1.0f, 0);
            bgfx_set_view_mode(kSpotSmapView, BGFX_VIEW_MODE_SEQUENTIAL);
            bgfx_set_view_transform(kSpotSmapView, s_identity, s_identity);
            bgfx_touch(kSpotSmapView);
        }
        bgfx_set_view_rect(kSpotSmapView,
            (uint16_t)L->X.S.posX, (uint16_t)L->X.S.posY,
            (uint16_t)L->X.S.size, (uint16_t)L->X.S.size);
        bgfx_set_view_transform(kSpotSmapView, s_identity,
            reinterpret_cast<const float*>(&L->X.S.combine));
        bgfx_touch(kSpotSmapView);
    }

    void SpotSmapEnd()
    {
        s_spotSmapActive = false;
    }

    bool SpotSmapActive()
    {
        return s_spotSmapActive;
    }

    // CRender::init_cascades, r2_R_sun.cpp:1327-1356: three cascades with their own
    // world-space map_size and their own bias, `size * fBias` with
    // fBias = -0.0000025f (:1331). ps_ssfx_shadow_cascades only replaces the three sizes
    // when R4FLAG_SSS_ADDON is set (ps_r4_shaders_flags, r4.cpp:352); the else arm at
    // :1345-1356 hard-codes 20 / 40 / 160, which is what the table below carries.
    //
    // Which sub_phase each index is accumulated under, r2_R_sun.cpp:1313-1319:
    //   0 -> SE_SUN_NEAR, 1 -> SE_SUN_MIDDLE, 2 (the last) -> SE_SUN_FAR.
    // The default `SE_SUN_FAR = 2` is the one this port can reach: see the note on
    // SetShadowUniforms() below.
    const u32 kSunCascadeCount = 3;
    const float kSunCascadeBiasBase = -0.0000025f;   // r2_R_sun.cpp:1331, fBias
    const float kSunCascadeSize[kSunCascadeCount] = { 20.f, 40.f, 160.f };  // :1348/:1351/:1354
    // The sub_phase indices themselves, r2_R_types.h SE_SUN_NEAR / SE_SUN_MIDDLE /
    // SE_SUN_FAR as ordered at r2_R_sun.cpp:1313-1319.
    const u32 kSunSubPhaseNear = 0;
    const u32 kSunSubPhaseMiddle = 1;
    const u32 kSunSubPhaseFar = 2;

    // Feeds accum_sun_near_ps.sc the m_shadow of r4_rendertarget_accum_direct.cpp:152-180:
    //   m_TexelAdjust * fuckingsun->X.D.combine * inverse(Device.mView)
    // where m_TexelAdjust is
    //   { 0.5, 0, 0, 0 / 0, -0.5, 0, 0 / 0, 0, fRange, 0 / 0.5, 0.5, fBias, 1 }
    // The reference picks fRange / fBias per sub_phase:
    //   accum_direct_cascade, r4_rendertarget_accum_direct.cpp:435 / :439-445
    //       fRange = (SE_SUN_NEAR==sub_phase) ? ps_r2_sun_depth_near_scale
    //                                           : ps_r2_sun_depth_far_scale
    //       fBias  = m_sun_cascades[cascade_ind].bias   (the per-cascade bias above)
    //   accum_direct, r4_rendertarget_accum_direct.cpp:152-155 (the pre-cascade path)
    //       fRange = (SE_SUN_NEAR==sub_phase) ? ps_r2_sun_depth_near_scale
    //                                           : ps_r2_sun_depth_far_scale
    //       fBias  = (SE_SUN_NEAR==sub_phase) ? -ps_r2_sun_depth_near_bias
    //                                           :  ps_r2_sun_depth_far_bias
    // and applies the tsm bias translate of :174-179 / :457 only for SE_SUN_FAR.
    //
    // SCOPE, and it is not the reference's default: r4_R_render.cpp:513 picks
    // render_sun_cascades() - three cascades, each with its own caster fit from
    // FixedConvexVolume::compute_caster_model_fixed (r2_R_sun.cpp:1175, the header is
    // r4_R_sun_support.h) and its own world re-walk - unless R2FLAGEXT_SUN_OLD is set,
    // and the shipped ps_r2_ls_flags_ext (xrRender_console.cpp:267-270) does NOT set it.
    // What this port renders is the other arm, :517-518 render_sun_near() +
    // render_sun(): one frustum-fitted SE_SUN_FAR map (BuildSunMatrix below, the fit of
    // r2_R_sun.cpp:322-327 over _far_ = min(OLES_SUN_LIMIT_27_01_07, far_plane)), and
    // for that map the pre-cascade bias pair is the reference's own value - which is the
    // pair applied here.
    //
    // Half of this is now unblocked and half is not. The stencil plane exists
    // (s_hdrDepthFormat, StencilWriteScene / StencilMaskLit, and CBackend::set_Stencil
    // is a real bgfx_set_stencil again), so item 2's "bgfx has no stencil plane" is
    // no longer the reason. What is still missing, and why, is:
    //   1. the caster fit. compute_caster_model_fixed (r2_R_sun.cpp:1175) needs
    //      FixedConvexVolume - the 468-line r4_R_sun_support.h - plus the `sun::ray`
    //      type it is written against. Neither r4_R_sun.h nor r2_R_sun.h is in
    //      archive_sourse (only r2_R_sun.cpp and the header-only r4_R_sun_support.h
    //      are), so `namespace sun`, LIGHT_XFORM::ray, the m_sun_cascades struct and
    //      its reset_chain semantics are all unavailable: the archived call sites
    //      (r2_R_sun.cpp:1118-1127, :1175, :1183) show the field names but not the
    //      types or the volume construction. Porting the header alone would give a
    //      470-line translation unit nothing can call.
    //   2. the shape of the accumulation. r4_rendertarget_accum_direct.cpp:586-608
    //      does not mask a full-screen draw - it draws 8 vertices / 16 indices
    //      (:609), i.e. the cascade volume itself, into rt_Accumulator with the scene
    //      depth attached, under D3DCMP_GREATEREQUAL for NEAR/MIDDLE and a
    //      dwLightMarkerID stencil. This port's accumulator pass is a full-screen
    //      triangle (AllocResolveTriangle) with no depth, so there is no volume draw
    //      to hang that split on. Additive accumulation of three per-cascade uniform
    //      sets would double-count the sun over the near field.
    // Both are left out rather than approximated. A three-map draw without them is
    // strictly worse than the single SE_SUN_FAR map this port renders.
    // _cascade is the NEAR / MIDDLE / FAR index (0 / 1 / 2 - the sub_phase numbering of
    // r2_R_sun.cpp:1313-1319), because the bias and the matrix are per cascade:
    // r4_rendertarget_accum_direct.cpp:435 / :439-445 reads
    // m_sun_cascades[cascade_ind].bias and the cascade's own combine, and
    // r2_R_sun.cpp:1314-1319 hands each accumulation its own pair of them.
    void SetShadowUniforms(u32 _cascade = kSunSubPhaseFar)
    {
        if (!bgfxIsValid(s_shadowMat) || !bgfxIsValid(s_shadowParams) || !s_sunMatrixValid)
            return;
        if (_cascade > 2 || !s_sunCascadeValid[_cascade])
            return;

        Fmatrix invView;
        invView.invert(Device.mView);

        // r4_rendertarget_accum_direct.cpp:435 - fRange per sub_phase; the bias is the
        // argument accum_direct_cascade is called with, i.e.
        // m_sun_cascades[cascade_ind].bias (r2_R_sun.cpp:1337/:1340/:1343), NOT the
        // pre-cascade -ps_r2_sun_depth_near_bias of :436-438, which only the non-cascade
        // accum_direct of :152-155 uses.
        const u32 sub_phase = _cascade;
        const float fRange = (sub_phase == kSunSubPhaseNear) ? kSunDepthNearScale : kSunDepthFarScale;
        const float fBias  = s_sunCascade[_cascade].bias;
        // r4_rendertarget_accum_direct.cpp:156-162, m_TexelAdjust, column-major.
        const SunMatrix texelAdjust =
        {
            {
                0.5f,  0.0f, 0.0f, 0.0f,
                0.0f, -0.5f, 0.0f, 0.0f,
                0.0f,  0.0f, fRange, 0.0f,
                0.5f,  0.5f, fBias, 1.0f,
            }
        };

        SunMatrix proj;
        SunMul(proj, texelAdjust, s_sunCascadeMatrixOf(_cascade));

        // r4_rendertarget_accum_direct.cpp:174-179, the tsm bias along L_dir.
        // L_dir is the view-space light direction accum_sun_near.ps:23 reads, i.e. the
        // same vector the resolve's u_sunDir carries (accum_sun_near_ps.sc:53-61 turns it
        // into the surface-to-light vector with -normalize), so the bias is taken from
        // the descriptor rather than from the fitted basis: the fit may rotate the
        // light space, the bias may not.
        Fvector vd;
        vd.set(0.0f, 0.0f, 0.0f);
        CEnvDescriptorMixer* env = g_pGamePersistent
            ? g_pGamePersistent->Environment().CurrentEnv
            : nullptr;
        if (env)
        {
            Device.mView.transform_dir(vd, env->sun_dir);
            vd.normalize_safe();
        }
        SunMatrix bias_t;
        bias_t.m[0] = 1.0f; bias_t.m[1] = 0.0f; bias_t.m[2] = 0.0f; bias_t.m[3] = 0.0f;
        bias_t.m[4] = 0.0f; bias_t.m[5] = 1.0f; bias_t.m[6] = 0.0f; bias_t.m[7] = 0.0f;
        bias_t.m[8] = 0.0f; bias_t.m[9] = 0.0f; bias_t.m[10] = 1.0f; bias_t.m[11] = 0.0f;
        bias_t.m[12] = vd.x * kSunTsmBias;
        bias_t.m[13] = vd.y * kSunTsmBias;
        bias_t.m[14] = vd.z * kSunTsmBias;
        bias_t.m[15] = 1.0f;
        proj.m[12] += bias_t.m[12] * proj.m[0] + bias_t.m[13] * proj.m[4] + bias_t.m[14] * proj.m[8];
        proj.m[13] += bias_t.m[12] * proj.m[1] + bias_t.m[13] * proj.m[5] + bias_t.m[14] * proj.m[9];
        proj.m[14] += bias_t.m[12] * proj.m[2] + bias_t.m[13] * proj.m[6] + bias_t.m[14] * proj.m[10];
        proj.m[15] += bias_t.m[12] * proj.m[3] + bias_t.m[13] * proj.m[7] + bias_t.m[14] * proj.m[11];

        SunMatrix m_shadow;
        SunMul(m_shadow, proj, reinterpret_cast<const SunMatrix&>(invView.m));
        bgfx_set_uniform(s_shadowMat, m_shadow.m, 1);

        const float params[4] =
        {
            float(kSunSmapSize),
            s_shadowMapValid ? 1.0f : 0.0f,
            float(kSunQuality),
            0.0f,
        };
        bgfx_set_uniform(s_shadowParams, params, 1);
    }

    // =========================================================================
    // Screen-space ambient occlusion, 1:1 with CRenderTarget::phase_ssao
    // (r4_rendertarget_phase_ssao.cpp:12-105).
    //
    // The reference runs this pass from inside phase_combine
    // (r4_rendertarget_phase_combine.cpp:77-93) whenever the SSAO mode asks for
    // a separate buffer, and the same kernel is also available inline in the
    // combine itself (combine_1.ps:148, the calc_ssao() that ssao.ps
    // implements). Both are the identical function; the separate pass is the one
    // that produces a buffer, so it is the one this port runs, and the resolve
    // consumes it where the reference's combine consumes its occ.
    //
    // The view has to sit after every writer of the G-buffer it reads
    // (kSceneView and kSceneFxView, the last of them at id 6) and before the
    // resolve that applies the factor, which is why it takes kSsaoView = 21 and
    // the resolve / high channel moved to 22 / 23. bgfx renders views in
    // ascending id order (bgfx_p.h:3452 collectUsedViews), not in call order.
    // =========================================================================
    bool SSAOPass()
    {
        s_ssaoOk = false;
        if (!IsReady() || !EnsureSsaoTargets() || !EnsureSsaoProgram() || !EnsureSsaoJitter())
            return false;

        bgfx_set_view_frame_buffer(kSsaoView, s_ssaoFb);
        // r4_rendertarget_phase_ssao.cpp:52-55, set_viewport(_w, _h) with
        // _w / _h = dwWidth / 2, dwHeight / 2.
        bgfx_set_view_rect(kSsaoView, 0, 0, (uint16_t)(s_width / 2), (uint16_t)(s_height / 2));
        // r4_rendertarget_phase_ssao.cpp:16-17 clears rt_ssao_temp to (0,0,0,0)
        // unconditionally, before the target is bound. It is unconditional because
        // the stencil the element declares (blender_ssao.cpp:17-18, LESSEQUAL 0xFF
        // with ref 0x01) is switched back off in code at
        // r4_rendertarget_phase_ssao.cpp:29 (RCache.set_Stencil(FALSE)) - so on the
        // reference no pixel of the viewport is ever skipped and the clear only sets
        // the value for the pixels the shader itself declines to write. Reproduce the
        // clear itself rather than rely on that: the pass bails out through
        // EnsureSsaoTargets / EnsureSsaoProgram / EnsureSsaoJitter above and on a
        // re-created target the untouched texels would otherwise read garbage.
        bgfx_set_view_clear(kSsaoView, BGFX_CLEAR_COLOR, 0, 1.0f, 0);
        bgfx_set_view_mode(kSsaoView, BGFX_VIEW_MODE_SEQUENTIAL);
        // r4_rendertarget_phase_ssao.cpp:69 sets m_v2w = inverse(Device.mView)
        // and ssao.ps:151 multiplies the view-space position with it to tile the
        // noise; the predefined u_invView is that matrix, so the view transform
        // is fed exactly as the resolve's is.
        bgfx_set_view_transform(kSsaoView, Device.mView.m, Device.mProject.m);
        bgfx_touch(kSsaoView);
        // The occlusion target carries no depth attachment, so there is no stencil
        // plane to test here - and the reference agrees: :29 does
        // set_Stencil(FALSE) before the pass, which is why its :16-17 clear is
        // unconditional. Stated explicitly because the encoder's stencil state
        // survives from the G-buffer pass that ran just before this one.
        StencilOff();

        bgfx_transient_vertex_buffer_t tvb;
        bgfx_alloc_transient_vertex_buffer(&tvb, 3, &s_ssaoLayout);
        if (!tvb.data)
            return false;
        // The reference fills a 4-vertex quad through g_combine and
        // combine_1.vs turns it into the fullscreen triangle the other passes
        // use here; a single 3-vertex triangle is the same coverage.
        struct Vertex
        {
            float x, y, z, u, v;
        };
        const Vertex vertices[3] =
        {
            { -1.0f, -1.0f, 0.0f, 0.0f, 1.0f },
            {  3.0f, -1.0f, 0.0f, 2.0f, 1.0f },
            { -1.0f,  3.0f, 0.0f, 0.0f, -1.0f },
        };
        std::memcpy(tvb.data, vertices, sizeof(vertices));

        bgfx_set_state(BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A, 0);
        bgfx_set_transient_vertex_buffer(0, &tvb, 0, 3);
        bgfx_set_texture(0, s_ssaoPositionSampler, GetPositionTexture(), 0);
        bgfx_set_texture(1, s_ssaoGbufSampler, GetGbufTexture(), 0);
        bgfx_set_texture(2, s_ssaoJitterSampler, s_ssaoJitter, 0);

        // r4_rendertarget_phase_ssao.cpp:40-46, the two constants the kernel
        // reads, and the same expressions the reference also feeds the inline
        // combine (r4_rendertarget_phase_combine.cpp:312-313).
        const float fov = Device.fFOV;
        float noise = 2.0f;
        noise *= tan(deg2rad(67.5f));
        noise /= tan(deg2rad(fov));
        float kernel = 150.0f;
        kernel *= tan(deg2rad(67.5f));
        kernel /= tan(deg2rad(fov));
        const float noiseTile[4] = { noise, 0.0f, 0.0f, 0.0f };
        const float kernelSize[4] = { kernel, 0.0f, 0.0f, 0.0f };
        bgfx_set_uniform(s_ssaoNoiseTileFactor, noiseTile, 1);
        bgfx_set_uniform(s_ssaoKernelSize, kernelSize, 1);

        bgfx_submit(kSsaoView, s_ssaoProgram, 0, BGFX_DISCARD_ALL);
        s_ssaoOk = true;

        return true;
    }

    // The 1x1 constant the resolve falls back to when the pass could not run: the
    // reference has no such state (its pass always runs and always writes the
    // target), so the neutral value is the one its own kernel produces for an
    // unoccluded surface and the one compute_colored_ao(1, albedo) returns
    // unchanged - i.e. no occlusion at all.
    bgfx_texture_handle_t GetSsaoTexture()
    {
        if (s_ssaoOk && bgfxIsValid(s_ssao))
            return s_ssao;
        if (!bgfxIsValid(s_ssaoFallback))
        {
            const uint64_t flags = BGFX_TEXTURE_U_CLAMP | BGFX_TEXTURE_V_CLAMP |
                BGFX_TEXTURE_MIN_POINT | BGFX_TEXTURE_MAG_POINT | BGFX_TEXTURE_MIP_POINT;
            const float white[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
            const uint32_t bytes = (uint32_t)sizeof(white);
            const bgfx_memory_t* mem = bgfx_copy(white, bytes);
            s_ssaoFallback = bgfx_create_texture_2d(1, 1, false, 1,
                BGFX_TEXTURE_FORMAT_R16F, flags, mem, 0);
            if (!bgfxIsValid(s_ssaoFallback))
            {
                s_ssaoFallback = BGFX_INVALID_HANDLE;
                return BGFX_INVALID_HANDLE;
            }
        }
        return s_ssaoFallback;
    }

    // The 1x1 black the ambient's ssfx_il tap reads while the indirect-light phase
    // is gated off. The reference clears rt_ssfx_temp2 to {0,0,0,1} every frame at
    // r4_rendertarget_phase_combine.cpp:122-123, BEFORE the `o.ssfx_il &&
    // ps_ssfx_il.y > 0` test at :131, so the gated-off combine still samples a
    // defined black - and black is the neutral of the arm: combine_1.ps:174
    // leaves it 0 and :179 evaluates lerp(1, 0, 0) == 1, so hdiffuse is untouched.
    // Unlike GetSsaoTexture() this is not a fallback for a failed pass but the
    // value the gate itself produces, which is why the gate lives at the call
    // site rather than here.
    bgfx_texture_handle_t GetSsfxIlNeutralTexture()
    {
        if (!bgfxIsValid(s_ssfxIlFallback))
        {
            const uint64_t flags = BGFX_TEXTURE_U_CLAMP | BGFX_TEXTURE_V_CLAMP |
                BGFX_TEXTURE_MIN_POINT | BGFX_TEXTURE_MAG_POINT | BGFX_TEXTURE_MIP_POINT;
            const float black[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
            const uint32_t bytes = (uint32_t)sizeof(black);
            const bgfx_memory_t* mem = bgfx_copy(black, bytes);
            s_ssfxIlFallback = bgfx_create_texture_2d(1, 1, false, 1,
                BGFX_TEXTURE_FORMAT_R16F, flags, mem, 0);
            if (!bgfxIsValid(s_ssfxIlFallback))
            {
                s_ssfxIlFallback = BGFX_INVALID_HANDLE;
                return BGFX_INVALID_HANDLE;
            }
        }
        return s_ssfxIlFallback;
    }

    // The fullscreen triangle all four lighting programs draw. The VS
    // (combine_1_vs.sc) emits clip space directly and ignores the matrices; the
    // camera transform only reaches the shaders through the predefined u_invView,
    // which the ambient cube lookup needs (hmodel.h:48, nw = mul(m_inv_V, normal)).
    bool AllocResolveTriangle(bgfx_transient_vertex_buffer_t& _tvb)
    {
        bgfx_alloc_transient_vertex_buffer(&_tvb, 3, &s_resolveLayout);
        if (!_tvb.data)
        {
            static bool s_resolveVbLogged = false;
            if (!s_resolveVbLogged)
            {
                s_resolveVbLogged = true;
                LogError("[BGFX] ResolvePass: transient vertex buffer failed, skipped");
            }
            return false;
        }
        struct Vertex
        {
            float x, y, z, u, v;
        };
        const Vertex vertices[3] =
        {
            { -1.0f, -1.0f, 0.0f, 0.0f, 1.0f },
            {  3.0f, -1.0f, 0.0f, 2.0f, 1.0f },
            { -1.0f,  3.0f, 0.0f, 0.0f, -1.0f },
        };
        std::memcpy(_tvb.data, vertices, sizeof(vertices));
        return true;
    }

    // Binds a full-screen lighting view: the target, the viewport, no clear of its
    // own, sequential mode and the camera transform (for u_invView). The VS emits
    // clip space directly and the G-buffer is view space, so the matrices never
    // reach the geometry - they are fed to the view only because the ambient cube
    // lookup needs the world-space normal and the predefined u_invView is the bgfx
    // mirror of m_inv_V, exactly as it is for the sky / cloud shaders.
    void BindLightingView(bgfx_view_id_t _view, bgfx_frame_buffer_handle_t _fb, uint16_t _clear)
    {
        bgfx_set_view_frame_buffer(_view, _fb);
        bgfx_set_view_rect(_view, 0, 0, s_width, s_height);
        bgfx_set_view_clear(_view, _clear, 0, 1.0f, 0);
        bgfx_set_view_mode(_view, BGFX_VIEW_MODE_SEQUENTIAL);
        bgfx_set_view_transform(_view, Device.mView.m, Device.mProject.m);
        bgfx_touch(_view);
        // The "lit image" mask, 1:1 with the two places the reference sets it
        // before its accumulators and its combine:
        //   r4_rendertarget_phase_accumulator.cpp:46 stamps 0x01 into the plane,
        //   :53 then gates every accumulator draw on it, and
        //   r4_rendertarget_phase_combine.cpp:178 does the same for combine_1 -
        //   all three are set_Stencil(TRUE, D3DCMP_LESSEQUAL, 0x01, 0xff, 0x00),
        //   commented "stencil should be >= 1". This is the hardware form of the
        //   mask; the shader-side dot(P, P) < 1e-6 early-out of
        //   combine_1_nomsaa_ps.sc:171 is what the port had instead, and it keys
        //   on the position G-buffer being unwritten rather than on the coverage the
        //   reference actually masks on.
        StencilMaskLit();
    }

    // The three G-buffer taps every one of the four programs starts from, plus the
    // sun shadow map the accumulators sample. The stage numbers are the ones the
    // .sc files declare, and they are the ones the fused resolve used, so the
    // bindings carry over unchanged.
    void BindLightingTextures()
    {
        bgfx_set_texture(0, s_litSampler, s_hdrColor, 0);
        bgfx_set_texture(1, s_litPositionSampler, s_hdrPosition, 0);
        bgfx_set_texture(2, s_litGbufSampler, s_hdrGbuf, 0);
    }

    // rt_Accumulator, the AXR r2_RT_accum. Two draws, one target, additive -
    // exactly the pair of accumulations the reference makes into it:
    //   accum_sun_near_ps.sc  the sun lobe, blender_light_direct.cpp:24
    //   accum_base_ps.sc      the point / spot volumes, blender_light_point.cpp:28
    //                          and blender_light_spot.cpp:28
    // Both are submitted with BLEND ADD - src ONE / dst ONE, which is the
    // D3DBLEND_ONE/D3DBLEND_ONE pair every one of those r_Pass calls declares with
    // blend = o.fp16_blend and dest = D3DBLEND_ONE - and the target is cleared to
    // {0,0,0,0} first, the r4_rendertarget_phase_accumulator.cpp:37-38 clear.
    bool SunMinmaxPass()
    {
        if (!EnsureSunMinmax())
            return false;
        if (!bgfxIsValid(s_shadowMap))
            return false;

        const u32 size = kSunSmapSize / 4;
        static const float s_minmaxIdentity[16] =
        {
            1.0f, 0.0f, 0.0f, 0.0f,
            0.0f, 1.0f, 0.0f, 0.0f,
            0.0f, 0.0f, 1.0f, 0.0f,
            0.0f, 0.0f, 0.0f, 1.0f,
        };
        bgfx_set_view_frame_buffer(kSunMinmaxView, s_smapMinmaxFb);
        bgfx_set_view_rect(kSunMinmaxView, 0, 0, (int)size, (int)size);
        // dx11MinMaxSMBlender.cpp:11-18 - the whole point of the target is that it
        // holds the sentinel -maxz, so no clear may erase the "fully occluded"
        // verdict the reduction writes, and the reference clears nothing either.
        bgfx_set_view_clear(kSunMinmaxView, BGFX_CLEAR_NONE, 0, 1.0f, 0);
        bgfx_set_view_mode(kSunMinmaxView, BGFX_VIEW_MODE_SEQUENTIAL);
        bgfx_set_view_transform(kSunMinmaxView, s_minmaxIdentity, s_minmaxIdentity);
        bgfx_touch(kSunMinmaxView);

        bgfx_transient_vertex_buffer_t tvb;
        if (!AllocResolveTriangle(tvb))
            return false;

        // smp_nofilter, no depth test, no blending (create_minmaxSM.cpp:3-28).
        bgfx_set_state(BGFX_STATE_WRITE_RGB, 0);
        bgfx_set_transient_vertex_buffer(0, &tvb, 0, 3);
        // s_smap = r2_RT_smap_depth at stage 0, SMAP_size through u_shadowParams.x,
        // exactly as every other consumer of the sun map sees it.
        bgfx_set_texture(0, s_smapSampler, s_shadowMap, 0);
        // SE_SUN_NEAR_MINMAX is the NEAR cascade's own element
        // (r4_rendertarget_accum_direct.cpp:324-325) and r2_R_sun.cpp:1305-1309 makes
        // the reduction for cascade 0 inside render_sun_cascade, so the reduction reads
        // the NEAR map - s_shadowMap, which is element 0 - under the NEAR bias.
        SetShadowUniforms(kSunSubPhaseNear);
        bgfx_submit(kSunMinmaxView, s_minmaxProgram, 0, BGFX_DISCARD_ALL);
        return true;
    }

    // The reflected / indirect element of rt_Accumulator, defined below the
    // accum pass that submits it.
    void AccumIndirectPass();

    // rt_Accumulator, the AXR r2_RT_accum. Three draws, one target, additive -
    // exactly the accumulations the reference makes into it:
    // =========================================================================
    // Hardware occlusion query - R4 phase_occq
    // (r4_rendertarget_phase_occq.cpp, called from r4_R_render.cpp:409)
    // =========================================================================
    //
    // No view of its own, exactly as in the reference: phase_occq is not a draw, it is
    // the state the occq draws run in - the scene target, the ">= 1" stencil mask and
    // colour writes off (r4_rendertarget_phase_occq.cpp:9-12). The draws themselves go
    // to kSceneView, which is the view that already carries s_hdrFb and therefore the
    // depth and the coverage stencil the query counts against. A separate view id would
    // mean a second binding of the same target, i.e. a second clear - the one thing
    // phase_occq must not do.
    bgfx_program_handle_t s_occqProgram = BGFX_INVALID_HANDLE;
    bgfx_vertex_buffer_handle_t s_occqVb = BGFX_INVALID_HANDLE;
    bgfx_index_buffer_handle_t s_occqIb = BGFX_INVALID_HANDLE;
    bgfx_vertex_layout_handle_t s_occqLayout = BGFX_INVALID_HANDLE;
    bool s_occqResourcesTried = false;

    // The unit cube the query box is scaled from: -0.5..0.5 on every axis, so a world
    // matrix of translate(center) * scale(2*R) spans the sphere exactly.
    static const float s_occqCubeVerts[8 * 3] =
    {
        -0.5f, -0.5f, -0.5f,     0.5f, -0.5f, -0.5f,     0.5f,  0.5f, -0.5f,    -0.5f,  0.5f, -0.5f,
        -0.5f, -0.5f,  0.5f,     0.5f, -0.5f,  0.5f,     0.5f,  0.5f,  0.5f,    -0.5f,  0.5f,  0.5f,
    };
    static const u16 s_occqCubeIdx[36] =
    {
         0, 1, 2,  0, 2, 3,   4, 6, 5,  4, 7, 6,
         0, 4, 5,  0, 5, 1,   1, 5, 6,  1, 6, 2,
         2, 6, 7,  2, 7, 3,   3, 7, 4,  3, 4, 0,
    };
    const u32 kOccqCubeNumVerts = 8;
    const u32 kOccqCubeNumIdx = 36;

    // The cascade accumulation pair. accumulation_sun.vs takes the volume's world
    // position and derives both the clip position (m_texgen is the world matrix; the
    // projection is the one the reference binds, mProject * mView) and the screen
    // texcoord (m_texgen, r4_rendertarget_accum_direct.cpp:485-491
    // u_compute_texgen_screen), which is what accum_sun_near.ps then samples the
    // G-buffer with.
    bool EnsureSunCascadeAccum()
    {
        if (bgfxIsValid(s_accumSunCascadeProgram) && bgfxIsValid(s_sunCuboidVb) &&
            bgfxIsValid(s_sunCuboidIb) && bgfxIsValid(s_sunCuboidLayout) &&
            bgfxIsValid(s_texgen) && bgfxIsValid(s_texgenJ))
            return true;

        s_accumSunCascadeProgram = BuildProgram("accum_sun_vs.sc", "accum_sun_near_ps.sc");
        if (!bgfxIsValid(s_accumSunCascadeProgram))
            return false;

        const bgfx_caps_t* caps = bgfx_get_caps();
        if (!caps)
            return false;
        bgfx_vertex_layout_t layoutDesc;
        bgfx_vertex_layout_begin(&layoutDesc, caps->rendererType);
        bgfx_vertex_layout_add(&layoutDesc, BGFX_ATTRIB_POSITION, 3, BGFX_ATTRIB_TYPE_FLOAT, false, false);
        bgfx_vertex_layout_end(&layoutDesc);
        s_sunCuboidLayout = bgfx_create_vertex_layout(&layoutDesc);
        if (!bgfxIsValid(s_sunCuboidLayout))
            return false;
        s_sunCuboidVb = bgfx_create_vertex_buffer(bgfx_copy(s_sunCuboidVerts, sizeof(s_sunCuboidVerts)),
            &layoutDesc, 0);
        if (!bgfxIsValid(s_sunCuboidVb))
            return false;
        s_sunCuboidIb = bgfx_create_index_buffer(bgfx_copy(s_sunCuboidIdx, sizeof(s_sunCuboidIdx)), 0);
        if (!bgfxIsValid(s_sunCuboidIb))
            return false;

        s_texgen = bgfx_create_uniform("u_texgen", BGFX_UNIFORM_TYPE_MAT4, 1);
        s_texgenJ = bgfx_create_uniform("u_texgen_J", BGFX_UNIFORM_TYPE_MAT4, 1);
        if (!bgfxIsValid(s_texgen) || !bgfxIsValid(s_texgenJ))
            return false;
        LogInfo("[BGFX] Sun cascade accumulation created: program %u, volume %u verts / %u indices",
            s_accumSunCascadeProgram.idx, kSunCuboidNumVerts, kSunCuboidNumIdx);
        return true;
    }

    // u_compute_texgen_screen, r4_rendertarget_accum_direct.cpp:485-491: world -> [0..1]
    // screen texcoord. The jitter copy is the same matrix - accum_sun.vs hands it to
    // v_texcoord1 and nothing in the cascade chain reads it, but the stage declares it.
    static void SunCascadeTexgen(Fmatrix& _out)
    {
        _out.mul(Device.mProject, Device.mView);
        _out.mulA_44(Fmatrix().scale(0.5f, 0.5f, 0.5f));
        _out.mulA_44(Fmatrix().translate(-1.0f, -1.0f, 0.0f));
        _out.mulA_44(Fmatrix().scale(1.0f/float(s_width), 1.0f/float(s_height), 1.0f));
    }

    // The three sun cascades, r2_R_sun.cpp:1313-1319 + :1303-1319's calls into
    // accum_direct_cascade. One draw per cascade, each with its own view (so its own
    // inverse cascade matrix), its own m_shadow and its own map, all additive into the
    // same rt_Accumulator. The coverage split is the volume: the reference also puts a
    // Z test (D3DCMP_GREATEREQUAL, :586-587) and a light-marker stencil (:608) on
    // NEAR / MIDDLE, but those are the D3D-side guards for the same boundary the volume
    // already draws - a pixel outside this cascade's cube is not rasterised at all here.
    bool SunCascadeAccumPass(bool _minmax)
    {
        if (!bgfxIsValid(s_hdrAccumFb) || !EnsureSunCascadeAccum())
            return false;
        if (!s_sunCascadeValid[0] || !s_sunCascadeValid[1] || !s_sunCascadeValid[2])
            return false;

        const bgfx_view_id_t accumViews[3] = { kAccumNearView, kAccumMidView, kAccumFarView };
        const bgfx_texture_handle_t cascadeMaps[3] =
        {
            s_shadowMap, s_sunSmap[1], s_sunSmap[2],
        };

        Fmatrix texgen;
        SunCascadeTexgen(texgen);

        for (u32 i = 0; i < 3; ++i)
        {
            // r4_rendertarget_accum_direct.cpp:516-519 - NEAR and MIDDLE invert their
            // own cascade matrix, FAR the previous cascade's, so the far map is allowed
            // to reach into the middle one's volume instead of leaving a seam.
            const u32 src = (i == kSunSubPhaseFar) ? (i - 1) : i;
            Fmatrix inv_cascade;
            inv_cascade.invert(s_sunCascade[src].xform);
            // The reference's MVP here is mProject * mView * inv(cull_xform)
            // (RCache xform_world/view/project at accum_direct.cpp:1049-1053 and the
            // set_xform pair the caller restores at :1322-1324), which is what the
            // volume vertices are drawn with.
            Fmatrix view;
            view.mul(Device.mView, inv_cascade);

            // rt_Accumulator is cleared ONCE per frame, by the view that owns it
            // (r4_rendertarget_phase_accumulator.cpp:37-38). kAccumView above already
            // cleared it and the dynamic-light draws filled it, so a second clear here
            // would wipe the point and spot sources before the resolve reads them. Every
            // cascade draw is additive into the one target (r2_R_sun.cpp:1313-1319).
            BindLightingView(accumViews[i], s_hdrAccumFb, BGFX_CLEAR_NONE);
            // Overrides the camera transform BindLightingView bound: the volume is drawn
            // through inverse(cull_xform), which is what RCache.set_xform_world held for
            // this accumulation (r4_rendertarget_accum_direct.cpp:515-528).
            bgfx_set_view_transform(accumViews[i], view.m, Device.mProject.m);

            // Addditive, the D3DBLEND_ONE/D3DBLEND_ONE pair of the sun blender
            // (blender_light_direct.cpp:24/:110).
            bgfx_set_state(BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_ONE, BGFX_STATE_BLEND_ONE) |
                BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A, 0);
            bgfx_set_vertex_buffer_with_layout(0, s_sunCuboidVb, 0, kSunCuboidNumVerts, s_sunCuboidLayout);
            bgfx_set_index_buffer(s_sunCuboidIb, 0, kSunCuboidNumIdx);

            // The same bindings the full-screen variant used, with this cascade's map.
            SetEnvironmentUniforms();
            SetShadowUniforms(i);
            BindLightingTextures();
            if (bgfxIsValid(s_smapSampler))
                bgfx_set_texture(5, s_smapSampler, cascadeMaps[i], 0);
            // r4_rendertarget_accum_direct.cpp:323-325 - only SE_SUN_NEAR takes the
            // min/max element.
            if (_minmax && i == kSunSubPhaseNear && bgfxIsValid(s_smapMinmaxSampler))
                bgfx_set_texture(6, s_smapMinmaxSampler, s_smapMinmax, 0);
            bgfx_set_uniform(s_texgen, texgen.m, 1);
            bgfx_set_uniform(s_texgenJ, texgen.m, 1);

            bgfx_submit(accumViews[i],
                (_minmax && i == kSunSubPhaseNear && bgfxIsValid(s_accumSunMinmaxProgram))
                    ? s_accumSunMinmaxProgram : s_accumSunCascadeProgram,
                0, BGFX_DISCARD_ALL);
        }
        return true;
    }

    const float* bgfxOccqCubeVertices(u32& _numVertices)
    {
        _numVertices = kOccqCubeNumVerts;
        return s_occqCubeVerts;
    }

    const u16* bgfxOccqCubeIndices(u32& _numIndices)
    {
        _numIndices = kOccqCubeNumIdx;
        return s_occqCubeIdx;
    }

    bool BuildOccqResources()
    {
        if (s_occqResourcesTried)
            return bgfxIsValid(s_occqProgram) && bgfxIsValid(s_occqVb) &&
                bgfxIsValid(s_occqIb) && bgfxIsValid(s_occqLayout);
        s_occqResourcesTried = true;

        const bgfx_caps_t* caps = bgfx_get_caps();
        if (!caps)
            return false;

        // blender_light_occq.cpp:16 - r_Pass("dumb", "dumb", ...). dumb_vs.sc is the
        // clip-position-only vertex stage and dumb_ps.sc the `return 0` pixel stage; the
        // two are the reference's occlusion pair verbatim.
        s_occqProgram = BuildProgram("dumb_vs.sc", "dumb_ps.sc");
        if (!bgfxIsValid(s_occqProgram))
            return false;

        // dumb_vs.sc:1 declares a_position alone, so the layout is the position and
        // nothing else - the volume carries no normal and no texture.
        bgfx_vertex_layout_t layoutDesc;
        bgfx_vertex_layout_begin(&layoutDesc, caps->rendererType);
        bgfx_vertex_layout_add(&layoutDesc, BGFX_ATTRIB_POSITION, 3, BGFX_ATTRIB_TYPE_FLOAT, false, false);
        bgfx_vertex_layout_end(&layoutDesc);
        s_occqLayout = bgfx_create_vertex_layout(&layoutDesc);
        if (!bgfxIsValid(s_occqLayout))
            return false;

        s_occqVb = bgfx_create_vertex_buffer(bgfx_copy(s_occqCubeVerts, sizeof(s_occqCubeVerts)),
            &layoutDesc, 0);
        if (!bgfxIsValid(s_occqVb))
            return false;
        s_occqIb = bgfx_create_index_buffer(bgfx_copy(s_occqCubeIdx, sizeof(s_occqCubeIdx)), 0);
        if (!bgfxIsValid(s_occqIb))
            return false;

        LogInfo("[BGFX] occlusion query resources created: program %u, cube %u verts / %u indices",
            s_occqProgram.idx, kOccqCubeNumVerts, kOccqCubeNumIdx);
        return true;
    }

    bool bgfxOccqResourcesGet(bgfx_program_handle_t& _prog, bgfx_vertex_buffer_handle_t& _vb,
        bgfx_index_buffer_handle_t& _ib, bgfx_vertex_layout_handle_t& _layout)
    {
        // r4_rendertarget_phase_occq.cpp:11 tests the volume against the 0x01 mask the
        // G-buffer writers stamp (StencilWriteScene). Without that plane every fragment
        // fails ">= 1" and every light would be culled, so the query stays off entirely.
        if (!HasHdrStencil())
            return false;
        if (!BuildOccqResources())
            return false;
        _prog = s_occqProgram;
        _vb = s_occqVb;
        _ib = s_occqIb;
        _layout = s_occqLayout;
        return true;
    }

    // r4_R_render.cpp:408-428 - phase_occq, LP_normal.clear(), LP_normal.vis_prepare() -
    // and r4_R_render.cpp:555 - LP.vis_update(). Both halves of the query land in one
    // place here, for the same reason light_vis.cpp:83 is the only draw between
    // occq_begin and occq_end: bgfx opens the D3D query inside the submit
    // (renderer_d3d11.cpp:7343-7345), so a frame that never submits has no query.
    //
    // It has to run HERE - after the last G-buffer writer, before BindLightingView -
    // because the query counts fragments against the scene depth and the 0x01 coverage
    // stencil, both of which live on s_hdrFb, and BindLightingView takes that target away
    // for rt_Accumulator.
    //
    // The reference walks light_Package's three vectors (Light_Package.cpp vis_prepare /
    // vis_update); this port's merged accumulator walks RImplementation.lstSpatial
    // instead (CollectDynamicLights above), so the same set is walked here. The repeat
    // of vis_prepare / vis_update inside CollectDynamicLights is harmless and is left
    // where it is: light_vis.cpp:37 returns on `frame < vis.frame2test` and :95 on
    // `!vis.pending`, and both were just consumed.
    void OccqPass()
    {
        if (!HasHdrStencil() || !g_pGameLevel || !g_SpatialSpace)
            return;

        // phase_occq.cpp:9-12 - the scene target with the ">= 1" mask on and colour
        // writes off. The target is already bound on kSceneView (BindScene above); what
        // is restated here is the mask, because the wallmark and SSAO passes in between
        // each leave their own stencil behind.
        StencilMaskLit();

        const Fvector bb_size = { 100.f, 100.f, 100.f };    // ps_r__opt_dist
        g_SpatialSpace->q_box(RImplementation.lstSpatial, 0, STYPE_LIGHTSOURCE,
            Device.vCameraPosition, bb_size);
        for (u32 i = 0; i < (u32)RImplementation.lstSpatial.size(); ++i)
        {
            ISpatial* spatial = RImplementation.lstSpatial[i];
            if (!spatial)
                continue;
            light* L = (light*)(spatial->dcast_Light());
            if (!L)
                continue;
            if (L->flags.type != IRender_Light::POINT && L->flags.type != IRender_Light::SPOT)
                continue;
            L->vis_prepare();
            L->vis_update();
        }
        StencilOff();
    }

    // rt_Accumulator, the AXR r2_RT_accum. Two draws, one target, additive -
    // exactly the pair of accumulations the reference makes into it:
    //   accum_sun_near_ps.sc  the sun lobe, blender_light_direct.cpp:24
    //   accum_base_ps.sc      the point / spot volumes, blender_light_point.cpp:28
    //                          and blender_light_spot.cpp:28 - and, per light class
    //                          and element, the six accum_omni_* / accum_spot_*
    //                          programs instead (see SubmitDynamicLights)
    // plus, into a target of its own, the volumetric sun shaft
    // (accum_volumetric_sun_nomsaa, r4_rendertarget_accum_direct.cpp:1074-1216) -
    // see VolumetricSunPass() below.
    // Both are submitted with BLEND ADD - src ONE / dst ONE, which is the
    // D3DBLEND_ONE/D3DBLEND_ONE pair every one of those r_Pass calls declares with
    // blend = o.fp16_blend and dest = D3DBLEND_ONE - and the target is cleared to
    // {0,0,0,0} first, the r4_rendertarget_phase_accumulator.cpp:37-38 clear.
    // SE_MASK_DIRECT - the direct-sun stencil mask, CBlender_accum_direct_mask
    // element 2 (r2_types.h:140, blender_light_mask.cpp:32-43) driving
    // accum_sun_mask_nomsaa. Submitted from AccumPass(), immediately before the
    // sun accumulator draw, which is where r4_rendertarget_accum_direct.cpp:68-123
    // puts it ("Perform masking (only once - on the first/near phase)").
    //
    // What it is: a fullscreen quad that reads the G-buffer normal + hemi
    // (accum_sun_mask.ps:22-25) and discards where `hemi * dot(Ldynamic_dir, N) +
    // EPS` falls under 1/255 - i.e. every surface the direct sun cannot reach at
    // all, faces turned away from it included. Its shader output is dead on
    // arrival: blender_light_mask.cpp:42 turns all four colour writes off, so the
    // L,L,L,L the shader computes never reaches rt_Accumulator. The draw exists
    // for the stencil word and nothing else.
    //
    // Why the plane matters: this port's stencil bit 0 is the lit-coverage marker
    // the whole frame gates on (StencilWriteScene stamps 0x01 per G-buffer writer,
    // StencilMaskLit tests it). The reference stamps that bit per light instead -
    // bit 0 the sun, bit 1 the next light, ... (reset_light_marker starts at 5 and
    // increments by 2, r4_rendertarget_accum_direct.cpp:276) - and the sun mask is
    // the pass that writes bit 0. So this narrows bit 0 from "geometry covered
    // this pixel" to "geometry the sun can actually light here", exactly as
    // :92/:98/:106 set_Stencil's REPLACE does there.
    //
    // Two deliberate spellings, both forced by this port and both documented at the
    // call site in R_Backend.h:
    //   ref / read mask   R4 tests with read mask 0x01 against dwLightMarkerID = 5,
    //                     i.e. (stencil & 1) <= 1, which is true for every value the
    //                     plane can hold here (nothing in this port writes > 1), so
    //                     the test is the full-mask ref 1 of StencilMaskLit. Note
    //                     the write mask is NOT free: bgfx derives StencilWriteMask
    //                     from the same RMASK field (bgfx_p.h:669
    //                     unpackStencilWriteMask), and R_Backend.h feeds both faces
    //                     the same word - so 0xff is what makes this a full-plane
    //                     REPLACE of 1, the outcome :92 produces.
    //   no stencil plane  HasHdrStencil() is the same gate every other stencil
    //                     state in the frame uses. Without one the REPLACE has no
    //                     target and the pass is skipped, leaving the plane exactly
    //                     as the scene writers left it.
    void SunMaskPass()
    {
        if (!bgfxIsValid(s_accumSunMaskProgram) || !bgfxIsValid(s_sunMaskDir) || !HasHdrStencil())
            return;

        // ColorWriteEnable(false x4) plus the D3DBLEND_ZERO / D3DBLEND_ONE pair
        // blender_light_mask.cpp:36 declares: state 0 is no colour write and no
        // blending, which makes the blend pair unobservable and is the one state
        // that cannot write back into the accumulator the clears below just made.
        bgfx_set_state(0, 0);
        // r4_rendertarget_accum_direct.cpp:92, the non-MSAA arm of the mask draw,
        // with the ref/mask reasoning above. The vertex buffer is the
        // AllocResolveTriangle fullscreen triangle and the VS is
        // stub_screen_space_vs.sc: R4 pairs this element with "stub_notransform_t"
        // (blender_light_mask.cpp:36), whose port in this tree
        // (stub_notransform_t_vs.sc) projects raw pixel coordinates through
        // u_screenRes, and every other fullscreen pass here draws in clip space
        // through the screen-space stub instead - same uv, one transform less.
        RCache.set_Stencil(TRUE, D3DCMP_LESSEQUAL, 0x01, 0xff, 0xff,
            D3DSTENCILOP_KEEP, D3DSTENCILOP_KEEP, D3DSTENCILOP_REPLACE);
        bgfx_submit(kAccumView, s_accumSunMaskProgram, 0, BGFX_DISCARD_ALL);
        // Hand the plane back in the state every accumulator draw after this one
        // expects: the same test, the three ops back at KEEP
        // (r4_rendertarget_accum_direct.cpp:657).
        StencilMaskLit();
    }

    bool AccumPass()
    {
        // r4_rendertarget_phase_scene.cpp:79 - m_bHasActiveVolumetric is per frame,
        // so the volumetric latch resets before anything can set it. The reference
        // clears it in phase_scene, which is the whole-frame reset phase; the
        // accumulator pass is this port's first per-frame hook inside the frame.
        VolumetricSunPass();
        if (!bgfxIsValid(s_hdrAccumFb) || !bgfxIsValid(s_accumSunProgram) ||
            !bgfxIsValid(s_accumBaseProgram))
            return false;

        // r4_R_render.cpp:409 - the occlusion-testing phase, before the accumulator is
        // bound. It draws into kSceneView, so it goes first.
        OccqPass();

        // r4_rendertarget_accum_direct.cpp:41-42 swaps the element whenever the
        // min/max reduction is in play, so the reduction runs first and the swap
        // decides which program the sun draw below uses. At the shipped
        // ps_r3_minmax_sm = 0 both halves are off (UseSunMinmax) and the nominminmax
        // element stands unchanged - as it does in the reference.
        const bool sunMinmax = bgfxIsValid(s_accumSunMinmaxProgram) && SunMinmaxPass();

        const float clear[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        BindLightingView(kAccumView, s_hdrAccumFb, BGFX_CLEAR_COLOR);

        bgfx_transient_vertex_buffer_t tvb;
        if (!AllocResolveTriangle(tvb))
            return false;

        // src ONE / dst ONE, i.e. the D3DBLEND_ONE/D3DBLEND_ONE pair every one of
        // those r_Pass calls declares with blend = o.fp16_blend and dest =
        // D3DBLEND_ONE, on RGB and alpha alike (rt_Accumulator is
        // D3DFMT_A16B16G16R16F, r4_rendertarget.cpp:456, so its alpha is a real
        // channel and not a constant). The reference binds HW.pBaseZB to the
        // accumulator as well (phase_accumulator.cpp:10); the per-pixel volume test
        // the accumulators run replaces that depth test, because both reject exactly
        // the pixels no G-buffer writer covered.
        bgfx_set_state(BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_ONE, BGFX_STATE_BLEND_ONE) |
            BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A, 0);
        bgfx_set_transient_vertex_buffer(0, &tvb, 0, 3);

        // The sun. SetEnvironmentUniforms feeds u_sunDir / u_sunColor / u_sunSpec
        // (the three Ldynamic vectors r4_rendertarget_phase_combine.cpp:299-316
        // hands the combine, and the accumulators read from the same cbuffer), and
        // SetShadowUniforms the m_shadow and the map size accum_sun_near.ps:69-72
        // applies to the whole lobe.
SetEnvironmentUniforms();
        SetShadowUniforms();
        BindLightingTextures();
        // SE_MASK_DIRECT, r4_rendertarget_accum_direct.cpp:68-123 - the mask is
        // drawn once per frame, before the near cascade's accumulator, and the
        // plane it writes is what the accumulators below then test. It comes after
        // BindLightingTextures() because accum_sun_mask_nomsaa_ps.sc reads the
        // packed normal + hemi out of stage 2, the same G-buffer tap the accumulators
        // take (BindLightingView's StencilMaskLit is re-armed inside the pass).
        SunMaskPass();
        // Back to the accumulator state the sun draw below needs.
        bgfx_set_state(BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_ONE, BGFX_STATE_BLEND_ONE) |
            BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A, 0);
        if (bgfxIsValid(s_smapSampler))
            bgfx_set_texture(5, s_smapSampler, s_shadowMap, 0);
        // Three draws, one per cascade: r2_R_sun.cpp:1313-1319 calls accum_direct_cascade
        // once for NEAR, once for MIDDLE and once for FAR, each with its own volume, its
        // own map and its own per-cascade bias, all of them additive into the one
        // rt_Accumulator (r4_rendertarget_accum_direct.cpp:313 / :435). o.sunstatic
        // (r4.cpp:279) still removes all three together: with it set,
        // r4_R_render.cpp:303 kills the dynamic sun and combine_1.ps:108-119 adds the
        // static lobe instead - the reference's USE_R2_STATIC_SUN pair, exactly one of
        // which runs, so the draws are skipped rather than zeroed.
        if (!::r2_sun_static)
            SunCascadeAccumPass(sunMinmax);

        // The local sources, i.e. accum_omni_unshadowed.ps / accum_spot_unshadowed.ps
        // over the volumes accum_point / accum_spot would have drawn. Same target,
        // same additive state: the second accumulation lands on top of the sun the
        // way r4_R_lights.cpp:191-271 adds it after accum_direct_blend.
        SetDynamicLightUniforms();
        // The spot atlas (stage 7) is bound per draw by SubmitDynamicLights(), not here:
        // there is one atlas per smap_ID (r2_R_lights.cpp:77-95), so a single binding
        // cannot serve every light of the merged array. The shader reads s_spotSmap only
        // for the lights whose u_lightParams.z is 1, i.e. the ones whose draw binds the
        // atlas they were packed into.
        SubmitDynamicLights();

        // The reflected / indirect element, the last of the writes rt_Accumulator
        // takes (blender_light_reflected.cpp:15). In the reference it is not a pass
        // but render_indirect, called right after each accum_point / accum_spot
        // (r2_R_lights.cpp:194-195, :206-207, :219-220, :252-253, :266-267), i.e.
        // interleaved per light; here it is one batched draw over the photon list
        // CollectIndirectLights() builds, which is the same per-photon term and the
        // same additive target.
        AccumIndirectPass();
        return true;
    }

    // The reflected / indirect element, accum_indirect.ps through
    // CBlender_accum_reflected (blender_light_reflected.cpp:15), the fourth and
    // last of the writes rt_Accumulator takes. Submitted from AccumPass above.
    //
    // The data exists now: light::gi_generate (light_GI.cpp:9) - the only producer
    // of light::indirect - is reached through light::vis_prepare (light_vis.cpp:13,
    // `if (int(indirect_photons)!=ps_r2_GI_photons) gi_generate()`), which
    // light_Package::vis_prepare calls for every light every frame. The guard stays
    // the reference's own: R2FLAG_GI (r2_R_lights.cpp:277) is not in the
    // ps_r2_ls_flags initialiser (bgfxRenderCompat.cpp:69-89, the
    // xrRender_console.cpp:247-265 copy), so in the shipped configuration both the
    // reference and this port collect no photons and the pass contributes nothing -
    // gi_generate itself sets indirect_photons to 0 when the flag is off
    // (light_GI.cpp:14) and clears the vector.
    //
    // So the submit is unconditional and empty-by-default rather than dropped:
    // turning r2_gi on is then all it takes for the reference's own terms to appear.
    // Same G-buffer stages (1 and 2) and additive state as the draw above, same
    // batching reason (accum_indirect_ps.sc's own array cap), see
    // CollectIndirectLights() for the per-photon construction.
    void AccumIndirectPass()
    {
        if (!bgfxIsValid(s_accumIndirectProgram) || !bgfxIsValid(s_indirectCount))
            return;
        u32 count = 0;
        SetIndirectUniforms(count);
        for (u32 base = 0; base < count; base += kMaxIndirectLights)
        {
            const u32 n = (count - base) < kMaxIndirectLights ? (count - base) : kMaxIndirectLights;
            const float count4[4] = { (float)n, 0.f, 0.f, 0.f };
            bgfx_set_uniform(s_indirectCount, count4, 1);
            bgfx_set_uniform(s_indirect, &s_indirectData[base * 12], 3 * kMaxIndirectLights);
            bgfx_submit(kAccumView, s_accumIndirectProgram, 0, BGFX_DISCARD_ALL);
        }
    }

    // The ambient half: hdiffuse, i.e. what hmodel() produces (combine_1.ps:166) and
    // what the SSAO factor scales (combine_1.ps:183). In the reference this is code
    // inside combine_1 rather than a target, so this pass is the port's way of
    // putting a boundary where the reference has a statement: it is a target of its
    // own because the sum at :187 and tonemap() at :213 both come after it, and
    // nothing writes it twice. No blend, the value is stored as computed.
    bool AmbientPass()
    {
        if (!bgfxIsValid(s_hdrAmbientFb) || !bgfxIsValid(s_ambientProgram))
            return false;

        BindLightingView(kAmbientView, s_hdrAmbientFb, BGFX_CLEAR_COLOR);

        bgfx_transient_vertex_buffer_t tvb;
        if (!AllocResolveTriangle(tvb))
            return false;

        bgfx_set_state(BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A, 0);
        bgfx_set_transient_vertex_buffer(0, &tvb, 0, 3);
        // u_hemiColor, u_ambient, u_cubeValid and the env_s0 / env_s1 pair come from
        // the same two calls the fused resolve made: SetEnvironmentUniforms for the
        // colours and BindAmbientCube for the two cubes plus the 0/1 switch that
        // keeps the cube-less constant alive while the level has no env cube.
        SetEnvironmentUniforms();
        BindAmbientCube();
        BindLightingTextures();
        // combine_1.ps:128-159 / :183, the SSAO factor. blender_combine.cpp:42 binds
        // the combine's s_occ to r2_RT_ssao_temp; the port's producer is SSAOPass(),
        // and the fallback is the neutral 1.0 texture.
        const bgfx_texture_handle_t occ = GetSsaoTexture();
        if (bgfxIsValid(occ))
            bgfx_set_texture(6, s_litOccSampler, occ, 0);
        {
            static bool s_occDbg = false;
            if (!s_occDbg)
            {
                s_occDbg = true;
                LogInfo("SSAO: occ=%d ssao=%d fallback=%d ok=%d",
                        occ.idx, s_ssao.idx, s_ssaoFallback.idx, (int)s_ssaoOk);
            }
        }
        // combine_1.ps:168-181 - the SSFX indirect light, which scales the hdiffuse
        // hmodel produced before the occ multiply at :183. blender_combine.cpp:45
        // binds the name to r2_RT_ssfx_temp2 unconditionally, so the reference
        // always has a defined texture here; the port's gate is the same one the
        // producer runs under (r4_rendertarget_phase_combine.cpp:131-135), and the
        // other half falls back to the 1x1 black that clear produces.
        //
        // The setup vector is ps_ssfx_il itself (Blender_Recorder_StandartBinding.
        // cpp:1012 r_Constant("ssfx_il_setup", &ssfx_il)), which is what
        // SsfxIlPass feeds the phase as ao_setup - same four floats, so the scale
        // divisor the producer divided its own target by and the divisor the
        // consumer divides its tc by are the same number.
        const float ilSetup[4] = { ps_ssfx_il.x, ps_ssfx_il.y, ps_ssfx_il.z, ps_ssfx_il.w };
        bgfx_set_uniform(s_ssfxIlSetup, ilSetup, 1);
        // BGFX_INVALID_HANDLE is a braced initializer, so the gate cannot be a
        // conditional expression - it is the two-step the reference's own clear
        // is: run the phase or leave the black it would have cleared to.
        bgfx_texture_handle_t ilBind = GetSsfxIlTexture();
        if (!(ps_ssfx_il.y > 0.0f) || !bgfxIsValid(ilBind))
            ilBind = GetSsfxIlNeutralTexture();
        if (bgfxIsValid(ilBind))
            bgfx_set_texture(5, s_ssfxIlSampler, ilBind, 0);
        bgfx_submit(kAmbientView, s_ambientProgram, 0, BGFX_DISCARD_ALL);
        return true;
    }

    // combine_1.ps's pre-tonemap half (combine_1_nomsaa_ps.sc): the accumulator tap
    // at :91, the static sun at :108-119 and the sum plus the gamma at :187-188. The
    // three inputs are the two targets the passes above wrote and attachment 0,
    // which the sky early-out still needs.
    //
    // ResolvePass() drives all three lighting passes in one call, because the
    // reference has no view ids to separate them on and bgfx sorts the views it is
    // given: order[] in bgfxRenderDeviceRender::Begin runs kAccumView, then
    // kAmbientView, then kResolveView, which is the reference's statement order.
    bool ResolvePass()
    {
        s_resolveOk = false;
        if (!IsReady() || !EnsureResolveProgram() || !bgfxIsValid(s_hdrLitFb))
            return false;

        // Any of the three failing leaves the frame exactly as it was before this
        // split: the post chain falls back to the unlit attachment 0.
        // AmbientPass is NOT called here: hmodel_ps.sc taps ssfx_il, and the reference
        // runs phase_ssfx_il (r4_rendertarget_phase_combine.cpp:131-135) after the
        // accumulator phase and before the combine, so the driver calls
        // AccumPass -> SsfxIlPass -> AmbientPass -> ResolvePass instead.
        if (!AccumPass())
            return false;

        BindLightingView(kResolveView, s_hdrLitFb, BGFX_CLEAR_NONE);

        bgfx_transient_vertex_buffer_t tvb;
        if (!AllocResolveTriangle(tvb))
            return false;

        bgfx_set_state(BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A, 0);
        bgfx_set_transient_vertex_buffer(0, &tvb, 0, 3);
        // The sun colour, the direction and the static-sun switch, the same three
        // the accumulators above read (r4_rendertarget_phase_combine.cpp:299-316 is
        // where the reference builds them for the combine).
        SetEnvironmentUniforms();
        BindLightingTextures();
        // The two targets the passes above produced. combine_1.ps:91 names the
        // first s_accumulator (blender_combine.cpp:34 binds it to r2_RT_accum); the
        // second is the hdiffuse combine_1.ps:166-183 leaves in its local.
        bgfx_set_texture(3, s_accumSampler, s_hdrAccum, 0);
        bgfx_set_texture(4, s_ambientSampler, s_hdrAmbient, 0);
        bgfx_submit(kResolveView, s_resolveProgram, 0, BGFX_DISCARD_ALL);
        s_resolveOk = true;
        // The lit mask is the last stencil state the frame sets: everything after
        // this view (the combine, the post chain, the UI) is a full-screen pass
        // that has to run over the sky pixels the mask just rejected, so the test
        // is switched off here - r4_R_render.cpp:443 and
        // r4_rendertarget_phase_combine.cpp:154 do the same before the combine.
        StencilOff();
        return true;
    }

    // What the post chain samples as "the HDR image". The lit target once the
    // resolve has run this frame, the raw unlit attachment 0 otherwise, so a
    // failed resolve degrades to the pre-stage-2 frame instead of a black one.
    bgfx_texture_handle_t GetLitTexture()
    {
        if (s_resolveOk && bgfxIsValid(s_hdrLit))
            return s_hdrLit;
        if (bgfxIsValid(s_hdrColor))
            return s_hdrColor;
        return BGFX_INVALID_HANDLE;
    }


    void DestroyDistort()
    {
        if (bgfxIsValid(s_distortFallback))
            bgfx_destroy_texture(s_distortFallback);
        s_distortFallback = BGFX_INVALID_HANDLE;
        s_distortOk = false;
    }

    bgfx_frame_buffer_handle_t GetDistortFrameBuffer()
    {
        if (bgfxIsValid(s_hdrDistortFb))
            return s_hdrDistortFb;
        return BGFX_INVALID_HANDLE;
    }

    // The 1x1 neutral 127,127,0,127 the combine falls back to when the distort
    // pass could not run: the reference clears rt_Generic_1 to exactly this
    // value every frame (r4_rendertarget_phase_combine.cpp:419-423), so a frame
    // with no distort geometry reads the clear value there - and the same clear
    // value here. With it bound the combine math (offset 0, distort.z 0) is a
    // no-op by construction.
    bgfx_texture_handle_t GetDistortTexture()
    {
        if (s_distortOk && bgfxIsValid(s_hdrDistort))
            return s_hdrDistort;
        if (!bgfxIsValid(s_distortFallback))
        {
            const uint64_t flags = BGFX_TEXTURE_U_CLAMP | BGFX_TEXTURE_V_CLAMP |
                BGFX_TEXTURE_MIN_POINT | BGFX_TEXTURE_MAG_POINT | BGFX_TEXTURE_MIP_POINT;
            // 127,127,0,127 in RGBA8 bytes: the neutral zero-offset mask.
            const uint8_t neutral[4] = { 127, 127, 0, 127 };
            const bgfx_memory_t* mem = bgfx_copy(neutral, (uint32_t)sizeof(neutral));
            s_distortFallback = bgfx_create_texture_2d(1, 1, false, 1,
                BGFX_TEXTURE_FORMAT_RGBA8, flags, mem, 0);
            if (!bgfxIsValid(s_distortFallback))
            {
                s_distortFallback = BGFX_INVALID_HANDLE;
                return BGFX_INVALID_HANDLE;
            }
        }
        return s_distortFallback;
    }

    bool DistortPass()
    {
        s_distortOk = false;
        if (!IsReady() || !bgfxIsValid(s_hdrDistortFb))
            return false;

        bgfx_set_view_frame_buffer(kDistortView, s_hdrDistortFb);
        bgfx_set_view_rect(kDistortView, 0, 0, s_width, s_height);
        // r4_rendertarget_phase_combine.cpp:419-423, the neutral clear. bgfx
        // clear colour is 0xRRGGBBAA: 127,127,0,127.
        bgfx_set_view_clear(kDistortView, BGFX_CLEAR_COLOR, 0x7F7F007F, 1.0f, 0);
        bgfx_set_view_mode(kDistortView, BGFX_VIEW_MODE_SEQUENTIAL);
        bgfx_set_view_transform(kDistortView, Device.mView.m, Device.mProject.m);
        bgfx_touch(kDistortView);

        s_distortOk = true;
        return true;
    }

    // The swap of r2_RT_luminance_cur / r2_RT_luminance_dest. The reference performs it
    // at the end of phase_combine (r4_rendertarget_phase_combine.cpp:678), which is why
    // the sky and combine_1 both read the previous frame's tm_scale. The
    // bgfx post chain has the same consumers, so the index flips here rather than inside
    // LuminancePass, which would publish the new value to the combine mid-frame.
    void EndFrameLuminance()
    {
        s_lumTonemapIndex = !s_lumTonemapIndex;
    }

    bool LuminancePass()
    {
        if (!IsReady() || !EnsureLuminanceTargets() || !EnsureLuminancePrograms() ||
            !EnsureBloomTargets())
            return false;

        const float deltaTime = Device.fTimeDelta > 0.0f ? Device.fTimeDelta : 0.0f;
        s_luminanceAdapt = 0.9f * s_luminanceAdapt + 0.1f * deltaTime * kTonemapAdaptation;
        const float none[3] = { 1.0f, 0.0f, 1.0f };
        const float full[3] = { kTonemapMiddleGray, 1.0f, kTonemapLowLum };
        const float middleGray[4] =
        {
            none[0] + (full[0] - none[0]) * kTonemapAmount,
            none[1] + (full[1] - none[1]) * kTonemapAmount,
            none[2] + (full[2] - none[2]) * kTonemapAmount,
            s_luminanceAdapt,
        };

        const u32 previous = s_lumTonemapIndex ? 1u : 0u;
        const u32 current = previous ^ 1u;
        // The first pass measures the bright-pass output, 1:1 with
        // blender_luminance.cpp:16-19 (s_image = r2_RT_bloom1): 256x256 in the high
        // domain, which bloom_luminance_1.ps:9 undoes with the def_hdr factor. This is
        // phase_bloom:131, i.e. after the bright pass and before the two gaussian
        // passes that overwrite rt_Bloom_1, so the chain has to run between them.
        // Three elements of CBlender_luminance (blender_luminance.cpp:15-38), each
        // its own reference program, run in the order phase_luminance does it
        // (r4_rendertarget_phase_luminance.cpp:19-143):
        //   0  rt_Bloom_1 256x256 => rt_LUM_64   bloom_luminance_1, "first 8 bilinear
        //      samples (8x4 = 32 pixels)" (:32-60)
        //   1  rt_LUM_64  64x64   => rt_LUM_8    bloom_luminance_2, "step (B)",
        //      4x4 bilinear over 8x8p (:62-91)
        //   2  rt_LUM_8   8x8     => rt_LUM_pool 1x1, "with exp", the only pass that
        //      mixes in the previous frame's result (:93-147)
        if (!SubmitLuminancePass(kLuminance64View, s_lum64Fb, 64, 64, s_lumProgram1,
            s_bloom1, s_lum1[previous], float(kBloomSize), float(kBloomSize), middleGray) ||
            !SubmitLuminancePass(kLuminance8View, s_lum8Fb, 8, 8, s_lumProgram2,
            s_lum64, s_lum1[previous], 64.0f, 64.0f, middleGray) ||
            !SubmitLuminancePass(kLuminance1View, s_lum1Fb[current], 1, 1, s_lumProgram3,
            s_lum8, s_lum1[previous], 8.0f, 8.0f, middleGray))
        {
            static bool s_luminanceLogged = false;
            if (!s_luminanceLogged)
            {
                s_luminanceLogged = true;
                LogError("[BGFX] LuminancePass: submit failed, skipped");
            }
            return false;
        }

        return true;
    }

    // R4 bloom chain, 1:1 with archive_sourse/Layers/xrRenderPC_R4/r4_rendertarget_phase_bloom.cpp:68-340.
    //   pass 0 (view kBloomBuildView) bloom_build  s_hdrHigh -> rt_Bloom_1, 4 taps over the central
    //                                            256x256 crop, avg in rgb and (luma - threshold) in a
    //   pass 1 (view kBloomBlurHView)  bloom_filter rt_Bloom_1 -> rt_Bloom_2, gaussian X
    //   pass 2 (view kBloomBlurVView)  bloom_filter rt_Bloom_2 -> rt_Bloom_1, gaussian Y
    // The bright pass reads the HIGH channel (blender_bloom_build.cpp:15-20,
    // s_image = r2_RT_generic1), which the combine_1 view wrote as its second MRT
    // attachment (common_functions.h:32) - so order[] has to place the whole bloom
    // chain AFTER kCombineView, which is what the reference does too (combine_1 at
    // r4_rendertarget_phase_combine.cpp:316, phase_bloom at :406). That is also why
    // b_params.x stays AXR's ps_r2_ls_bloom_threshold untouched: the value it
    // thresholds is already a high-domain (rgb/9) one.
    // phase_luminance() sits between the build and the filter in the original (:131),
    // and LuminancePass runs there.
    bool BloomPass()
    {
        if (!IsReady() || !EnsureBloomTargets() || !EnsureBloomPrograms())
            return false;
        // No high channel means no bright pass. Reading the un-encoded lit image here
        // would be 9x too bright, which is worse than a frame without bloom.
        const bgfx_texture_handle_t high = s_hdrHigh;
        if (!bgfxIsValid(high))
            return false;

        // phase_bloom:85-99. The quad interpolates a_i .. 1+a_i, so the v_texcoord0 term is
        // exactly the pixel's normalized position inside the 256x256 target and the two
        // half-texel / one-texel offsets below are a_0/a_1/a_2/a_3 moved onto the shader.
        //   half = { .5f/width, .5f/height }
        //   one  = { 1/width, 1/height } * { (width/2)/256, (height/2)/256 } = { 1/512, 1/512 }
        // i.e. one is half a texel of the 256x256 target, which is what makes the 4 taps the
        // 2x2 sub-texel box of the destination pixel (the /2 in avg absorbs the other half).
        const float buildSetup[4] =
        {
            0.5f / float(s_width), 0.5f / float(s_height),
            0.5f / float(kBloomSize), 0.5f / float(kBloomSize),
        };
        // b_params = (s, s, s, f_bloom_factor) with s = ps_r2_ls_bloom_threshold
        // (phase_bloom:119-125). The fourth term is the eased bloom_speed accumulator
        // and it is ANIMATED, 1:1 with phase_bloom:120
        //   f_bloom_factor = .9f*f_bloom_factor + .1f*ps_r2_ls_bloom_speed*Device.fTimeDelta
        // which used to be pinned to 0 here, i.e. a bloom frozen in time instead of the
        // reference's slow breathing. f_bloom_factor lives in CRenderTarget in the
        // reference (r4_rendertarget.h) and starts at 0, which is what s_bloomFactor
        // does; ps_r2_ls_bloom_speed is the console default 100.0f
        // (xrRender_console.cpp:283).
        s_bloomFactor = .9f * s_bloomFactor + .1f * ps_r2_ls_bloom_speed * Device.fTimeDelta;
        const float buildParams[4] = { kBloomThreshold, kBloomThreshold, kBloomThreshold, s_bloomFactor };

        // Gaussian weights, phase_bloom:234-240 (X) and :313-321 (Y). The vertical pass scales
        // the radius by height/width, the horizontal one does not.
        const float kernelH = kBloomKernelG;
        const float kernelV = kBloomKernelG * float(s_height) / float(s_width);
        float w0[4], w1[4];
        CalcGauss_wave(w0, w1, kernelH, kernelH / 3.0f, kBloomKernelScale);
        float v0[4], v1[4];
        CalcGauss_wave(v0, v1, kernelV, kernelV / 3.0f, kBloomKernelScale);

        // The filter setup mirrors the v_filter vertex layout: the taps sit at
        // a_0 +/- (2k-1+0.5) texels (phase_bloom:172-179 / :252-259), and a_0 is the
        // half-texel shifted interpolated uv.
        const float filterStep = 1.0f / float(kBloomSize);
        const float filterSetupH[4] = { filterStep, 1.0f, 0.0f, 0.0f };
        const float filterSetupV[4] = { filterStep, 0.0f, 1.0f, 0.0f };

        // bgfx_set_uniform must precede the bgfx_submit inside SubmitBloomPass: the submit
        // snapshots the currently bound uniform values, not the ones set afterwards.
        bgfx_set_uniform(s_bloomSetup, buildSetup, 1);
        bgfx_set_uniform(s_bloomParams, buildParams, 1);
        // blender_bloom_build.cpp:16 - r_Pass(..., FALSE, FALSE, FALSE, FALSE, SRCALPHA,
        // INVSRCALPHA): the 4th bool is bABlend and it is FALSE, so Blender_Recorder.cpp:236-239
        // forces ALPHABLENDENABLE=FALSE, SRCBLEND=ONE, DESTBLEND=ZERO. The trailing SRCALPHA /
        // INVSRCALPHA arguments are dead and the pass OVERWRITES rt_Bloom_1. No BLEND_ALPHA here.
        if (!SubmitBloomPass(kBloomBuildView, s_bloom1Fb, s_bloomBuildProgram, s_bloomImage, high,
            BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A))
            return false;

        // phase_bloom:133-134 - `if (RImplementation.o.ssfx_bloom) return;`, the
        // Anomaly bloom short-circuit that skips both filter paths. o.ssfx_bloom is
        // FALSE in the reference default (r4.cpp), so the chain continues and the two
        // branches below are reached.
        if (ps_r2_ls_flags.test(R2FLAG_FASTBLOOM))
        {
            // FAST FILTER, phase_bloom:139-162. Element 3 reads rt_Bloom_1 and writes
            // rt_Bloom_2 (:155-157), element 4 reads rt_Bloom_2 and writes rt_Bloom_1
            // (:160-162) - the same two targets the SLOW gaussians use, in the same
            // direction, so the consumer (combine_bloom, blender_combine.cpp:66
            // s_bloom = r2_RT_bloom1) cannot tell which of the two ran.
            //   dd  = (1/_w, 1/_h) * ps_r2_ls_bloom_kernel_b     (:141-142)
            //   p0  = ( .5/_w, .5/_h), p1 = ( (_w+.5)/_w, (_h+.5)/_h )  (:143-144)
            // with _w/_h = BLOOM_size_X/Y = kBloomSize. Both land in the shader as
            // u_texel and u_kernelB (ps_r2_ls_bloom_kernel_b, xrRender_console.cpp:282
            // default 0.7f); the reference's four corner texcoord pairs are rebuilt
            // there from the same two values, which is what bloom_filter_f_ps.sc
            // documents.
            if (!EnsureBloomFastPrograms())
                return false;
            const float texel[4] = { 1.0f / float(kBloomSize), 1.0f / float(kBloomSize), 0.0f, 0.0f };
            const float kernelB[4] = { ps_r2_ls_bloom_kernel_b, 0.0f, 0.0f, 0.0f };
            bgfx_set_uniform(s_bloomFastTexel, texel, 1);
            bgfx_set_uniform(s_bloomFastKernelB, kernelB, 1);
            if (!SubmitBloomPass(kBloomBlurHView, s_bloom2Fb, s_bloomFastProgram, s_bloomSource, s_bloom1,
                BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A))
                return false;
            if (!SubmitBloomPass(kBloomBlurVView, s_bloom1Fb, s_bloomFastProgram, s_bloomSource, s_bloom2,
                BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A))
                return false;
            return true;
        }

        bgfx_set_uniform(s_filterSetup, filterSetupH, 1);
        bgfx_set_uniform(s_bloomWeight0, w0, 1);
        bgfx_set_uniform(s_bloomWeight1, w1, 1);
        if (!SubmitBloomPass(kBloomBlurHView, s_bloom2Fb, s_bloomFilterProgram, s_bloomSource, s_bloom1,
            BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A))
            return false;

        bgfx_set_uniform(s_filterSetup, filterSetupV, 1);
        bgfx_set_uniform(s_bloomWeight0, v0, 1);
        bgfx_set_uniform(s_bloomWeight1, v1, 1);
        if (!SubmitBloomPass(kBloomBlurVView, s_bloom1Fb, s_bloomFilterProgram, s_bloomSource, s_bloom2,
            BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A))
            return false;
        return true;
    }

    // R4 screen-space sunshafts, 1:1 with archive_sourse/Layers/xrRenderPC_R4/
    // r4_rendertarget_phase_ss_sunshafts.cpp:3-160, driven by blender_ss_sunshafts.cpp.
    //   mask   (E[0]) s_position -> rt_sunshafts_0, no c_sunshafts bind (:32-52)
    //   blur 1 (E[1]) rt_sunshafts_0 -> rt_sunshafts_1, c_sunshafts.z = 1.0 (:54-77)
    //   blur 2 (E[2]) rt_sunshafts_1 -> rt_sunshafts_0, c_sunshafts.z = 0.7 (:79-102)
    //   blur 3 (E[3]) rt_sunshafts_0 -> rt_sunshafts_1, c_sunshafts.z = 0.3 (:104-127)
    //   final  (E[4]) s_position + rt_sunshafts_1 + s_image -> rt_Generic, z = 0.0,
    //                  then copied into rt_Generic_0 (:131-159)
    // c_sunshafts = (intensity * 4, length, size, radius) with intensity from the
    // environment descriptor and length / radius from ps_r2_ss_sunshafts_length /
    // ps_r2_ss_sunshafts_radius (:27-30). The final output here is s_sunshaftsOut,
    // the port's stand-in for rt_Generic copied into rt_Generic_0, i.e. the target
    // the SMAA edge pass reads instead of the plain combine output.
    bool SunshaftsPass()
    {
        s_sunshaftsRan = false;
        if (!IsReady())
            return false;
        // Gate 1:1 with r4_rendertarget_phase_combine.cpp:448-452:
        //   if (!_menu_pp) { if (ps_r_sun_shafts > 0 && !m_bCubemapScreenshotInProcess
        //       && (mode == SCREEN_SPACE || mode == COMBINE_SUNSHAFTS)) phase_sunshafts(); }
        // _menu_pp is g_pGamePersistent->OnRenderPPUI_query() (:54). The cubemap
        // conjunct is trivially true: ScreenshotImpl is a no-op in this port
        // (bgfxRenderInterface.h), so a cubemap screenshot can never be in process.
        const bool menuPP = g_pGamePersistent ? g_pGamePersistent->OnRenderPPUI_query() : false;
        if (menuPP)
            return false;
        if (ps_r_sun_shafts == 0)
            return false;
        if (ps_sunshafts_mode != R2SS_SCREEN_SPACE && ps_sunshafts_mode != R2SS_COMBINE_SUNSHAFTS)
            return false;
        const uint16_t width = (uint16_t)Device.dwWidth;
        const uint16_t height = (uint16_t)Device.dwHeight;
        if (width == 0 || height == 0)
            return false;
        if (!EnsureSunshaftsTargets(width, height) || !EnsureSunshaftsPrograms() || !EnsureSunshaftsJitter())
            return false;
        const bgfx_texture_handle_t position = GetPositionTexture();
        if (!bgfxIsValid(position) || !bgfxIsValid(s_smaaInput))
            return false;
        CEnvDescriptorMixer* env = g_pGamePersistent
            ? g_pGamePersistent->Environment().CurrentEnv
            : nullptr;
        if (!env)
            return false;

        const float paramsX = env->m_fSunShaftsIntensity * 4.0f;        const float paramsY = ps_r2_ss_sunshafts_length;
        const float paramsW = ps_r2_ss_sunshafts_radius;
        const float texel[4] =
        {
            1.0f / float(width), 1.0f / float(height), float(width), float(height),
        };
        const float screenRes[4] =
        {
            float(width), float(height), 1.0f / float(width), 1.0f / float(height),
        };
        // ogse_c_screen, binder_screen_params: (fFOV, fASPECT, tan(fov/2), far * 0.75).
        const float fov = float(Device.fFOV);
        const float screenParams[4] =
        {
            fov, float(Device.fASPECT), tanf(fov * (3.14159265f / 180.0f) * 0.5f),
            env->far_plane * 0.75f,
        };
        const float sunDirW[4] = { env->sun_dir.x, env->sun_dir.y, env->sun_dir.z, 0.0f };
        Fvector vd;
        Device.mView.transform_dir(vd, env->sun_dir);
        vd.normalize_safe();
        const float sunDirE[4] = { vd.x, vd.y, vd.z, 0.0f };
        const float sunColor[4] = { env->sun_color.x, env->sun_color.y, env->sun_color.z, 0.0f };
        const float eyeDir[4] =
        {
            Device.vCameraDirection.x, Device.vCameraDirection.y, Device.vCameraDirection.z, 0.0f,
        };
        // The sun screen position both shaders need: sun_pos_world out of the sun
        // direction (FARPLANE 180.0, ogse_functions.h:7) plus the eye, projected by
        // Device.mFullTransform - the same m_VP the HLSL mul(m_VP, sun_pos_world)
        // multiplies - then proj_to_screen divided by w (common_functions.h:184).
        // Fmatrix::transform(Fvector4, Fvector4) is that row-major multiply without
        // the perspective divide, so the CPU result matches the shader one exactly.
        float sunPosScreen[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
        {
            const Fvector& sd = env->sun_dir;
            const float denom = 1.0f - sd.y * sd.y;
            const float sunDist = denom > 1e-6f ? 180.0f / sqrtf(denom) : 180.0f;
            Fvector4 sunWorld;
            sunWorld.set(sunDist * sd.x + Device.vCameraPosition.x,
                sunDist * sd.y + Device.vCameraPosition.y,
                sunDist * sd.z + Device.vCameraPosition.z, 1.0f);
            Fvector4 projected;
            Device.mFullTransform.transform(projected, sunWorld);
            if (fabsf(projected.w) > 1e-6f)
            {
                sunPosScreen[0] = (projected.x + projected.w) * 0.5f / projected.w;
                sunPosScreen[1] = (projected.w - projected.y) * 0.5f / projected.w;
                sunPosScreen[2] = projected.z / projected.w;
                sunPosScreen[3] = 1.0f;
            }
        }
        // timers.x, binder_times: RDEVICE.fTimeGlobal.
        const float time[4] = { Device.fTimeGlobal, 0.0f, 0.0f, 0.0f };
        // SUN_SHAFTS_QUALITY, r4.cpp:1352-1359: the ps_r_sun_shafts value, defined
        // only under advancedpp - the same gate the pass itself runs under.
        const float quality[4] = { float(ps_r_sun_shafts), 0.0f, 0.0f, 0.0f };

        const uint64_t pointFlags =
            BGFX_SAMPLER_MIN_POINT | BGFX_SAMPLER_MAG_POINT | BGFX_SAMPLER_MIP_POINT;
        const uint64_t writeState = BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A;

        // Shared inputs, bound once: bgfx_submit snapshots them per submit, and no
        // submit below rebinds another texture to the same stage with other flags.
        bgfx_set_uniform(s_sunshaftsTexel, texel, 1);
        bgfx_set_uniform(s_sunshaftsSunDirW, sunDirW, 1);
        bgfx_set_uniform(s_sunshaftsEyeDir, eyeDir, 1);
        bgfx_set_uniform(s_sunshaftsSunPos, sunPosScreen, 1);
        bgfx_set_uniform(s_sunshaftsSunDirE, sunDirE, 1);
        bgfx_set_uniform(s_sunshaftsSunColor, sunColor, 1);
        bgfx_set_uniform(s_sunshaftsScreenRes, screenRes, 1);
        bgfx_set_uniform(s_sunshaftsScreenParams, screenParams, 1);
        bgfx_set_uniform(s_sunshaftsTime, time, 1);
        bgfx_set_uniform(s_sunshaftsQuality, quality, 1);

        // Mask generation (:32-52): s_position sampled with smp_nofilter, no
        // c_sunshafts bind in the reference either.
        bgfx_set_texture(0, s_sunshaftsPosition, position, pointFlags);
        if (!SubmitSunshafts(kSunshaftsView, s_sunshafts0Fb, s_sunshaftsMaskProgram, width, height, writeState))
            return false;

        // The three blur passes (:54-127): the ping-pong pair with c_sunshafts.z =
        // 1.0 / 0.7 / 0.3, s_sun_shafts sampled with smp_rtlinear.
        const float sizes[3] = { 1.0f, 0.7f, 0.3f };
        bgfx_frame_buffer_handle_t blurDst[3] = { s_sunshafts1Fb, s_sunshafts0Fb, s_sunshafts1Fb };
        bgfx_texture_handle_t blurSrc[3] = { s_sunshafts0, s_sunshafts1, s_sunshafts0 };
        // Blurs 1 and 3 share a target, so they share a view; blur 2 needs its
        // own. bgfx keeps one framebuffer per view (bgfx_p.h:3038), so a single
        // view for all three would send every one of them to the last target.
        const bgfx_view_id_t blurView[3] = { kSunshaftsBlurAView, kSunshaftsBlurBView, kSunshaftsBlurAView };
        for (u32 i = 0; i < 3; ++i)
        {
            const float params[4] = { paramsX, paramsY, sizes[i], paramsW };
            bgfx_set_uniform(s_sunshaftsParams, params, 1);
            bgfx_set_texture(0, s_sunshaftsShafts, blurSrc[i], 0);
            if (!SubmitSunshafts(blurView[i], blurDst[i], s_sunshaftsBlurProgram, width, height, writeState))
                return false;
        }

        // Blend pass (:131-155): s_position (nofilter) + s_sun_shafts (rtlinear) +
        // s_image (rtlinear, the combine output) + jitter(C), c_sunshafts.z = 0.0.
        // The reference writes rt_Generic and copies it over rt_Generic_0 (:159);
        // here the final target IS the published output, no copy is needed.
        const float finalParams[4] = { paramsX, paramsY, 0.0f, paramsW };
        bgfx_set_uniform(s_sunshaftsParams, finalParams, 1);
        bgfx_set_texture(0, s_sunshaftsPosition, position, pointFlags);
        bgfx_set_texture(1, s_sunshaftsShafts, s_sunshafts1, 0);
        bgfx_set_texture(2, s_sunshaftsImage, s_smaaInput, 0);
        bgfx_set_texture(3, s_sunshaftsJitterU0, s_sunshaftsJitterTex0, pointFlags);
        bgfx_set_texture(4, s_sunshaftsJitterU1, s_sunshaftsJitterTex1, pointFlags);
        bgfx_set_texture(5, s_sunshaftsNoiseU, s_sunshaftsNoiseTex, 0);
        if (!SubmitSunshafts(kSunshaftsFinalView, s_sunshaftsOutFb, s_sunshaftsFinalProgram, width, height, writeState))
            return false;

        s_sunshaftsRan = true;
        return true;
    }

    bgfx_texture_handle_t GetSunshaftsOutput()
    {
        if (s_sunshaftsRan && bgfxIsValid(s_sunshaftsOut))
            return s_sunshaftsOut;
        return s_smaaInput;
    }

    // =========================================================================
    // Volumetric sun shafts
    // =========================================================================
    // Reference: archive_sourse/Layers/xrRenderPC_R4/
    //   r4_rendertarget.cpp:664-692               the three program names + the
    //                                              advancedpp / dx10_minmax_sm /
    //                                              dx10_msaa gates
    //   r4_rendertarget_phase_accumulator.cpp:63-88 phase_vol_accumulator, the
    //                                              rt_Generic_2 bind and the one-shot
    //                                              clear (m_bHasActiveVolumetric)
    //   r4_rendertarget_phase_scene.cpp:79        the per-frame reset of that flag
    //   r4_rendertarget_accum_direct.cpp:1074-1216 accum_direct_volumetric, the pass
    //   r4_rendertarget.cpp:673-674               its only call site (SE_SUN_FAR)
    //   r4_rendertarget.cpp:1354-1367             need_to_render_sunshafts
    //   r4_rendertarget.cpp:1369-1393             use_minmax_sm_this_frame
    //   r4_rendertarget_phase_combine.cpp:392-393 the call
    //   r4_rendertarget_phase_combine.cpp:806-842 phase_combine_volumetric, the pass
    //
    // shaders_r4/r3/accum_volumetric_sun.ps is the whole accumulator (the reference
    // names the _nomsaa / _minmax / _msaaN wrappers, which are one-line #define
    // shims over it) and combine_volumetric.ps is the consumer.
    //
    // NOT carried over, and the reason the accumulator is the only draw: R4 also has
    // an accum_volumetric pair for the SPOT volumes (r4_rendertarget_accum_spot.cpp:
    // 262-280, blender_light_spot.cpp:285, "accum_volumetric" / "accum_volumetric_msaa"
    // over lights\\lights_spot01). Those two .ps files are NOT in the port's shader
    // set and not in shaders_r4 either - only accum_volumetric.vs is, orphaned - so
    // there is nothing to bind and the spot half of the feature is absent here exactly
    // as it is in the reference tree. s_volumetric / s_volumetric_msaa in the port's
    // light.cpp:87-100 name that pair; they are the AXR-inherited spelling of the
    // same dead feature and are left alone rather than half-wired.

    void DestroyVolumetric()
    {
        if (bgfxIsValid(s_volumetricFb))
            bgfx_destroy_frame_buffer(s_volumetricFb);
        s_volumetricFb = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_volumetric))
            bgfx_destroy_texture(s_volumetric);
        s_volumetric = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_volumetricSunProgram))
            bgfx_destroy_program(s_volumetricSunProgram);
        s_volumetricSunProgram = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_volumetricSunMinmaxProgram))
            bgfx_destroy_program(s_volumetricSunMinmaxProgram);
        s_volumetricSunMinmaxProgram = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_combineVolumetricProgram))
            bgfx_destroy_program(s_combineVolumetricProgram);
        s_combineVolumetricProgram = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_volSmapSampler))
            bgfx_destroy_uniform(s_volSmapSampler);
        s_volSmapSampler = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_volPositionSampler))
            bgfx_destroy_uniform(s_volPositionSampler);
        s_volPositionSampler = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_volJitterSampler))
            bgfx_destroy_uniform(s_volJitterSampler);
        s_volJitterSampler = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_volShaftsIntensity))
            bgfx_destroy_uniform(s_volShaftsIntensity);
        s_volShaftsIntensity = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_volRaySamples))
            bgfx_destroy_uniform(s_volRaySamples);
        s_volRaySamples = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_volScreenRes))
            bgfx_destroy_uniform(s_volScreenRes);
        s_volScreenRes = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_volSsfxVolumetric))
            bgfx_destroy_uniform(s_volSsfxVolumetric);
        s_volSsfxVolumetric = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_vollightSampler))
            bgfx_destroy_uniform(s_vollightSampler);
        s_vollightSampler = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_volNoiseSampler))
            bgfx_destroy_uniform(s_volNoiseSampler);
        s_volNoiseSampler = BGFX_INVALID_HANDLE;
        s_volumetricWidth = 0;
        s_volumetricHeight = 0;
        s_volumetricActive = false;
    }

    // rt_Generic_2. r4_rendertarget.cpp creates rt_Generic_0..4 as a pool of
    // same-format full-res targets and rt_Generic_2 is one of them, so RGBA16F with no
    // depth attachment when o.ssfx_volumetric is set - which it is here, the test at
    // r4.cpp:412 being FS.exist on ssfx_volumetric_blur.ps and the port shipping
    // ssfx_volumetric_blur_ps.sc. That is exactly the
    // `o.ssfx_volumetric ? NULL : HW.pBaseZB` of phase_accumulator.cpp:69-71: no depth,
    // and phase_vol_accumulator's own RCache.set_Stencil(FALSE) (:85) means no stencil
    // mask either - the shaft is written over the whole target and the shader's own
    // per-pixel depth term (accum_volumetric_sun.ps:65/:73) does the culling.
    bool EnsureVolumetricTargets(uint16_t _width, uint16_t _height)
    {
        if (bgfxIsValid(s_volumetricFb) && s_volumetricWidth == _width &&
            s_volumetricHeight == _height)
            return true;
        DestroyVolumetric();
        if (_width == 0 || _height == 0)
            return false;
        const uint64_t flags = BGFX_TEXTURE_RT | BGFX_TEXTURE_U_CLAMP | BGFX_TEXTURE_V_CLAMP;
        s_volumetric = bgfx_create_texture_2d(_width, _height, false, 1,
            BGFX_TEXTURE_FORMAT_RGBA16F, flags, nullptr, 0);
        if (!bgfxIsValid(s_volumetric))
        {
            LogError("[BGFX] Volumetric target texture create failed (%ux%u)", _width, _height);
            DestroyVolumetric();
            return false;
        }
        bgfx_texture_handle_t attachment[1] = { s_volumetric };
        s_volumetricFb = bgfx_create_frame_buffer_from_handles(1, attachment, false);
        if (!bgfxIsValid(s_volumetricFb))
        {
            LogError("[BGFX] Volumetric framebuffer create failed (%ux%u)", _width, _height);
            DestroyVolumetric();
            return false;
        }
        s_volumetricWidth = _width;
        s_volumetricHeight = _height;
        return true;
    }

    // The three reference programs. Same fullscreen VS as the accumulators - the
    // reference's own ("accum_sun", "accum_volumetric_sun_nomsaa"), i.e. accum_sun.vs,
    // whose port twin is combine_1_vs.sc; the quad it rasterises is g_combine
    // (r4_rendertarget_accum_direct.cpp:1146-1148, the commented-out
    // set_Geometry(g_combine_2UV) - the geometry is already the combine quad there,
    // so the fullscreen triangle is 1:1).
    bool EnsureVolumetricPrograms()
    {
        if (bgfxIsValid(s_volumetricSunProgram) && bgfxIsValid(s_volSmapSampler) &&
            bgfxIsValid(s_volPositionSampler) && bgfxIsValid(s_volJitterSampler) &&
            bgfxIsValid(s_volShaftsIntensity) && bgfxIsValid(s_volRaySamples) &&
            bgfxIsValid(s_volScreenRes) && bgfxIsValid(s_volSsfxVolumetric))
            return true;
        // r4_rendertarget.cpp:666, "accum_volumetric_sun_nomsaa" - the build without
        // MSAA_OPTIMIZATION, which is the only configuration this port draws.
        s_volumetricSunProgram = BuildProgram("combine_1_vs.sc", "accum_volumetric_sun_nomsaa_ps.sc");
        // r4_rendertarget.cpp:669, "accum_volumetric_sun_nomsaa_minmax" - the element
        // accum_direct.cpp:1102-1103 substitutes when use_minmax_sm_this_frame() holds.
        // Built under the same UseSunMinmax() the sun accumulator's minmax element uses
        // (:2755), i.e. off at the shipped ps_r3_minmax_sm = 0.
        if (UseSunMinmax())
            s_volumetricSunMinmaxProgram = BuildProgram("combine_1_vs.sc", "accum_volumetric_sun_minmax_ps.sc");
        // r4_rendertarget.cpp:894, "combine_volumetric" - phase_combine_volumetric's
        // element (:836). Same VS: the pass draws g_combine (phase_combine.cpp:838).
        s_combineVolumetricProgram = BuildProgram("combine_1_vs.sc", "combine_volumetric_ps.sc");
        // The samplers and uniforms the two .sc files declare, by the stage each
        // declares it at. u_shadowMat / u_shadowParams / u_sunDir / u_sunColor /
        // u_fogParams already exist and are fed by SetShadowUniforms() /
        // SetEnvironmentUniforms(); only what is unique to these two passes is created
        // here.
        s_volSmapSampler = bgfx_create_uniform("s_smap", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_volPositionSampler = bgfx_create_uniform("s_position", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_volJitterSampler = bgfx_create_uniform("jitter0", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_volShaftsIntensity = bgfx_create_uniform("u_sunShaftsIntensity", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_volRaySamples = bgfx_create_uniform("u_raySamples", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_volScreenRes = bgfx_create_uniform("u_screenRes", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_volSsfxVolumetric = bgfx_create_uniform("u_ssfxVolumetric", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_vollightSampler = bgfx_create_uniform("s_vollight", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_volNoiseSampler = bgfx_create_uniform("s_noise", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        if (!bgfxIsValid(s_volumetricSunProgram) || !bgfxIsValid(s_volSmapSampler) ||
            !bgfxIsValid(s_volPositionSampler) || !bgfxIsValid(s_volJitterSampler) ||
            !bgfxIsValid(s_volShaftsIntensity) || !bgfxIsValid(s_volRaySamples) ||
            !bgfxIsValid(s_volScreenRes) || !bgfxIsValid(s_volSsfxVolumetric) ||
            !bgfxIsValid(s_vollightSampler) || !bgfxIsValid(s_volNoiseSampler))
        {
            LogError("[BGFX] Volumetric program/uniform build failed: sun=%u minmax=%u combine=%u",
                s_volumetricSunProgram.idx, s_volumetricSunMinmaxProgram.idx,
                s_combineVolumetricProgram.idx);
            DestroyVolumetric();
            return false;
        }
        LogInfo("[BGFX] Volumetric programs created: sun=%u minmax=%u combine=%u",
            s_volumetricSunProgram.idx, s_volumetricSunMinmaxProgram.idx,
            s_combineVolumetricProgram.idx);
        return true;
    }

    // need_to_render_sunshafts() - r4_rendertarget.cpp:1354-1367. advancedpp is a
    // constant here (see the note in port/bgfxHDR.h), so what is left is
    // ps_r_sun_shafts > 0 and envdesc.m_fSunShaftsIntensity >= 0.0001.
    bool NeedToRenderSunshafts()
    {
        if (ps_r_sun_shafts == 0)
            return false;
        CEnvDescriptorMixer* env = g_pGamePersistent
            ? g_pGamePersistent->Environment().CurrentEnv
            : nullptr;
        if (!env)
            return false;
        return env->m_fSunShaftsIntensity >= 0.0001f;
    }

    // CRenderTarget::accum_direct_volumetric (r4_rendertarget_accum_direct.cpp:
    // 1074-1216) and the phase_vol_accumulator bind it opens with
    // (r4_rendertarget_phase_accumulator.cpp:63-88). Called from AccumPass(), right
    // after the sun accumulator draw - the reference's position is inside
    // accum_direct, between the SE_SUN_FAR accumulator and render_lights.
    void VolumetricSunPass()
    {
        // The flag is the reference's per-frame latch: phase_scene.cpp:79 clears it at
        // the top of every frame, phase_vol_accumulator sets it on the first
        // volumetric draw of the frame and the combine reads it at :392. Resetting it
        // here rather than in phase_scene is the same statement at the only point
        // this port has a per-frame hook - the accumulator pass - and the two are in
        // the same frame by construction.
        s_volumetricActive = false;
        // need_to_render_sunshafts() - :1078, the caller's own conjunct at :673 and
        // this one are the same test.
        if (!NeedToRenderSunshafts())
            return;
        // :1081, the mode. This is what separates the volumetric shafts from the
        // screen-space ones SunshaftsPass runs on (mode SCREEN_SPACE /
        // COMBINE_SUNSHAFTS, phase_combine.cpp:450).
        if (ps_sunshafts_mode != R2SS_VOLUMETRIC && ps_sunshafts_mode != R2SS_COMBINE_SUNSHAFTS)
            return;
        // R4 draws once, for SE_SUN_FAR (:673-674), so there is one submit here - and
        // the ZFunc switch at :1198-1203 resolves to D3DCMP_ALWAYS on that arm, i.e.
        // no depth test, which is the state SubmitVolumetric sets. The D3DCMP_GREATER
        // near arm is unreachable from the only call site.
        if (!IsReady() || !EnsureVolumetricTargets(s_width, s_height) ||
            !EnsureVolumetricPrograms() || !bgfxIsValid(s_shadowMap) ||
            !EnsureSunshaftsJitter() || !EnsureSsaoJitter())
            return;
        const bgfx_texture_handle_t position = GetPositionTexture();
        if (!bgfxIsValid(position))
            return;

        // phase_vol_accumulator: the first draw of the frame clears rt_Generic_2 to
        // {0,0,0,0} (:74-75) and sets m_bHasActiveVolumetric (:67); later draws in
        // the same frame bind it without clearing (:79-83), because the shaft
        // accumulates additively across the cascades. One submit per frame here, so
        // the clear is unconditional - it IS the first draw.
        const bool first = !s_volumetricActive;
        s_volumetricActive = true;

        bgfx_set_view_frame_buffer(kVolumetricAccumView, s_volumetricFb);
        bgfx_set_view_rect(kVolumetricAccumView, 0, 0, s_width, s_height);
        bgfx_set_view_clear(kVolumetricAccumView,
            first ? BGFX_CLEAR_COLOR : BGFX_CLEAR_NONE, 0, 1.0f, 0);
        bgfx_set_view_mode(kVolumetricAccumView, BGFX_VIEW_MODE_SEQUENTIAL);
        // The fullscreen quad, so the camera transform does not move it; see
        // CombinePass1 for why the transform is still bound.
        bgfx_set_view_transform(kVolumetricAccumView, Device.mView.m, Device.mProject.m);
        bgfx_touch(kVolumetricAccumView);

        bgfx_transient_vertex_buffer_t tvb;
        if (!AllocResolveTriangle(tvb))
            return;

        // Additive, src ONE / dst ONE: the D3DBLEND_ONE/D3DBLEND_ONE pair of
        // CBlender_accum_direct_volumetric_sun_msaa::Compile (blender_light_direct.cpp:
        // 359), the blender bound to the "accum_volumetric_sun_*" names. No depth test
        // and no depth write - phase_vol_accumulator binds no Z surface when
        // o.ssfx_volumetric is set (:69/:71) and D3DCMP_ALWAYS is chosen at :1203.
        bgfx_set_state(BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_ONE, BGFX_STATE_BLEND_ONE) |
            BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A, 0);
        bgfx_set_transient_vertex_buffer(0, &tvb, 0, 3);

        // m_shadow, SMAP_size, Ldynamic_dir, Ldynamic_color and fog_params - the same
        // five the sun accumulator above already binds for accum_sun_near, off the same
        // two setters (accum_direct.cpp:1154-1155 and :1177 here).
        SetShadowUniforms(kSunSubPhaseFar);
        SetEnvironmentUniforms();

        // sun_shafts_intensity (accum_volumetric_sun.ps:72, max_density). R4 binds it
        // through the constant setup registered at r4.cpp:433; the value is
        // envdesc.m_fSunShaftsIntensity, the same number need_to_render_sunshafts()
        // just tested.
        CEnvDescriptorMixer* env = g_pGamePersistent->Environment().CurrentEnv;
        const float intensity[4] = { env->m_fSunShaftsIntensity, 0.f, 0.f, 0.f };
        bgfx_set_uniform(s_volShaftsIntensity, intensity, 1);
        // RAY_SAMPLES, the loop count of accum_volumetric_sun.ps:95 and the divisor of
        // :62/:73. The reference bakes it in from SUN_SHAFTS_QUALITY =
        // ps_r_sun_shafts (r4.cpp:1352-1359) through the #define ladder at
        // accum_volumetric_sun.ps:12-21: 1 -> 15, 2 -> 25, 3 -> 30. Those three
        // numbers, not a fitted one - and note the shader early-returns zero when the
        // value is 0, i.e. when SUN_SHAFTS_QUALITY is undefined, which is why the
        // ps_r_sun_shafts > 0 conjunct of the gate is load-bearing and not just a
        // switch.
        u32 raySamples = 25;
        if (ps_r_sun_shafts == 1)
            raySamples = 15;
        else if (ps_r_sun_shafts >= 3)
            raySamples = 30;
        const float ray[4] = { float(raySamples), 0.f, 0.f, 0.f };
        bgfx_set_uniform(s_volRaySamples, ray, 1);
        // screen_res, accum_volumetric_sun.ps:61 - the jitter lookup divides the
        // texcoord by JITTER_TEXTURE_SIZE (64, :10) and scales by screen_res.x / ResScale.
        const float screenRes[4] =
        {
            float(s_width), float(s_height), 1.f / float(s_width), 1.f / float(s_height),
        };
        bgfx_set_uniform(s_volScreenRes, screenRes, 1);
        // ssfx_volumetric (accum_volumetric_sun.ps:34, :52-55). ResScale = .w divides
        // both the screen position and the jitter lookup; at the reference default
        // (xrRender_console.cpp:1404, (0, 0, 1.0, 1.0)) it is 1, i.e. no downscale -
        // which is also what R4 does at accum_direct.cpp:1092-1093, where .w == 1
        // leaves the viewport at full resolution.
        const Fvector4& ssfxVol = ps_ssfx_volumetric;
        const float ssfx[4] = { ssfxVol.x, ssfxVol.y, ssfxVol.z, ssfxVol.w };
        bgfx_set_uniform(s_volSsfxVolumetric, ssfx, 1);

        // s_smap = r2_RT_smap_depth, the sun map kShadowView filled (stage 0, the
        // shadow() comparison sampler of accum_volumetric_sun.ps:29/:101 reduced to a
        // step() against the sampled depth). s_position = r2_RT_P (stage 1) and
        // jitter0 (stage 2), both point-sampled exactly as the reference's
        // smp_nofilter / smp_jitter.
        const uint64_t pointFlags =
            BGFX_SAMPLER_MIN_POINT | BGFX_SAMPLER_MAG_POINT | BGFX_SAMPLER_MIP_POINT;
        // accum_direct_volumetric is called under sub_phase == SE_SUN_FAR only
        // (r4_rendertarget_accum_direct.cpp:673), so the shaft reads the FAR cascade's map.
        bgfx_set_texture(0, s_volSmapSampler, bgfxIsValid(s_sunSmap[kSunSubPhaseFar])
                ? s_sunSmap[kSunSubPhaseFar] : s_shadowMap, pointFlags);
        bgfx_set_texture(1, s_volPositionSampler, position, pointFlags);
        bgfx_set_texture(2, s_volJitterSampler, s_ssaoJitter, pointFlags);

        // accum_direct.cpp:1102-1103 - the min/max element when the reduction ran.
        // The reduction is the same one the sun accumulator's min/max element keys on
        // (SunMinmaxPass, :110-111 of UseSunMinmax's own contract), so both agree.
        const bool minmax = bgfxIsValid(s_volumetricSunMinmaxProgram) && UseSunMinmax();
        bgfx_submit(kVolumetricAccumView,
            minmax ? s_volumetricSunMinmaxProgram : s_volumetricSunProgram,
            0, BGFX_DISCARD_ALL);
    }

    bool SubmitVolumetricCombine()
    {
        bgfx_set_view_frame_buffer(kReservedVolumetricView, s_hdrGeneric0Fb);
        bgfx_set_view_rect(kReservedVolumetricView, 0, 0, s_width, s_height);
        // r4_rendertarget_phase_combine.cpp:816-819 - the low/high pair with
        // HW.pBaseZB, i.e. the same two attachments combine_1 wrote at :143-145. The
        // port's pair carries no depth, and the pass tests none: R4's own u_setrt
        // there binds the depth but phase_combine_volumetric never sets a Z func, and
        // the D3DCOLORWRITEENABLE_RGB mask at :821/:841 (RGB only, alpha preserved) is
        // the only state the reference changes - both channels are written whole by
        // gl_FragData, so WRITE_RGB|WRITE_A is the same pixels.
        bgfx_set_view_clear(kReservedVolumetricView, BGFX_CLEAR_NONE, 0, 1.0f, 0);
        bgfx_set_view_mode(kReservedVolumetricView, BGFX_VIEW_MODE_SEQUENTIAL);
        bgfx_set_view_transform(kReservedVolumetricView, Device.mView.m, Device.mProject.m);
        bgfx_touch(kReservedVolumetricView);

        bgfx_transient_vertex_buffer_t tvb;
        if (!AllocResolveTriangle(tvb))
            return false;
        // No blend: R4's element has no blend arguments (the r_Pass at
        // phase_combine.cpp:836 goes through the default, blend FALSE) - the pass
        // OVERWRITES rt_Generic_0 / rt_Generic_1 rather than adding to them.
        bgfx_set_state(BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A, 0);
        bgfx_set_transient_vertex_buffer(0, &tvb, 0, 3);

        // s_vollight = rt_Generic_2 (stage 0), s_tonemap = r2_RT_luminance_cur
        // (stage 1), s_position = r2_RT_P (stage 2), s_noise (stage 3).
        // u_ssfxVolumetric.w divides the lookup (:87), u_screenRes fixes the noise
        // aspect (:92-93), and u_ppImg / u_ppCg are the CDL the shader's own
        // color_grading reads (combine_volumetric.ps:24-25, 43-44).
        bgfx_set_texture(0, s_vollightSampler, s_volumetric, 0);
        const bgfx_texture_handle_t tonemap = GetTonemapTexture();
        if (bgfxIsValid(tonemap))
            bgfx_set_texture(1, s_tonemapSampler, tonemap, 0);
        const bgfx_texture_handle_t position = GetPositionTexture();
        if (bgfxIsValid(position))
            bgfx_set_texture(2, s_positionSampler, position, 0);
        // The dither the combine subtracts. The reference's own is fx\\fx_noise
        // (combine_volumetric.ps:8 in this port's transcription); the port's noise
        // sheets are the ones generate_jitter produces for the sunshafts
        // (r4_rendertarget.cpp:270-291), which is the same texture family the
        // reference samples here.
        if (bgfxIsValid(s_sunshaftsNoiseTex))
            bgfx_set_texture(3, s_volNoiseSampler, s_sunshaftsNoiseTex, 0);
        const float screenRes[4] =
        {
            float(s_width), float(s_height), 1.f / float(s_width), 1.f / float(s_height),
        };
        bgfx_set_uniform(s_volScreenRes, screenRes, 1);
        const Fvector4& ssfxVol = ps_ssfx_volumetric;
        const float ssfx[4] = { ssfxVol.x, ssfxVol.y, ssfxVol.z, ssfxVol.w };
        bgfx_set_uniform(s_volSsfxVolumetric, ssfx, 1);
        bgfx_submit(kReservedVolumetricView, s_combineVolumetricProgram, 0, BGFX_DISCARD_ALL);
        return true;
    }

    // CRenderTarget::phase_combine_volumetric (r4_rendertarget_phase_combine.cpp:
    // 806-842), reached from :392-393. The whole gate is m_bHasActiveVolumetric, which
    // VolumetricSunPass() above sets - so the two are on and off together, as in the
    // reference.
    bool VolumetricCombinePass()
    {
        if (!s_volumetricActive)
            return false;
        if (!IsReady() || !bgfxIsValid(s_volumetric) || !bgfxIsValid(s_volumetricFb) ||
            !bgfxIsValid(s_hdrGeneric0Fb) || !EnsureCombineProgram() ||
            !EnsureVolumetricPrograms())
            return false;
        if (!bgfxIsValid(s_combineVolumetricProgram))
            return false;
        // u_ppImg / u_ppCg, the CDL combine_volumetric.ps:43-44 reads. The combine
        // program created them (EnsureCombineProgram) with the reference's own
        // defaults, xrRender_console.cpp:411-414, which is where the same values come
        // from for combine_2_naa_ps.sc - nothing frame-specific feeds them.
        static const float ppImg[4] = { 1.0f, 1.0f, 1.0f, 0.0f };
        static const float ppCg[4] = { 1.0f, 1.0f, 1.0f, 0.0f };
        bgfx_set_uniform(s_ppImg, ppImg, 1);
        bgfx_set_uniform(s_ppCg, ppCg, 1);
        return SubmitVolumetricCombine();
    }

    void DestroyRainDrops()
    {
        if (bgfxIsValid(s_rainDropsFb))
            bgfx_destroy_frame_buffer(s_rainDropsFb);
        s_rainDropsFb = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_rainDrops))
            bgfx_destroy_texture(s_rainDrops);
        s_rainDrops = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_rainDropsProgram))
            bgfx_destroy_program(s_rainDropsProgram);
        s_rainDropsProgram = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_rainImage))
            bgfx_destroy_uniform(s_rainImage);
        s_rainImage = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_rainParams))
            bgfx_destroy_uniform(s_rainParams);
        s_rainParams = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_rainTime))
            bgfx_destroy_uniform(s_rainTime);
        s_rainTime = BGFX_INVALID_HANDLE;
        s_rainDropsWidth = 0;
        s_rainDropsHeight = 0;
        s_rainDropsRan = false;
    }

    bool EnsureRainDropsTargets(uint16_t _width, uint16_t _height)
    {
        if (bgfxIsValid(s_rainDropsFb) && s_rainDropsWidth == _width && s_rainDropsHeight == _height)
            return true;
        DestroyRainDrops();
        if (_width == 0 || _height == 0)
            return false;
        const uint64_t flags = BGFX_TEXTURE_RT | BGFX_TEXTURE_U_CLAMP | BGFX_TEXTURE_V_CLAMP;
        s_rainDrops = bgfx_create_texture_2d(_width, _height, false, 1, BGFX_TEXTURE_FORMAT_RGBA8, flags, nullptr, 0);
        if (!bgfxIsValid(s_rainDrops))
        {
            LogError("[BGFX] Rain drops target texture create failed (%ux%u)", _width, _height);
            DestroyRainDrops();
            return false;
        }
        bgfx_texture_handle_t a[] = { s_rainDrops };
        s_rainDropsFb = bgfx_create_frame_buffer_from_handles(1, a, true);
        if (!bgfxIsValid(s_rainDropsFb))
        {
            LogError("[BGFX] Rain drops framebuffer create failed (%ux%u)", _width, _height);
            DestroyRainDrops();
            return false;
        }
        s_rainDropsWidth = _width;
        s_rainDropsHeight = _height;
        return true;
    }

    bool EnsureRainDropsProgram()
    {
        if (bgfxIsValid(s_rainDropsProgram) && bgfxIsValid(s_rainImage) &&
            bgfxIsValid(s_rainParams) && bgfxIsValid(s_rainTime))
            return true;
        std::vector<uint8_t> vsBlob;
        std::vector<uint8_t> psBlob;
        if (!bgfxShaderCompileFile("stub_screen_space_vs.sc", 'v', vsBlob) ||
            !bgfxShaderCompileFile("ogsr_rain_drops_ps.sc", 'f', psBlob) ||
            vsBlob.empty() || psBlob.empty())
        {
            LogError("[BGFX] Rain drops program build failed");
            return false;
        }
        bgfx_shader_handle_t vsh = bgfx_create_shader(bgfx_copy(vsBlob.data(), (uint32_t)vsBlob.size()));
        bgfx_shader_handle_t fsh = bgfx_create_shader(bgfx_copy(psBlob.data(), (uint32_t)psBlob.size()));
        if (!bgfxIsValid(vsh) || !bgfxIsValid(fsh))
        {
            if (bgfxIsValid(vsh))
                bgfx_destroy_shader(vsh);
            if (bgfxIsValid(fsh))
                bgfx_destroy_shader(fsh);
            LogError("[BGFX] Rain drops shader create failed");
            return false;
        }
        s_rainDropsProgram = bgfx_create_program(vsh, fsh, true);
        if (!bgfxIsValid(s_rainDropsProgram))
        {
            bgfx_destroy_shader(vsh);
            bgfx_destroy_shader(fsh);
            LogError("[BGFX] Rain drops program create failed");
            return false;
        }
        s_rainImage = bgfx_create_uniform("s_image", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_rainParams = bgfx_create_uniform("u_rainParams", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_rainTime = bgfx_create_uniform("u_time", BGFX_UNIFORM_TYPE_VEC4, 1);
        if (!bgfxIsValid(s_rainImage) || !bgfxIsValid(s_rainParams) || !bgfxIsValid(s_rainTime))
        {
            LogError("[BGFX] Rain drops uniforms create failed");
            DestroyRainDrops();
            return false;
        }
        LogInfo("[BGFX] Rain drops program created: %u", s_rainDropsProgram.idx);
        return true;
    }

    // CRenderTarget::PhaseRainDrops (xrRender/rendertarget_raindrops.cpp:3-141),
    // CPU half: the shelter raycast and the ~20 s eased rain_drops_factor.
    // Device.m_SecondViewport.IsSVPActive() has no port counterpart - there is
    // no second viewport - so the scope gate is skipped. The fullscreen v_aa
    // quad (:94-130) is the shared combine-layout triangle; only uv0 (tc0)
    // matters, the ogsr_rain_drops.ps main reads _in.tc0 alone (:172).
    bool RainDropsPass(uint16_t _width, uint16_t _height)
    {
        s_rainDropsRan = false;
        if (!IsReady() || _width == 0 || _height == 0)
            return false;
        // r4_rendertarget_phase_combine.cpp:548-549
        //   if (ps_r2_postscreen_flags.test(R2FLAG_RAIN_DROPS) && !bWinterMode)
        //       PhaseRainDrops();
        // The winter half of the gate was missing: the effect is the rain-on-glass
        // pass, so in winter mode (the snow weather) it has no business running.
        if (!ps_r2_postscreen_flags.test(R2FLAG_RAIN_DROPS) || bWinterMode)
            return false;

        static float rain_drops_factor = 0.f;
        static u32 steps_finished = 0;
        static bool saved_rain_drops_control = false;
        bool current_rain_drops_control =
            g_pGamePersistent->GetHudGlassEnabled() && !g_pGamePersistent->GetClearMaskProcess();
        if (saved_rain_drops_control != current_rain_drops_control)
        {
            saved_rain_drops_control = current_rain_drops_control;
            rain_drops_factor = 0.f;
            steps_finished = 0;
        }
        if (!current_rain_drops_control)
            return false;

        auto update_rain_drops_factor = [](bool act_on_rain)
        {
            float rain_factor = g_pGamePersistent->pEnvironment->CurrentEnv->rain_density;
            if (!fis_zero(rain_factor))
            {
                constexpr u32 change_step = 200;
                constexpr u32 steps_count = 100;
                constexpr float step_rain_factor_change = 1.f / float(steps_count);
                static bool saved_rain_flag = act_on_rain;
                if (saved_rain_flag != act_on_rain)
                {
                    saved_rain_flag = act_on_rain;
                    steps_finished = 0;
                }
                if (steps_finished < (steps_count + 1))
                {
                    static u32 last_update = Device.dwTimeGlobal;
                    if (Device.dwTimeGlobal > (last_update + change_step))
                    {
                        last_update = Device.dwTimeGlobal;
                        steps_finished++;
                        if (act_on_rain)
                            rain_drops_factor += step_rain_factor_change;
                        else
                            rain_drops_factor -= step_rain_factor_change;
                    }
                }
                else if (act_on_rain)
                {
                    rain_drops_factor = std::max(rain_drops_factor, rain_factor);
                }
                rain_drops_factor = std::clamp(rain_drops_factor, 0.f, rain_factor);
            }
            else
            {
                steps_finished = 0;
                rain_drops_factor = 0.f;
            }
        };

        static bool actor_in_hideout = true;
        static u32 last_ray_pick_time = Device.dwTimeGlobal;
        if (Device.dwTimeGlobal > (last_ray_pick_time + 1000))
        {
            last_ray_pick_time = Device.dwTimeGlobal;
            collide::rq_result RQ;
            actor_in_hideout = !!g_pGameLevel->ObjectSpace.RayPick(
                Device.vCameraPosition, Fvector().set(0, 1, 0), 50.f,
                collide::rqtBoth, RQ, g_pGameLevel->CurrentViewEntity());
        }
        update_rain_drops_factor(!actor_in_hideout);
        if (fis_zero(rain_drops_factor))
            return false;

        if (!EnsureRainDropsTargets(_width, _height) || !EnsureRainDropsProgram())
            return false;
        if (!bgfxIsValid(s_smaaInput))
            return false;

        bgfx_set_view_frame_buffer(kRainDropsView, s_rainDropsFb);
        bgfx_set_view_rect(kRainDropsView, 0, 0, _width, _height);
        bgfx_set_view_clear(kRainDropsView, BGFX_CLEAR_NONE, 0, 1.0f, 0);
        bgfx_set_view_mode(kRainDropsView, BGFX_VIEW_MODE_SEQUENTIAL);
        bgfx_touch(kRainDropsView);

        bgfx_transient_vertex_buffer_t tvb;
        bgfx_alloc_transient_vertex_buffer(&tvb, 3, &s_combineLayout);
        if (!tvb.data)
            return false;
        static const float verts[3][5] =
        {
            { -1.0f, -1.0f, 0.0f, 0.0f, 1.0f },
            { 3.0f, -1.0f, 0.0f, 2.0f, 1.0f },
            { -1.0f, 3.0f, 0.0f, 0.0f, -1.0f },
        };
        std::memcpy(tvb.data, verts, sizeof(verts));

        // smp_nofilter in the reference (ogsr_rain_drops.ps:188): point sampling.
        const uint64_t pointFlags =
            BGFX_SAMPLER_MIN_POINT | BGFX_SAMPLER_MAG_POINT | BGFX_SAMPLER_MIP_POINT;
        const float params[4] = { rain_drops_factor, ps_r2_rain_drops_intensity, ps_r2_rain_drops_speed, 0.0f };
        const float time[4] = { Device.fTimeGlobal, 0.0f, 0.0f, 0.0f };
        bgfx_set_state(BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A, 0);
        bgfx_set_transient_vertex_buffer(0, &tvb, 0, 3);
        bgfx_set_texture(0, s_rainImage, s_smaaInput, pointFlags);
        bgfx_set_uniform(s_rainParams, params, 1);
        bgfx_set_uniform(s_rainTime, time, 1);
        bgfx_submit(kRainDropsView, s_rainDropsProgram, 0, BGFX_DISCARD_ALL);
        s_rainDropsRan = true;
        return true;
    }

    bgfx_texture_handle_t GetPostCombineSource()
    {
        // The DOF sits inside the R4FLAG_SSS_ADDON block at
        // r4_rendertarget_phase_combine.cpp:508-509, i.e. after FXAA (:454-460) and
        // before the rain drops (:548-549), and it rewrites rt_Generic_0, so its
        // output is what everything downstream of it in the chain reads.
        if (s_dofRan && bgfxIsValid(s_dofTex))
            return s_dofTex;
        // FXAA rewrites rt_Generic_0 in the reference (the CopyResource at
        // r4_rendertarget_phase_FXAA.cpp:28), so its output is the head of the chain
        // for everything that follows - the rain drops first, as in :454-460 vs :548.
        if (s_fxaaRan && bgfxIsValid(s_fxaaTex))
            return s_fxaaTex;
        if (s_rainDropsRan && bgfxIsValid(s_rainDrops))
            return s_rainDrops;
        return GetSunshaftsOutput();
    }

    // ---- Flagged post block (AXR r4_rendertarget_phase_combine.cpp:478-541) ----
    //
    // The reference runs, in this exact order and all on rt_Generic_0:
    //   :479-483  PhaseVignette             R_FLAG_VIGNETTE
    //   :486-487  phase_film_grain           R_FLAG_FILM_GRAIN
    //   :489-510  the R4FLAG_SSS_ADDON block: phase_blur :493, phase_ssfx_bloom
    //             :496-502, phase_lut :505-506, phase_dof :508-509
    //   :527-528  phase_chrom_aberration     R_FLAG_CHROMATIC_ABERRATION
    //   :537-538  phase_nightvision          ps_r__ShaderNVG == 1
    //
    // What this port implements is the vignette, the film grain, the LUT and the
    // chromatic aberration - each on its own view, in that order, ping-ponging
    // through two targets. The two R4FLAG_SSS_ADDON entries the port does not
    // have (phase_blur's blur pyramid and phase_ssfx_bloom) are skipped without
    // disturbing the order of the ones it does: the LUT reads the same image the
    // film grain wrote in the reference too, because phase_blur/phase_ssfx_bloom
    // in the reference write their own rt_blur_* / rt_ssfx_bloom* targets and
    // leave rt_Generic_0 untouched (rendertarget_phase_blur.cpp:18-120,
    // r4_rendertarget_phase_sunshafts-style blur targets) - only their E[2]/E[3]
    // blend back later. So dropping them does not move a single read.
    //
    // The chromatic aberration is nested in the reference inside the HUD block
    // (:519-529, after R_FLAG_HUD_DYN_EFFECTS and the actor-alive check); that
    // gate is on by default (xrRender_console.cpp:364-366) and the port carries no
    // actor-alive state, so only the R_FLAG_CHROMATIC_ABERRATION gate is honoured.

    void DestroyFlaggedPost()
    {
        for (int i = 0; i < 2; i++)
        {
            if (bgfxIsValid(s_flaggedFb[i]))
                bgfx_destroy_frame_buffer(s_flaggedFb[i]);
            s_flaggedFb[i] = BGFX_INVALID_HANDLE;
            if (bgfxIsValid(s_flaggedDst[i]))
                bgfx_destroy_texture(s_flaggedDst[i]);
            s_flaggedDst[i] = BGFX_INVALID_HANDLE;
        }
        s_flaggedSrc = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_lutAtlasTex))
            bgfx_destroy_texture(s_lutAtlasTex);
        s_lutAtlasTex = BGFX_INVALID_HANDLE;
        s_flaggedWidth = 0;
        s_flaggedHeight = 0;
        s_flaggedRan = false;
    }

    void DestroyFlaggedPostPrograms()
    {
        if (bgfxIsValid(s_vignetteProgram))
            bgfx_destroy_program(s_vignetteProgram);
        if (bgfxIsValid(s_filmGrainProgram))
            bgfx_destroy_program(s_filmGrainProgram);
        if (bgfxIsValid(s_lutProgram))
            bgfx_destroy_program(s_lutProgram);
        if (bgfxIsValid(s_chromaticProgram))
            bgfx_destroy_program(s_chromaticProgram);
        s_vignetteProgram = BGFX_INVALID_HANDLE;
        s_filmGrainProgram = BGFX_INVALID_HANDLE;
        s_lutProgram = BGFX_INVALID_HANDLE;
        s_chromaticProgram = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_flaggedImage))
            bgfx_destroy_uniform(s_flaggedImage);
        if (bgfxIsValid(s_lutAtlas))
            bgfx_destroy_uniform(s_lutAtlas);
        if (bgfxIsValid(s_ssfxLut))
            bgfx_destroy_uniform(s_ssfxLut);
        if (bgfxIsValid(s_chromaticParams))
            bgfx_destroy_uniform(s_chromaticParams);
        if (bgfxIsValid(s_tnmpOnOff))
            bgfx_destroy_uniform(s_tnmpOnOff);
        s_flaggedImage = BGFX_INVALID_HANDLE;
        s_lutAtlas = BGFX_INVALID_HANDLE;
        s_ssfxLut = BGFX_INVALID_HANDLE;
        s_chromaticParams = BGFX_INVALID_HANDLE;
        s_tnmpOnOff = BGFX_INVALID_HANDLE;
        s_flaggedProgramsReady = false;
    }

    bool EnsureFlaggedPostTargets(uint16_t _width, uint16_t _height)
    {
        if (bgfxIsValid(s_flaggedFb[0]) && s_flaggedWidth == _width && s_flaggedHeight == _height)
            return true;
        DestroyFlaggedPost();
        if (_width == 0 || _height == 0)
            return false;
        const uint64_t flags = BGFX_TEXTURE_RT | BGFX_TEXTURE_U_CLAMP | BGFX_TEXTURE_V_CLAMP;
        for (int i = 0; i < 2; i++)
        {
            s_flaggedDst[i] = bgfx_create_texture_2d(_width, _height, false, 1,
                BGFX_TEXTURE_FORMAT_RGBA8, flags, nullptr, 0);
            if (!bgfxIsValid(s_flaggedDst[i]))
            {
                LogError("[BGFX] Flagged post target %d create failed (%ux%u)", i, _width, _height);
                DestroyFlaggedPost();
                return false;
            }
            bgfx_texture_handle_t a[] = { s_flaggedDst[i] };
            s_flaggedFb[i] = bgfx_create_frame_buffer_from_handles(1, a, true);
            if (!bgfxIsValid(s_flaggedFb[i]))
            {
                LogError("[BGFX] Flagged post framebuffer %d create failed", i);
                DestroyFlaggedPost();
                return false;
            }
        }
        s_flaggedWidth = _width;
        s_flaggedHeight = _height;
        return true;
    }

    bool EnsureFlaggedPostPrograms()
    {
        if (s_flaggedProgramsReady)
            return true;
        struct Spec
        {
            const char* _file;
            bgfx_shader_handle_t* _out;
        };
        // stub_screen_space is the vertex pass every one of these blenders uses
        // (blender_vignette.cpp:15, blender_film_grain.cpp:16, blender_lut.cpp:15,
        // blender_chromatic_aberration.cpp:16), and the reference fills g_combine
        // for all of them, so one VS blob serves the four programs.
        std::vector<uint8_t> vsBlob;
        if (!bgfxShaderCompileFile("stub_screen_space_vs.sc", 'v', vsBlob) || vsBlob.empty())
        {
            LogError("[BGFX] Flagged post VS build failed");
            return false;
        }
        const Spec specs[] =
        {
            { "vignette_ps.sc", &s_vignetteProgram },
            { "film_grain_ps.sc", &s_filmGrainProgram },
            { "pp_lut_ps.sc", &s_lutProgram },
            { "chromatic_aberration_ps.sc", &s_chromaticProgram },
        };
        for (const Spec& spec : specs)
        {
            std::vector<uint8_t> psBlob;
            if (!bgfxShaderCompileFile(spec._file, 'f', psBlob) || psBlob.empty())
            {
                LogError("[BGFX] Flagged post PS build failed: %s", spec._file);
                DestroyFlaggedPostPrograms();
                return false;
            }
            bgfx_shader_handle_t vsh = bgfx_create_shader(bgfx_copy(vsBlob.data(), (uint32_t)vsBlob.size()));
            bgfx_shader_handle_t fsh = bgfx_create_shader(bgfx_copy(psBlob.data(), (uint32_t)psBlob.size()));
            if (!bgfxIsValid(vsh) || !bgfxIsValid(fsh))
            {
                if (bgfxIsValid(vsh))
                    bgfx_destroy_shader(vsh);
                if (bgfxIsValid(fsh))
                    bgfx_destroy_shader(fsh);
                LogError("[BGFX] Flagged post shader create failed: %s", spec._file);
                DestroyFlaggedPostPrograms();
                return false;
            }
            *spec._out = bgfx_create_program(vsh, fsh, true);
            if (!bgfxIsValid(*spec._out))
            {
                bgfx_destroy_shader(vsh);
                bgfx_destroy_shader(fsh);
                LogError("[BGFX] Flagged post program create failed: %s", spec._file);
                DestroyFlaggedPostPrograms();
                return false;
            }
        }
        s_flaggedImage = bgfx_create_uniform("s_image", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_lutAtlas = bgfx_create_uniform("s_lut_atlas", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_ssfxLut = bgfx_create_uniform("ssfx_lut", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_chromaticParams = bgfx_create_uniform("u_chromaticParams", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_tnmpOnOff = bgfx_create_uniform("tnmp_onoff", BGFX_UNIFORM_TYPE_VEC4, 1);
        if (!bgfxIsValid(s_flaggedImage) || !bgfxIsValid(s_lutAtlas) ||
            !bgfxIsValid(s_ssfxLut) || !bgfxIsValid(s_chromaticParams) || !bgfxIsValid(s_tnmpOnOff))
        {
            LogError("[BGFX] Flagged post uniforms create failed");
            DestroyFlaggedPostPrograms();
            return false;
        }
        s_flaggedProgramsReady = true;
        LogInfo("[BGFX] Flagged post programs created: vignette=%u film_grain=%u lut=%u chromatic=%u",
            s_vignetteProgram.idx, s_filmGrainProgram.idx, s_lutProgram.idx, s_chromaticProgram.idx);
        return true;
    }

    // ps_r4_shaders_flags (xrRender_console.cpp:406) is declared in xrRender, which
    // this layer does not link, so the port mirrors the reference default:
    // R4FLAG_ES_ADDON only (xrRender_console.cpp:406) - R4FLAG_SS_LUT (1<<9) and
    // R4FLAG_SSS_ADDON (1<<0) are OFF, exactly as in the reference build. The
    // console commands that set them (xrRender_console.cpp:1365, :1374) live in the
    // same unlinked module, so there is no way to turn them on at runtime here -
    // the gate below therefore never fires, which matches the reference defaults
    // and keeps the LUT out of the frame until a console path exists.
    const u32 kPortR4ShaderFlags = 0; // R4FLAG_ES_ADDON; see above

    bool FlaggedPostPass(uint16_t _width, uint16_t _height)
    {
        s_flaggedRan = false;
        if (!IsReady() || _width == 0 || _height == 0)
            return false;

        // The four gates, verbatim from r4_rendertarget_phase_combine.cpp.
        const bool bVignette = ps_r2_postscreen_flags.test(R_FLAG_VIGNETTE);
        const bool bFilmGrain = ps_r2_postscreen_flags.test(R_FLAG_FILM_GRAIN);
        const bool bSssAddon = (kPortR4ShaderFlags & R4FLAG_SSS_ADDON) != 0;
        const bool bLut = bSssAddon && (kPortR4ShaderFlags & R4FLAG_SS_LUT) != 0;
        const bool bChromatic = ps_r2_postscreen_flags.test(R_FLAG_CHROMATIC_ABERRATION);
        if (!bVignette && !bFilmGrain && !bLut && !bChromatic)
            return false;

        if (!EnsureFlaggedPostTargets(_width, _height) || !EnsureFlaggedPostPrograms())
            return false;

        bgfx_texture_handle_t src = GetPostCombineSource();
        if (!bgfxIsValid(src))
            return false;

        // The g_combine fullscreen triangle, i.e. the same three vertices
        // CombinePass1 uses (r4_rendertarget_phase_combine.cpp:284-287 gives the
        // four-corner form; the port's shared combine layout emits the equivalent
        // covering triangle).
        struct Vertex
        {
            float x, y, z, u, v;
        };
        const Vertex vertices[3] =
        {
            { -1.0f, -1.0f, 0.0f, 0.0f, 1.0f },
            {  3.0f, -1.0f, 0.0f, 2.0f, 1.0f },
            { -1.0f,  3.0f, 0.0f, 0.0f, -1.0f },
        };

        int slot = 0;
        // setup_view / submit are the per-pass bodies below. Every one of them:
        // r_Pass(..., false, FALSE, FALSE) i.e. no z, no stencil, no colour write
        // suppression (blender_vignette.cpp:15 etc.), CULL_NONE
        // (RenderTargetPhaseVignette.cpp:30) and CULL_NONE again in every sibling
        // phase - so BGFX_STATE_WRITE_RGB | WRITE_A with no blend and no depth,
        // the same state SMAAPass submits with.
        auto run_pass = [&](bgfx_view_id_t _view, bgfx_shader_handle_t _program) -> bool
        {
            bgfx_set_view_frame_buffer(_view, s_flaggedFb[slot]);
            bgfx_set_view_rect(_view, 0, 0, _width, _height);
            bgfx_set_view_clear(_view, BGFX_CLEAR_NONE, 0, 1.0f, 0);
            bgfx_set_view_mode(_view, BGFX_VIEW_MODE_SEQUENTIAL);
            bgfx_set_view_transform(_view, s_identity, s_identity);
            bgfx_touch(_view);

            bgfx_transient_vertex_buffer_t tvb;
            bgfx_alloc_transient_vertex_buffer(&tvb, 3, &s_combineLayout);
            if (!tvb.data)
                return false;
            std::memcpy(tvb.data, vertices, sizeof(vertices));

            bgfx_set_state(BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A, 0);
            bgfx_set_transient_vertex_buffer(0, &tvb, 0, 3);
            // s_image = rt_Generic_0 (blender_vignette.cpp:15) - the running head of
            // the chain.
            bgfx_set_texture(0, s_flaggedImage, src, 0);
            bgfx_submit(_view, _program, 0, BGFX_DISCARD_ALL);

            src = s_flaggedDst[slot];
            slot ^= 1;
            return true;
        };

        // :479-483. Radial darkening, no uniforms.
        if (bVignette && !run_pass(kVignetteView, s_vignetteProgram))
            return false;
        // :486-487. timers.x (film_grain.ps:12) - STATIC_FILM_GRAIN is not defined
        // in the AXR build, so the animated branch is the only one.
        if (bFilmGrain)
        {
            const float time[4] = { Device.fTimeGlobal, 0.0f, 0.0f, 0.0f };
            bgfx_set_uniform(s_ppTime, time, 1);
            if (!run_pass(kFilmGrainView, s_filmGrainProgram))
                return false;
        }
        // :505-506, nested in the R4FLAG_SSS_ADDON block at :489. ssfx_lut is
        // ps_ssfx_lut (blender_lut.cpp), which lives in the unlinked xrRender
        // module; the reference reads it back from the SSS menu
        // (xrRender_console.cpp), so the port supplies the same struct the default
        // produces: x = table 0 amount, y = the selected group index. With x = 0
        // pp_lut.ps:76 returns base_col unchanged, i.e. the pass is a faithful
        // no-op - which is what an unset LUT table means in R4 too.
        if (bLut)
        {
            if (!bgfxIsValid(s_lutAtlasTex))
            {
                unsigned int lw = 0, lh = 0;
                // "shaders\lut_atlas" (blender_lut.cpp:18) = gamedata/textures/shaders/lut_atlas.dds.
                if (!bgfxLoadWorldTexture("shaders\\lut_atlas", s_lutAtlasTex, lw, lh))
                    s_lutAtlasTex = BGFX_INVALID_HANDLE;
            }
            if (!bgfxIsValid(s_lutAtlasTex))
            {
                LogError("[BGFX] Flagged post: lut_atlas missing, LUT pass skipped");
                return false;
            }
            const float ssfx[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
            // img_corrections defaults (xrRender_console.cpp:411-414): exposure 1,
            // gamma 1, saturation 1 - the identity the reference default is.
            const float corrections[4] = { 1.0f, 1.0f, 1.0f, 0.0f };
            const float cg[4] = { 0.5f, 0.5f, 0.5f, 1.0f };
            const float tonemap[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
            // smp_linear (pp_lut.ps:61) - flags 0 is bgfx's linear filter.
            bgfx_set_texture(1, s_lutAtlas, s_lutAtlasTex, 0);
            bgfx_set_uniform(s_ssfxLut, ssfx, 1);
            bgfx_set_uniform(s_ppImg, corrections, 1);
            bgfx_set_uniform(s_ppCg, cg, 1);
            bgfx_set_uniform(s_tnmpOnOff, tonemap, 1); // tnmp_onoff, pp_lut.ps:38
            if (!run_pass(kLutView, s_lutProgram))
                return false;
        }
        // :527-528. chromatic_aberration_params.x = g_pGamePersistent->GetActorIntoxication()
        // clamped 0..1 (rendertarget_phase_chromatic_aberration.cpp:8-9).
        if (bChromatic)
        {
            float intensity = 0.0f;
            if (g_pGamePersistent)
            {
                intensity = g_pGamePersistent->GetActorIntoxication();
                intensity = _min(_max(intensity, 0.0f), 1.0f);
            }
            const float params[4] = { intensity, 0.0f, 0.0f, 0.0f };
            bgfx_set_uniform(s_chromaticParams, params, 1);
            if (!run_pass(kChromaticView, s_chromaticProgram))
                return false;
        }

        s_flaggedSrc = src;
        s_flaggedRan = true;
        return true;
    }

    bgfx_texture_handle_t GetFlaggedPostOutput()
    {
        if (s_flaggedRan && bgfxIsValid(s_flaggedSrc))
            return s_flaggedSrc;
        return GetPostCombineSource();
    }

    // ---- FXAA (AXR CRenderTarget::phase_fxaa, r4_rendertarget_phase_FXAA.cpp) ----
    //
    //   u_setrt(rt_Generic, NULL, NULL, HW.pBaseZB)            (:11)
    //   the g_fxaa quad, RCache.set_Element(s_fxaa->E[0])      (:13-26)
    //   CopyResource(rt_Generic_0 <- rt_Generic)               (:28)
    //
    // so the pass reads rt_Generic_0 (blender_fxaa.cpp:17) and leaves the anti-aliased
    // image where the rest of phase_combine finds it. The port's equivalent is its own
    // full-res RGBA8 target plus GetPostCombineSource() handing it out as the chain
    // head, which is what the CopyResource achieves in the reference (the two are the
    // same for every reader: rain drops, flagged post, HUD, SMAA).
    void DestroyFxaa()
    {
        if (bgfxIsValid(s_fxaaFb))
            bgfx_destroy_frame_buffer(s_fxaaFb);
        if (bgfxIsValid(s_fxaaTex))
            bgfx_destroy_texture(s_fxaaTex);
        s_fxaaFb = BGFX_INVALID_HANDLE;
        s_fxaaTex = BGFX_INVALID_HANDLE;
        s_fxaaWidth = 0;
        s_fxaaHeight = 0;
        s_fxaaRan = false;
    }

    void DestroyFxaaPrograms()
    {
        if (bgfxIsValid(s_fxaaProgram))
            bgfx_destroy_program(s_fxaaProgram);
        if (bgfxIsValid(s_fxaaImage))
            bgfx_destroy_uniform(s_fxaaImage);
        if (bgfxIsValid(s_fxaaMetrics))
            bgfx_destroy_uniform(s_fxaaMetrics);
        s_fxaaProgram = BGFX_INVALID_HANDLE;
        s_fxaaImage = BGFX_INVALID_HANDLE;
        s_fxaaMetrics = BGFX_INVALID_HANDLE;
    }

    bool EnsureFxaaTargets(uint16_t _width, uint16_t _height)
    {
        if (bgfxIsValid(s_fxaaFb) && s_fxaaWidth == _width && s_fxaaHeight == _height)
            return true;
        DestroyFxaa();
        if (_width == 0 || _height == 0)
            return false;
        const uint64_t flags = BGFX_TEXTURE_RT | BGFX_TEXTURE_U_CLAMP | BGFX_TEXTURE_V_CLAMP;
        s_fxaaTex = bgfx_create_texture_2d(_width, _height, false, 1, BGFX_TEXTURE_FORMAT_RGBA8, flags, nullptr, 0);
        if (!bgfxIsValid(s_fxaaTex))
        {
            LogError("[BGFX] FXAA target create failed (%ux%u)", _width, _height);
            DestroyFxaa();
            return false;
        }
        bgfx_texture_handle_t a[] = { s_fxaaTex };
        s_fxaaFb = bgfx_create_frame_buffer_from_handles(1, a, true);
        if (!bgfxIsValid(s_fxaaFb))
        {
            LogError("[BGFX] FXAA framebuffer create failed");
            DestroyFxaa();
            return false;
        }
        s_fxaaWidth = _width;
        s_fxaaHeight = _height;
        LogInfo("[BGFX] FXAA target created: %ux%u", _width, _height);
        return true;
    }

    bool EnsureFxaaPrograms()
    {
        if (bgfxIsValid(s_fxaaProgram) && bgfxIsValid(s_fxaaImage) && bgfxIsValid(s_fxaaMetrics))
            return true;
        // blender_fxaa.cpp:16 r_Pass("fxaa_main", "fxaa_main") - the pixel stage of the
        // pair; fxaa_main.vs:17-24 only turns the quad corner into a clip position and
        // forwards Tex0, which is stub_screen_space_vs.sc.
        s_fxaaProgram = BuildProgram("stub_screen_space_vs.sc", "fxaa_main_ps.sc");
        if (!bgfxIsValid(s_fxaaProgram))
        {
            LogError("[BGFX] FXAA program build failed");
            return false;
        }
        // blender_fxaa.cpp:17-18: s_base0 = r2_RT_generic0 through smp_rtlinear.
        s_fxaaImage = bgfx_create_uniform("s_fxaaImage", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        // fxaa_main.ps:14 fxaaQualityRcpFrame = 1/screen_res.xy, .zw = the resolution.
        s_fxaaMetrics = bgfx_create_uniform("u_fxaaMetrics", BGFX_UNIFORM_TYPE_VEC4, 1);
        if (!bgfxIsValid(s_fxaaImage) || !bgfxIsValid(s_fxaaMetrics))
        {
            LogError("[BGFX] FXAA uniforms create failed");
            DestroyFxaaPrograms();
            return false;
        }
        LogInfo("[BGFX] FXAA program created: %u", s_fxaaProgram.idx);
        return true;
    }

    bool FxaaPass(uint16_t _width, uint16_t _height)
    {
        s_fxaaRan = false;
        if (!IsReady() || _width == 0 || _height == 0)
            return false;
        // The reference gate, r4_rendertarget_phase_combine.cpp:454-460:
        //   //FXAA
        //   if (r2_aa_mode == 2) { PIX_EVENT(FXAA); phase_fxaa(); RCache.set_Stencil(FALSE); }
        // r2_aa_mode is the post-AA selector (xrRender_console.cpp:21, :1280): 2 FXAA,
        // 3 DLAA, 4 SMAA, anything else none. It is a SELECTOR, so with it off nothing
        // else may run an AA pass either - SMAAPass carries the same gate.
        if (r2_aa_mode != 2)
            return false;
        if (!EnsureFxaaTargets(_width, _height) || !EnsureFxaaPrograms())
            return false;

        // r4_rendertarget_phase_FXAA.cpp:9 - the g_fxaa quad is offset by
        // (ps_r1_pps_u, ps_r1_pps_v), the R1 projection-shift pair (r1_pixel_overhead);
        // both default to 0 and this port has no R1 pixel overhead, so the quad is the
        // plain full-screen one.
        bgfx_set_view_frame_buffer(kFxaaView, s_fxaaFb);
        bgfx_set_view_rect(kFxaaView, 0, 0, _width, _height);
        bgfx_set_view_clear(kFxaaView, BGFX_CLEAR_NONE, 0, 1.0f, 0);
        bgfx_set_view_mode(kFxaaView, BGFX_VIEW_MODE_SEQUENTIAL);
        bgfx_set_view_transform(kFxaaView, s_identity, s_identity);
        bgfx_touch(kFxaaView);

        bgfx_transient_vertex_buffer_t tvb;
        bgfx_alloc_transient_vertex_buffer(&tvb, 3, &s_combineLayout);
        if (!tvb.data)
            return false;
        struct Vertex
        {
            float x, y, z, u, v;
        };
        const Vertex vertices[3] =
        {
            { -1.0f, -1.0f, 0.0f, 0.0f, 1.0f },
            {  3.0f, -1.0f, 0.0f, 2.0f, 1.0f },
            { -1.0f,  3.0f, 0.0f, 0.0f, -1.0f },
        };
        std::memcpy(tvb.data, vertices, sizeof(vertices));

        // blender_fxaa.cpp:16 r_Pass(..., false, FALSE, FALSE): no z, no stencil, no
        // blend - the pass overwrites rt_Generic, which is why the reference copies it
        // back over rt_Generic_0 rather than blending into it.
        bgfx_set_state(BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A, 0);
        bgfx_set_transient_vertex_buffer(0, &tvb, 0, 3);
        const bgfx_texture_handle_t src = GetPostCombineSource();
        if (!bgfxIsValid(src))
            return false;
        // smp_rtlinear - flags 0 is bgfx's linear filter.
        bgfx_set_texture(0, s_fxaaImage, src, 0);
        const float metrics[4] = { 1.0f / float(_width), 1.0f / float(_height), float(_width), float(_height) };
        bgfx_set_uniform(s_fxaaMetrics, metrics, 1);
        bgfx_submit(kFxaaView, s_fxaaProgram, 0, BGFX_DISCARD_ALL);
        s_fxaaRan = true;
        return true;
    }

    // ---- HUD block (AXR r4_rendertarget_phase_combine.cpp:512-541) ----
    //
    //   //Hud Effects, Hud Mask, Nightvision
    //   if (!_menu_pp && g_pGamePersistent->GetActor() && g_pGamePersistent->IsCamFirstEye())
    //   {
    //       bool IsActorAlive       = g_pGamePersistent->GetActorAliveStatus();
    //       int  NightVisionType    = g_pGamePersistent->GetNightvisionType();
    //       bool NightVisionEnabled = g_pGamePersistent->GetActorNightvision();
    //       if (ps_r2_postscreen_flags.test(R_FLAG_HUD_DYN_EFFECTS) && IsActorAlive)
    //       {
    //           phase_hud_blood();        // :521
    //           phase_hud_power();        // :522
    //           phase_hud_bleeding();     // :523
    //           phase_hud_intoxication(); // :524
    //           if (ps_r2_postscreen_flags.test(R_FLAG_CHROMATIC_ABERRATION))
    //               phase_chrom_aberration();  // :527-528
    //       }
    //       if (ps_r2_postscreen_flags.test(R_FLAG_HUD_MASK) && HudGlassEnabled && IsActorAlive)
    //       {
    //           phase_hud_mask();  // :533
    //           phase_hud_frost(); // :534
    //       }
    //       if (IsActorAlive && NightVisionEnabled && NightVisionType > 0 && ps_r__ShaderNVG == 1)
    //           phase_nightvision();   // :537-538
    //       else
    //           g_pGamePersistent->devices_shader_data.nightvision_lum_factor = 0.0f;  // :540
    //   }
    //
    // HudGlassEnabled is read once at the top of phase_combine (:55), outside the
    // block. Every phase here is r_Pass(..., FALSE, FALSE, FALSE)
    // (blender_hud_*.cpp), i.e. no z, no stencil, no blend, CULL_NONE
    // (rendertarget_phase_hud_effects.cpp:35-36) - the same state FlaggedPostPass
    // submits - and each rewrites rt_Generic_0, hence the ping-pong.
    void DestroyHud()
    {
        for (int i = 0; i < 2; i++)
        {
            if (bgfxIsValid(s_hudFb[i]))
                bgfx_destroy_frame_buffer(s_hudFb[i]);
            s_hudFb[i] = BGFX_INVALID_HANDLE;
            if (bgfxIsValid(s_hudDst[i]))
                bgfx_destroy_texture(s_hudDst[i]);
            s_hudDst[i] = BGFX_INVALID_HANDLE;
        }
        s_hudSrc = BGFX_INVALID_HANDLE;
        s_hudWidth = 0;
        s_hudHeight = 0;
        s_hudRan = false;
    }

    void DestroyHudPrograms()
    {
        bgfx_program_handle_t* programs[7] = { &s_hudBloodProgram, &s_hudPowerProgram,
            &s_hudBleedingProgram, &s_hudIntoxicationProgram, &s_hudMaskProgram,
            &s_hudFrostProgram, &s_nightVisionProgram };
        for (int i = 0; i < 7; i++)
        {
            if (bgfxIsValid(*programs[i]))
                bgfx_destroy_program(*programs[i]);
            *programs[i] = BGFX_INVALID_HANDLE;
        }
        bgfx_uniform_handle_t* uniforms[15] = { &s_hudImage, &s_hudBloodSampler, &s_hudPowerSampler,
            &s_hudBleedingSampler, &s_hudIntoxicationSampler, &s_hudMaskSampler, &s_hudFrostSampler,
            &s_hudBloodParams, &s_hudPowerParams, &s_hudBleedingParams, &s_hudIntoxicationParams,
            &s_hudMaskParams, &s_hudFrostParams, &s_nightVisionType, &s_hudScreenRes };
        for (int i = 0; i < 15; i++)
        {
            if (bgfxIsValid(*uniforms[i]))
                bgfx_destroy_uniform(*uniforms[i]);
            *uniforms[i] = BGFX_INVALID_HANDLE;
        }
        bgfx_uniform_handle_t* extra[2] = { &s_hudTimers, &s_nightVisionDevice };
        for (int i = 0; i < 2; i++)
        {
            if (bgfxIsValid(*extra[i]))
                bgfx_destroy_uniform(*extra[i]);
            *extra[i] = BGFX_INVALID_HANDLE;
        }
        bgfx_texture_handle_t* sheets[5] = { &s_hudBloodTex, &s_hudPowerTex, &s_hudBleedingTex,
            &s_hudIntoxicationTex, &s_hudFrostTex };
        for (int i = 0; i < 5; i++)
        {
            if (bgfxIsValid(*sheets[i]))
                bgfx_destroy_texture(*sheets[i]);
            *sheets[i] = BGFX_INVALID_HANDLE;
        }
        for (int i = 0; i < 6; i++)
        {
            if (bgfxIsValid(s_hudMaskTex[i]))
                bgfx_destroy_texture(s_hudMaskTex[i]);
            s_hudMaskTex[i] = BGFX_INVALID_HANDLE;
        }
    }

    bool EnsureHudTargets(uint16_t _width, uint16_t _height)
    {
        if (bgfxIsValid(s_hudFb[0]) && s_hudWidth == _width && s_hudHeight == _height)
            return true;
        DestroyHud();
        if (_width == 0 || _height == 0)
            return false;
        const uint64_t flags = BGFX_TEXTURE_RT | BGFX_TEXTURE_U_CLAMP | BGFX_TEXTURE_V_CLAMP;
        for (int i = 0; i < 2; i++)
        {
            s_hudDst[i] = bgfx_create_texture_2d(_width, _height, false, 1, BGFX_TEXTURE_FORMAT_RGBA8, flags, nullptr, 0);
            if (!bgfxIsValid(s_hudDst[i]))
            {
                LogError("[BGFX] HUD target %d create failed (%ux%u)", i, _width, _height);
                DestroyHud();
                return false;
            }
            bgfx_texture_handle_t a[] = { s_hudDst[i] };
            s_hudFb[i] = bgfx_create_frame_buffer_from_handles(1, a, true);
            if (!bgfxIsValid(s_hudFb[i]))
            {
                LogError("[BGFX] HUD framebuffer %d create failed", i);
                DestroyHud();
                return false;
            }
        }
        s_hudWidth = _width;
        s_hudHeight = _height;
        return true;
    }

    // Every overlay sheet of the block, loaded on first use through the same VFS
    // texture cache the LUT atlas uses (bgfxLoadWorldTexture). The names are the
    // reference's own r_dx10Texture strings.
    bool EnsureHudTexture(bgfx_texture_handle_t& _tex, const char* _name)
    {
        if (bgfxIsValid(_tex))
            return true;
        unsigned int w = 0, h = 0;
        if (!bgfxLoadWorldTexture(_name, _tex, w, h) || !bgfxIsValid(_tex))
        {
            LogError("[BGFX] HUD: overlay texture '%s' missing", _name);
            _tex = BGFX_INVALID_HANDLE;
            return false;
        }
        return true;
    }

    bool EnsureHudPrograms()
    {
        if (bgfxIsValid(s_hudBloodProgram) && bgfxIsValid(s_hudPowerProgram) &&
            bgfxIsValid(s_hudBleedingProgram) && bgfxIsValid(s_hudIntoxicationProgram) &&
            bgfxIsValid(s_hudMaskProgram) && bgfxIsValid(s_hudFrostProgram) &&
            bgfxIsValid(s_nightVisionProgram) && bgfxIsValid(s_hudImage))
            return true;
        // blender_hud_*.cpp: every one of them r_Pass("stub_screen_space", ...), the
        // same vertex stage the flagged post block already uses; blender_nightvision.cpp
        // :16 pairs "stub_screen_space" with "nightvision_gen_main" for element 1.
        s_hudBloodProgram = BuildProgram("stub_screen_space_vs.sc", "hud_blood_ps.sc");
        s_hudPowerProgram = BuildProgram("stub_screen_space_vs.sc", "hud_power_ps.sc");
        s_hudBleedingProgram = BuildProgram("stub_screen_space_vs.sc", "hud_bleeding_ps.sc");
        s_hudIntoxicationProgram = BuildProgram("stub_screen_space_vs.sc", "hud_intoxication_ps.sc");
        s_hudMaskProgram = BuildProgram("stub_screen_space_vs.sc", "hud_mask_ps.sc");
        s_hudFrostProgram = BuildProgram("stub_screen_space_vs.sc", "hud_frost_ps.sc");
        s_nightVisionProgram = BuildProgram("stub_screen_space_vs.sc", "nightvision_gen_main_ps.sc");
        // s_image, the running head of the chain (r2_RT_generic0 in every blender).
        s_hudImage = bgfx_create_uniform("s_image", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_hudBloodSampler = bgfx_create_uniform("s_hud_blood", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_hudPowerSampler = bgfx_create_uniform("s_hud_power", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_hudBleedingSampler = bgfx_create_uniform("s_hud_bleeding", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_hudIntoxicationSampler = bgfx_create_uniform("s_hud_intoxication", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_hudMaskSampler = bgfx_create_uniform("s_hud_mask", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_hudFrostSampler = bgfx_create_uniform("s_hud_frost", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_hudBloodParams = bgfx_create_uniform("u_hudBloodParams", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_hudPowerParams = bgfx_create_uniform("u_hudPowerParams", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_hudBleedingParams = bgfx_create_uniform("u_hudBleedingParams", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_hudIntoxicationParams = bgfx_create_uniform("u_hudIntoxicationParams", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_hudMaskParams = bgfx_create_uniform("u_hudMaskParams", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_hudFrostParams = bgfx_create_uniform("u_hudFrostParams", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_nightVisionType = bgfx_create_uniform("u_nightVisionType", BGFX_UNIFORM_TYPE_VEC4, 1);
        // screen_res, the R4 r_Constant("screen_res") the visor math reads
        // (hud_mask.ps:24 visor_ratio).
        s_hudScreenRes = bgfx_create_uniform("u_screenRes", BGFX_UNIFORM_TYPE_VEC4, 1);
        // timers.x = game time in seconds (r_Constant("timers")), the bleeding pulse
        // (hud_bleeding.ps:11-12) and the nightvision jitter / warp line
        // (nightvision_gen_1.h:44/:56/:60).
        s_hudTimers = bgfx_create_uniform("u_timers", BGFX_UNIFORM_TYPE_VEC4, 1);
        // device_influence (Blender_Recorder_StandartBinding.cpp:535-549): the three
        // psy / radiation zone factors out of devices_shader_data.
        s_nightVisionDevice = bgfx_create_uniform("u_deviceInfluence", BGFX_UNIFORM_TYPE_VEC4, 1);
        if (!bgfxIsValid(s_hudBloodProgram) || !bgfxIsValid(s_hudPowerProgram) ||
            !bgfxIsValid(s_hudBleedingProgram) || !bgfxIsValid(s_hudIntoxicationProgram) ||
            !bgfxIsValid(s_hudMaskProgram) || !bgfxIsValid(s_hudFrostProgram) ||
            !bgfxIsValid(s_nightVisionProgram) || !bgfxIsValid(s_hudImage) ||
            !bgfxIsValid(s_hudBloodSampler) || !bgfxIsValid(s_hudPowerSampler) ||
            !bgfxIsValid(s_hudBleedingSampler) || !bgfxIsValid(s_hudIntoxicationSampler) ||
            !bgfxIsValid(s_hudMaskSampler) || !bgfxIsValid(s_hudFrostSampler) ||
            !bgfxIsValid(s_hudBloodParams) || !bgfxIsValid(s_hudPowerParams) ||
            !bgfxIsValid(s_hudBleedingParams) || !bgfxIsValid(s_hudIntoxicationParams) ||
            !bgfxIsValid(s_hudMaskParams) || !bgfxIsValid(s_hudFrostParams) ||
            !bgfxIsValid(s_nightVisionType) || !bgfxIsValid(s_hudScreenRes) ||
            !bgfxIsValid(s_hudTimers) || !bgfxIsValid(s_nightVisionDevice))
        {
            LogError("[BGFX] HUD program/uniform creation failed");
            DestroyHudPrograms();
            return false;
        }
        LogInfo("[BGFX] HUD programs created: blood=%u power=%u bleeding=%u intox=%u mask=%u frost=%u nvg=%u",
            s_hudBloodProgram.idx, s_hudPowerProgram.idx, s_hudBleedingProgram.idx,
            s_hudIntoxicationProgram.idx, s_hudMaskProgram.idx, s_hudFrostProgram.idx,
            s_nightVisionProgram.idx);
        return true;
    }

    bool HudPass(uint16_t _width, uint16_t _height)
    {
        s_hudRan = false;
        if (!IsReady() || _width == 0 || _height == 0)
            return false;
        if (!g_pGamePersistent)
            return false;
        // The block gate, :513. _menu_pp is OnRenderPPUI_query()
        // (r4_rendertarget_phase_combine.cpp:54).
        if (g_pGamePersistent->OnRenderPPUI_query())
            return false;
        if (!g_pGamePersistent->GetActor() || !g_pGamePersistent->IsCamFirstEye())
            return false;

        const bool bActorAlive = g_pGamePersistent->GetActorAliveStatus();
        const int nightVisionType = g_pGamePersistent->GetNightvisionType();
        const bool nightVisionEnabled = g_pGamePersistent->GetActorNightvision();
        const bool hudGlass = g_pGamePersistent->GetHudGlassEnabled();
        // :519 R_FLAG_HUD_DYN_EFFECTS && IsActorAlive
        const bool bDynEffects = ps_r2_postscreen_flags.test(R_FLAG_HUD_DYN_EFFECTS) && bActorAlive;
        // :531 R_FLAG_HUD_MASK && HudGlassEnabled && IsActorAlive
        const bool bHudMask = ps_r2_postscreen_flags.test(R_FLAG_HUD_MASK) && hudGlass && bActorAlive;
        // :537 IsActorAlive && NightVisionEnabled && NightVisionType > 0 && ps_r__ShaderNVG == 1
        const bool bNightVision = bActorAlive && nightVisionEnabled && nightVisionType > 0 &&
            ps_r__ShaderNVG == 1;
        if (!bDynEffects && !bHudMask && !bNightVision)
        {
            // :540 - the else arm is only reachable from INSIDE the block, i.e. with a
            // living actor in first person, so with the whole block gated off the
            // reference never reaches it either and the factor is left alone.
            return false;
        }
        if (!EnsureHudTargets(_width, _height) || !EnsureHudPrograms())
            return false;

        bgfx_texture_handle_t src = GetFlaggedPostOutput();
        if (!bgfxIsValid(src))
            return false;

        struct Vertex
        {
            float x, y, z, u, v;
        };
        const Vertex vertices[3] =
        {
            { -1.0f, -1.0f, 0.0f, 0.0f, 1.0f },
            {  3.0f, -1.0f, 0.0f, 2.0f, 1.0f },
            { -1.0f,  3.0f, 0.0f, 0.0f, -1.0f },
        };

        int slot = 0;
        auto run_pass = [&](bgfx_view_id_t _view, bgfx_program_handle_t _program,
            bgfx_uniform_handle_t _overlaySampler, bgfx_texture_handle_t _overlay) -> bool
        {
            bgfx_set_view_frame_buffer(_view, s_hudFb[slot]);
            bgfx_set_view_rect(_view, 0, 0, _width, _height);
            bgfx_set_view_clear(_view, BGFX_CLEAR_NONE, 0, 1.0f, 0);
            bgfx_set_view_mode(_view, BGFX_VIEW_MODE_SEQUENTIAL);
            bgfx_set_view_transform(_view, s_identity, s_identity);
            bgfx_touch(_view);

            bgfx_transient_vertex_buffer_t tvb;
            bgfx_alloc_transient_vertex_buffer(&tvb, 3, &s_combineLayout);
            if (!tvb.data)
                return false;
            std::memcpy(tvb.data, vertices, sizeof(vertices));

            bgfx_set_state(BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A, 0);
            bgfx_set_transient_vertex_buffer(0, &tvb, 0, 3);
            bgfx_set_texture(0, s_hudImage, src, 0);
            if (bgfxIsValid(_overlaySampler) && bgfxIsValid(_overlay))
                bgfx_set_texture(1, _overlaySampler, _overlay, 0);
            bgfx_submit(_view, _program, 0, BGFX_DISCARD_ALL);

            src = s_hudDst[slot];
            slot ^= 1;
            return true;
        };

        const float timers[4] = { Device.fTimeGlobal, 0.0f, 0.0f, 0.0f };
        const float screenRes[4] = { float(_width), float(_height), 1.0f / float(_width), 1.0f / float(_height) };
        if (bDynEffects)
        {
            // :521. hud_blood_params.x = ActorMaxHealth - ActorHealth
            // (rendertarget_phase_hud_effects.cpp:48), s_hud_blood =
            // shaders\hud_mask\hud_blood (blender_hud_blood.cpp:17).
            const float maxHealth = g_pGamePersistent->GetActorMaxHealth();
            const float health = g_pGamePersistent->GetActorHealth();
            const float blood[4] = { maxHealth - health, 0.0f, 0.0f, 0.0f };
            bgfx_set_uniform(s_hudBloodParams, blood, 1);
            if (!EnsureHudTexture(s_hudBloodTex, "shaders\\hud_mask\\hud_blood"))
                return false;
            if (!run_pass(kHudBloodView, s_hudBloodProgram, s_hudBloodSampler, s_hudBloodTex))
                return false;
            // :522. hud_power_params.x = ActorMaxPower - ActorCurrentPower (:102),
            // s_hud_power = shaders\hud_mask\hud_power (blender_hud_stamina.cpp:17).
            const float maxPower = g_pGamePersistent->GetActorMaxPower();
            const float power = g_pGamePersistent->GetActorPower();
            const float stamina[4] = { maxPower - power, 0.0f, 0.0f, 0.0f };
            bgfx_set_uniform(s_hudPowerParams, stamina, 1);
            if (!EnsureHudTexture(s_hudPowerTex, "shaders\\hud_mask\\hud_power"))
                return false;
            if (!run_pass(kHudPowerView, s_hudPowerProgram, s_hudPowerSampler, s_hudPowerTex))
                return false;
            // :523. hud_bleeding_params.x = GetActorBleeding() (:155), s_hud_bleeding
            // = shaders\hud_mask\hud_bleeding (blender_hud_bleeding.cpp:17).
            const float bleeding = g_pGamePersistent->GetActorBleeding();
            const float bleedingParams[4] = { bleeding, 0.0f, 0.0f, 0.0f };
            bgfx_set_uniform(s_hudBleedingParams, bleedingParams, 1);
            bgfx_set_uniform(s_hudTimers, timers, 1);
            if (!EnsureHudTexture(s_hudBleedingTex, "shaders\\hud_mask\\hud_bleeding"))
                return false;
            if (!run_pass(kHudBleedingView, s_hudBleedingProgram, s_hudBleedingSampler, s_hudBleedingTex))
                return false;
            // :524. hud_intoxication_params.x = GetActorIntoxication() (:208),
            // s_hud_intoxication = shaders\hud_mask\hud_intoxication
            // (blender_hud_intoxication.cpp:17).
            const float intox = g_pGamePersistent->GetActorIntoxication();
            const float intoxParams[4] = { intox, 0.0f, 0.0f, 0.0f };
            bgfx_set_uniform(s_hudIntoxicationParams, intoxParams, 1);
            if (!EnsureHudTexture(s_hudIntoxicationTex, "shaders\\hud_mask\\hud_intoxication"))
                return false;
            if (!run_pass(kHudIntoxicationView, s_hudIntoxicationProgram, s_hudIntoxicationSampler, s_hudIntoxicationTex))
                return false;
        }

        if (bHudMask)
        {
            // :533. hud_mask_params = 1.0 (rendertarget_phase_hud_mask.cpp:47) and the
            // element is E[HudGlassElement] (:46) - one of six blenders, each bound to
            // its own sheet ui_hud_mask_d_0 .. _d_5 (blender_hud_mask.cpp).
            const int element = g_pGamePersistent->GetHudGlassElement();
            if (element < 0 || element > 5)
                return false;
            char maskName[64];
            sprintf_s(maskName, "shaders\\hud_mask\\ui_hud_mask_d_%d", element);
            if (!EnsureHudTexture(s_hudMaskTex[element], maskName))
                return false;
            // hud_mask_common.h:28 declares hud_mask_params as a float2 the reference
            // fills with 1.0; the port binds it as a vec4.
            const float maskParams[4] = { 1.0f, 0.0f, 0.0f, 0.0f };
            bgfx_set_uniform(s_hudMaskParams, maskParams, 1);
            bgfx_set_uniform(s_hudScreenRes, screenRes, 1);
            if (!run_pass(kHudMaskView, s_hudMaskProgram, s_hudMaskSampler, s_hudMaskTex[element]))
                return false;
            // :534. hud_frost_params.x = GetActorFrostbite() (:261), s_hud_frost =
            // shaders\hud_mask\hud_frost (blender_hud_frost.cpp:15).
            const float frost = g_pGamePersistent->GetActorFrostbite();
            const float frostParams[4] = { frost, 0.0f, 0.0f, 0.0f };
            bgfx_set_uniform(s_hudFrostParams, frostParams, 1);
            bgfx_set_uniform(s_hudScreenRes, screenRes, 1);
            if (!EnsureHudTexture(s_hudFrostTex, "shaders\\hud_mask\\hud_frost"))
                return false;
            if (!run_pass(kHudFrostView, s_hudFrostProgram, s_hudFrostSampler, s_hudFrostTex))
                return false;
        }

        if (bNightVision)
        {
            // :537-538 -> phase_nightvision -> s_nightvision->E[NightVisionType ? 1 : 0]
            // (rendertarget_phase_nightvision.cpp:47) with night_vision_type =
            // NightVisionType (:48). The gate already requires NightVisionType > 0, so
            // element 1 - nightvision_gen_main - is the only one that can be selected,
            // which is the program built above; element 0 is the dummy copy_nomsaa the
            // blender carries for the r2_nightvision == 0 case that cannot reach here.
            const float nvType[4] = { float(nightVisionType), 0.0f, 0.0f, 0.0f };
            bgfx_set_uniform(s_nightVisionType, nvType, 1);
            bgfx_set_uniform(s_hudTimers, timers, 1);
            bgfx_set_uniform(s_hudScreenRes, screenRes, 1);
            // device_influence, Blender_Recorder_StandartBinding.cpp:540-545.
            const float device[4] = { g_pGamePersistent->devices_shader_data.device_global_psy_influence,
                g_pGamePersistent->devices_shader_data.device_psy_zone_influence,
                g_pGamePersistent->devices_shader_data.device_radiation_zone_influence, 0.0f };
            bgfx_set_uniform(s_nightVisionDevice, device, 1);
            if (!run_pass(kNightVisionView, s_nightVisionProgram, BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE))
                return false;
        }
        else
        {
            // :539-540 - the night vision is off, so the luminance adaptation factor the
            // combine folds into L_ambient (:220) has to go back to zero or the screen
            // keeps the brightened exposure of the last lit frame.
            g_pGamePersistent->devices_shader_data.nightvision_lum_factor = 0.0f;
        }

        s_hudSrc = src;
        s_hudRan = true;
        return true;
    }

    // The chain head for the pass that follows the HUD block. In the reference that is
    // still rt_Generic_0, which every phase above rewrote in place.
    bgfx_texture_handle_t GetHudOutput()
    {
        if (s_hudRan && bgfxIsValid(s_hudSrc))
            return s_hudSrc;
        return GetFlaggedPostOutput();
    }

    // ---- Cut mask (AXR CRenderTarget::phase_cut, r4_rendertarget_phase_cut.cpp) ----
    //
    // Reached from r4_R_render.cpp:344-347:
    //   if (currentViewPort == SECONDARY_WEAPON_SCOPE) { Target->phase_cut(); }
    // i.e. only for the scope viewport, where it clears the depth and draws the wpn_cut
    // alpha mask before the scope geometry goes down.
    void DestroyCut()
    {
        if (bgfxIsValid(s_cutFb))
            bgfx_destroy_frame_buffer(s_cutFb);
        if (bgfxIsValid(s_cutTex))
            bgfx_destroy_texture(s_cutTex);
        s_cutFb = BGFX_INVALID_HANDLE;
        s_cutTex = BGFX_INVALID_HANDLE;
        s_cutWidth = 0;
        s_cutHeight = 0;
    }

    void DestroyCutPrograms()
    {
        if (bgfxIsValid(s_cutProgram))
            bgfx_destroy_program(s_cutProgram);
        if (bgfxIsValid(s_cutBase))
            bgfx_destroy_uniform(s_cutBase);
        if (bgfxIsValid(s_cutScreenRes))
            bgfx_destroy_uniform(s_cutScreenRes);
        s_cutProgram = BGFX_INVALID_HANDLE;
        s_cutBase = BGFX_INVALID_HANDLE;
        s_cutScreenRes = BGFX_INVALID_HANDLE;
    }

    bool EnsureCutTargets(uint16_t _width, uint16_t _height)
    {
        if (bgfxIsValid(s_cutFb) && s_cutWidth == _width && s_cutHeight == _height)
            return true;
        DestroyCut();
        if (_width == 0 || _height == 0)
            return false;
        const uint64_t flags = BGFX_TEXTURE_RT | BGFX_TEXTURE_U_CLAMP | BGFX_TEXTURE_V_CLAMP;
        s_cutTex = bgfx_create_texture_2d(_width, _height, false, 1, BGFX_TEXTURE_FORMAT_RGBA8, flags, nullptr, 0);
        if (!bgfxIsValid(s_cutTex))
        {
            LogError("[BGFX] Cut target create failed (%ux%u)", _width, _height);
            DestroyCut();
            return false;
        }
        bgfx_texture_handle_t a[] = { s_cutTex };
        s_cutFb = bgfx_create_frame_buffer_from_handles(1, a, true);
        if (!bgfxIsValid(s_cutFb))
        {
            LogError("[BGFX] Cut framebuffer create failed");
            DestroyCut();
            return false;
        }
        s_cutWidth = _width;
        s_cutHeight = _height;
        return true;
    }

    bool EnsureCutPrograms()
    {
        if (bgfxIsValid(s_cutProgram) && bgfxIsValid(s_cutBase) && bgfxIsValid(s_cutScreenRes))
            return true;
        // blender_cut.cpp:14 r_Pass("stub_notransform_t", "cut", FALSE, TRUE, TRUE,
        // D3DBLEND_SRCALPHA, D3DBLEND_INVSRCALPHA). cut.ps rebuilds its sample
        // coordinate from svp_screen_res (the g_combine quad's own half-texel inset,
        // :24-25 of the phase), so both halves of the contract are the screen-space
        // vertex stage plus the resolution uniform.
        s_cutProgram = BuildProgram("stub_screen_space_vs.sc", "cut_ps.sc");
        if (!bgfxIsValid(s_cutProgram))
        {
            LogError("[BGFX] Cut program build failed");
            return false;
        }
        s_cutBase = bgfx_create_uniform("s_base", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_cutScreenRes = bgfx_create_uniform("svp_screen_res", BGFX_UNIFORM_TYPE_VEC4, 1);
        if (!bgfxIsValid(s_cutBase) || !bgfxIsValid(s_cutScreenRes))
        {
            LogError("[BGFX] Cut uniforms create failed");
            DestroyCutPrograms();
            return false;
        }
        return true;
    }

    bool CutPass(uint16_t _width, uint16_t _height)
    {
        if (!IsReady() || _width == 0 || _height == 0)
            return false;
        // r4_R_render.cpp:344 - the reference calls phase_cut for the scope viewport
        // only; MAIN_VIEWPORT never sees it. Render->currentViewPort in R4 is
        // CRender::currentViewPort here (Light_DB.cpp:221-223 reads the same member).
        if (RImplementation.currentViewPort != SECONDARY_WEAPON_SCOPE)
            return false;
        if (!EnsureCutTargets(_width, _height) || !EnsureCutPrograms())
            return false;
        bgfx_texture_handle_t mask = BGFX_INVALID_HANDLE;
        unsigned int mw = 0, mh = 0;
        if (!bgfxLoadWorldTexture("wpn\\wpn_cut", mask, mw, mh) || !bgfxIsValid(mask))
        {
            LogError("[BGFX] Cut: wpn\\wpn_cut missing");
            return false;
        }

        bgfx_set_view_frame_buffer(kCutView, s_cutFb);
        bgfx_set_view_rect(kCutView, 0, 0, _width, _height);
        // :5-13 the reference clears the DEPTH buffer (0.0f, stencil 0) and
        // :14 u_setrt(rt_temp_without_samples, 0, HW.pBaseZB) - the colour target is not
        // cleared, the mask is drawn over it. The target here is the mask's own, so the
        // clear is to transparent black and the alpha blend below composites it.
        bgfx_set_view_clear(kCutView, BGFX_CLEAR_COLOR, 0x00000000, 1.0f, 0);
        bgfx_set_view_mode(kCutView, BGFX_VIEW_MODE_SEQUENTIAL);
        bgfx_set_view_transform(kCutView, s_identity, s_identity);
        bgfx_touch(kCutView);

        bgfx_transient_vertex_buffer_t tvb;
        bgfx_alloc_transient_vertex_buffer(&tvb, 3, &s_combineLayout);
        if (!tvb.data)
            return false;
        struct Vertex
        {
            float x, y, z, u, v;
        };
        // p0 = (.5/_w, .5/_h), p1 = ((_w+.5)/_w, (_h+.5)/_h) (:24-25) - the half-texel
        // inset the reference's g_combine quad carries; on a covering triangle it
        // collapses to the plain corners, and cut.ps re-applies the inset through
        // svp_screen_res on the sampled coordinate.
        const Vertex vertices[3] =
        {
            { -1.0f, -1.0f, 0.0f, 0.0f, 1.0f },
            {  3.0f, -1.0f, 0.0f, 2.0f, 1.0f },
            { -1.0f,  3.0f, 0.0f, 0.0f, -1.0f },
        };
        std::memcpy(tvb.data, vertices, sizeof(vertices));

        // :43-44 SetDepthFunc(D3DCMP_ALWAYS) + SetDepthEnable(TRUE) - the mask is drawn
        // regardless of what the depth buffer holds - with SRCALPHA/INVSRCALPHA
        // (blender_cut.cpp:14) and ALPHATOCOVERAGE on (:17), which has no bgfx state bit
        // and is a no-op at full coverage.
        bgfx_set_state(BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A |
            BGFX_STATE_DEPTH_TEST_ALWAYS |
            BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_SRC_ALPHA, BGFX_STATE_BLEND_INV_SRC_ALPHA), 0);
        bgfx_set_transient_vertex_buffer(0, &tvb, 0, 3);
        bgfx_set_texture(0, s_cutBase, mask, 0);
        const float screenRes[4] = { float(_width), float(_height), 1.0f / float(_width), 1.0f / float(_height) };
        bgfx_set_uniform(s_cutScreenRes, screenRes, 1);
        bgfx_submit(kCutView, s_cutProgram, 0, BGFX_DISCARD_ALL);
        return true;
    }

    // Post-process parameters (CRenderTarget::param_*, r4_rendertarget.cpp:311-329
    // defaults, r4_rendertarget.h:352-369). Written by the IRender_Target
    // set_* hooks (r4_rendertarget.h:482-498) the engine drives for hit blur,
    // sleepiness and friends; the bgfx interface forwards them here.
    // Texture handles live here too so SetPpCmTextures (called any time) sees them.
    bgfx_texture_handle_t s_ppNoiseTex = BGFX_INVALID_HANDLE;
    unsigned int s_ppNoiseW = 0;
    unsigned int s_ppNoiseH = 0;
    bgfx_texture_handle_t s_ppCmTex0 = BGFX_INVALID_HANDLE;
    bgfx_texture_handle_t s_ppCmTex1 = BGFX_INVALID_HANDLE;
    float s_ppBlur = 0.f;
    float s_ppGray = 0.f;
    float s_ppDualityH = 0.f;
    float s_ppDualityV = 0.f;
    float s_ppNoise = 0.f;
    float s_ppNoiseScale = 1.f;
    float s_ppNoiseFps = 25.f;
    u32 s_ppColorBase = 0x007f7f7f; // color_rgba(127,127,127,0)
    u32 s_ppColorGray = 0x00555555; // color_rgba(85,85,85,0)
    Fvector s_ppColorAdd = { 0.0f, 0.0f, 0.0f };
    float s_ppCmInfluence = 0.f;
    float s_ppCmInterpolate = 0.f;
    float s_ppNoiseTime = 1 / 100.0f;
    u32 s_ppNoiseShiftW = 0;
    u32 s_ppNoiseShiftH = 0;

    void SetPpBlur(float f) { s_ppBlur = f; }
    void SetPpGray(float f) { s_ppGray = f; }
    void SetPpDualityH(float f) { s_ppDualityH = _abs(f); }
    void SetPpDualityV(float f) { s_ppDualityV = _abs(f); }
    void SetPpNoise(float f) { s_ppNoise = f; }
    void SetPpNoiseScale(float f) { s_ppNoiseScale = f; }
    void SetPpNoiseFps(float f) { s_ppNoiseFps = _abs(f) + EPS_S; }
    void SetPpColorBase(u32 f) { s_ppColorBase = f; }
    void SetPpColorGray(u32 f) { s_ppColorGray = f; }
    void SetPpColorAdd(const Fvector& f) { s_ppColorAdd = f; }
    void SetPpCmInfluence(float f) { s_ppCmInfluence = f; }
    void SetPpCmInterpolate(float f) { s_ppCmInterpolate = f; }
    void SetPpCmTextures(const shared_str& tex0, const shared_str& tex1)
    {
        // color_map_manager.SetTextures in the reference; the port loads both
        // LUTs straight through the VFS texture cache (miss = invalid handle,
        // the CM path then falls back to E[0] - see PpPass). shared_str::c_str
        // is NULL for an empty string (xrstring.h:129) and the engine passes
        // empties when no LUT is bound - strlen(NULL) AV'd the game here.
        const char* n0 = tex0.c_str();
        const char* n1 = tex1.c_str();
        unsigned int w = 0, h = 0;
        if (n0 && *n0 && bgfxLoadWorldTexture(n0, s_ppCmTex0, w, h))
        {
        }
        else
            s_ppCmTex0 = BGFX_INVALID_HANDLE;
        if (n1 && *n1 && bgfxLoadWorldTexture(n1, s_ppCmTex1, w, h))
        {
        }
        else
            s_ppCmTex1 = BGFX_INVALID_HANDLE;
    }

    // LDR color target (AXR rt_Color, r4_rendertarget.cpp): the combine_2
    // output the SMAA resolve feeds and phase_pp reads. Full-res RGBA8.
    bgfx_frame_buffer_handle_t s_colorFb = BGFX_INVALID_HANDLE;
    bgfx_texture_handle_t s_color = BGFX_INVALID_HANDLE;
    uint16_t s_colorWidth = 0;
    uint16_t s_colorHeight = 0;
    bgfx_program_handle_t s_ppProgram = BGFX_INVALID_HANDLE;
    bgfx_program_handle_t s_ppCmProgram = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_ppBase0 = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_ppBase1 = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_ppNoiseU = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_ppGrad0 = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_ppGrad1 = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_brightness = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_colormap = BGFX_INVALID_HANDLE;
    bgfx_vertex_layout_t s_ppLayout;
    bool s_ppLayoutReady = false;

    void DestroyPp()
    {
        if (bgfxIsValid(s_colorFb))
            bgfx_destroy_frame_buffer(s_colorFb);
        s_colorFb = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_color))
            bgfx_destroy_texture(s_color);
        s_color = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_ppProgram))
            bgfx_destroy_program(s_ppProgram);
        s_ppProgram = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_ppCmProgram))
            bgfx_destroy_program(s_ppCmProgram);
        s_ppCmProgram = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_ppBase0))
            bgfx_destroy_uniform(s_ppBase0);
        s_ppBase0 = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_ppBase1))
            bgfx_destroy_uniform(s_ppBase1);
        s_ppBase1 = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_ppNoiseU))
            bgfx_destroy_uniform(s_ppNoiseU);
        s_ppNoiseU = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_ppGrad0))
            bgfx_destroy_uniform(s_ppGrad0);
        s_ppGrad0 = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_ppGrad1))
            bgfx_destroy_uniform(s_ppGrad1);
        s_ppGrad1 = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_brightness))
            bgfx_destroy_uniform(s_brightness);
        s_brightness = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_colormap))
            bgfx_destroy_uniform(s_colormap);
        s_colormap = BGFX_INVALID_HANDLE;
        s_colorWidth = 0;
        s_colorHeight = 0;
        s_ppLayoutReady = false;
    }

    bool EnsurePpTargets(uint16_t _width, uint16_t _height)
    {
        if (bgfxIsValid(s_colorFb) && s_colorWidth == _width && s_colorHeight == _height)
            return true;
        if (bgfxIsValid(s_colorFb))
            bgfx_destroy_frame_buffer(s_colorFb);
        s_colorFb = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_color))
            bgfx_destroy_texture(s_color);
        s_color = BGFX_INVALID_HANDLE;
        if (_width == 0 || _height == 0)
            return false;
        const uint64_t flags = BGFX_TEXTURE_RT | BGFX_TEXTURE_U_CLAMP | BGFX_TEXTURE_V_CLAMP;
        s_color = bgfx_create_texture_2d(_width, _height, false, 1, BGFX_TEXTURE_FORMAT_RGBA8, flags, nullptr, 0);
        if (!bgfxIsValid(s_color))
        {
            LogError("[BGFX] PP color target texture create failed (%ux%u)", _width, _height);
            return false;
        }
        bgfx_texture_handle_t a[] = { s_color };
        s_colorFb = bgfx_create_frame_buffer_from_handles(1, a, true);
        if (!bgfxIsValid(s_colorFb))
        {
            LogError("[BGFX] PP color framebuffer create failed (%ux%u)", _width, _height);
            bgfx_destroy_texture(s_color);
            s_color = BGFX_INVALID_HANDLE;
            return false;
        }
        s_colorWidth = _width;
        s_colorHeight = _height;
        return true;
    }

    bool EnsurePpPrograms()
    {
        if (!s_ppLayoutReady)
        {
            // TL_2c3uv (phase_PP.cpp:91-104): pos + 2 colors + 3 UVs.
            bgfx_vertex_layout_begin(&s_ppLayout, bgfx_get_renderer_type());
            bgfx_vertex_layout_add(&s_ppLayout, BGFX_ATTRIB_POSITION, 3, BGFX_ATTRIB_TYPE_FLOAT, false, false);
            bgfx_vertex_layout_add(&s_ppLayout, BGFX_ATTRIB_TEXCOORD0, 2, BGFX_ATTRIB_TYPE_FLOAT, false, false);
            bgfx_vertex_layout_add(&s_ppLayout, BGFX_ATTRIB_TEXCOORD1, 2, BGFX_ATTRIB_TYPE_FLOAT, false, false);
            bgfx_vertex_layout_add(&s_ppLayout, BGFX_ATTRIB_TEXCOORD2, 2, BGFX_ATTRIB_TYPE_FLOAT, false, false);
            bgfx_vertex_layout_add(&s_ppLayout, BGFX_ATTRIB_COLOR0, 4, BGFX_ATTRIB_TYPE_FLOAT, false, false);
            bgfx_vertex_layout_add(&s_ppLayout, BGFX_ATTRIB_COLOR1, 4, BGFX_ATTRIB_TYPE_FLOAT, false, false);
            bgfx_vertex_layout_end(&s_ppLayout);
            s_ppLayoutReady = true;
        }
        if (bgfxIsValid(s_ppProgram) && bgfxIsValid(s_ppCmProgram) &&
            bgfxIsValid(s_ppBase0) && bgfxIsValid(s_ppBase1) && bgfxIsValid(s_ppNoiseU) &&
            bgfxIsValid(s_ppGrad0) && bgfxIsValid(s_ppGrad1) &&
            bgfxIsValid(s_brightness) && bgfxIsValid(s_colormap))
            return true;
        std::vector<uint8_t> vsBlob;
        std::vector<uint8_t> psBlob;
        std::vector<uint8_t> cmBlob;
        if (!bgfxShaderCompileFile("postprocess_vs.sc", 'v', vsBlob) || vsBlob.empty() ||
            !bgfxShaderCompileFile("postprocess_ps.sc", 'f', psBlob) || psBlob.empty() ||
            !bgfxShaderCompileFile("postprocess_cm_ps.sc", 'f', cmBlob) || cmBlob.empty())
        {
            LogError("[BGFX] PP program build failed");
            return false;
        }
        bgfx_shader_handle_t vsh = bgfx_create_shader(bgfx_copy(vsBlob.data(), (uint32_t)vsBlob.size()));
        bgfx_shader_handle_t fsh = bgfx_create_shader(bgfx_copy(psBlob.data(), (uint32_t)psBlob.size()));
        bgfx_shader_handle_t cmsh = bgfx_create_shader(bgfx_copy(cmBlob.data(), (uint32_t)cmBlob.size()));
        if (!bgfxIsValid(vsh) || !bgfxIsValid(fsh) || !bgfxIsValid(cmsh))
        {
            if (bgfxIsValid(vsh))
                bgfx_destroy_shader(vsh);
            if (bgfxIsValid(fsh))
                bgfx_destroy_shader(fsh);
            if (bgfxIsValid(cmsh))
                bgfx_destroy_shader(cmsh);
            LogError("[BGFX] PP shader create failed");
            return false;
        }
        // The VS blob is shared: one VS handle per program (a shader handle
        // cannot back two programs).
        bgfx_shader_handle_t vsh2 = bgfx_create_shader(bgfx_copy(vsBlob.data(), (uint32_t)vsBlob.size()));
        if (!bgfxIsValid(vsh2))
        {
            bgfx_destroy_shader(vsh);
            bgfx_destroy_shader(fsh);
            bgfx_destroy_shader(cmsh);
            LogError("[BGFX] PP shader create failed");
            return false;
        }
        s_ppProgram = bgfx_create_program(vsh, fsh, true);
        s_ppCmProgram = bgfx_create_program(vsh2, cmsh, true);
        if (!bgfxIsValid(s_ppProgram) || !bgfxIsValid(s_ppCmProgram))
        {
            if (bgfxIsValid(s_ppProgram))
                bgfx_destroy_program(s_ppProgram);
            else
            {
                bgfx_destroy_shader(vsh);
                bgfx_destroy_shader(fsh);
            }
            if (bgfxIsValid(s_ppCmProgram))
                bgfx_destroy_program(s_ppCmProgram);
            else
            {
                bgfx_destroy_shader(vsh2);
                bgfx_destroy_shader(cmsh);
            }
            s_ppProgram = BGFX_INVALID_HANDLE;
            s_ppCmProgram = BGFX_INVALID_HANDLE;
            LogError("[BGFX] PP program create failed");
            return false;
        }
        s_ppBase0 = bgfx_create_uniform("s_base0", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_ppBase1 = bgfx_create_uniform("s_base1", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_ppNoiseU = bgfx_create_uniform("s_noise", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_ppGrad0 = bgfx_create_uniform("s_grad0", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_ppGrad1 = bgfx_create_uniform("s_grad1", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_brightness = bgfx_create_uniform("c_brightness", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_colormap = bgfx_create_uniform("c_colormap", BGFX_UNIFORM_TYPE_VEC4, 1);
        if (!bgfxIsValid(s_ppBase0) || !bgfxIsValid(s_ppBase1) || !bgfxIsValid(s_ppNoiseU) ||
            !bgfxIsValid(s_ppGrad0) || !bgfxIsValid(s_ppGrad1) ||
            !bgfxIsValid(s_brightness) || !bgfxIsValid(s_colormap))
        {
            LogError("[BGFX] PP uniforms create failed");
            DestroyPp();
            return false;
        }
        // s_noise = fx\fx_noise2 (postprocess.s:16), wrap sampling: the noise
        // TCs run past 1 (u_calc_tc_noise), so clamp would streak the edges.
        if (!bgfxIsValid(s_ppNoiseTex))
        {
            unsigned int w = 0, h = 0;
            bgfx_texture_handle_t noise = BGFX_INVALID_HANDLE;
            if (bgfxLoadWorldTexture("fx\\fx_noise2", noise, w, h) && bgfxIsValid(noise))
            {
                s_ppNoiseTex = noise;
                s_ppNoiseW = w;
                s_ppNoiseH = h;
            }
            else
                LogError("[BGFX] PP noise texture 'fx\\fx_noise2' load failed");
        }
        LogInfo("[BGFX] PP programs created: %u/%u", s_ppProgram.idx, s_ppCmProgram.idx);
        return true;
    }

    // CRenderTarget::phase_pp (r4_rendertarget_phase_PP.cpp:106-160): the LDR
    // rt_Color (s_color here) to the backbuffer, always - PP_Complex is TRUE by
    // the HOLGER-HACK (phase_combine.cpp:552), so there is no u_need_PP gate.
    // The MSAA element branch (:114-123) is skipped: noMSAA only.
    bool PpPass(uint16_t _width, uint16_t _height)
    {
        if (!IsReady() || _width == 0 || _height == 0)
            return false;
        if (!EnsurePpTargets(_width, _height) || !EnsurePpPrograms())
            return false;
        if (!bgfxIsValid(s_color) || !bgfxIsValid(s_ppNoiseTex))
            return false;

        // Element 0 for normal post-process, element 4 for color map (phase_PP.cpp:110-112).
        const bool bCMap = (s_ppCmInfluence > 0.001f) && // u_need_CM (:86-89)
            bgfxIsValid(s_ppCmTex0) && bgfxIsValid(s_ppCmTex1);

        const float tw = float(_width);
        const float th = float(_height);
        if (th != float(Device.dwHeight))
            s_ppBlur = 1.f; // u_calc_tc_duality_ss (:41)

        // u_calc_tc_duality_ss (:36-54).
        Fvector2 shift, p0, p1;
        shift.set(.5f / tw, .5f / th);
        shift.mul(s_ppBlur);
        p0.set(.5f / tw, .5f / th).add(shift);
        p1.set((tw + .5f) / tw, (th + .5f) / th).add(shift);
        const float shift_u = s_ppDualityH * .5f;
        const float shift_v = s_ppDualityV * .5f;
        Fvector2 r0, r1, l0, l1;
        r0.set(p0.x, p0.y); r1.set(p1.x - shift_u, p1.y - shift_v);
        l0.set(p0.x + shift_u, p0.y + shift_v); l1.set(p1.x, p1.y);

        // u_calc_tc_noise (:4-34).
        const u32 ntw = iCeil(float(s_ppNoiseW) * s_ppNoiseScale + EPS_S);
        const u32 nth = iCeil(float(s_ppNoiseH) * s_ppNoiseScale + EPS_S);
        s_ppNoiseTime -= Device.fTimeDelta;
        if (s_ppNoiseTime < 0)
        {
            s_ppNoiseShiftW = ::Random.randI(ntw ? ntw : 1);
            s_ppNoiseShiftH = ::Random.randI(nth ? nth : 1);
            const float fps_time = 1 / s_ppNoiseFps;
            while (s_ppNoiseTime < 0)
                s_ppNoiseTime += fps_time;
        }
        const float start_u = (float(s_ppNoiseShiftW) + .5f) / float(ntw ? ntw : 1);
        const float start_v = (float(s_ppNoiseShiftH) + .5f) / float(nth ? nth : 1);
        const u32 cnt_w = _width / (ntw ? ntw : 1);
        const u32 cnt_h = _height / (nth ? nth : 1);
        const float end_u = start_u + float(cnt_w) + 1;
        const float end_v = start_v + float(cnt_h) + 1;
        Fvector2 n0, n1;
        n0.set(start_u, start_v);
        n1.set(end_u, end_v);

        // TL_2c3uv (:125-128): gblend/nblend from gray/noise, colors packed
        // 0..1 (D3DCOLOR vertex colors arrive normalized in the shader).
        const int gblend = clampr(iFloor((1 - s_ppGray) * 255.f), 0, 255);
        const int nblend = clampr(iFloor((1 - s_ppNoise) * 255.f), 0, 255);
        const u32 p_color = (s_ppColorBase & 0x00ffffff) | (u32(nblend) << 24);
        const u32 p_gray = (s_ppColorGray & 0x00ffffff) | (u32(gblend) << 24);
        const float c0[4] = {
            float((p_color >> 16) & 0xff) / 255.f, float((p_color >> 8) & 0xff) / 255.f,
            float(p_color & 0xff) / 255.f, float((p_color >> 24) & 0xff) / 255.f };
        const float c1[4] = {
            float((p_gray >> 16) & 0xff) / 255.f, float((p_gray >> 8) & 0xff) / 255.f,
            float(p_gray & 0xff) / 255.f, float((p_gray >> 24) & 0xff) / 255.f };

        // The fullscreen triangle covers quad [0,1]^2 with vertices at q =
        // (0,1), (2,1), (0,-1) - q.y = 0 is the TOP (R4 TL verts: pv[1] =
        // (du+0,dv+0) carries r0, pv[0] = (du+0,dv+h) carries (r0.x,r1.y)).
        // v0 is the BOTTOM-left (pos y = -1), v2 the top-left (pos y = 3), so
        // v0 = C, v2 = A, v1 = 2B+C-2A, and each TC channel is affine: exact
        // inside the quad.
        struct PpVertex { float x, y, z, r0x, r0y, l0x, l0y, n0x, n0y, c0r, c0g, c0b, c0a, c1r, c1g, c1b, c1a; };
        const float R[3][2] = { { r0.x, r1.y }, { 2 * r1.x - r0.x, r1.y }, { r0.x, 2 * r0.y - r1.y } };
        const float L[3][2] = { { l0.x, l1.y }, { 2 * l1.x - l0.x, l1.y }, { l0.x, 2 * l0.y - l1.y } };
        const float N[3][2] = { { n0.x, n1.y }, { 2 * n1.x - n0.x, n1.y }, { n0.x, 2 * n0.y - n1.y } };
        const float P[3][3] = { { -1.0f, -1.0f, 0.0f }, { 3.0f, -1.0f, 0.0f }, { -1.0f, 3.0f, 0.0f } };
        PpVertex verts[3];
        for (int i = 0; i < 3; i++)
        {
            verts[i].x = P[i][0]; verts[i].y = P[i][1]; verts[i].z = P[i][2];
            verts[i].r0x = R[i][0]; verts[i].r0y = R[i][1];
            verts[i].l0x = L[i][0]; verts[i].l0y = L[i][1];
            verts[i].n0x = N[i][0]; verts[i].n0y = N[i][1];
            verts[i].c0r = c0[0]; verts[i].c0g = c0[1]; verts[i].c0b = c0[2]; verts[i].c0a = c0[3];
            verts[i].c1r = c1[0]; verts[i].c1g = c1[1]; verts[i].c1b = c1[2]; verts[i].c1a = c1[3];
        }

        bgfx_set_view_frame_buffer(kPpView, BGFX_INVALID_HANDLE);
        bgfx_set_view_rect(kPpView, 0, 0, _width, _height);
        bgfx_set_view_clear(kPpView, BGFX_CLEAR_NONE, 0, 1.0f, 0);
        bgfx_set_view_mode(kPpView, BGFX_VIEW_MODE_SEQUENTIAL);
        bgfx_touch(kPpView);

        bgfx_transient_vertex_buffer_t tvb;
        bgfx_alloc_transient_vertex_buffer(&tvb, 3, &s_ppLayout);
        if (!tvb.data)
            return false;
        std::memcpy(tvb.data, verts, sizeof(verts));

        // c_brightness = param_color_add (:129/:156), c_colormap =
        // (influence, interpolate) (:157). Base textures bind rtlinear
        // (postprocess.s:20), noise linear (:21), grads rtlinear (:38-39).
        const float bright[4] = { s_ppColorAdd.x, s_ppColorAdd.y, s_ppColorAdd.z, 0.0f };
        const float cmap[4] = { s_ppCmInfluence, s_ppCmInterpolate, 0.0f, 0.0f };
        bgfx_set_state(BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A, 0);
        bgfx_set_transient_vertex_buffer(0, &tvb, 0, 3);
        bgfx_set_texture(0, s_ppBase0, s_color, 0);
        bgfx_set_texture(1, s_ppBase1, s_color, 0);
        bgfx_set_texture(2, s_ppNoiseU, s_ppNoiseTex, 0);
        if (bCMap)
        {
            bgfx_set_texture(3, s_ppGrad0, s_ppCmTex0, 0);
            bgfx_set_texture(4, s_ppGrad1, s_ppCmTex1, 0);
        }
        bgfx_set_uniform(s_brightness, bright, 1);
        if (bCMap)
            bgfx_set_uniform(s_colormap, cmap, 1);
        bgfx_submit(kPpView, bCMap ? s_ppCmProgram : s_ppProgram, 0, BGFX_DISCARD_ALL);
        return true;
    }

// combine_1 (AXR r4_rendertarget_phase_combine.cpp:299-316,
    // blender_combine.cpp:14-61 driving combine_1_nomsaa). It writes BOTH halves of
    // the split-HDR pair - gl_FragData[0] low, gl_FragData[1] high - into the two
    // attachments of s_hdrGeneric0Fb, i.e. the bgfx twin of
    // u_setrt(rt_Generic_0, rt_Generic_1, 0, HW.pBaseZB) at :143-145, and the
    // reference's own tonemap() output pair at common_functions.h:23-33.
    // It has to run BEFORE the bloom chain, because the bright pass reads the high
    // attachment (blender_bloom_build.cpp:18) - the reference order is combine_1 at
    // :316 and phase_bloom at :406.
    bool CombinePass1()
    {
        if (!IsReady() || !EnsureCombineProgram() || !bgfxIsValid(s_hdrGeneric0Fb))
            return false;
        const bgfx_texture_handle_t tonemap = GetTonemapTexture();
        if (!bgfxIsValid(tonemap))
        {
            static bool s_combineTonemapLogged = false;
            if (!s_combineTonemapLogged)
            {
                s_combineTonemapLogged = true;
                LogError("[BGFX] CombinePass1: tonemap invalid, skipped");
            }
            return false;
        }

        struct Vertex
        {
            float x, y, z, u, v;
        };
        const Vertex vertices[3] =
        {
            { -1.0f, -1.0f, 0.0f, 0.0f, 1.0f },
            {  3.0f, -1.0f, 0.0f, 2.0f, 1.0f },
            { -1.0f,  3.0f, 0.0f, 0.0f, -1.0f },
        };

        bgfx_set_view_frame_buffer(kCombineView, s_hdrGeneric0Fb);
        bgfx_set_view_rect(kCombineView, 0, 0, s_width, s_height);
        bgfx_set_view_clear(kCombineView, BGFX_CLEAR_NONE, 0, 1.0f, 0);
        bgfx_set_view_mode(kCombineView, BGFX_VIEW_MODE_SEQUENTIAL);
        // combine_vs.sc emits clip space straight from a_position, so the camera
        // transform does not move the fullscreen triangle. It is still needed here:
        // bgfx derives the predefined per-view u_invView from it, which is the
        // mirror of the AXR m_v2w / m_inv_V that compute_height_fog and
        // combine_1.ps:194 read. Same pattern as the world pass in
        // bgfxRenderDeviceRender::SetCacheXform and bgfxParticleRender.cpp:85.
        bgfx_set_view_transform(kCombineView, Device.mView.m, Device.mProject.m);
        bgfx_touch(kCombineView);

        bgfx_transient_vertex_buffer_t tvb;
        bgfx_alloc_transient_vertex_buffer(&tvb, 3, &s_combineLayout);
        if (!tvb.data)
        {
            static bool s_combineVbLogged = false;
            if (!s_combineVbLogged)
            {
                s_combineVbLogged = true;
                LogError("[BGFX] CombinePass1: transient vertex buffer failed, skipped");
            }
            return false;
        }
        std::memcpy(tvb.data, vertices, sizeof(vertices));

        const float exposure[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
        // r4_rendertarget_phase_combine.cpp:299-316 renders this pass with the
        // blend and the mask of blender_combine.cpp:16-18:
        //   r_Pass(..., TRUE, D3DBLEND_INVSRCALPHA, D3DBLEND_SRCALPHA)
        //   r_Stencil(TRUE, D3DCMP_LESSEQUAL, 0xff, 0x00) / r_StencilRef(0x01)
        // and :178 sets the same mask on the state before it. Both are load-bearing
        // for the sky, which the reference draws into this very pair at :166 / :170:
        //   * the stencil ("ref <= stencil", i.e. StencilMaskLit) rejects every pixel
        //     no G-buffer writer covered, which is where the sky's LEQUAL depth test
        //     left rt_Generic_0 alone - so the combine never overwrites the sky;
        //   * the blend is src * (1 - skyblend) + dst * skyblend, and skyblend is what
        //     combine_1.ps:214-215 puts in o.low.a / o.high.a (skyblend = saturate(fog
        //     * fog), :204). At skyblend 0 the pixel is the pass's own output, and as
        //     the fog saturates the fogged geometry hands over to what the sky left in
        //     the target. Without either half the sky cannot survive this pass, which
        //     is why the port's combine used to be opaque and why kSkyView had to sit
        //     in the G-buffer block.
        StencilMaskLit();
        bgfx_set_state(BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A |
            BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_INV_SRC_ALPHA, BGFX_STATE_BLEND_SRC_ALPHA), 0);
        bgfx_set_transient_vertex_buffer(0, &tvb, 0, 3);
        SetEnvironmentUniforms();
        bgfx_set_texture(0, s_hdrSampler, GetLitTexture(), 0);
        bgfx_set_texture(1, s_tonemapSampler, tonemap, 0);
        bgfx_set_texture(2, s_positionSampler, GetPositionTexture(), 0);
        bgfx_set_uniform(s_exposure, exposure, 1);
        bgfx_submit(kCombineView, s_combineProgram, 0, BGFX_DISCARD_ALL);
        // The lit mask is the last stencil state of the sky+combine block: the bloom
        // chain and everything after it is a full-screen pass that has to run over the
        // sky pixels the mask just rejected.
        StencilOff();
        return true;
    }

    // combine_2_naa (AXR r4_rendertarget_phase_combine.cpp:557-657,
    // blender_combine.cpp:63-160): the LATER reference combine pass, the one the
    // bloom chain exists for. It reads the low channel combine_1 left in
    // rt_Generic_0 as s_image (:65), rt_Bloom_1 as s_bloom
    // (blender_bloom_build.cpp:22-35) and the distortion mask as s_distort (:125),
    // then produces the final LDR image. It therefore runs AFTER phase_bloom and
    // AFTER the distort fill (:411-437) - the reference's own order, and the reason
    // the two combines are separate shaders here.
    bool CombinePass2(uint16_t _width, uint16_t _height)
    {
        if (!IsReady() || !EnsureCombine2Program() || !bgfxIsValid(s_hdrGeneric0))
            return false;
        if (_width == 0 || _height == 0)
            return false;

        struct Vertex
        {
            float x, y, z, u, v;
        };
        const Vertex vertices[3] =
        {
            { -1.0f, -1.0f, 0.0f, 0.0f, 1.0f },
            {  3.0f, -1.0f, 0.0f, 2.0f, 1.0f },
            { -1.0f,  3.0f, 0.0f, 0.0f, -1.0f },
        };

        // With SMAA ready the combine feeds the SMAA input target and the
        // resolve pass presents to the backbuffer; otherwise combine presents
        // directly (SMAAPass then draws nothing), so the frame stays intact.
        // (No ternary: bgfx frame-buffer handles are structs, not scalars.)
        // LDR rt_Color (phase_combine.cpp:562): with phase_pp present the
        // combine output is an intermediate even without SMAA - PpPass presents
        // to the backbuffer. Falls back to the backbuffer when s_color is down
        // so the frame stays intact (PpPass then draws nothing).
        if (IsSmaaReady(_width, _height))
            bgfx_set_view_frame_buffer(kCombine2View, s_smaaInputFb);
        else if (EnsurePpTargets(_width, _height))
            bgfx_set_view_frame_buffer(kCombine2View, s_colorFb);
        else
            bgfx_set_view_frame_buffer(kCombine2View, BGFX_INVALID_HANDLE);
        bgfx_set_view_rect(kCombine2View, 0, 0, _width, _height);
        bgfx_set_view_clear(kCombine2View, BGFX_CLEAR_NONE, 0, 1.0f, 0);
        bgfx_set_view_mode(kCombine2View, BGFX_VIEW_MODE_SEQUENTIAL);
        bgfx_set_view_transform(kCombine2View, Device.mView.m, Device.mProject.m);
        bgfx_touch(kCombine2View);

        bgfx_transient_vertex_buffer_t tvb;
        bgfx_alloc_transient_vertex_buffer(&tvb, 3, &s_combineLayout);
        if (!tvb.data)
            return false;
        std::memcpy(tvb.data, vertices, sizeof(vertices));

        bgfx_set_state(BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A, 0);
        bgfx_set_transient_vertex_buffer(0, &tvb, 0, 3);
        // s_image = rt_Generic_0 (blender_combine.cpp:65): the low channel combine_1
        // wrote one pass ago, plus whatever forward geometry landed on it since.
        bgfx_set_texture(0, s_combine2ImageSampler, s_hdrGeneric0, 0);
        bgfx_set_texture(2, s_positionSampler, GetPositionTexture(), 0);
        const bgfx_texture_handle_t bloom = GetBloomTexture();
        if (bgfxIsValid(bloom))
            bgfx_set_texture(3, s_bloomSampler, bloom, 0);
        // The distortion mask (AXR s_distort -> r2_RT_generic1,
        // blender_combine.cpp:125/:152): the distort target when the pass ran,
        // the neutral 1x1 127,127,0,127 otherwise - the reference clear value
        // on a frame with no distort geometry
        // (r4_rendertarget_phase_combine.cpp:419-423). The sampler is always
        // bound: with the neutral the combine math is a no-op by construction.
        const bgfx_texture_handle_t distort = GetDistortTexture();
        if (bgfxIsValid(distort))
            bgfx_set_texture(4, s_distortSampler, distort, 0);
        // combine_2 tail (r4_rendertarget_phase_combine.cpp:95-114,
        // combine_2_naa.ps:97-98,152-155,173-174): motion matrices, blur scale,
        // post-screen switches, img/cg grading, r_color_drag. The port renders
        // MAIN_VIEWPORT only, so Matrix_previous always advances (no
        // SECONDARY_WEAPON_SCOPE branch) and isSecondVPActive is 0.
        {
            static Fmatrix m_saved_viewproj;
            Fmatrix m_invview;
            m_invview.invert(Device.mView);
            Fmatrix m_prev;
            m_prev.mul(m_saved_viewproj, m_invview); // Matrix_previous
            Fmatrix m_cur;
            m_cur.set(Device.mProject); // Matrix_current
            m_saved_viewproj.set(Device.mFullTransform);
            bgfx_set_uniform(s_mCurrent, m_cur.m, 1);
            bgfx_set_uniform(s_mPrevious, m_prev.m, 1);
            // m_blur_scale = (ps_r2_mblur / 2) * !cubemap, div 12 (mblur.h:15).
            // ScreenshotImpl is a no-op in the port, so the cubemap factor is 1.
            const float scale = (ps_r2_mblur / 2.f) / 12.f;
            const float mblur[4] = { scale, -scale, 0.0f, 0.0f };
            bgfx_set_uniform(s_mBlur, mblur, 1);
            // R_FLAG_VIGNETTE/R_FLAG_FILM_GRAIN both default off
            // (xrRender_console.cpp:363-367); the port carries no postscreen
            // flags yet, so the factors stay off.
            const float ppflags[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
            bgfx_set_uniform(s_ppFlags, ppflags, 1);
            // pp_img_corrections/pp_img_cg defaults (xrRender_console.cpp:411-414).
            const float ppimg[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
            bgfx_set_uniform(s_ppImg, ppimg, 1);
            const float ppcg[4] = { 0.5f, 0.5f, 0.5f, 1.0f };
            bgfx_set_uniform(s_ppCg, ppcg, 1);
            // ps_color_grading default (xrRender_console.cpp:355); the weather
            // fold has no port counterpart yet.
            const float drag[4] = { 1.0f, 1.0f, 1.0f, 0.0f };
            bgfx_set_uniform(s_colorDrag, drag, 1);
        }
        bgfx_submit(kCombine2View, s_combine2Program, 0, BGFX_DISCARD_ALL);
        return true;
    }

    void DestroySmaaTargets()
    {
        if (bgfxIsValid(s_smaaInputFb))
            bgfx_destroy_frame_buffer(s_smaaInputFb);
        if (bgfxIsValid(s_forwardFb))
            bgfx_destroy_frame_buffer(s_forwardFb);
        if (bgfxIsValid(s_smaaEdgesFb))
            bgfx_destroy_frame_buffer(s_smaaEdgesFb);
        if (bgfxIsValid(s_smaaBlendFb))
            bgfx_destroy_frame_buffer(s_smaaBlendFb);
        s_smaaInputFb = BGFX_INVALID_HANDLE;
        s_forwardFb = BGFX_INVALID_HANDLE;
        s_smaaEdgesFb = BGFX_INVALID_HANDLE;
        s_smaaBlendFb = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_smaaInput))
            bgfx_destroy_texture(s_smaaInput);
        if (bgfxIsValid(s_smaaEdges))
            bgfx_destroy_texture(s_smaaEdges);
        if (bgfxIsValid(s_smaaBlend))
            bgfx_destroy_texture(s_smaaBlend);
        s_smaaInput = BGFX_INVALID_HANDLE;
        s_smaaEdges = BGFX_INVALID_HANDLE;
        s_smaaBlend = BGFX_INVALID_HANDLE;
        s_smaaWidth = 0;
        s_smaaHeight = 0;
    }

    void DestroySmaaPrograms()
    {
        if (bgfxIsValid(s_smaaEdgeProgram))
            bgfx_destroy_program(s_smaaEdgeProgram);
        if (bgfxIsValid(s_smaaBlendProgram))
            bgfx_destroy_program(s_smaaBlendProgram);
        if (bgfxIsValid(s_smaaResolveProgram))
            bgfx_destroy_program(s_smaaResolveProgram);
        s_smaaEdgeProgram = BGFX_INVALID_HANDLE;
        s_smaaBlendProgram = BGFX_INVALID_HANDLE;
        s_smaaResolveProgram = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_smaaImage))
            bgfx_destroy_uniform(s_smaaImage);
        if (bgfxIsValid(s_smaaEdgesU))
            bgfx_destroy_uniform(s_smaaEdgesU);
        if (bgfxIsValid(s_smaaArea))
            bgfx_destroy_uniform(s_smaaArea);
        if (bgfxIsValid(s_smaaSearch))
            bgfx_destroy_uniform(s_smaaSearch);
        if (bgfxIsValid(s_smaaBlendU))
            bgfx_destroy_uniform(s_smaaBlendU);
        if (bgfxIsValid(s_smaaMetrics))
            bgfx_destroy_uniform(s_smaaMetrics);
        s_smaaImage = BGFX_INVALID_HANDLE;
        s_smaaEdgesU = BGFX_INVALID_HANDLE;
        s_smaaArea = BGFX_INVALID_HANDLE;
        s_smaaSearch = BGFX_INVALID_HANDLE;
        s_smaaBlendU = BGFX_INVALID_HANDLE;
        s_smaaMetrics = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_smaaAreaTex))
            bgfx_destroy_texture(s_smaaAreaTex);
        if (bgfxIsValid(s_smaaSearchTex))
            bgfx_destroy_texture(s_smaaSearchTex);
        s_smaaAreaTex = BGFX_INVALID_HANDLE;
        s_smaaSearchTex = BGFX_INVALID_HANDLE;
    }

    bool EnsureSmaaTextures()
    {
        if (bgfxIsValid(s_smaaAreaTex) && bgfxIsValid(s_smaaSearchTex))
            return true;
        unsigned int w = 0, h = 0;
        if (!bgfxIsValid(s_smaaAreaTex))
        {
            if (!bgfxLoadWorldTexture("shaders\\smaa_area_tex_dx10", s_smaaAreaTex, w, h) &&
                !bgfxLoadWorldTexture("shaders\\smaa_area_tex_dx9", s_smaaAreaTex, w, h))
            {
                LogError("[BGFX] SMAA area texture load failed, SMAA disabled");
                return false;
            }
            LogInfo("[BGFX] SMAA area texture %ux%u", w, h);
        }
        if (!bgfxIsValid(s_smaaSearchTex))
        {
            if (!bgfxLoadWorldTexture("shaders\\smaa_search_tex", s_smaaSearchTex, w, h))
            {
                LogError("[BGFX] SMAA search texture load failed, SMAA disabled");
                return false;
            }
            LogInfo("[BGFX] SMAA search texture %ux%u", w, h);
        }
        return bgfxIsValid(s_smaaAreaTex) && bgfxIsValid(s_smaaSearchTex);
    }

    bool EnsureSmaaPrograms()
    {
        if (bgfxIsValid(s_smaaEdgeProgram) && bgfxIsValid(s_smaaBlendProgram) &&
            bgfxIsValid(s_smaaResolveProgram) && bgfxIsValid(s_smaaImage) &&
            bgfxIsValid(s_smaaEdgesU) && bgfxIsValid(s_smaaArea) &&
            bgfxIsValid(s_smaaSearch) && bgfxIsValid(s_smaaBlendU) &&
            bgfxIsValid(s_smaaMetrics))
            return true;
        DestroySmaaPrograms();
        if (!s_combineLayoutReady)
        {
            LogError("[BGFX] SMAA needs the combine vertex layout");
            return false;
        }
        s_smaaEdgeProgram = BuildProgram("stub_screen_space_vs.sc", "smaa_edge_detect_ps.sc");
        s_smaaBlendProgram = BuildProgram("stub_screen_space_vs.sc", "smaa_neighbour_blend_ps.sc");
        s_smaaResolveProgram = BuildProgram("stub_screen_space_vs.sc", "smaa_bweight_calc_ps.sc");
        s_smaaImage = bgfx_create_uniform("s_smaaImage", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_smaaEdgesU = bgfx_create_uniform("s_smaaEdges", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_smaaArea = bgfx_create_uniform("s_smaaArea", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_smaaSearch = bgfx_create_uniform("s_smaaSearch", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_smaaBlendU = bgfx_create_uniform("s_smaaBlend", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_smaaMetrics = bgfx_create_uniform("u_smaaMetrics", BGFX_UNIFORM_TYPE_VEC4, 1);
        if (!bgfxIsValid(s_smaaEdgeProgram) || !bgfxIsValid(s_smaaBlendProgram) ||
            !bgfxIsValid(s_smaaResolveProgram) || !bgfxIsValid(s_smaaImage) ||
            !bgfxIsValid(s_smaaEdgesU) || !bgfxIsValid(s_smaaArea) ||
            !bgfxIsValid(s_smaaSearch) || !bgfxIsValid(s_smaaBlendU) ||
            !bgfxIsValid(s_smaaMetrics))
        {
            LogError("[BGFX] SMAA program build failed");
            DestroySmaaPrograms();
            return false;
        }
        LogInfo("[BGFX] SMAA programs created: %u %u %u",
            s_smaaEdgeProgram.idx, s_smaaBlendProgram.idx, s_smaaResolveProgram.idx);
        return true;
    }

    bool EnsureSmaaTargets(uint16_t _width, uint16_t _height)
    {
        if (bgfxIsValid(s_smaaInputFb) && bgfxIsValid(s_smaaEdgesFb) &&
            bgfxIsValid(s_smaaBlendFb) && s_smaaWidth == _width && s_smaaHeight == _height)
            return true;
        DestroySmaaTargets();
        if (_width == 0 || _height == 0)
            return false;
        const uint64_t flags = BGFX_TEXTURE_RT | BGFX_TEXTURE_U_CLAMP | BGFX_TEXTURE_V_CLAMP;
        s_smaaInput = bgfx_create_texture_2d(_width, _height, false, 1, BGFX_TEXTURE_FORMAT_RGBA8, flags, nullptr, 0);
        s_smaaEdges = bgfx_create_texture_2d(_width, _height, false, 1, BGFX_TEXTURE_FORMAT_RGBA8, flags, nullptr, 0);
        s_smaaBlend = bgfx_create_texture_2d(_width, _height, false, 1, BGFX_TEXTURE_FORMAT_RGBA8, flags, nullptr, 0);
        if (!bgfxIsValid(s_smaaInput) || !bgfxIsValid(s_smaaEdges) || !bgfxIsValid(s_smaaBlend))
        {
            LogError("[BGFX] SMAA target texture create failed (%ux%u)", _width, _height);
            DestroySmaaTargets();
            return false;
        }
        bgfx_texture_handle_t aIn[] = { s_smaaInput };
        bgfx_texture_handle_t aEd[] = { s_smaaEdges };
        bgfx_texture_handle_t aBl[] = { s_smaaBlend };
        s_smaaInputFb = bgfx_create_frame_buffer_from_handles(1, aIn, true);
        s_smaaEdgesFb = bgfx_create_frame_buffer_from_handles(1, aEd, true);
        s_smaaBlendFb = bgfx_create_frame_buffer_from_handles(1, aBl, true);
        if (!bgfxIsValid(s_smaaInputFb) || !bgfxIsValid(s_smaaEdgesFb) || !bgfxIsValid(s_smaaBlendFb))
        {
            LogError("[BGFX] SMAA target framebuffer create failed (%ux%u)", _width, _height);
            DestroySmaaTargets();
            return false;
        }
        s_smaaWidth = _width;
        s_smaaHeight = _height;
        LogInfo("[BGFX] SMAA targets created: %ux%u", _width, _height);
        return true;
    }

    bool IsSmaaReady(uint16_t _width, uint16_t _height)
    {
        return EnsureSmaaTargets(_width, _height) && EnsureSmaaPrograms() && EnsureSmaaTextures();
    }

    // Binds the fullscreen triangle + metrics for an SMAA pass. Textures are
    // bound by the caller AFTER this and BEFORE the single submit (bgfx
    // snapshots uniforms/textures at submit, like SubmitBloomPass).
    static bool SetupSmaaDraw(uint16_t _width, uint16_t _height)
    {
        bgfx_transient_vertex_buffer_t tvb;
        bgfx_alloc_transient_vertex_buffer(&tvb, 3, &s_combineLayout);
        if (!tvb.data)
            return false;
        static const float verts[3][5] =
        {
            { -1.0f, -1.0f, 0.0f, 0.0f, 1.0f },
            { 3.0f, -1.0f, 0.0f, 2.0f, 1.0f },
            { -1.0f, 3.0f, 0.0f, 0.0f, -1.0f },
        };
        std::memcpy(tvb.data, verts, sizeof(verts));

        const float metrics[4] = { 1.0f / _width, 1.0f / _height, (float)_width, (float)_height };
        bgfx_set_state(BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A, 0);
        bgfx_set_transient_vertex_buffer(0, &tvb, 0, 3);
        bgfx_set_uniform(s_smaaMetrics, metrics, 1);
        return true;
    }

    static void SetupSmaaView(bgfx_view_id_t _view, bgfx_frame_buffer_handle_t _fb,
        uint16_t _width, uint16_t _height, bool _clear)
    {
        bgfx_set_view_frame_buffer(_view, _fb);
        bgfx_set_view_rect(_view, 0, 0, _width, _height);
        bgfx_set_view_clear(_view, _clear ? BGFX_CLEAR_COLOR : BGFX_CLEAR_NONE, 0, 1.0f, 0);
        bgfx_set_view_mode(_view, BGFX_VIEW_MODE_SEQUENTIAL);
        bgfx_set_view_transform(_view, s_identity, s_identity);
        bgfx_touch(_view);
    }

    bool SMAAPass(uint16_t _width, uint16_t _height)
    {
        if (!IsReady() || _width == 0 || _height == 0)
            return false;
        // The reference gate, r4_rendertarget_phase_combine.cpp:469-475:
        //   //SMAA
        //   if (r2_aa_mode == 4) { PIX_EVENT(SMAA); phase_smaa(); RCache.set_Stencil(FALSE); }
        // r2_aa_mode is the post-AA selector (xrRender_console.cpp:21, :1280): 2 FXAA,
        // 3 DLAA, 4 SMAA. This pass used to run unconditionally, which made AA
        // impossible to turn off and would have collided with FXAA once that pass
        // landed; the switch now picks exactly one, as in the reference.
        if (r2_aa_mode != 4)
            return false;
        if (!IsSmaaReady(_width, _height))
            return false;
        const uint64_t pointFlags =
            BGFX_SAMPLER_MIN_POINT | BGFX_SAMPLER_MAG_POINT | BGFX_SAMPLER_MIP_POINT;
        // Pass 0 (rendertarget_phase_smaa.cpp:19-36): edge detect on the combine
        // LDR output, point sampling (SMAASamplePoint), cleared to 0 like the
        // reference ClearRenderTargetView. Stencil optimisation skipped (same output).
        // The input is the drops target when PhaseRainDrops ran - the rain drops
        // refract the finished combine LDR ahead of SMAA (see RainDropsPass).
        // The input is the chain head the reference finds in rt_Generic_0 at this
        // point - the HUD block's output when it ran (see HudPass), else the rain
        // drops target, else the sunshafts output.
        SetupSmaaView(kSmaaEdgeView, s_smaaEdgesFb, _width, _height, true);
        if (!SetupSmaaDraw(_width, _height))
            return false;
        bgfx_set_texture(0, s_smaaImage, GetHudOutput(), pointFlags);
        bgfx_submit(kSmaaEdgeView, s_smaaEdgeProgram, 0, BGFX_DISCARD_ALL);
        // Pass 1 (:38-57): blend weights from edges + area (linear) + search (point).
        SetupSmaaView(kSmaaBlendView, s_smaaBlendFb, _width, _height, true);
        if (!SetupSmaaDraw(_width, _height))
            return false;
        bgfx_set_texture(0, s_smaaEdgesU, s_smaaEdges, 0);
        bgfx_set_texture(1, s_smaaArea, s_smaaAreaTex, 0);
        bgfx_set_texture(2, s_smaaSearch, s_smaaSearchTex, pointFlags);
        bgfx_submit(kSmaaBlendView, s_smaaBlendProgram, 0, BGFX_DISCARD_ALL);
        // Pass 2 (:60-76): neighbourhood blend of the combine image, linear.
        // Into s_color (rt_Color): PpPass presents to the backbuffer from
        // there. Falls back to the backbuffer when s_color is down (PpPass
        // then draws nothing and the frame stays intact as before).
        // Same chain head as the edge pass above.
        if (EnsurePpTargets(_width, _height))
            SetupSmaaView(kSmaaResolveView, s_colorFb, _width, _height, false);
        else
            SetupSmaaView(kSmaaResolveView, BGFX_INVALID_HANDLE, _width, _height, false);
        if (!SetupSmaaDraw(_width, _height))
            return false;
        bgfx_set_texture(0, s_smaaImage, GetHudOutput(), 0);
        bgfx_set_texture(1, s_smaaBlendU, s_smaaBlend, 0);
        bgfx_submit(kSmaaResolveView, s_smaaResolveProgram, 0, BGFX_DISCARD_ALL);
        return true;
    }

    // The three screen-space blocks whose .sc files the port already ships and
    // whose C++ did not call: the Anomaly indirect light (phase_ssfx_il), the
    // Holger depth of field (phase_dof) and the Anomaly bloom (phase_ssfx_bloom).
    //
    // All three live in phase_combine, and the port's ps_r4_shaders_flags is
    // { R4FLAG_ES_ADDON } (xrRender_console.cpp:406), so each is gated exactly as
    // the reference gates it and is therefore off by default. Every pass returns
    // false rather than drawing something approximate, so a missing target or
    // program leaves the frame exactly as it was before the pass existed.
    //
    // All three draw the same fullscreen triangle out of stub_screen_space: the
    // reference's own quad is four vertices through combine_1.vs (the FVF::TL
    // pv->set() run every phase repeats), which covers the same rectangle - the
    // same substitution SSAOPass and SubmitSunshafts already make.
    bgfx_vertex_layout_t s_ssfxLayout;
    bool s_ssfxLayoutReady = false;

    bool EnsureSsfxLayout()
    {
        if (s_ssfxLayoutReady)
            return true;
        bgfx_vertex_layout_begin(&s_ssfxLayout, bgfx_get_renderer_type());
        bgfx_vertex_layout_add(&s_ssfxLayout, BGFX_ATTRIB_POSITION, 3, BGFX_ATTRIB_TYPE_FLOAT, false, false);
        bgfx_vertex_layout_add(&s_ssfxLayout, BGFX_ATTRIB_TEXCOORD0, 2, BGFX_ATTRIB_TYPE_FLOAT, false, false);
        bgfx_vertex_layout_end(&s_ssfxLayout);
        s_ssfxLayoutReady = true;
        return true;
    }

    bool AllocSsfxTriangle(bgfx_transient_vertex_buffer_t& _tvb)
    {
        if (!EnsureSsfxLayout())
            return false;
        bgfx_alloc_transient_vertex_buffer(&_tvb, 3, &s_ssfxLayout);
        if (!_tvb.data)
            return false;
        struct Vertex
        {
            float x, y, z, u, v;
        };
        const Vertex vertices[3] =
        {
            { -1.0f, -1.0f, 0.0f, 0.0f, 1.0f },
            {  3.0f, -1.0f, 0.0f, 2.0f, 1.0f },
            { -1.0f,  3.0f, 0.0f, 0.0f, -1.0f },
        };
        std::memcpy(_tvb.data, vertices, sizeof(vertices));
        bgfx_set_state(BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A, 0);
        bgfx_set_transient_vertex_buffer(0, &_tvb, 0, 3);
        return true;
    }

    // Binds the target, the rect and the transform, then submits. None of the three
    // phases clears its target: every draw of each chain overwrites the whole
    // rectangle (the reference has no Clear in phase_ssfx_il, phase_dof or
    // phase_ssfx_bloom either). _transform is the pair the caller wants; the three
    // passes pass s_identity except ssfx_il, whose shaders read the predefined
    // u_proj / u_view.
    bool SubmitSsfxPass(bgfx_view_id_t _view, bgfx_frame_buffer_handle_t _fb,
        bgfx_program_handle_t _program, uint16_t _width, uint16_t _height,
        const float* _viewXform = nullptr, const float* _projXform = nullptr)
    {
        bgfx_set_view_frame_buffer(_view, _fb);
        bgfx_set_view_rect(_view, 0, 0, _width, _height);
        bgfx_set_view_clear(_view, BGFX_CLEAR_NONE, 0, 1.0f, 0);
        bgfx_set_view_mode(_view, BGFX_VIEW_MODE_SEQUENTIAL);
        bgfx_set_view_transform(_view,
            _viewXform ? _viewXform : s_identity,
            _projXform ? _projXform : s_identity);
        bgfx_touch(_view);
        bgfx_transient_vertex_buffer_t tvb;
        if (!AllocSsfxTriangle(tvb))
            return false;
        bgfx_submit(_view, _program, 0, BGFX_DISCARD_ALL);
        return true;
    }

    // A 1x1 constant the passes fall back to when the reference's producer of a
    // texture does not exist in this port - the same idea as GetSsaoTexture's
    // neutral 1x1: the value has to be the one the shader itself would read on a
    // frame where nothing wrote that target.
    bgfx_texture_handle_t GetSsfxBlack()
    {
        static bgfx_texture_handle_t s_black = BGFX_INVALID_HANDLE;
        if (!bgfxIsValid(s_black))
        {
            const uint64_t flags = BGFX_TEXTURE_U_CLAMP | BGFX_TEXTURE_V_CLAMP |
                BGFX_TEXTURE_MIN_POINT | BGFX_TEXTURE_MAG_POINT | BGFX_TEXTURE_MIP_POINT;
            const float zero[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
            const uint32_t bytes = (uint32_t)sizeof(zero);
            const bgfx_memory_t* mem = bgfx_copy(zero, bytes);
            s_black = bgfx_create_texture_2d(1, 1, false, 1, BGFX_TEXTURE_FORMAT_RGBA8, flags, mem, 0);
            if (!bgfxIsValid(s_black))
            {
                s_black = BGFX_INVALID_HANDLE;
                return BGFX_INVALID_HANDLE;
            }
        }
        return s_black;
    }

    void DestroySsfxTarget(bgfx_texture_handle_t& _tex, bgfx_frame_buffer_handle_t& _fb)
    {
        if (bgfxIsValid(_fb))
            bgfx_destroy_frame_buffer(_fb);
        _fb = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(_tex))
            bgfx_destroy_texture(_tex);
        _tex = BGFX_INVALID_HANDLE;
    }

    bool CreateSsfxTarget(bgfx_texture_handle_t& _tex, bgfx_frame_buffer_handle_t& _fb,
        uint16_t _w, uint16_t _h, bgfx_texture_format_t _format)
    {
        const uint64_t flags = BGFX_TEXTURE_RT | BGFX_TEXTURE_U_CLAMP | BGFX_TEXTURE_V_CLAMP;
        _tex = bgfx_create_texture_2d(_w, _h, false, 1, _format, flags, nullptr, 0);
        if (!bgfxIsValid(_tex))
        {
            _tex = BGFX_INVALID_HANDLE;
            return false;
        }
        bgfx_texture_handle_t attachment[1] = { _tex };
        _fb = bgfx_create_frame_buffer_from_handles(1, attachment, true);
        if (!bgfxIsValid(_fb))
        {
            _fb = BGFX_INVALID_HANDLE;
            bgfx_destroy_texture(_tex);
            _tex = BGFX_INVALID_HANDLE;
            return false;
        }
        return true;
    }

    // Row-major 4x4 multiply, the D3DXMatrixMultiply(out, a, b) convention - the
    // shape SunMul above implements, spelled out here so this block does not reach
    // into the sun pass's types.
    void SsfxMul16(float* _dst, const float* _a, const float* _b)
    {
        float r[16];
        for (int i = 0; i < 4; ++i)
        {
            for (int j = 0; j < 4; ++j)
            {
                float s = 0.0f;
                for (int k = 0; k < 4; ++k)
                    s += _a[k * 4 + j] * _b[i * 4 + k];
                r[i * 4 + j] = s;
            }
        }
        std::memcpy(_dst, r, sizeof(r));
    }

    // =====================================================================
    // SSFX indirect light - CRenderTarget::phase_ssfx_il
    // (r4_rendertarget_phase_ssao.cpp:163-300).
    //
    // The reference's five draws, in order:
    //   :201-209  the IL itself (ssfx_il.ps, element 3 of CBlender_ssfx_ao) into
    //             rt_ssfx_temp2 at w/ScaleFactor x h/ScaleFactor, the viewport set
    //             to that size at :180
    //   :210      CopyResource(rt_ssfx_temp2 -> rt_ssfx_il): the history is this
    //             frame's UNBLURRED IL
    //   :232-240  blur 1, element 4, rt_ssfx_temp2 -> rt_ssfx_temp3, blur_setup.y 0.25
    //   :253-261  blur 2, element 5, rt_ssfx_temp3 -> rt_ssfx_temp2, 0.5
    //   :274-282  blur 3, element 4, rt_ssfx_temp2 -> rt_ssfx_temp3, 0.75
    //   :294-302  blur 4, element 5, rt_ssfx_temp3 -> rt_ssfx_temp2, 1.0
    // so the phase ends in rt_ssfx_temp2, which blender_combine.cpp:45 binds to the
    // combine as ssfx_il.
    //
    // The rt_ssfx_il history needs two textures here instead of a CopyResource:
    // bgfx's C API in this port has no blit (bgfx_capi.h exposes none), and the IL
    // draw both reads and writes at the same size, so the pair is double buffered -
    // the IL reads the previous frame's slot and writes this frame's, and the index
    // flips at the end of the phase. The value the reference copies is therefore the
    // same one, one frame later. The blur pair is separate storage for the same
    // reason: the history has to keep holding the UNBLURRED value while the blurs run.
    // =====================================================================
    bgfx_program_handle_t s_ilProgram = BGFX_INVALID_HANDLE;
    bgfx_program_handle_t s_ilBlurProgram = BGFX_INVALID_HANDLE;
    bgfx_program_handle_t s_copyProgram = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_ilPosSampler = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_ilGbufSampler = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_ilAccumSampler = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_ilHistorySampler = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_ilPrevPosSampler = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_ilJitterSampler = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_ilAoSetup = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_ilSetup2 = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_ilMatrixCurrent[4] =
        { BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE };
    bgfx_uniform_handle_t s_ilMatrixPrevious[4] =
        { BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE };
    bgfx_uniform_handle_t s_ilTimer = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_ilBlurImage = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_ilBlurSetup = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_prevPosGeneric = BGFX_INVALID_HANDLE;
    bgfx_texture_handle_t s_ilUnb[2] = { BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE };
    bgfx_frame_buffer_handle_t s_ilUnbFb[2] = { BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE };
    bgfx_texture_handle_t s_ilTemp2 = BGFX_INVALID_HANDLE;
    bgfx_frame_buffer_handle_t s_ilTemp2Fb = BGFX_INVALID_HANDLE;
    bgfx_texture_handle_t s_ilTemp3 = BGFX_INVALID_HANDLE;
    bgfx_frame_buffer_handle_t s_ilTemp3Fb = BGFX_INVALID_HANDLE;
    bgfx_texture_handle_t s_ilPrevPos = BGFX_INVALID_HANDLE;
    bgfx_frame_buffer_handle_t s_ilPrevPosFb = BGFX_INVALID_HANDLE;
    uint16_t s_ilWidth = 0;
    uint16_t s_ilHeight = 0;
    u32 s_ilIndex = 0;
    // r4_rendertarget.h:169 Matrix_previous / Matrix_current, filled at
    // r4_rendertarget_phase_combine.cpp:106-108:
    //   Matrix_previous.mul(m_saved_viewproj, m_invview);  // previous frame's VP
    //   Matrix_current.set(Device.mProject);              // this frame's projection
    //   m_saved_viewproj.set(Device.mFullTransform);
    // The port has no Matrix_previous pair, so m_saved_viewproj is kept here and the
    // invert is of the CURRENT view, exactly as in the reference.
    float s_ilSavedViewProj[16] = {};
    bool s_ilHasSavedViewProj = false;

    void DestroySsfxIl()
    {
        for (int i = 0; i < 2; ++i)
            DestroySsfxTarget(s_ilUnb[i], s_ilUnbFb[i]);
        DestroySsfxTarget(s_ilTemp2, s_ilTemp2Fb);
        DestroySsfxTarget(s_ilTemp3, s_ilTemp3Fb);
        DestroySsfxTarget(s_ilPrevPos, s_ilPrevPosFb);
        s_ilWidth = 0;
        s_ilHeight = 0;
        s_ilIndex = 0;
        s_ilHasSavedViewProj = false;
        if (bgfxIsValid(s_ssfxIlFallback))
            bgfx_destroy_texture(s_ssfxIlFallback);
        s_ssfxIlFallback = BGFX_INVALID_HANDLE;
    }

    void DestroySsfxIlPrograms()
    {
        if (bgfxIsValid(s_ilProgram))
            bgfx_destroy_program(s_ilProgram);
        s_ilProgram = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_ilBlurProgram))
            bgfx_destroy_program(s_ilBlurProgram);
        s_ilBlurProgram = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_copyProgram))
            bgfx_destroy_program(s_copyProgram);
        s_copyProgram = BGFX_INVALID_HANDLE;
        bgfx_uniform_handle_t* uniforms[] =
        {
            &s_ilPosSampler, &s_ilGbufSampler, &s_ilAccumSampler, &s_ilHistorySampler,
            &s_ilPrevPosSampler, &s_ilJitterSampler, &s_ilAoSetup, &s_ilSetup2,
            &s_ilTimer, &s_ilBlurImage, &s_ilBlurSetup, &s_prevPosGeneric,
        };
        for (u32 i = 0; i < sizeof(uniforms) / sizeof(uniforms[0]); ++i)
        {
            if (bgfxIsValid(*uniforms[i]))
                bgfx_destroy_uniform(*uniforms[i]);
            *uniforms[i] = BGFX_INVALID_HANDLE;
        }
        for (int i = 0; i < 4; ++i)
        {
            if (bgfxIsValid(s_ilMatrixCurrent[i]))
                bgfx_destroy_uniform(s_ilMatrixCurrent[i]);
            s_ilMatrixCurrent[i] = BGFX_INVALID_HANDLE;
            if (bgfxIsValid(s_ilMatrixPrevious[i]))
                bgfx_destroy_uniform(s_ilMatrixPrevious[i]);
            s_ilMatrixPrevious[i] = BGFX_INVALID_HANDLE;
        }
    }

    bool EnsureSsfxIlTargets()
    {
        // ScaleFactor, r4_rendertarget_phase_ssao.cpp:174 -
        // _min(_max(ps_ssfx_il.x, 1.0f), 8.0f): the resolution divisor, the same
        // number the shader reads as ao_setup.x.
        const float scale = _min(_max(ps_ssfx_il.x, 1.0f), 8.0f);
        const u32 w = (u32)Device.dwWidth / (u32)scale;
        const u32 h = (u32)Device.dwHeight / (u32)scale;
        if (w == 0 || h == 0)
            return false;
        const uint16_t tw = (uint16_t)w;
        const uint16_t th = (uint16_t)h;
        if (bgfxIsValid(s_ilTemp2Fb) && bgfxIsValid(s_ilTemp3Fb) &&
            bgfxIsValid(s_ilUnbFb[0]) && bgfxIsValid(s_ilUnbFb[1]) &&
            s_ilWidth == tw && s_ilHeight == th)
            return true;
        DestroySsfxIl();
        // rt_ssfx_temp2 / rt_ssfx_temp3 / rt_ssfx_il, all D3DFMT_A8R8G8B8
        // (r4_rendertarget.cpp:541-542, :547).
        if (!CreateSsfxTarget(s_ilUnb[0], s_ilUnbFb[0], tw, th, BGFX_TEXTURE_FORMAT_RGBA8) ||
            !CreateSsfxTarget(s_ilUnb[1], s_ilUnbFb[1], tw, th, BGFX_TEXTURE_FORMAT_RGBA8) ||
            !CreateSsfxTarget(s_ilTemp2, s_ilTemp2Fb, tw, th, BGFX_TEXTURE_FORMAT_RGBA8) ||
            !CreateSsfxTarget(s_ilTemp3, s_ilTemp3Fb, tw, th, BGFX_TEXTURE_FORMAT_RGBA8))
        {
            LogError("[BGFX] ssfx_il target create failed");
            DestroySsfxIl();
            return false;
        }
        s_ilWidth = tw;
        s_ilHeight = th;
        return true;
    }

    bool EnsureSsfxPrevPosTarget()
    {
        // rt_ssfx_prevPos, D3DFMT_A16B16G16R16F at full resolution
        // (r4_rendertarget.cpp:548).
        if (bgfxIsValid(s_ilPrevPosFb))
            return true;
        DestroySsfxTarget(s_ilPrevPos, s_ilPrevPosFb);
        if (!CreateSsfxTarget(s_ilPrevPos, s_ilPrevPosFb, s_width, s_height, BGFX_TEXTURE_FORMAT_RGBA16F))
        {
            LogError("[BGFX] ssfx_prevPos target create failed");
            return false;
        }
        return true;
    }

    bool EnsureSsfxIlPrograms()
    {
        if (bgfxIsValid(s_ilProgram) && bgfxIsValid(s_ilBlurProgram) &&
            bgfxIsValid(s_copyProgram) && bgfxIsValid(s_ilPosSampler))
            return true;
        // blender_blur.cpp:264-285 and :287-307: both IL elements are
        // r_Pass("stub_screen_space", ...), so both take stub_screen_space_vs.sc.
        // r3/copy.ps - which blender_light_mask.cpp drives from "stub_notransform_t" -
        // is the same clip-space passthrough, so the shared screen-space VS runs it.
        s_ilProgram = BuildProgram("stub_screen_space_vs.sc", "ssfx_il_ps.sc");
        s_ilBlurProgram = BuildProgram("stub_screen_space_vs.sc", "ssfx_il_blur_ps.sc");
        s_copyProgram = BuildProgram("stub_screen_space_vs.sc", "copy_ps.sc");
        if (!bgfxIsValid(s_ilProgram) || !bgfxIsValid(s_ilBlurProgram) || !bgfxIsValid(s_copyProgram))
        {
            LogError("[BGFX] ssfx_il program build failed");
            DestroySsfxIlPrograms();
            return false;
        }
        s_ilPosSampler = bgfx_create_uniform("s_position", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_ilGbufSampler = bgfx_create_uniform("s_gbuf", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_ilAccumSampler = bgfx_create_uniform("s_accumulator", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_ilHistorySampler = bgfx_create_uniform("ssfx_ao", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_ilPrevPosSampler = bgfx_create_uniform("s_prev_pos", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_ilJitterSampler = bgfx_create_uniform("jitter0", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_ilAoSetup = bgfx_create_uniform("u_ao_setup", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_ilSetup2 = bgfx_create_uniform("u_ssfx_il_setup2", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_ilTimer = bgfx_create_uniform("u_timer", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_ilBlurImage = bgfx_create_uniform("ao_image", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_ilBlurSetup = bgfx_create_uniform("u_blur_setup", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_prevPosGeneric = bgfx_create_uniform("s_generic", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        static const char* kMatrixCurrent[4] = { "u_m_current0", "u_m_current1", "u_m_current2", "u_m_current3" };
        static const char* kMatrixPrevious[4] = { "u_m_previous0", "u_m_previous1", "u_m_previous2", "u_m_previous3" };
        for (int i = 0; i < 4; ++i)
        {
            s_ilMatrixCurrent[i] = bgfx_create_uniform(kMatrixCurrent[i], BGFX_UNIFORM_TYPE_VEC4, 1);
            s_ilMatrixPrevious[i] = bgfx_create_uniform(kMatrixPrevious[i], BGFX_UNIFORM_TYPE_VEC4, 1);
        }
        if (!bgfxIsValid(s_ilPosSampler) || !bgfxIsValid(s_ilGbufSampler) ||
            !bgfxIsValid(s_ilAccumSampler) || !bgfxIsValid(s_ilHistorySampler) ||
            !bgfxIsValid(s_ilPrevPosSampler) || !bgfxIsValid(s_ilJitterSampler) ||
            !bgfxIsValid(s_ilAoSetup) || !bgfxIsValid(s_ilSetup2) ||
            !bgfxIsValid(s_ilTimer) || !bgfxIsValid(s_ilBlurImage) ||
            !bgfxIsValid(s_ilBlurSetup) || !bgfxIsValid(s_prevPosGeneric))
        {
            LogError("[BGFX] ssfx_il uniforms create failed");
            DestroySsfxIlPrograms();
            return false;
        }
        LogInfo("[BGFX] ssfx_il programs created: il=%u blur=%u copy=%u",
            s_ilProgram.idx, s_ilBlurProgram.idx, s_copyProgram.idx);
        return true;
    }

    bool SsfxIlPass()
    {
        if (!IsReady())
            return false;
        // The reference gate, r4_rendertarget_phase_combine.cpp:131-135:
        //   if (RImplementation.o.ssfx_il && ps_ssfx_il.y > 0) { ... phase_ssfx_il(); }
        // o.ssfx_il (r4.cpp:414) is `FS.exist(r3\ssfx_il.ps)` - "the shader is
        // installed". This port ships ssfx_il_ps.sc, which is that file's
        // transcription, so that half of the gate is answered by the program's own
        // build below and the console half is what is left.
        if (!(ps_ssfx_il.y > 0.0f))
            return false;
        if (!EnsureSsfxIlTargets() || !EnsureSsfxIlPrograms() || !EnsureSsaoJitter())
            return false;
        const bgfx_texture_handle_t position = GetPositionTexture();
        const bgfx_texture_handle_t gbuf = GetGbufTexture();
        if (!bgfxIsValid(position) || !bgfxIsValid(gbuf) || !bgfxIsValid(s_hdrAccum))
            return false;

        const uint32_t cur = s_ilIndex;
        const uint32_t prev = 1u - cur;

        // ao_setup / ssfx_il_setup2, r4_rendertarget_phase_ssao.cpp:202-204 and
        // xrRender_console.cpp:1413-1414 - the whole ps_ssfx_il vector, and the
        // companion Distance / HUD / Flora vector.
        const float aoSetup[4] = { ps_ssfx_il.x, ps_ssfx_il.y, ps_ssfx_il.z, ps_ssfx_il.w };
        const float setup2[4] =
        {
            ps_ssfx_il_setup1.x, ps_ssfx_il_setup1.y, ps_ssfx_il_setup1.z, ps_ssfx_il_setup1.w,
        };
        // timers.xx, ssfx_il.ps:52 - binder_times' RDEVICE.fTimeGlobal.
        const float timer[4] = { Device.fTimeGlobal, 0.0f, 0.0f, 0.0f };

        // m_current / m_previous, :203-204, i.e. r4_rendertarget.h:169 as filled by
        // r4_rendertarget_phase_combine.cpp:106-108.
        Fmatrix invView;
        invView.invert(Device.mView);
        float matrixPrevious[16];
        if (s_ilHasSavedViewProj)
            SsfxMul16(matrixPrevious, s_ilSavedViewProj, &invView.m[0][0]);
        else
            std::memcpy(matrixPrevious, &invView.m[0][0], sizeof(matrixPrevious));
        bgfx_set_uniform(s_ilAoSetup, aoSetup, 1);
        bgfx_set_uniform(s_ilSetup2, setup2, 1);
        bgfx_set_uniform(s_ilTimer, timer, 1);
        for (int i = 0; i < 4; ++i)
        {
            bgfx_set_uniform(s_ilMatrixCurrent[i], &Device.mProject.m[i][0], 1);
            bgfx_set_uniform(s_ilMatrixPrevious[i], &matrixPrevious[i * 4], 1);
        }

        // The IL draw (:201-209). ssfx_ao is the reference's rt_ssfx_il - the
        // previous frame's unblurred IL - and s_prev_pos the rt_ssfx_prevPos the
        // refresh pass writes at the end of phase_combine. SSFX_view_to_uv
        // multiplies u_proj and the flora arm multiplies u_view (ssfx_il.ps:59,
        // :126-130), so this view carries the real camera transform, the same
        // Device.mView / Device.mProject the SSAO pass feeds.
        bgfx_set_view_frame_buffer(kSsfxIlView, s_ilUnbFb[cur]);
        bgfx_set_view_rect(kSsfxIlView, 0, 0, s_ilWidth, s_ilHeight);
        bgfx_set_view_clear(kSsfxIlView, BGFX_CLEAR_NONE, 0, 1.0f, 0);
        bgfx_set_view_mode(kSsfxIlView, BGFX_VIEW_MODE_SEQUENTIAL);
        bgfx_set_view_transform(kSsfxIlView, Device.mView.m, Device.mProject.m);
        bgfx_touch(kSsfxIlView);
        bgfx_transient_vertex_buffer_t tvb;
        if (!AllocSsfxTriangle(tvb))
            return false;
        bgfx_set_texture(0, s_ilPosSampler, position, 0);
        bgfx_set_texture(1, s_ilGbufSampler, gbuf, 0);
        bgfx_set_texture(2, s_ilAccumSampler, s_hdrAccum, 0);
        bgfx_set_texture(3, s_ilHistorySampler, s_ilUnb[prev], 0);
        bgfx_set_texture(4, s_ilPrevPosSampler, GetSsfxPrevPosTexture(), 0);
        bgfx_set_texture(5, s_ilJitterSampler, s_ssaoJitter, 0);
        bgfx_submit(kSsfxIlView, s_ilProgram, 0, BGFX_DISCARD_ALL);

        // The four blurs (:232-302). Element 4 reads rt_ssfx_temp2, element 5
        // rt_ssfx_temp3 (blender_blur.cpp:290, :301) - one .sc, and the C++ binds
        // ao_image to whichever of the two the previous step wrote. The chain starts
        // on this frame's unblurred IL and ends back in rt_ssfx_temp2.
        const bgfx_view_id_t blurView[4] =
        {
            kSsfxIlBlur1View, kSsfxIlBlur2View, kSsfxIlBlur3View, kSsfxIlBlur4View,
        };
        const float strength[4] = { 0.25f, 0.5f, 0.75f, 1.0f };
        bgfx_texture_handle_t blurSrc = s_ilUnb[cur];
        for (int i = 0; i < 4; ++i)
        {
            const bool toTemp3 = (i % 2) == 0;
            // blur_setup, r4_rendertarget_phase_ssao.cpp:233, :254, :275, :295:
            // (1, 0.25|0.5|0.75|1.0, scale_X, scale_Y), scale_X / scale_Y the IL
            // target's pixel size.
            const float blurSetup[4] =
            {
                1.0f, strength[i], float(s_ilWidth), float(s_ilHeight),
            };
            bgfx_set_uniform(s_ilBlurSetup, blurSetup, 1);
            bgfx_set_uniform(s_ilAoSetup, aoSetup, 1);
            bgfx_set_texture(0, s_ilBlurImage, blurSrc, 0);
            if (!SubmitSsfxPass(blurView[i], toTemp3 ? s_ilTemp3Fb : s_ilTemp2Fb,
                    s_ilBlurProgram, s_ilWidth, s_ilHeight))
                return false;
            blurSrc = toTemp3 ? s_ilTemp3 : s_ilTemp2;
        }

        // This frame's unblurred IL becomes next frame's history - the reference's
        // CopyResource at :210, done by flipping the double buffer.
        s_ilIndex ^= 1u;
        std::memcpy(s_ilSavedViewProj, &Device.mFullTransform.m[0][0], sizeof(s_ilSavedViewProj));
        s_ilHasSavedViewProj = true;
        return true;
    }

    bgfx_texture_handle_t GetSsfxIlTexture()
    {
        // rt_ssfx_temp2 after the fourth blur.
        if (bgfxIsValid(s_ilTemp2))
            return s_ilTemp2;
        return BGFX_INVALID_HANDLE;
    }

    bgfx_texture_handle_t GetSsfxIlHistory()
    {
        if (bgfxIsValid(s_ilUnb[0]) && bgfxIsValid(s_ilUnb[1]))
            return s_ilUnb[s_ilIndex];
        return BGFX_INVALID_HANDLE;
    }

    bool SsfxPrevPosPass()
    {
        if (!IsReady())
            return false;
        if (!EnsureSsfxPrevPosTarget() || !EnsureSsfxIlPrograms())
            return false;
        const bgfx_texture_handle_t position = GetPositionTexture();
        if (!bgfxIsValid(position))
            return false;
        // r4_rendertarget_phase_combine.cpp:369:
        //   HW.pContext->CopyResource(rt_ssfx_prevPos->pTexture->surface_get(),
        //                             rt_Position->pTexture->surface_get());
        // A full-screen point fetch of the position G-buffer into a target of its own
        // is the same copy at the same resolution - bgfx has no blit in this C API,
        // and this is what r3/copy.ps is.
        bgfx_set_view_frame_buffer(kSsfxPrevPosView, s_ilPrevPosFb);
        bgfx_set_view_rect(kSsfxPrevPosView, 0, 0, s_width, s_height);
        bgfx_set_view_clear(kSsfxPrevPosView, BGFX_CLEAR_NONE, 0, 1.0f, 0);
        bgfx_set_view_mode(kSsfxPrevPosView, BGFX_VIEW_MODE_SEQUENTIAL);
        bgfx_set_view_transform(kSsfxPrevPosView, s_identity, s_identity);
        bgfx_touch(kSsfxPrevPosView);
        bgfx_transient_vertex_buffer_t tvb;
        if (!AllocSsfxTriangle(tvb))
            return false;
        bgfx_set_texture(0, s_prevPosGeneric, position, 0);
        bgfx_submit(kSsfxPrevPosView, s_copyProgram, 0, BGFX_DISCARD_ALL);
        return true;
    }

    bgfx_texture_handle_t GetSsfxPrevPosTexture()
    {
        if (bgfxIsValid(s_ilPrevPos))
            return s_ilPrevPos;
        // The first frame, and every frame the refresh could not run: the
        // reference's own rt_ssfx_prevPos is a freshly created resource then, i.e.
        // zero, and ssfx_il.ps:157's abs(1 - P.z / prev_P.z) saturates on it.
        return GetSsfxBlack();
    }

    // =====================================================================
    // Depth of field - CRenderTarget::phase_dof
    // (xrRender/rendertarget_phase_dof.cpp:3-77, driven by blender_dof.cpp:12-38).
    //
    // Two draws in the reference: element 0 ("depth_of_field") into rt_dof, then a
    // second quad with element 1 ("post_processing") sampling r2_RT_dof and, on
    // DX11, a CopyResource back into rt_Generic_0 (:83). This port fuses them the
    // way every other pass here does - the DOF result IS the published output and
    // GetPostCombineSource() hands it to the rain drops, the flagged post block and
    // SMAA - so one view, one draw.
    //
    // GATE, r4_rendertarget_phase_combine.cpp:508-509 inside the R4FLAG_SSS_ADDON
    // block at :489:
    //   if (ps_r2_ls_flags.test(R2FLAG_DOF)) phase_dof();
    // Neither R4FLAG_SSS_ADDON nor R2FLAG_DOF is in the port's defaults
    // (xrRender_console.cpp:406 ships R4FLAG_ES_ADDON only), so the pass is off by
    // default - 1:1 with the reference build, and not forced on here.
    //
    // INPUT NOTE: s_blur_2 is r2_RT_blur2 (blender_dof.cpp:22), written by
    // phase_blur (:493) - the blur pyramid this port has not built. The pass
    // therefore samples a 1x1 black there, which is what every arm of the shader
    // that reads it multiplies by zero anyway: blur_far only matters when the near
    // arm (ssfx_wpn_dof_1.w) or the far arm (ssfx_wpn_dof_1.z) is above zero.
    // =====================================================================
    bgfx_program_handle_t s_dofProgram = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_dofImage = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_dofBlur2 = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_dofPosition = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_dofScreenRes = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_dofWpn1 = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_dofWpn2 = BGFX_INVALID_HANDLE;
    bgfx_frame_buffer_handle_t s_dofFb = BGFX_INVALID_HANDLE;
    uint16_t s_dofWidth = 0;
    uint16_t s_dofHeight = 0;

    void DestroyDof()
    {
        DestroySsfxTarget(s_dofTex, s_dofFb);
        s_dofWidth = 0;
        s_dofHeight = 0;
        s_dofRan = false;
    }

    void DestroyDofPrograms()
    {
        if (bgfxIsValid(s_dofProgram))
            bgfx_destroy_program(s_dofProgram);
        s_dofProgram = BGFX_INVALID_HANDLE;
        bgfx_uniform_handle_t* uniforms[] =
        {
            &s_dofImage, &s_dofBlur2, &s_dofPosition, &s_dofScreenRes, &s_dofWpn1, &s_dofWpn2,
        };
        for (u32 i = 0; i < sizeof(uniforms) / sizeof(uniforms[0]); ++i)
        {
            if (bgfxIsValid(*uniforms[i]))
                bgfx_destroy_uniform(*uniforms[i]);
            *uniforms[i] = BGFX_INVALID_HANDLE;
        }
    }

    bool EnsureDofTargets(uint16_t _width, uint16_t _height)
    {
        if (bgfxIsValid(s_dofFb) && s_dofWidth == _width && s_dofHeight == _height)
            return true;
        DestroyDof();
        // rt_dof, D3DFMT_A8R8G8B8 at main resolution (r4_rendertarget.cpp:494).
        if (!CreateSsfxTarget(s_dofTex, s_dofFb, _width, _height, BGFX_TEXTURE_FORMAT_RGBA8))
        {
            LogError("[BGFX] DOF target create failed");
            return false;
        }
        s_dofWidth = _width;
        s_dofHeight = _height;
        return true;
    }

    bool EnsureDofPrograms()
    {
        if (bgfxIsValid(s_dofProgram) && bgfxIsValid(s_dofImage))
            return true;
        // blender_dof.cpp:19 - r_Pass("stub_screen_space", "depth_of_field", ...).
        s_dofProgram = BuildProgram("stub_screen_space_vs.sc", "depth_of_field_ps.sc");
        if (!bgfxIsValid(s_dofProgram))
        {
            LogError("[BGFX] DOF program build failed");
            DestroyDofPrograms();
            return false;
        }
        s_dofImage = bgfx_create_uniform("s_image", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_dofBlur2 = bgfx_create_uniform("s_blur_2", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_dofPosition = bgfx_create_uniform("s_position", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_dofScreenRes = bgfx_create_uniform("u_screenRes", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_dofWpn1 = bgfx_create_uniform("u_ssfxWpnDof1", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_dofWpn2 = bgfx_create_uniform("u_ssfxWpnDof2", BGFX_UNIFORM_TYPE_VEC4, 1);
        if (!bgfxIsValid(s_dofImage) || !bgfxIsValid(s_dofBlur2) || !bgfxIsValid(s_dofPosition) ||
            !bgfxIsValid(s_dofScreenRes) || !bgfxIsValid(s_dofWpn1) || !bgfxIsValid(s_dofWpn2))
        {
            LogError("[BGFX] DOF uniforms create failed");
            DestroyDofPrograms();
            return false;
        }
        LogInfo("[BGFX] DOF program created: %u", s_dofProgram.idx);
        return true;
    }

    bool DofPass(uint16_t _width, uint16_t _height)
    {
        s_dofRan = false;
        if (!IsReady() || _width == 0 || _height == 0)
            return false;
        // The reference gate, r4_rendertarget_phase_combine.cpp:489 / :508-509.
        // ps_r4_shaders_flags is declared in xrRender, which this layer does not
        // link, so the R4FLAG_SSS_ADDON conjunct is read off kPortR4ShaderFlags -
        // the port's mirror of the reference default (see the note on that constant
        // above): R4FLAG_SSS_ADDON is off, so the block never runs, exactly as in the
        // reference build. R2FLAG_DOF IS in the port's own ps_r2_ls_flags mirror
        // (bgfxRenderCompat.cpp:77, i.e. xrRender_console.cpp:257), so that half of
        // the gate is live and would fire on its own.
        if ((kPortR4ShaderFlags & R4FLAG_SSS_ADDON) == 0)
            return false;
        if (!ps_r2_ls_flags.test(R2FLAG_DOF))
            return false;
        if (!EnsureDofTargets(_width, _height) || !EnsureDofPrograms())
            return false;
        const bgfx_texture_handle_t source = GetPostCombineSource();
        const bgfx_texture_handle_t position = GetPositionTexture();
        if (!bgfxIsValid(source) || !bgfxIsValid(position))
            return false;

        // screen_res, r_Constant("screen_res"): .xy the pixel size the CA vector
        // and ssfx_pixel_size read, .y/.x the aspect ratio at screenspace_dof.h:43.
        const float screenRes[4] =
        {
            float(_width), float(_height), 1.0f / float(_width), 1.0f / float(_height),
        };
        // ssfx_wpn_dof_1 / ssfx_wpn_dof_2, r_Constant("ssfx_wpn_dof_1"/"_2")
        // (Blender_Recorder_StandartBinding.cpp:607-621): the depth thresholds, the
        // near / far amounts and the peripheral-vision amount. Engine-side they are
        // the ps_ssfx_wpn_dof_* pair x_ray.h:82-83 declares, both zero by default
        // (x_ray.cpp:93-94) - i.e. every DOF arm off, the reference's own default.
        const float wpn1[4] =
        {
            ps_ssfx_wpn_dof_1.x, ps_ssfx_wpn_dof_1.y, ps_ssfx_wpn_dof_1.z, ps_ssfx_wpn_dof_1.w,
        };
        const float wpn2[4] = { ps_ssfx_wpn_dof_2, 0.0f, 0.0f, 0.0f };
        bgfx_set_uniform(s_dofScreenRes, screenRes, 1);
        bgfx_set_uniform(s_dofWpn1, wpn1, 1);
        bgfx_set_uniform(s_dofWpn2, wpn2, 1);

        // r2_RT_generic0 as s_image (blender_dof.cpp:21) - the head of the chain at
        // this point of the reference's phase_combine - r2_RT_P as s_position (:20)
        // and r2_RT_blur2 as s_blur_2 (:22); the last has no producer here, see the
        // block note above.
        bgfx_set_view_frame_buffer(kDofView, s_dofFb);
        bgfx_set_view_rect(kDofView, 0, 0, _width, _height);
        bgfx_set_view_clear(kDofView, BGFX_CLEAR_NONE, 0, 1.0f, 0);
        bgfx_set_view_mode(kDofView, BGFX_VIEW_MODE_SEQUENTIAL);
        bgfx_set_view_transform(kDofView, s_identity, s_identity);
        bgfx_touch(kDofView);
        bgfx_transient_vertex_buffer_t tvb;
        if (!AllocSsfxTriangle(tvb))
            return false;
        bgfx_set_texture(0, s_dofImage, source, 0);
        bgfx_set_texture(1, s_dofBlur2, GetSsfxBlack(), 0);
        bgfx_set_texture(2, s_dofPosition, position, 0);
        bgfx_submit(kDofView, s_dofProgram, 0, BGFX_DISCARD_ALL);
        s_dofRan = true;
        return true;
    }

    bgfx_texture_handle_t GetDofOutput()
    {
        if (s_dofRan && bgfxIsValid(s_dofTex))
            return s_dofTex;
        return GetPostCombineSource();
    }

    // =====================================================================
    // Anomaly bloom - CRenderTarget::phase_ssfx_bloom
    // (r4_rendertarget_phase_bloom.cpp:342-509).
    //
    // Sixteen draws, all of them r_Pass("stub_screen_space", ...)
    // (blender_bloom_build.cpp:149, :164, :199, :212, :225, :253, :262, :272,
    // :280, :289, :298, :322, :332, :342, :352, :362), so all sixteen take
    // stub_screen_space_vs.sc. There is no ssfx_bloom_vs in the reference - the five
    // pixel stages are the whole set (game_unpacked/shaders/r3/ssfx_bloom*), and the
    // port's copy of that name is a ten-line duplicate of stub_screen_space_vs.sc -
    // so nothing here references it.
    //
    //   :355-370  build            -> rt_ssfx_bloom1                    (w/2)
    //   :377-392  lens build       -> rt_ssfx_bloom_tmp4                (w/4)
    //   :397-416  lens blur 0      -> rt_ssfx_bloom_tmp4_2              (w/4)
    //   :397-416  lens blur 1      -> rt_ssfx_bloom_lens                (w/4)
    //   :427-450  downsample 0..5  -> tmp2 / tmp4 / tmp8 / tmp16 / tmp32 / tmp64
    //   :458-481  upsample 0..4    -> tmp32_2 / tmp16_2 / tmp8_2 / tmp4_2 / tmp2
    //   :486-504  combine          -> rt_ssfx_bloom1                    (w/2)
    //
    // GATE, r4_rendertarget_phase_combine.cpp:496-502: o.ssfx_bloom (the FS.exist
    // test of r4.cpp:415, answered by the five shipped .sc files) and
    // o.dx11_ss_bloom = ps_r4_shaders_flags.test(R4FLAG_SS_BLOOM) (r4.cpp:369),
    // MAIN_VIEWPORT only. R4FLAG_SS_BLOOM is not in the port's defaults
    // (xrRender_console.cpp:406 ships R4FLAG_ES_ADDON only), so the block is off by
    // default and is not forced on here.
    //
    // INPUT NOTE: s_scene is r2_RT_blur_2 (blender_bloom_build.cpp:152), the output
    // of phase_blur - the blur pyramid this port has not built. The build pass
    // samples the chain head in its place, i.e. the same image before the pyramid
    // has blurred it; that is the one input this block cannot reproduce and it is
    // called out rather than papered over. s_emissive is rt_ssfx_bloom_emissive,
    // which no pass here writes, so it reads the 1x1 black - the value that target
    // holds on a frame with no emissive geometry, which is every frame here.
    // =====================================================================
    enum
    {
        kSsfxBlBloom1 = 0,
        kSsfxBlLens,
        kSsfxBlTmp2,
        kSsfxBlTmp4,
        kSsfxBlTmp8,
        kSsfxBlTmp16,
        kSsfxBlTmp32,
        kSsfxBlTmp64,
        kSsfxBlTmp4_2,
        kSsfxBlTmp8_2,
        kSsfxBlTmp16_2,
        kSsfxBlTmp32_2,
        kSsfxBlTargetCount,
    };

    bgfx_program_handle_t s_ssfxBloomProgram = BGFX_INVALID_HANDLE;
    bgfx_program_handle_t s_ssfxBloomCombineProgram = BGFX_INVALID_HANDLE;
    bgfx_program_handle_t s_ssfxBloomDownProgram = BGFX_INVALID_HANDLE;
    bgfx_program_handle_t s_ssfxBloomUpProgram = BGFX_INVALID_HANDLE;
    bgfx_program_handle_t s_ssfxBloomFlaresProgram = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_ssfxBloomPosition = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_ssfxBloomScene = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_ssfxBloomEmissive = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_ssfxBloomLensColors = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_ssfxBloomResult = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_ssfxBloomStarburst = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_ssfxBloomLens = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_ssfxBloomLensDirt = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_ssfxBloomDown = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_ssfxBloomUp = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_ssfxBloomBlurSetup = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_ssfxBloomSetup1 = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_ssfxBloomSetup2 = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_ssfxBloomMaskControl = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_ssfxBloomScreenRes = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_ssfxBloomCamAngle = BGFX_INVALID_HANDLE;
    bgfx_texture_handle_t s_ssfxBlTex[kSsfxBlTargetCount] =
    {
        BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE,
        BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE,
        BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE,
    };
    bgfx_frame_buffer_handle_t s_ssfxBlFb[kSsfxBlTargetCount] =
    {
        BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE,
        BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE,
        BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE,
    };
    bgfx_texture_handle_t s_ssfxBlStarburstTex = BGFX_INVALID_HANDLE;
    bgfx_texture_handle_t s_ssfxBlLensDirtTex = BGFX_INVALID_HANDLE;
    bgfx_texture_handle_t s_ssfxBlLensColorsTex = BGFX_INVALID_HANDLE;
    uint16_t s_ssfxBlWidth = 0;
    uint16_t s_ssfxBlHeight = 0;
    bool s_ssfxBloomRan = false;

    // The 13 targets and their divisors, r4_rendertarget.cpp:553-565: bloom1 and the
    // tmp2..tmp64 chain are A16B16G16R16F, the lens target is A8R8G8B8, and the
    // divisor is the RtCreationParams scale.
    static const u32 kSsfxBlDivisor[kSsfxBlTargetCount] =
    {
        2,  // bloom1
        4,  // lens
        2,  // tmp2
        4,  // tmp4
        8,  // tmp8
        16, // tmp16
        32, // tmp32
        64, // tmp64
        4,  // tmp4_2
        8,  // tmp8_2
        16, // tmp16_2
        32, // tmp32_2
    };

    bool SsfxBlFormat(int _target, bgfx_texture_format_t& _format)
    {
        _format = (_target == kSsfxBlLens)
            ? BGFX_TEXTURE_FORMAT_RGBA8
            : BGFX_TEXTURE_FORMAT_RGBA16F;
        return IsTextureSupported(_format);
    }

    void DestroySsfxBloom()
    {
        for (int i = 0; i < kSsfxBlTargetCount; ++i)
            DestroySsfxTarget(s_ssfxBlTex[i], s_ssfxBlFb[i]);
        if (bgfxIsValid(s_ssfxBlStarburstTex))
            bgfx_destroy_texture(s_ssfxBlStarburstTex);
        s_ssfxBlStarburstTex = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_ssfxBlLensDirtTex))
            bgfx_destroy_texture(s_ssfxBlLensDirtTex);
        s_ssfxBlLensDirtTex = BGFX_INVALID_HANDLE;
        if (bgfxIsValid(s_ssfxBlLensColorsTex))
            bgfx_destroy_texture(s_ssfxBlLensColorsTex);
        s_ssfxBlLensColorsTex = BGFX_INVALID_HANDLE;
        s_ssfxBlWidth = 0;
        s_ssfxBlHeight = 0;
        s_ssfxBloomRan = false;
    }

    void DestroySsfxBloomPrograms()
    {
        bgfx_program_handle_t* programs[] =
        {
            &s_ssfxBloomProgram, &s_ssfxBloomCombineProgram, &s_ssfxBloomDownProgram,
            &s_ssfxBloomUpProgram, &s_ssfxBloomFlaresProgram,
        };
        for (u32 i = 0; i < sizeof(programs) / sizeof(programs[0]); ++i)
        {
            if (bgfxIsValid(*programs[i]))
                bgfx_destroy_program(*programs[i]);
            *programs[i] = BGFX_INVALID_HANDLE;
        }
        bgfx_uniform_handle_t* uniforms[] =
        {
            &s_ssfxBloomPosition, &s_ssfxBloomScene, &s_ssfxBloomEmissive,
            &s_ssfxBloomLensColors, &s_ssfxBloomResult, &s_ssfxBloomStarburst,
            &s_ssfxBloomLens, &s_ssfxBloomLensDirt, &s_ssfxBloomDown, &s_ssfxBloomUp,
            &s_ssfxBloomBlurSetup, &s_ssfxBloomSetup1, &s_ssfxBloomSetup2,
            &s_ssfxBloomMaskControl, &s_ssfxBloomScreenRes, &s_ssfxBloomCamAngle,
        };
        for (u32 i = 0; i < sizeof(uniforms) / sizeof(uniforms[0]); ++i)
        {
            if (bgfxIsValid(*uniforms[i]))
                bgfx_destroy_uniform(*uniforms[i]);
            *uniforms[i] = BGFX_INVALID_HANDLE;
        }
    }

    bool EnsureSsfxBloomTargets(uint16_t _width, uint16_t _height)
    {
        if (bgfxIsValid(s_ssfxBlFb[kSsfxBlBloom1]) && s_ssfxBlWidth == _width &&
            s_ssfxBlHeight == _height && bgfxIsValid(s_ssfxBlStarburstTex) &&
            bgfxIsValid(s_ssfxBlLensDirtTex) && bgfxIsValid(s_ssfxBlLensColorsTex))
            return true;
        DestroySsfxBloom();
        if (_width == 0 || _height == 0)
            return false;
        for (u32 i = 0; i < kSsfxBlTargetCount; ++i)
        {
            const u32 divisor = kSsfxBlDivisor[i];
            const uint16_t tw = (uint16_t)(_width / divisor);
            const uint16_t th = (uint16_t)(_height / divisor);
            if (tw == 0 || th == 0)
            {
                DestroySsfxBloom();
                return false;
            }
            bgfx_texture_format_t format;
            if (!SsfxBlFormat((int)i, format))
            {
                LogError("[BGFX] ssfx_bloom: target format %d unavailable", (int)format);
                DestroySsfxBloom();
                return false;
            }
            if (!CreateSsfxTarget(s_ssfxBlTex[i], s_ssfxBlFb[i], tw, th, format))
            {
                LogError("[BGFX] ssfx_bloom target %d create failed", (int)i);
                DestroySsfxBloom();
                return false;
            }
        }
        // The three overlay sheets, blender_bloom_build.cpp:169-172 and :202-203 -
        // the same gamedata/textures/shaders/*.dds the LUT atlas comes from.
        unsigned int lw = 0, lh = 0;
        if (!bgfxLoadWorldTexture("shaders\\starburst", s_ssfxBlStarburstTex, lw, lh) ||
            !bgfxLoadWorldTexture("shaders\\lens_dirt", s_ssfxBlLensDirtTex, lw, lh) ||
            !bgfxLoadWorldTexture("shaders\\lens_colors", s_ssfxBlLensColorsTex, lw, lh) ||
            !bgfxIsValid(s_ssfxBlStarburstTex) || !bgfxIsValid(s_ssfxBlLensDirtTex) ||
            !bgfxIsValid(s_ssfxBlLensColorsTex))
        {
            LogError("[BGFX] ssfx_bloom: starburst / lens_dirt / lens_colors missing");
            DestroySsfxBloom();
            return false;
        }
        s_ssfxBlWidth = _width;
        s_ssfxBlHeight = _height;
        return true;
    }

    bool EnsureSsfxBloomPrograms()
    {
        if (bgfxIsValid(s_ssfxBloomProgram) && bgfxIsValid(s_ssfxBloomCombineProgram) &&
            bgfxIsValid(s_ssfxBloomDownProgram) && bgfxIsValid(s_ssfxBloomUpProgram) &&
            bgfxIsValid(s_ssfxBloomFlaresProgram))
            return true;
        // Every one of the sixteen elements is r_Pass("stub_screen_space", ...), so
        // every one of the five programs takes stub_screen_space_vs.sc. There is no
        // ssfx_bloom_vs in R4 to take instead.
        s_ssfxBloomProgram = BuildProgram("stub_screen_space_vs.sc", "ssfx_bloom_ps.sc");
        s_ssfxBloomCombineProgram = BuildProgram("stub_screen_space_vs.sc", "ssfx_bloom_combine_ps.sc");
        s_ssfxBloomDownProgram = BuildProgram("stub_screen_space_vs.sc", "ssfx_bloom_downsample_ps.sc");
        s_ssfxBloomUpProgram = BuildProgram("stub_screen_space_vs.sc", "ssfx_bloom_upsample_ps.sc");
        s_ssfxBloomFlaresProgram = BuildProgram("stub_screen_space_vs.sc", "ssfx_bloom_flares_ps.sc");
        if (!bgfxIsValid(s_ssfxBloomProgram) || !bgfxIsValid(s_ssfxBloomCombineProgram) ||
            !bgfxIsValid(s_ssfxBloomDownProgram) || !bgfxIsValid(s_ssfxBloomUpProgram) ||
            !bgfxIsValid(s_ssfxBloomFlaresProgram))
        {
            LogError("[BGFX] ssfx_bloom program build failed");
            DestroySsfxBloomPrograms();
            return false;
        }
        s_ssfxBloomPosition = bgfx_create_uniform("s_position", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_ssfxBloomScene = bgfx_create_uniform("s_scene", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_ssfxBloomEmissive = bgfx_create_uniform("s_emissive", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_ssfxBloomLensColors = bgfx_create_uniform("s_lenscolors", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_ssfxBloomResult = bgfx_create_uniform("s_ssfx_bloom", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_ssfxBloomStarburst = bgfx_create_uniform("s_starburst", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_ssfxBloomLens = bgfx_create_uniform("s_bloom_lens", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_ssfxBloomLensDirt = bgfx_create_uniform("s_ssfx_lensdirt", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_ssfxBloomDown = bgfx_create_uniform("s_downsample", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_ssfxBloomUp = bgfx_create_uniform("s_bloom", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_ssfxBloomBlurSetup = bgfx_create_uniform("blur_setup", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_ssfxBloomSetup1 = bgfx_create_uniform("ssfx_bloom_1", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_ssfxBloomSetup2 = bgfx_create_uniform("ssfx_bloom_2", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_ssfxBloomMaskControl = bgfx_create_uniform("mask_control", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_ssfxBloomScreenRes = bgfx_create_uniform("screen_res", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_ssfxBloomCamAngle = bgfx_create_uniform("u_camAngle", BGFX_UNIFORM_TYPE_VEC4, 1);
        if (!bgfxIsValid(s_ssfxBloomPosition) || !bgfxIsValid(s_ssfxBloomScene) ||
            !bgfxIsValid(s_ssfxBloomEmissive) || !bgfxIsValid(s_ssfxBloomLensColors) ||
            !bgfxIsValid(s_ssfxBloomResult) || !bgfxIsValid(s_ssfxBloomStarburst) ||
            !bgfxIsValid(s_ssfxBloomLens) || !bgfxIsValid(s_ssfxBloomLensDirt) ||
            !bgfxIsValid(s_ssfxBloomDown) || !bgfxIsValid(s_ssfxBloomUp) ||
            !bgfxIsValid(s_ssfxBloomBlurSetup) || !bgfxIsValid(s_ssfxBloomSetup1) ||
            !bgfxIsValid(s_ssfxBloomSetup2) || !bgfxIsValid(s_ssfxBloomMaskControl) ||
            !bgfxIsValid(s_ssfxBloomScreenRes) || !bgfxIsValid(s_ssfxBloomCamAngle))
        {
            LogError("[BGFX] ssfx_bloom uniforms create failed");
            DestroySsfxBloomPrograms();
            return false;
        }
        LogInfo("[BGFX] ssfx_bloom programs created: build=%u combine=%u down=%u up=%u flares=%u",
            s_ssfxBloomProgram.idx, s_ssfxBloomCombineProgram.idx,
            s_ssfxBloomDownProgram.idx, s_ssfxBloomUpProgram.idx,
            s_ssfxBloomFlaresProgram.idx);
        return true;
    }

    bool SsfxBloomPass(uint16_t _width, uint16_t _height)
    {
        s_ssfxBloomRan = false;
        if (!IsReady() || _width == 0 || _height == 0)
            return false;
        // The reference gate, r4_rendertarget_phase_combine.cpp:496-502.
        // o.dx11_ss_bloom = ps_r4_shaders_flags.test(R4FLAG_SS_BLOOM) (r4.cpp:369);
        // ps_r4_shaders_flags is declared in xrRender, which this layer does not
        // link, so the flag is read off kPortR4ShaderFlags - the port's mirror of the
        // reference default, where R4FLAG_SS_BLOOM is off. The block therefore never
        // runs here, which is 1:1 with the reference build and is not forced on.
        if ((kPortR4ShaderFlags & R4FLAG_SS_BLOOM) == 0)
            return false;
        if (RImplementation.currentViewPort != MAIN_VIEWPORT)
            return false;
        if (!EnsureSsfxBloomTargets(_width, _height) || !EnsureSsfxBloomPrograms())
            return false;
        const bgfx_texture_handle_t position = GetPositionTexture();
        const bgfx_texture_handle_t source = GetPostCombineSource();
        if (!bgfxIsValid(position) || !bgfxIsValid(source))
            return false;

        const bgfx_texture_handle_t black = GetSsfxBlack();
        const float screenRes[4] =
        {
            float(_width), float(_height), 1.0f / float(_width), 1.0f / float(_height),
        };
        const float setup1[4] =
        {
            ps_ssfx_bloom_1.x, ps_ssfx_bloom_1.y, ps_ssfx_bloom_1.z, ps_ssfx_bloom_1.w,
        };
        const float setup2[4] =
        {
            ps_ssfx_bloom_2.x, ps_ssfx_bloom_2.y, ps_ssfx_bloom_2.z, ps_ssfx_bloom_2.w,
        };
        // mask_control, r4_rendertarget_phase_bloom.cpp:498-502: the lens-dirt mask
        // is the HUD glass AND R4FLAG_SS_BLOOM_MASK_DIRT AND R_FLAG_HUD_MASK.
        const float dirt = (g_pGamePersistent && g_pGamePersistent->GetHudGlassEnabled() &&
            (kPortR4ShaderFlags & R4FLAG_SS_BLOOM_MASK_DIRT) != 0 &&
            ps_r2_postscreen_flags.test(R_FLAG_HUD_MASK)) ? 1.0f : 0.0f;
        const float maskControl[4] = { dirt, 0.0f, 0.0f, 0.0f };
        // u_camAngle: the reference's ssfx_bloom_combine.ps has no such input at all
        // (its shader_param_6 is commented out at :20), so the starburst is sampled
        // at (radial, radial) with no scroll - which is exactly what the shader's
        // `+ sOffset` / `- sOffset` pair reduces to at zero.
        const float camAngle[4] = { 0.0f, 0.0f, 0.0f, 0.0f };

        const uint16_t halfW = (uint16_t)(_width / 2);
        const uint16_t halfH = (uint16_t)(_height / 2);
        const uint16_t quarterW = (uint16_t)(_width / 4);
        const uint16_t quarterH = (uint16_t)(_height / 4);

        // Build (:355-370): s_position, s_scene (r2_RT_blur_2) and s_emissive.
        bgfx_set_uniform(s_ssfxBloomSetup1, setup1, 1);
        bgfx_set_texture(0, s_ssfxBloomPosition, position, 0);
        bgfx_set_texture(1, s_ssfxBloomScene, source, 0);
        bgfx_set_texture(2, s_ssfxBloomEmissive, black, 0);
        if (!SubmitSsfxPass(kSsfxBloomBuildView, s_ssfxBlFb[kSsfxBlBloom1],
                s_ssfxBloomProgram, halfW, halfH))
            return false;

        // Lens build (:377-392, element 0 of CBlender_ssfx_bloom_lens):
        // s_emissive + s_lenscolors.
        bgfx_set_uniform(s_ssfxBloomScreenRes, screenRes, 1);
        bgfx_set_texture(0, s_ssfxBloomEmissive, black, 0);
        bgfx_set_texture(1, s_ssfxBloomLensColors, s_ssfxBlLensColorsTex, 0);
        if (!SubmitSsfxPass(kSsfxBloomLensView, s_ssfxBlFb[kSsfxBlTmp4],
                s_ssfxBloomFlaresProgram, quarterW, quarterH))
            return false;

        // The two lens blurs (:395-416): element 1 then element 2, both the upsample
        // program, both reading rt_ssfx_bloom_tmp4 / _tmp4_2, with
        // blur_setup = (w/4, h/4, 0, 2.0 + 3.0 * step).
        const bgfx_view_id_t lensBlurView[2] = { kSsfxBloomLensBlurAView, kSsfxBloomLensBlurBView };
        const int lensBlurDst[2] = { kSsfxBlTmp4_2, kSsfxBlLens };
        const int lensBlurSrc[2] = { kSsfxBlTmp4, kSsfxBlTmp4_2 };
        for (int i = 0; i < 2; ++i)
        {
            const float blurSetup[4] =
            {
                float(quarterW), float(quarterH), 0.0f, 2.0f + 3.0f * float(i),
            };
            bgfx_set_uniform(s_ssfxBloomBlurSetup, blurSetup, 1);
            bgfx_set_texture(0, s_ssfxBloomUp, s_ssfxBlTex[lensBlurSrc[i]], 0);
            bgfx_set_texture(1, s_ssfxBloomDown, s_ssfxBlTex[lensBlurSrc[i]], 0);
            if (!SubmitSsfxPass(lensBlurView[i], s_ssfxBlFb[lensBlurDst[i]],
                    s_ssfxBloomUpProgram, quarterW, quarterH))
                return false;
        }

        // Downsample (:427-450): six halving steps, blur_setup.w is
        // ps_ssfx_bloom_2.x (the blur radius) throughout, and the source of each is
        // the previous step's target (blender_bloom_build.cpp:255, :264, :274, :283,
        // :291, :300).
        const bgfx_view_id_t downView[6] =
        {
            kSsfxBloomDown2View, kSsfxBloomDown4View, kSsfxBloomDown8View,
            kSsfxBloomDown16View, kSsfxBloomDown32View, kSsfxBloomDown64View,
        };
        const int downSrc[6] =
        {
            kSsfxBlBloom1, kSsfxBlTmp2, kSsfxBlTmp4, kSsfxBlTmp8, kSsfxBlTmp16, kSsfxBlTmp32,
        };
        for (int i = 0; i < 6; ++i)
        {
            const u32 sampleScale = 1u << (i + 1);
            const uint16_t dw = (uint16_t)(_width / sampleScale);
            const uint16_t dh = (uint16_t)(_height / sampleScale);
            if (dw == 0 || dh == 0)
                return false;
            const float blurSetup[4] = { float(dw), float(dh), 0.0f, ps_ssfx_bloom_2.x };
            bgfx_set_uniform(s_ssfxBloomBlurSetup, blurSetup, 1);
            bgfx_set_texture(0, s_ssfxBloomUp, s_ssfxBlTex[downSrc[i]], 0);
            if (!SubmitSsfxPass(downView[i], s_ssfxBlFb[downSrc[i] + 1],
                    s_ssfxBloomDownProgram, dw, dh))
                return false;
        }

        // Upsample (:458-481): five steps back up, ending in rt_ssfx_bloom_tmp2. The
        // source pairings are the blender's own - tmp64/tmp64, tmp32/tmp32_2,
        // tmp16/tmp16_2, tmp8/tmp8_2, tmp4/tmp4_2 (blender_bloom_build.cpp:324-325,
        // :334-335, :344-345, :354-355, :364-365) - s_downsample then s_bloom.
        const bgfx_view_id_t upView[5] =
        {
            kSsfxBloomUp32View, kSsfxBloomUp16View, kSsfxBloomUp8View,
            kSsfxBloomUp4View, kSsfxBloomUp2View,
        };
        const int upDown[5] = { kSsfxBlTmp64, kSsfxBlTmp32, kSsfxBlTmp16, kSsfxBlTmp8, kSsfxBlTmp4 };
        const int upBloom[5] =
        {
            kSsfxBlTmp64, kSsfxBlTmp32_2, kSsfxBlTmp16_2, kSsfxBlTmp8_2, kSsfxBlTmp4_2,
        };
        const int upDst[5] =
        {
            kSsfxBlTmp32_2, kSsfxBlTmp16_2, kSsfxBlTmp8_2, kSsfxBlTmp4_2, kSsfxBlTmp2,
        };
        for (int i = 0; i < 5; ++i)
        {
            const u32 sampleScale = 1u << (5 - i);
            const uint16_t uw = (uint16_t)(_width / sampleScale);
            const uint16_t uh = (uint16_t)(_height / sampleScale);
            if (uw == 0 || uh == 0)
                return false;
            const float blurSetup[4] = { float(uw), float(uh), 0.0f, ps_ssfx_bloom_2.x };
            bgfx_set_uniform(s_ssfxBloomBlurSetup, blurSetup, 1);
            bgfx_set_texture(0, s_ssfxBloomUp, s_ssfxBlTex[upBloom[i]], 0);
            bgfx_set_texture(1, s_ssfxBloomDown, s_ssfxBlTex[upDown[i]], 0);
            if (!SubmitSsfxPass(upView[i], s_ssfxBlFb[upDst[i]],
                    s_ssfxBloomUpProgram, uw, uh))
                return false;
        }

        // Combine (:486-504): rt_ssfx_bloom_tmp2 as s_ssfx_bloom plus the three sheets
        // and rt_ssfx_bloom_lens, back into rt_ssfx_bloom1 - the same target the
        // build wrote, which is why this draw needs its own view.
        bgfx_set_uniform(s_ssfxBloomSetup1, setup1, 1);
        bgfx_set_uniform(s_ssfxBloomSetup2, setup2, 1);
        bgfx_set_uniform(s_ssfxBloomMaskControl, maskControl, 1);
        bgfx_set_uniform(s_ssfxBloomScreenRes, screenRes, 1);
        bgfx_set_uniform(s_ssfxBloomCamAngle, camAngle, 1);
        bgfx_set_texture(0, s_ssfxBloomResult, s_ssfxBlTex[kSsfxBlTmp2], 0);
        bgfx_set_texture(1, s_ssfxBloomStarburst, s_ssfxBlStarburstTex, 0);
        bgfx_set_texture(2, s_ssfxBloomLens, s_ssfxBlTex[kSsfxBlLens], 0);
        bgfx_set_texture(3, s_ssfxBloomLensDirt, s_ssfxBlLensDirtTex, 0);
        if (!SubmitSsfxPass(kSsfxBloomCombineView, s_ssfxBlFb[kSsfxBlBloom1],
                s_ssfxBloomCombineProgram, halfW, halfH))
            return false;

        s_ssfxBloomRan = true;
        return true;
    }

    bgfx_texture_handle_t GetSsfxBloomTexture()
    {
        if (s_ssfxBloomRan && bgfxIsValid(s_ssfxBlTex[kSsfxBlBloom1]))
            return s_ssfxBlTex[kSsfxBlBloom1];
        return BGFX_INVALID_HANDLE;
    }

    bgfx_texture_handle_t GetBloomTexture()
    {
        if (bgfxIsValid(s_bloom1))
            return s_bloom1;
        return BGFX_INVALID_HANDLE;
    }

    bgfx_texture_handle_t GetTonemapTexture()
    {
        const u32 index = s_lumTonemapIndex ? 1u : 0u;
        if (bgfxIsValid(s_lum1[index]))
            return s_lum1[index];
        return BGFX_INVALID_HANDLE;
    }

    bgfx_texture_handle_t GetPositionTexture()
    {
        if (bgfxIsValid(s_hdrPosition))
            return s_hdrPosition;
        return BGFX_INVALID_HANDLE;
    }

    bgfx_texture_handle_t GetGbufTexture()
    {
        if (bgfxIsValid(s_hdrGbuf))
            return s_hdrGbuf;
        return BGFX_INVALID_HANDLE;
    }

    bgfx_frame_buffer_handle_t GetWallmarkFrameBuffer()
    {
        if (bgfxIsValid(s_hdrAlbedoFb))
            return s_hdrAlbedoFb;
        return BGFX_INVALID_HANDLE;
    }

    // rt_Generic_0 + rt_Generic_1 + HW.pBaseZB - the binding phase_combine holds
    // across the sky and combine_1 (r4_rendertarget_phase_combine.cpp:145). Both
    // halves matter for the sky: sky2.ps:59-60 / sky2_ps.sc:336-337 write o.low AND
    // o.high = o.low / def_hdr, exactly as the reference does, so a single-output
    // binding would drop the high channel the bloom bright pass reads
    // (blender_bloom_build.cpp:18 s_image = r2_RT_generic1).
    bgfx_frame_buffer_handle_t GetSkyFrameBuffer()
    {
        if (bgfxIsValid(s_hdrGeneric0Fb))
            return s_hdrGeneric0Fb;
        return BGFX_INVALID_HANDLE;
    }

    // The reference binds the forward pass to rt_Generic_0 with the level depth
    // still attached (r4_rendertarget_phase_combine.cpp:378-380, the same pair
    // phase_wallmarks sets at :794-799), so the forward geometry lands on the
    // combined, tone-mapped image and still depth-tests against the level.
    // rt_Generic_0 is the port's combine output, i.e. s_smaaInput.
    bgfx_frame_buffer_handle_t GetForwardFrameBuffer()
    {
        if (!bgfxIsValid(s_forwardFb) && bgfxIsValid(s_smaaInput) && bgfxIsValid(s_hdrDepth))
        {
            bgfx_texture_handle_t attachments[2] = { s_smaaInput, s_hdrDepth };
            s_forwardFb = bgfx_create_frame_buffer_from_handles(2, attachments, false);
            if (!bgfxIsValid(s_forwardFb))
            {
                LogError("[BGFX] Forward framebuffer create failed");
                s_forwardFb = BGFX_INVALID_HANDLE;
            }
        }
        return s_forwardFb;
    }

}
