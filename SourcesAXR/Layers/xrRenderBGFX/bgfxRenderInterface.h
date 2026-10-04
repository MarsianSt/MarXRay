#pragma once

#include "stdafx.h"
#include "bgfx_capi.h"
#include "bgfxUIState.h"
#include "..\..\Include\xrRender\RenderFactory.h"

#include <algorithm>
#include <vector>

#ifndef ENGINE_API
#define ENGINE_API
#endif

#include "..\..\xrEngine\Render.h"
#include "bgfxUIShader.h"
#include "port\bgfxModelBridge.h"
#include "port\bgfxDetails.h"
#include "port\bgfxHDR.h"
#include "port\bgfxRenderCompat.h"	// RImplementation (CLight_DB, LoadLights, light_create)
#include "port\light.h"				// REAL light type (AXR R4 1:1)
#include "port\bgfxWallMarks.h"
#include "port\bgfxParticleRender.h"
#include "port\SkeletonCustom.h"		// CKinematics::AddWallmark (skeleton wallmarks)

// xr_ioc_cmd.cpp:478, the live engine flag CCC_r2 drives (xr_ioc_cmd.cpp:564). Imported
// from AdvancedXRay.exe like every other engine global this layer reads.
extern ENGINE_API BOOL r2_sun_static;

class bgfxRenderTarget : public IRender_Target
{
public:
    u32 m_width = 0;
    u32 m_height = 0;

    virtual void set_blur(float f) override { bgfxHDR::SetPpBlur(f); }
    virtual void set_gray(float f) override { bgfxHDR::SetPpGray(f); }
    virtual void set_duality_h(float f) override { bgfxHDR::SetPpDualityH(f); }
    virtual void set_duality_v(float f) override { bgfxHDR::SetPpDualityV(f); }
    virtual void set_noise(float f) override { bgfxHDR::SetPpNoise(f); }
    virtual void set_noise_scale(float f) override { bgfxHDR::SetPpNoiseScale(f); }
    virtual void set_noise_fps(float f) override { bgfxHDR::SetPpNoiseFps(f); }
    virtual void set_color_base(u32 f) override { bgfxHDR::SetPpColorBase(f); }
    virtual void set_color_gray(u32 f) override { bgfxHDR::SetPpColorGray(f); }
    virtual void set_color_add(const Fvector &f) override { bgfxHDR::SetPpColorAdd(f); }
    virtual u32 get_width() override { return m_width; }
    virtual u32 get_height() override { return m_height; }
    virtual void set_cm_imfluence(float f) override { bgfxHDR::SetPpCmInfluence(f); }
    virtual void set_cm_interpolate(float f) override { bgfxHDR::SetPpCmInterpolate(f); }
    virtual void set_cm_textures(const shared_str &tex0, const shared_str &tex1) override { bgfxHDR::SetPpCmTextures(tex0, tex1); }
};

extern bgfxRenderTarget g_bgfxRenderTarget;

// ---------------------------------------------------------------------------
// Stub dynamic light: implements all IRender_Light virtuals so the game can
// create/release lights safely (state is stored CPU-side only — no GPU).
// ---------------------------------------------------------------------------
class bgfxLight : public IRender_Light
{
public:
    LT        m_type         = POINT;
    bool      m_active       = false;
    bool      m_shadow       = false;
    bool      m_volumetric   = false;
    float     m_volQuality   = 1.f;
    float     m_volIntensity = 1.f;
    float     m_volDistance  = 1.f;
    Fvector   m_position     = {0.f, 0.f, 0.f};
    Fvector   m_direction    = {0.f, 0.f, 1.f};
    Fvector   m_right        = {1.f, 0.f, 0.f};
    float     m_cone         = 0.5f;
    float     m_range        = 10.f;
    float     m_virtualSize  = 10.f;
    float     m_brightness   = 1.f;
    shared_str m_texture;
    Fcolor    m_color        = {1.f, 1.f, 1.f, 1.f};
    bool      m_hudMode      = false;
    bool      m_moveable     = false;
    bool      m_flare        = false;

    virtual void set_type(LT type) override { m_type = type; }
    virtual void set_active(bool b) override { m_active = b; }
    virtual bool get_active() override { return m_active; }
    virtual void set_shadow(bool b) override { m_shadow = b; }
    virtual void set_volumetric(bool b) override { m_volumetric = b; }
    virtual void set_volumetric_quality(float f) override { m_volQuality = f; }
    virtual void set_volumetric_intensity(float f) override { m_volIntensity = f; }
    virtual void set_volumetric_distance(float f) override { m_volDistance = f; }
    virtual void set_position(const Fvector& P) override { m_position = P; }
    virtual void set_rotation(const Fvector& D, const Fvector& R) override { m_direction = D; m_right = R; }
    virtual void set_cone(float angle) override { m_cone = angle; }
    virtual void set_range(float R) override { m_range = R; }
    virtual float get_range() const override { return m_range; }
    virtual void set_virtual_size(float R) override { m_virtualSize = R; }
    virtual void set_texture(LPCSTR name) override { m_texture = name; }
    virtual void set_color(const Fcolor& C) override { m_color = C; m_brightness = C.intensity(); }
    virtual void set_color(float r, float g, float b) override { m_color.set(r, g, b, 1.f); m_brightness = m_color.intensity(); }
    virtual void set_hud_mode(bool b) override { m_hudMode = b; }
    virtual bool get_hud_mode() override { return m_hudMode; }
    virtual void set_moveable(bool b) override { m_moveable = b; }
    virtual void set_flare(bool b) override { m_flare = b; }
};

// The set of live dynamic lights, the bgfx stand-in for the AXR light database
// (SourcesAXR/Layers/xrRender/Light_DB.cpp) that the STYPE_LIGHTSOURCE spatial
// query refills every frame (r2_R_calculate.cpp:58-73) and that
// light::export_to (light.cpp:362-367) splits into package.v_point / package.v_spot.
// The reference reaches the lights through ISpatial, because its own light class
// derives from it; the port's light class is a plain IRender_Light with no spatial
// registration, so this registry is the only place the set exists. bgfxHDR's
// resolve pass walks it once per frame and fills the uniform the accumulators read
// (deferred_light_ps.sc). Order is creation order, which is the order the reference
// sees them in too - the spatial query returns them in DB order, not sorted.
inline std::vector<bgfxLight*>& bgfxDynamicLights()
{
    static std::vector<bgfxLight*> s_lights;
    return s_lights;
}

// ---------------------------------------------------------------------------
// Stub dynamic glow.
// ---------------------------------------------------------------------------
class bgfxGlow : public IRender_Glow
{
public:
    bool      m_active      = false;
    Fvector   m_position    = {0.f, 0.f, 0.f};
    Fvector   m_direction   = {0.f, 0.f, 1.f};
    float     m_radius      = 1.f;
    shared_str m_texture;
    Fcolor    m_color       = {1.f, 1.f, 1.f, 1.f};

    virtual void set_active(bool b) override { m_active = b; }
    virtual bool get_active() override { return m_active; }
    virtual void set_position(const Fvector& P) override { m_position = P; }
    virtual void set_direction(const Fvector& P) override { m_direction = P; }
    virtual void set_radius(float R) override { m_radius = R; }
    virtual void set_texture(LPCSTR name) override { m_texture = name; }
    virtual void set_color(const Fcolor& C) override { m_color = C; }
    virtual void set_color(float r, float g, float b) override { m_color.set(r, g, b, 1.f); }
};

// ---------------------------------------------------------------------------
// Stub object-specific info: implements all IRender_ObjectSpecific virtuals so
// the game can call ROS()->* safely (state stored CPU-side only).
// ---------------------------------------------------------------------------
class bgfxObjectSpecific : public IRender_ObjectSpecific
{
public:
    u32   m_mode      = TRACE_ALL;
    float m_lum       = 1.f;
    float m_hemi      = 1.f;
    float m_hemi_cube[6] = { 1.f, 1.f, 1.f, 1.f, 1.f, 1.f };

    virtual void force_mode(u32 mode) override { m_mode = mode; }
    virtual float get_luminocity() override { return m_lum; }
    virtual float get_luminocity_hemi() override { return m_hemi; }
    virtual float* get_luminocity_hemi_cube() override { return m_hemi_cube; }
};

class bgfxRenderInterface : public IRender_interface
{
public:
    bgfxRenderInterface() = default;
    virtual ~bgfxRenderInterface() override = default;

    // Feature level
    virtual GenerationLevel get_generation() override { return GENERATION_R2; }
    // r4.cpp:279 `o.sunstatic = ps_r2_static_flags.test(R2FLAG_STATIC_SUN) || r2_sun_static;`,
    // returned by r4.h:294 is_sun_static(). r2_sun_static is the live engine flag and is
    // FALSE for every renderer this port replaces (xr_ioc_cmd.cpp:564 sets it to
    // renderer_value<2; the bgfx backend is renderer_value 6, so the reference evaluates
    // the whole expression to FALSE too and Environment.cpp:528 calls
    // calculate_dynamic_sun_dir()).
    // The R2FLAG_STATIC_SUN term is left out rather than faked: ps_r2_static_flags is
    // defined in the xrRender module (xrRender_console.cpp:404) which is not part of this
    // solution - only xrRenderBGFX is - so it cannot be linked from here; and its only
    // writer, the "r2_static_sun" console command (xrRender_console.cpp:1272), lives in
    // that same unbuilt module. Every process that runs this port therefore has the flag at
    // its initial value { R2FLAG_USE_BUMP } (xrRender_console.cpp:404), with
    // R2FLAG_STATIC_SUN clear - the constant false this term already reduces to.
    virtual bool is_sun_static() override { return r2_sun_static != FALSE; }
    virtual DWORD get_dx_level() override { return 0x00009000; }

    // Loading / Unloading
    virtual void create() override {}
    virtual void destroy() override {}
    virtual void reset_begin() override {}
    virtual void reset_end() override {}

    virtual void level_Load(IReader* fs) override
    {
        bgfxLoadGeometry();
        bgfxLoadVisuals(fs);
        RImplementation.LoadLights(fs);	// CRender::LoadLights, r4_loader.cpp:325-330
        bgfxDetailsLoad();
    }
    virtual void level_Unload() override { bgfxDetailsUnload(); }

    virtual HRESULT shader_compile(LPCSTR, DWORD const*, UINT, LPCSTR, LPCSTR, DWORD, void*&) override
    {
        return E_FAIL;
    }

    // Information
    virtual void Statistics(CGameFont* F) override {}

    virtual LPCSTR getShaderPath() override { return "shaders"; }
    virtual IRender_Sector* getSector(int id) override { return nullptr; }
    virtual IRenderVisual* getVisual(int id) override { return static_cast<IRenderVisual*>(bgfxGetVisual(id)); }
    virtual IRender_Sector* detectSector(const Fvector& P) override { return nullptr; }
    virtual IRender_Target* getTarget() override { return &g_bgfxRenderTarget; }

    virtual SurfaceParams getSurface(const char* nameTexture) override { return SurfaceParams(); }

    // Main
    virtual void set_Transform(Fmatrix* M) override { if (M) m_transform = *M; }
    virtual void set_HUD(BOOL V) override { m_hud = V; }
    virtual BOOL get_HUD() override { return m_hud; }
    virtual void set_Invisible(BOOL V) override { m_invisible = V; }
    virtual void Render3DStatic() override {}
    virtual void set_UI(BOOL V) override { m_ui = V; }
    virtual void flush() override {}
    virtual void set_Object(IRenderable* O) override { m_object = O; }
    virtual void add_Occluder(Fbox2& bb_screenspace) override { (void)bb_screenspace; }
    virtual void add_Visual(IRenderVisual* V, bool ignore_opt = false) override
    {
        (void)ignore_opt;
        if (!V || m_invisible)
            return;
        bgfxAddDynamicVisual(V, &m_transform._11, m_hud, m_invisible);
    }
    virtual void add_Geometry(IRenderVisual* V) override { (void)V; }
    virtual void add_StaticWallmark(const wm_shader& S, const Fvector& P, float s, CDB::TRI* T, Fvector* V) override
    {
        if (!T || !V || T->suppress_wm)
            return;
        bgfxUIShader* sh = (bgfxUIShader*)&*S;
        if (!sh)
            return;
        bgfx_texture_handle_t tex = sh->GetTexture();
        if (!bgfxIsValid(tex))
            return;
        bgfxWallMarks::AddWallmark(T, V, P, tex, s);
    }
    virtual void add_StaticWallmark(IWallMarkArray* pArray, const Fvector& P, float s, CDB::TRI* T, Fvector* V) override
    {
        if (!pArray || !T || !V || T->suppress_wm)
            return;
        wm_shader S = pArray->GenerateWallmark();
        add_StaticWallmark(S, P, s, T, V);
    }
    virtual void clear_static_wallmarks() override { bgfxWallMarks::Clear(); }
    // Blood on animated meshes (skeleton wallmarks).
    //
    // 1:1 with CRender::add_SkeletonWallmark (r4.cpp:695-700), which forwards to
    // CWallmarksEngine::AddSkeletonWallmark (WallmarksEngine.cpp:288-298). The
    // engine itself is ported in port/bgfxWallMarks.cpp; CKinematics::AddWallmark
    // (SkeletonCustom.cpp:577) does the CPU work of picking the bone under the
    // ray and building the bone-weighted faces.
    virtual void add_SkeletonWallmark(const Fmatrix* xf, IKinematics* obj, IWallMarkArray* pArray, const Fvector& start, const Fvector& dir, float size) override
    {
        if (!xf || !obj || !pArray)
            return;
        // WallmarksEngine.cpp:290 - wallmarks are a PHASE_NORMAL-only pass.
        if (::RImplementation.phase != CRender::PHASE_NORMAL)
            return;
        // optimization cheat: don't allow wallmarks more than 50 m from viewer/actor
        if (xf->c.distance_to_sqr(Device.vCameraPosition) > _sqr(50.f))
            return;
        wm_shader& sh = pArray->GenerateWallmark();
        if (!&*sh)
            return;
        // R4 hands CWallmarksEngine a ref_shader; here GenerateWallmark yields a
        // wm_shader (FactoryPtr<IUIShader>) and CKinematics::AddWallmark still
        // wants a ref_shader. Bridge by texture name - the one thing both carry -
        // so the ref_shader identity (and with it CSkeletonWallmark::Similar and
        // the wm_slot key) is per texture, as it is in R4.
        bgfxUIShader* ui = (bgfxUIShader*)&*sh;
        ref_shader rs = bgfxWallMarks::RefShaderForTexture(ui ? ui->GetTexName() : nullptr);
        if (!&*rs)
            return;
        ((CKinematics*)obj)->AddWallmark(xf, start, dir, rs, size);
    }

    // Object specific
    virtual IRender_ObjectSpecific* ros_create(IRenderable* parent) override { (void)parent; return xr_new<bgfxObjectSpecific>(); }
    virtual void ros_destroy(IRender_ObjectSpecific*& p) override { xr_delete(p); }

    // Lighting/glowing: REAL R4 light (CRender::light_create, r4.cpp:651).
    virtual IRender_Light* light_create() override
    {
        return RImplementation.light_create();
    }
    virtual void light_destroy(IRender_Light* p_) override
    {
        (void)p_;
        // 1:1 with R4: CRender has NO light_destroy (r4.cpp has only
        // light_create:651); the empty IRender_interface base hook applies.
        // Deleting here is fatal: ~IRender_Light (xrEngine/Render.cpp:9)
        // re-enters this hook, so delete-in-hook recurses forever (stack
        // overflow). Deletion happens via ref_light/resptr + virtual dtor.
    }
    virtual IRender_Glow* glow_create() override { return xr_new<bgfxGlow>(); }
    virtual void glow_destroy(IRender_Glow* p_) override {}

    // Models
    virtual IRenderVisual* model_CreateParticles(LPCSTR name) override { return static_cast<IRenderVisual*>(bgfxModelCreateParticles(name)); }
    virtual IRenderVisual* model_Create(LPCSTR name, IReader* data = 0) override
    {
        return static_cast<IRenderVisual*>(bgfxModelCreate(name));
    }
    virtual IRenderVisual* model_CreateChild(LPCSTR name, IReader* data) override { return static_cast<IRenderVisual*>(bgfxModelCreateChild(name, data)); }
    virtual IRenderVisual* model_Duplicate(IRenderVisual* V) override { return static_cast<IRenderVisual*>(bgfxModelDuplicate(V)); }
    virtual void model_Delete(IRenderVisual*& V, BOOL bDiscard = FALSE) override { bgfxModelDelete(reinterpret_cast<void**>(&V), bDiscard); }
    virtual void model_Logging(BOOL bEnable) override {}
    virtual void models_Prefetch() override {}
    virtual void models_Clear(BOOL b_complete) override {}

    // Occlusion culling
    virtual BOOL occ_visible(vis_data& V) override { return TRUE; }
    virtual BOOL occ_visible(Fbox& B) override { return TRUE; }
    virtual BOOL occ_visible(sPoly& P) override { return TRUE; }

    // Main render
    virtual void Calculate() override {}
    virtual void Render() override
    {
        static u32 s_calls = 0;
        if (s_calls < 3)
            LogInfo("[BGFX] IRender_interface::Render() pass");
        ++s_calls;
        // The menu PP path, 1:1 with r4_R_render.cpp:275-281. There the
        // reference leaves the whole 3D chain when the menu asks for it:
        //   bool _menu_pp = g_pGamePersistent->OnRenderPPUI_query();
        //   if (currentViewPort == MAIN_VIEWPORT && _menu_pp) { render_menu(); return; }
        // OnRenderPPUI_query() is CMainMenu::OnRenderPPUI_query()
        // (MainMenu.cpp:407-410: the main menu is active and b_shniaganeed_pp is
        // on). render_menu() itself (r4_R_render.cpp:215-259) draws the menu UI
        // into rt_Generic_0 and blits it with the s_menu quad; the dialogs then
        // go on top from CMainMenu::OnRender_PP (MainMenu.cpp:456-460).
        // The bgfx layer has no such LDR round trip: the menu UI is submitted to
        // the backbuffer view (kUiView) by CMainMenu::OnRender / OnRender_PP
        // right after this call - the very two hooks render_menu's callers drive
        // - so the menu frame is the same picture the reference ends up with,
        // without the rt_Generic_0 copy. The backbuffer clear is not lost: it
        // rides kSceneView, which is cleared in Begin() every frame either way.
        if (currentViewPort == MAIN_VIEWPORT && g_pGamePersistent &&
            g_pGamePersistent->OnRenderPPUI_query())
        {
            if (s_calls < 4)
                LogInfo("[BGFX] menu PP path, 3D chain skipped (AXR r4_R_render.cpp:277)");
            return;
        }
        // R2 combine: sky/clouds are the background, submitted before the world.
        // TEMP-PORT: one automatic frame grab 3 s into the level, so an
        // unattended run leaves something to look at. Delete with the rest of
        // the temporary porting scaffolding.
        {
            static float s_sshotT = 0.f;
            static u32 s_sshotN = 0;
            static u32 s_sshotNext = 600;
            s_sshotT += Device.fTimeDelta;
            ++s_sshotN;
            if (s_sshotT >= 3.f && s_sshotN >= s_sshotNext)
            {
                char name[32];
                sprintf_s(name, "auto_%u", s_sshotNext);
                s_sshotNext += 300;
                if (s_sshotNext > 1500)
                    s_sshotNext = 0xFFFFFFFFu;
                Screenshot(SM_NORMAL, name);
            }
        }
        bgfxRenderEnvironmentSky();
        bgfxRenderSceneObjects();
        bgfxRenderWorld();
        bgfxDetailsRender();    // grass / detail objects (level.details)
        bgfxWallMarks::Render();    // bullet holes / blood on level geometry
        bgfxRenderDynamic(0);   // world dynamics: flush CPU-side visuals to the port
        // R2 combine (flares over scene) + R2 forward (rain/thunder after sorted).
        bgfxRenderEnvironmentFx();
        // Screen-space ambient occlusion (AXR r4_rendertarget_phase_ssao.cpp,
        // phase_combine calls it before the combine draws): the half-resolution
        // occlusion buffer out of the G-buffer the scene views just finished
        // writing. Applied by the resolve below, where the reference combine
        // applies it (combine_1.ps:183).
        bgfxHDR::SSAOPass();
        // Stage-2 lighting: sun + hemi ambient out of the G-buffer into the lit
        // HDR target (AXR accum_sun.ps + hmodel(), which the reference sums in
        // The accumulator phase runs first on its own, because the indirect light it
        // feeds on is produced from the accumulator and the position G-buffer.
        bgfxHDR::AccumPass();
        // SSFX indirect light (AXR CRenderTarget::phase_ssfx_il,
        // r4_rendertarget_phase_ssao.cpp:163-300, reached from
        // r4_rendertarget_phase_combine.cpp:131-135 under `o.ssfx_il &&
        // ps_ssfx_il.y > 0`). The IL plus four blurs, out of the position G-buffer
        // and the accumulator the phase above filled. Its result is consumed by the
        // next line: AmbientPass binds it to hmodel_ps.sc as ssfx_il, the tap
        // combine_1.ps:171 makes between the two cube stages and s_occ.
        bgfxHDR::SsfxIlPass();
        bgfxHDR::AmbientPass();
        // combine_1.ps:114-166). Falls back to the unlit attachment 0 when the
        // resolve is unavailable, so the frame never breaks.
        bgfxHDR::ResolvePass();
        // combine_1 (r4_rendertarget_phase_combine.cpp:299-316, blender_combine.cpp:14-61):
        // the fog, the sky blend and tonemap() over the lit image. Writes BOTH halves of
        // the split-HDR pair - low into rt_Generic_0, high into rt_Generic_1 - as the two
        // attachments of one MRT pass (common_functions.h:23-33, the u_setrt pair at
        // :143-145). It runs before the bloom because the bright pass reads the high
        // attachment (blender_bloom_build.cpp:18).
        bgfxHDR::CombinePass1();
        bgfxHDR::BloomPass();
        // phase_bloom:131 - the middle-grey measurement reads the bright-pass output,
        // so the luminance chain runs after the bright pass and before the gaussians.
        bgfxHDR::LuminancePass();
        // Distortion mask fill (r_dsgraph_render_distort,
        // r4_rendertarget_phase_combine.cpp:411-437): binds the mask target with
        // the neutral 127,127,0,127 clear and draws the queued particle_distort
        // quads back-to-front into it. Runs before the combine reads the mask;
        // when the target is unavailable both calls draw nothing and the
        // combine samples the neutral fallback, i.e. a no-op by construction.
        bgfxHDR::DistortPass();
        bgfxParticles::SetDistortFrameBuffer(bgfxHDR::GetDistortFrameBuffer());
        bgfxParticles::RenderDistortPass();
        // combine_2_naa (r4_rendertarget_phase_combine.cpp:557-657,
        // blender_combine.cpp:63-160): the later combine pass, and the consumer of
        // everything phase_combine produced between the two combines - it reads the
        // low channel combine_1 wrote (s_image = rt_Generic_0), the bloom the bright
        // pass left in rt_Bloom_1 and the mask filled just above, then produces the
        // final LDR image. This is the pass that used to be missing, which is why
        // s_bloomSampler was bound and thrown away before.
        bgfxHDR::CombinePass2((u16)Device.dwWidth, (u16)Device.dwHeight);
        // render_forward (r4_rendertarget_phase_combine.cpp:374-388, call at :386 ->
        // r4_R_render.cpp:617-640) runs after combine_1 and before phase_bloom, into
        // rt_Generic_0 with the scene depth attached (u_setrt(rt_Generic_0,0,0,HW.pBaseZB)).
        // Only blend/add particle materials take this path in the reference; the SET
        // ones still go through the deferred G-buffer (Blender_Particle.cpp:126).
        bgfxParticles::SetForwardFrameBuffer(bgfxHDR::GetForwardFrameBuffer());
        bgfxParticles::RenderForwardPass();
        // rt_ssfx_prevPos = rt_Position (r4_rendertarget_phase_combine.cpp:368-369):
        // the position history the next frame's ssfx_il temporal blend disoccludes
        // against (ssfx_il.ps:151/:157). The reference does it with CopyResource
        // right here, between the rain last pass and render_forward.
        bgfxHDR::SsfxPrevPosPass();
        // Screen-space sunshafts (AXR CRenderTarget::phase_sunshafts,
        // r4_rendertarget_phase_combine.cpp:448-452): mask + three blur passes +
        // final combine over the combined image, under the reference gate. Draws
        // nothing when gated off, and the SMAA edge pass then reads the plain
        // combine output.
        bgfxHDR::SunshaftsPass();
        // Volumetric sun shafts, the OTHER half of the OGSE sun-shaft feature:
        // CRenderTarget::phase_combine_volumetric
        // (r4_rendertarget_phase_combine.cpp:806-842, reached from :392-393 under
        // `if (m_bHasActiveVolumetric)`). The accumulator it reads is
        // CRenderTarget::accum_direct_volumetric, which bgfxHDR::VolumetricSunPass
        // submits from inside the accum pass above - i.e. from rt_Accumulator's own
        // slot, which is where the reference makes it too (accum_direct_blend,
        // r4_R_render.cpp:520). Gate, mode vector and default are the reference's:
        // ps_r_sun_shafts > 0, envdesc.m_fSunShaftsIntensity >= 0.0001,
        // ps_sunshafts_mode VOLUMETRIC or COMBINE_SUNSHAFTS - so with the shipped
        // ps_sunshafts_mode = 1 (SCREEN_SPACE) neither half of the pair runs and
        // order[]'s slot draws nothing.
        bgfxHDR::VolumetricCombinePass();
        // FXAA (AXR r4_rendertarget_phase_FXAA.cpp:4-29, called from
        // r4_rendertarget_phase_combine.cpp:454-460): the reference's second post-AA
        // slot, right after the sunshafts and before the rain drops, under the
        // `r2_aa_mode == 2` gate. It rewrites rt_Generic_0 in place, so the rain
        // drops, the flagged post block, the HUD block and SMAA all read the
        // anti-aliased image. Draws nothing in any other mode - the switch picks ONE
        // post AA (2 FXAA / 3 DLAA / 4 SMAA), which is why SMAAPass below gates on it
        // too and why the two can never both run.
        bgfxHDR::FxaaPass((u16)Device.dwWidth, (u16)Device.dwHeight);
        // Anomaly bloom (AXR CRenderTarget::phase_ssfx_bloom,
        // r4_rendertarget_phase_bloom.cpp:342-509): sixteen passes under the
        // reference gate `o.ssfx_bloom && o.dx11_ss_bloom` and MAIN_VIEWPORT
        // (r4_rendertarget_phase_combine.cpp:496-502), where o.dx11_ss_bloom is
        // R4FLAG_SS_BLOOM - a flag the port does not set by default, so the block
        // is off here exactly as it is in the reference build. Its output is
        // produced but not consumed yet (see the note on SsfxIlPass above).
        bgfxHDR::SsfxBloomPass((u16)Device.dwWidth, (u16)Device.dwHeight);
        // Depth of field (AXR CRenderTarget::phase_dof,
        // xrRender/rendertarget_phase_dof.cpp:3-77), the last member of the same
        // reference block: gated on R4FLAG_SSS_ADDON AND R2FLAG_DOF
        // (r4_rendertarget_phase_combine.cpp:489 / :508-509), neither of which the
        // port sets by default. Draws nothing when gated off, and the rain drops
        // below then read the pre-DOF image as before.
        bgfxHDR::DofPass((u16)Device.dwWidth, (u16)Device.dwHeight);
        // Screen-space rain drops on the HUD glass (AXR PhaseRainDrops,
        // r4_rendertarget_phase_combine.cpp:548-549): refracts the combine LDR
        // ahead of SMAA when the eased rain factor is above zero, draws nothing
        // otherwise, and the SMAA edge pass then reads the plain sunshafts
        // output as before.
        bgfxHDR::RainDropsPass((u16)Device.dwWidth, (u16)Device.dwHeight);
        // Flagged post block (AXR r4_rendertarget_phase_combine.cpp:478-541): the
        // vignette (R_FLAG_VIGNETTE), the film grain (R_FLAG_FILM_GRAIN), the Anomaly
        // LUT (R4FLAG_SS_LUT, nested in R4FLAG_SSS_ADDON) and the chromatic aberration
        // (R_FLAG_CHROMATIC_ABERRATION), in that order, all reading and rewriting the
        // combine low channel rt_Generic_0. Draws nothing unless a flag is set; the
        // SMAA edge pass then reads the plain combine output as before.
        bgfxHDR::FlaggedPostPass((u16)Device.dwWidth, (u16)Device.dwHeight);
        // HUD block (AXR r4_rendertarget_phase_combine.cpp:512-541): blood, power,
        // bleeding, intoxication, the HUD mask, the frost and the night vision, each
        // rewriting the low channel rt_Generic_0 under its own R4 gate - the actor has
        // to be alive and the camera first-eye, R_FLAG_HUD_DYN_EFFECTS /
        // R_FLAG_HUD_MASK / HudGlassEnabled for the mask block, and ps_r__ShaderNVG == 1
        // with the night vision on for the NVG block, whose else arm resets
        // nightvision_lum_factor to 0. The chromatic aberration of the same reference
        // block (:527-528) is the one member already inside FlaggedPostPass above.
        bgfxHDR::HudPass((u16)Device.dwWidth, (u16)Device.dwHeight);
        // Cut mask (AXR CRenderTarget::phase_cut, r4_rendertarget_phase_cut.cpp:3-51,
        // reached from r4_R_render.cpp:344-347): the wpn_cut alpha overdraw for the
        // second weapon scope viewport. Draws nothing for MAIN_VIEWPORT, which is the
        // only viewport the reference reaches it from.
        bgfxHDR::CutPass((u16)Device.dwWidth, (u16)Device.dwHeight);
        // r2_RT_luminance_cur / _dest swap (r4_rendertarget_phase_combine.cpp:678): the
        // value the sky and combine_1 just used stays current for the
        // whole frame, the result of this frame's chain becomes it for the next one.
        bgfxHDR::EndFrameLuminance();
        bgfxHDR::SMAAPass((u16)Device.dwWidth, (u16)Device.dwHeight);
        // LDR post-process (AXR CRenderTarget::phase_pp,
        // r4_rendertarget_phase_combine.cpp:667-671): the s_color (rt_Color)
        // image to the backbuffer - gamma/brightness/contrast, noise and the
        // color-map path. Always runs (PP_Complex is TRUE by the HOLGER-HACK);
        // UI draws on top of it as before.
        bgfxHDR::PpPass((u16)Device.dwWidth, (u16)Device.dwHeight);
        if (currentViewPort == MAIN_VIEWPORT)
            bgfxRenderHudPass();    // actor hands + weapon (see bgfxRenderCompat)
        bgfxClearDynamic();
    }

    // [FFT++]
    virtual void BeforeWorldRender() override {}
    virtual void AfterWorldRender() override {}

    // Screenshot
    virtual void Screenshot(ScreenshotMode mode = SM_NORMAL, LPCSTR name = 0) override
    {
        if (mode != SM_NORMAL)
            return; // gamesave/mp modes need DDS — not implemented yet

        static u32 s_ssCount = 0;
        char buf[64];
        // bgfx hands the frame to XrCbScreenShot (bgfxRenderDeviceRender.cpp:55),
        // which writes the PNG into $screenshots$ - the name is just the file.
        if (name && name[0])
        {
            strncpy_s(buf, name, _TRUNCATE);
        }
        else
        {
            xr_sprintf(buf, sizeof(buf), "ssq_%u", ++s_ssCount);
        }
        bgfx_frame_buffer_handle_t fb;
        fb.idx = 0xFFFF; // default framebuffer
        bgfx_request_screen_shot(fb, buf);
    }
    virtual void Screenshot(ScreenshotMode mode, CMemoryWriter& memory_writer) override {}
    virtual void ScreenshotAsyncBegin() override {}
    virtual void ScreenshotAsyncEnd(CMemoryWriter& memory_writer) override {}

    virtual void CreatePanorama() override {}

    // Render mode
    virtual void rmNear() override {}
    virtual void rmFar() override {}
    virtual void rmNormal() override {}
    virtual u32 memory_usage() override { return 0; }

    virtual u32 active_phase() override { return 0; }
    virtual void RenderToTarget(RRT target) override {}

    virtual bool isActorShadowEnabled() override { return false; }

    virtual void RenderApplyRTandZB() override {}

protected:
    Fmatrix       m_transform  = Fidentity;   // set_Transform
    BOOL          m_hud        = FALSE;       // set_HUD / get_HUD
    BOOL          m_invisible  = FALSE;       // set_Invisible
    BOOL          m_ui         = FALSE;       // set_UI
    IRenderable*  m_object     = nullptr;     // set_Object

    virtual void ScreenshotImpl(ScreenshotMode mode, LPCSTR name, CMemoryWriter* memory_writer) override {}
};
