#include "stdafx.h"
#pragma hdrstop

#include "bgfxRenderCompat.h"
#include "bgfxPuddles.h"
#include "bgfxVisualTypes.h"
#include "bgfxVisualCompat.h"
#include "bgfxCROS.h"
#include "bgfxD3DX.h"
#include "ModelPool.h"
#include "FBasicVisual.h"
#include "FVisual.h"
#include "FProgressive.h"
#include "FTreeVisual.h"
#include "FLOD.h"
#include "FHierrarhyVisual.h"
#include "FSkinned.h"
#include "SkeletonCustom.h"
#include "ParticleEffect.h"
#include "ParticleGroup.h"
#include "PSLibrary.h"
#include "../../../xrEngine/fmesh.h"
#include "../../../xrEngine/xrLevel.h"

#include "../bgfx_capi.h"
#include "../bgfxWorldProgram.h"
#include "../bgfxUIShader.h"
#include "../bgfxUIProgram.h"

#include "../../../xrEngine/Render.h"
#include "../../../xrEngine/IGame_Level.h"
#include "../../../xrEngine/IGame_Persistent.h"
#include "../../../xrEngine/Environment.h"
#include "../../../xrEngine/xr_object.h"
#include "../../../xrEngine/device.h"
#include "../../../xrEngine/CustomHUD.h"
#include "bgfxModelBridge.h"
#include "bgfxHDR.h"
#include "bgfxWallMarks.h"

// Ported light database (AXR R4 1:1): CLight_DB, light, light_Package.
#include "Light_DB.h"
#include "Light_Package.h"

// ============================================================================
// xrRender console variables used by the ported light files.
// The xrRender module (xrRender_console.cpp) is not part of this solution,
// so the ECORE_API externs from Layers/xrRender/xrRender_console.h are defined
// here with the reference defaults (xrRender_console.cpp line numbers kept).
// ============================================================================
int			ps_r__LightSleepFrames = 10;										// xrRender_console.cpp:200
// Sunshaft gate + params (xrRender_console.cpp:78, :88, :351-352). Same shape as
// ps_r__LightSleepFrames above: the xrRender module is not built, so the port
// carries the reference defaults.
u32			ps_r_sun_shafts = 2;
u32			ps_sunshafts_mode = 1;
float		ps_r2_ss_sunshafts_length = 1.f;
float		ps_r2_ss_sunshafts_radius = 1.f;
// Motion-blur scale (xrRender_console.cpp:293, default .1f). Feeds the combine
// m_blur uniform (r4_rendertarget_phase_combine.cpp:112-113).
float		ps_r2_mblur = .1f;
// Rain drops on the HUD glass (xrRender_console.cpp:357-358) + the post-screen
// switchboard (xrRender_console.cpp:363-367, R2FLAG_RAIN_DROPS on by default).
float		ps_r2_rain_drops_intensity = 0.00025f;
float		ps_r2_rain_drops_speed = 1.25f;
Flags32		ps_r2_postscreen_flags = { R_FLAG_HUD_MASK
	| R_FLAG_HUD_DYN_EFFECTS
	| R2FLAG_RAIN_DROPS
	| R_FLAG_CHROMATIC_ABERRATION
};
Flags32		ps_r2_ls_flags = { R2FLAG_SUN									// xrRender_console.cpp:247-265
	| R2FLAG_EXP_DONT_TEST_UNSHADOWED
	| R2FLAG_USE_NVSTENCIL | R2FLAG_EXP_SPLIT_SCENE
	| R2FLAG_EXP_MT_CALC | R3FLAG_DYN_WET_SURF
	| R3FLAG_VOLUMETRIC_SMOKE
	| R3FLAG_MSAA_OPT
	| R3FLAG_GBUFFER_OPT
	| R2FLAG_DETAIL_BUMP
	| R2FLAG_DOF
	| R2FLAG_SOFT_PARTICLES
	| R2FLAG_SOFT_WATER
	| R2FLAG_STEEP_PARALLAX
	| R2FLAG_SUN_FOCUS
	| R2FLAG_SUN_TSM
	| R2FLAG_TONEMAP
	| R2FLAG_EXP_MT_DETAILS
	};
// Anti-aliasing mode switch (xrRender_console.cpp:21, the R2 default is 1 = none).
// The reference picks exactly one post AA pass off it, 1:1
// (r4_rendertarget_phase_combine.cpp):
//   r2_aa_mode == 2 -> phase_fxaa   (:455-460, PIX_EVENT(FXAA))
//   r2_aa_mode == 3 -> phase_dlaa   (:463-467)
//   r2_aa_mode == 4 -> phase_smaa   (:470-475, PIX_EVENT(SMAA))
// so the port has to carry the switch: the aa passes are alternatives, not a chain.
// The default stays 4 (= SMAA) rather than the R4 1 because this port has always
// run SMAA every frame (SMAAPass was unconditional until the FXAA pass landed) and
// dropping it would silently change the shipped frame; CMD4 (xrRender_console.cpp:1280)
// is unreachable here the same way every other xrRender console command is.
u32			r2_aa_mode = 4;
// f_bloom_factor animation speed (xrRender_console.cpp:283, "bloom_speed" 100.0f) and
// the FASTBLOOM box width (:282, "bloom_kernel_b" 0.7f). Both feed phase_bloom
// (r4_rendertarget_phase_bloom.cpp:120 f_bloom_factor -> b_params.w and :141-142
// dd = (1/_w, 1/_h) * ps_r2_ls_bloom_kernel_b).
float		ps_r2_ls_bloom_speed = 100.0f;
float		ps_r2_ls_bloom_kernel_b = 0.7f;
// Light-flare mode switch (xrRender_console.cpp:150, default 2) and the gate it drives,
// CRenderTarget::render_flare's call site (r4_rendertarget_accum_spot.cpp:257-259):
//   L->flags.bFlare && ((HudGlassEnabled && R_FLAG_HUD_MASK && ps_r2_flares == 2)
//                       || ps_r2_flares == 1)
// plus the lens-flare draw switch at r4_rendertarget_phase_combine.cpp:663.
u32			ps_r2_flares = 2;
int			ps_r2_GI_photons = 16;											// xrRender_console.cpp:295
float		ps_r2_GI_clip = EPS_L;											// xrRender_console.cpp:296
float		ps_r2_GI_refl = .9f;											// xrRender_console.cpp:297
float		ps_r2_slight_fade = 0.5f;										// xrRender_console.cpp:325
// Spot shadow-map depth range and bias - the fRange / fBias of
// r4_rendertarget_accum_spot.cpp:95 and :101, i.e. the _33 and _43 rows of
// m_TexelAdjust. bgfxHDR::SpotShadowMatrix reads these two live, so the
// r2_ls_depth_scale / r2_ls_depth_bias console commands (xrRender_console.cpp:1220-1221)
// reach the port exactly as they reach the reference. The reference's defaults are
// 1.00001f / -0.0003f (xrRender_console.cpp:298-299), NOT the 1.0f / -0.0001f its
// own header comments quote (xrRender_console.h:121-122).
float		ps_r2_ls_depth_scale = 1.00001f;								// xrRender_console.cpp:298
float		ps_r2_ls_depth_bias = -0.0003f;								// xrRender_console.cpp:299
float		ps_r2_sun_lumscale = 1.0f;	// xrRender_console.cpp:312 fallback ("start_settings"/"sun_lumscale", no advanced_settings in this layer)
float		ps_r2_aref_strength = 300.f;	// xrRender_console.cpp (READ_IF_EXISTS "start_settings"/"r2_aref_strength", 300.f)
BOOL		r2_sun_static = FALSE;	// xrRender_console.cpp (no CCC_Mask command; R2FLAG_SUN_STATIC half of o.sunstatic in r4.cpp:279 deliberately dropped, see bgfxRenderInterface.h:169-182)
float		r_ssaGLOD_start = 0.f, r_ssaGLOD_end = 0.f;	// r__dsgraph_build.cpp:20 (runtime-computed in r2_R_calculate, not ported)

// ============================================================================
// Global instances
// ============================================================================
CRender RImplementation;

static CLightTarget g_lightTarget;	// live target for light::set_texture (port/light.cpp:84)

CRender::CRender() : phase(PHASE_NONE), pool(nullptr)
{
	ZeroMemory(&o, sizeof(o));	// dx10_msaa=0: bgfx has no D3D MSAA accumulator path
	Target = &g_lightTarget;
}
CRender::~CRender()
{
	if (pool)
		xr_delete(pool);
}

void bgfxEnsureModelPool()
{
	if (!RImplementation.pool)
		RImplementation.pool = xr_new<CModelPool>();
}

// CRender::LoadLights вЂ” archive_sourse/Layers/xrRenderPC_R4/r4_loader.cpp:325-330, verbatim.
void CRender::LoadLights(IReader* fs)
{
	// lights
	Lights.Load(fs);
	Lights.LoadHemi();
}

// light_Package::clear вЂ” SourcesAXR/Layers/xrRender/Light_Package.cpp:4-9, verbatim.
void	light_Package::clear()
{
	v_point.clear();
	v_spot.clear();
	v_shadowed.clear();
}

// SourcesAXR/Layers/xrRender/Light_Package.cpp:12-71, verbatim. sort / vis_prepare /
// vis_update used to be absent from this layer for want of light::vis_prepare /
// light::vis_update (light_vis.cpp, not ported); port/light_vis.cpp is the R4
// light_vis.cpp 1:1, so the whole package interface is here now.
//
// vis_prepare / vis_update are the OCCQ half of the frame: r4_R_render.cpp:427 calls
// vis_prepare right after the shadow maps are packed, r4_R_render.cpp:555 calls
// vis_update, and render_lights - the function that tests vis.visible before every
// accum_point / accum_spot (r2_R_lights.cpp:193, :204, :251, :264) - runs right after.
IC bool pred_light_cmp(light* _1, light* _2)
{
	return _1->range > _2->range; // sort by range
}

void	light_Package::sort		()
{
	// resort lights (pending -> at the end), maintain stable order
	std::stable_sort	(v_point.begin(),	v_point.end(),		pred_light_cmp);
	std::stable_sort	(v_spot.begin(),	v_spot.end(),		pred_light_cmp);
	std::stable_sort	(v_shadowed.begin(),v_shadowed.end(),	pred_light_cmp);
}

void light_Package::vis_prepare()
{
    for (light* L : v_point)
        L->vis_prepare();
    for (light* L : v_shadowed)
        L->vis_prepare();
    for (light* L : v_spot)
        L->vis_prepare();
}

void light_Package::vis_update()
{
    if (!v_spot.empty())
    {
        for (int it = v_spot.size() - 1; it >= 0; it--)
        {
            light* L = v_spot[it];
            L->vis_update();
        }
    }

    if (!v_shadowed.empty())
    {
        for (int it = v_shadowed.size() - 1; it >= 0; it--)
        {
            light* L = v_shadowed[it];
            L->vis_update();
        }
    }

    if (!v_point.empty())
    {
        for (int it = v_point.size() - 1; it >= 0; it--)
        {
            light* L = v_point[it];
            L->vis_update();
        }
    }
}

// ============================================================================
// Hardware occlusion queries
//
// CRender::occq_begin / occq_end / occq_get / occq_free are r4.h:253-256, which forward
// to R_occlusion (archive_sourse/Layers/xrRender/r__occlusion.cpp). On top of that shape
// sits bgfx's hardware query: bgfx_create_occlusion_query (bgfx.idl.inl:658),
// bgfx_submit_occlusion_query (:1280) and bgfx_get_result (:665), which on D3D11 are
// OcclusionQueryD3D11::begin / ::end / ::resolve (renderer_d3d11.cpp:6181-6224).
//
// ONE DIFFERENCE FROM THE REFERENCE, and it is forced by bgfx: R_occlusion::occq_get
// SPINS until GetData answers (r__occlusion.cpp:122-132, up to 500 ms), so the caller
// gets this frame's verdict. bgfx cannot block - getResult only reads what the render
// thread has already retired (bgfx_p.h:7063-7079) and answers NoResult until then - so a
// query submitted now is answered a frame or two later. The pool below therefore keeps
// each handle across tests and reports the answer of the PREVIOUS submit, which is what
// light_vis.cpp:88-89 (10..20 frames to the next test of a visible light) is built to
// absorb. Nothing else changes shape: occq_begin still hands back an ID, occq_get still
// returns a fragment count whose zero end means "culled".
// ============================================================================
namespace
{
	// R_occlusion::used / pool / fids (r__occlusion.cpp:3-5). The ID handed to the caller
	// is the slot index - light::vis.query_id (light.h:73) keeps it across frames, so a
	// slot IS a light, and occq_begin honours the ID it is given when that slot is live.
	// 64 is well under bgfx's caps.limits.maxOcclusionQueries and over the number of
	// shadowed point/spot lights a frame can plausibly test.
	const u32	kOccqSlots = 64;
	// The reference's worst case for a fully visible volume (r__occlusion.cpp:113 sets
	// exactly this on a timeout) and this port's "no answer yet" value: both readers -
	// smapvis::flushoccq (light_smapvis.cpp:85) and light::vis_update (light_vis.cpp:100)
	// - read "big" as visible and only the zero end as culled.
	const u64	kOccqVisible = 0xFFFFFFFFull;
	// How long a submit may go unanswered before its handle is dropped and the light is
	// declared visible again. A visible light is 10..20 frames from its next test, so four
	// frames of slack costs nothing and bounds the damage if a backend loses a query.
	const u32	kOccqResolveTimeout = 4;

	struct SOccqSlot
	{
		bgfx_occlusion_query_handle_t	query;
		u32							submitFrame;
		u64							fragments;		// what occq_get reports
		bool						submitted;		// a submit is outstanding on `query`
	};

	SOccqSlot	s_occqSlots[kOccqSlots];
	u32			s_occqFree[kOccqSlots];
	u32			s_occqFreeTop = 0;
	bool		s_occqInit = false;
	bool		s_occqUsable = false;
	u32			s_occqOpen = 0xFFFFFFFFu;		// the slot occq_begin last handed out
	bool		s_occqDrawArmed = false;		// ...and whether it still wants its volume drawn

	void occq_init()
	{
		for (u32 i = 0; i < kOccqSlots; ++i)
		{
			s_occqSlots[i].query = BGFX_INVALID_HANDLE;
			s_occqSlots[i].submitFrame = 0;
			s_occqSlots[i].fragments = kOccqVisible;
			s_occqSlots[i].submitted = false;
			s_occqFree[i] = kOccqSlots - 1 - i;
		}
		s_occqFreeTop = kOccqSlots;
		s_occqInit = true;
		s_occqUsable = false;
		s_occqOpen = 0xFFFFFFFFu;
		s_occqDrawArmed = false;

		// BGFX_CAPS_OCCLUSION_QUERY (defines.h:450). Without it bgfx::getResult asserts
		// (bgfx.cpp:6637), so the whole chain stays off - which is also how the reference
		// behaves with no query support: R_occlusion::occq_begin hands back
		// iInvalidHandle and occq_get then answers 0xffffffff (r__occlusion.cpp:110-111).
		const bgfx_caps_t* caps = bgfx_get_caps();
		if (!caps)
			return;
		s_occqUsable = (0 != (caps->supported & BGFX_CAPS_OCCLUSION_QUERY)) &&
			(0 != caps->limits.maxOcclusionQueries);
	}

	// Reads the answer of the outstanding submit, if the backend has one. Invisible is
	// bgfx's word for a zero count (bgfx_p.h:7069 case 0), Visible is the only case that
	// also fills _result - the raw sample count, which is what both readers want.
	void occq_peek(u32 _id)
	{
		SOccqSlot& slot = s_occqSlots[_id];
		if (!slot.submitted)
			return;

		int32_t samples = 0;
		const bgfx_occlusion_query_result_t res = bgfx_get_result(slot.query, &samples);
		if (BGFX_OCCLUSION_QUERY_RESULT_NORESULT == res)
		{
			// Still in flight. light_vis.cpp:88-89 gives a visible light 10..20 frames
			// before it asks again, so this is the normal state, not an error; the
			// timeout is only the escape hatch.
			if (Device.dwFrame - slot.submitFrame <= kOccqResolveTimeout)
				return;
			bgfx_destroy_occlusion_query(slot.query);
			slot.query = bgfx_create_occlusion_query();
			slot.submitted = false;
			slot.fragments = kOccqVisible;
			return;
		}

		slot.submitted = false;
		slot.fragments = (BGFX_OCCLUSION_QUERY_RESULT_VISIBLE == res)
			? (u64)(samples > 0 ? samples : 1)
			: 0ull;
	}
}

// R_occlusion::occq_begin (r__occlusion.cpp:52-97), with the D3D9 query object replaced
// by a bgfx handle. Returns the query order, which only the D3D9 backend had; bgfx
// resolves on its own schedule, so it is always 0 - light::vis.query_order (light.h:73)
// has no other reader (light_vis.cpp:75 only stores it).
u32 CRender::occq_begin(u32& ID)
{
	ID = 0xFFFFFFFFu;
	s_occqOpen = 0xFFFFFFFFu;
	s_occqDrawArmed = false;

	if (!s_occqInit)
		occq_init();
	if (!s_occqUsable)
		return 0;

	bgfx_program_handle_t prog = BGFX_INVALID_HANDLE;
	bgfx_vertex_buffer_handle_t vb = BGFX_INVALID_HANDLE;
	bgfx_index_buffer_handle_t ib = BGFX_INVALID_HANDLE;
	bgfx_vertex_layout_handle_t layout = BGFX_INVALID_HANDLE;
	if (!bgfxHDR::bgfxOccqResourcesGet(prog, vb, ib, layout))
		return 0;

	u32 id = ID;
	if (id >= kOccqSlots || !bgfxIsValid(s_occqSlots[id].query))
	{
		// A fresh test (or one whose slot was released). Out of slots is the reference's
		// CreateQuery failure (r__occlusion.cpp:75-82): no ID, and the reader that follows
		// gets the "visible" answer.
		if (0 == s_occqFreeTop)
			return 0;
		id = s_occqFree[--s_occqFreeTop];
		s_occqSlots[id].query = bgfx_create_occlusion_query();
		s_occqSlots[id].fragments = kOccqVisible;
		s_occqSlots[id].submitted = false;
		if (!bgfxIsValid(s_occqSlots[id].query))
		{
			s_occqFree[s_occqFreeTop++] = id;
			return 0;
		}
	}
	else
	{
		// The slot is live: collect the answer the previous submit produced, if any.
		occq_peek(id);
	}

	ID = id;
	s_occqOpen = id;
	// A second Begin on a query whose GetData has not come back yet is undefined for
	// D3D11, so the volume is drawn only when nothing is outstanding. Otherwise the
	// pending query keeps the one submit it already has and the caller reads the
	// previous answer - occq_peek has just refreshed it.
	s_occqDrawArmed = !s_occqSlots[id].submitted;
	return 0;
}

// R_occlusion::occq_end (r__occlusion.cpp:99-106). There is no EndQuery to call: bgfx
// opens and closes the D3D query inside the submit (renderer_d3d11.cpp:7343 and :7460),
// which CLightTarget::draw_volume makes between this call and the next occq_begin.
void CRender::occq_end(u32& ID)
{
	(void)ID;
	s_occqOpen = 0xFFFFFFFFu;
	s_occqDrawArmed = false;
}

// R_occlusion::occq_get (r__occlusion.cpp:108-147) minus the spin and minus the release:
// the handle has to outlive the answer (see the block comment above), so occq_free is
// left to light.cpp:63 and to the pool.
u64 CRender::occq_get(u32& ID)
{
	if (!s_occqUsable || ID >= kOccqSlots || !bgfxIsValid(s_occqSlots[ID].query))
		return kOccqVisible;
	occq_peek(ID);
	if (0 == s_occqSlots[ID].fragments)
		++RImplementation.stats.o_culled;
	else
		++RImplementation.stats.o_queries;
	return s_occqSlots[ID].fragments;
}

// R_occlusion::occq_free (r__occlusion.cpp:149-156): destroy the handle and return the
// slot to the free list. light.cpp:62-63 does this for a light that goes away with a
// test still pending, and CRender's own teardown is not reached in the port.
void CRender::occq_free(u32 ID)
{
	if (ID >= kOccqSlots)
		return;
	SOccqSlot& slot = s_occqSlots[ID];
	if (!bgfxIsValid(slot.query))
		return;
	bgfx_destroy_occlusion_query(slot.query);
	slot.query = BGFX_INVALID_HANDLE;
	slot.submitted = false;
	slot.fragments = kOccqVisible;
	if (s_occqFreeTop < kOccqSlots)
		s_occqFree[s_occqFreeTop++] = ID;
}

// CRenderTarget::draw_volume (r4_rendertarget.cpp), the volume draw light::vis_prepare
// issues between occq_begin and occq_end (light_vis.cpp:83). The reference rasterizes
// s_volume - the light's own falloff mesh - and lets the HW occlusion query count the
// fragments that survive the 0x01 stencil and the scene depth
// (r4_rendertarget.cpp:242 "dumb test", blender_light_occq.cpp:16-22). This port has no
// per-light mesh - accum_base_ps.sc evaluates the volumes per pixel - so the query runs
// over the light's spatial sphere, which is the same volume's bounding sphere. That can
// only ever be the looser test: the box circumscribes the cone, so it can lose a fragment
// the reference counted but it cannot cull a light the reference would have kept.
void CLightTarget::draw_volume(light* L)
{
	if (!L || 0xFFFFFFFFu == s_occqOpen || !s_occqDrawArmed)
		return;

	bgfx_program_handle_t prog = BGFX_INVALID_HANDLE;
	bgfx_vertex_buffer_handle_t vb = BGFX_INVALID_HANDLE;
	bgfx_index_buffer_handle_t ib = BGFX_INVALID_HANDLE;
	bgfx_vertex_layout_handle_t layout = BGFX_INVALID_HANDLE;
	if (!bgfxHDR::bgfxOccqResourcesGet(prog, vb, ib, layout))
		return;

	// R4's s_volume spans the attenuation range (light.cpp builds it from L->range) and
	// the sphere is what ISpatial registers the light with. Taking the larger of the two,
	// with the same 1.01 slack light_vis.cpp:61 gives its own safe-area test, keeps the
	// box a superset of the reference's volume in every case.
	const float sphereR = L->spatial.sphere.R;
	float radius = L->range;
	if (_valid(sphereR) && sphereR > radius)
		radius = sphereR;
	radius *= 1.01f;
	if (!_valid(radius) || radius <= 0.f)
		return;

	Fmatrix xform;
	// scale() sets the matrix up from scratch (_matrix.h:257-261) and translate_over()
	// only writes the translation column (:242-246), so this order is translate * scale.
	xform.scale(radius, radius, radius);
	xform.translate_over(L->position);

	u32 numVerts = 0, numIndices = 0;
	bgfxHDR::bgfxOccqCubeVertices(numVerts);
	bgfxHDR::bgfxOccqCubeIndices(numIndices);

	// r4_rendertarget_phase_occq.cpp:10-12 and blender_light_occq.cpp:22-23: colour
	// writes off, culling off, depth test on with no depth write. The stencil is already
	// the ">= 1" mask light_vis.cpp:82 set (D3DCMP_LESSEQUAL, 0x01) - it is deliberately
	// NOT restated here, so the query reads exactly the state vis_prepare set up.
	bgfx_set_transform(xform.m, 1);
	bgfx_set_state(BGFX_STATE_DEPTH_TEST_LEQUAL, 0);
	bgfx_set_vertex_buffer_with_layout(0, vb, 0, numVerts, layout);
	bgfx_set_index_buffer(ib, 0, numIndices);

	// The submit IS the query: renderer_d3d11.cpp:7343-7345 wraps this draw in
	// OcclusionQueryD3D11::begin and :7460 in ::end.
	bgfx_submit_occlusion_query(bgfxHDR::kSceneView, prog,
		s_occqSlots[s_occqOpen].query, 0, BGFX_SUBMIT_INTERNAL_OCCLUSION_VISIBLE);

	s_occqSlots[s_occqOpen].submitted = true;
	s_occqSlots[s_occqOpen].submitFrame = Device.dwFrame;
	s_occqDrawArmed = false;
}

// Submits one particle visual. CParticleEffect::Render feeds its live PAPI
// particle array to bgfxParticles::SubmitPAPI (particle view, kView=6).
// CParticleGroup has no Render of its own (same as the reference), so its
// items' visuals are walked and each effect rendered individually.
void bgfxDrawParticleVisual(dxRender_Visual* v)
{
	if (!v)
		return;
	switch (v->Type)
	{
	case MT_PARTICLE_EFFECT:
		static_cast<PS::CParticleEffect*>(v)->Render(0.f);
		break;
	case MT_PARTICLE_GROUP:
	{
		PS::CParticleGroup* g = static_cast<PS::CParticleGroup*>(v);
		for (PS::CParticleGroup::SItemVecIt it = g->items.begin(); it != g->items.end(); ++it)
		{
			xr_vector<dxRender_Visual*> visuals;
			it->GetVisuals(visuals);
			for (dxRender_Visual* e : visuals)
				bgfxDrawParticleVisual(e);
		}
		break;
	}
	default:
		break;
	}
}

// ============================================================================
// CPU-side geometry store.
// The ported visuals reference buffers by a global u32 id resolved through
// RImplementation.getVB/getIB/getVB_Format. The geometry container is parsed
// from level.geom into real, reference-counted CPU buffers keyed by id.
// Before that container is loaded the ids still resolve to the empty stubs
// below (used by game models that reference level-geometry ids early).
// ============================================================================

namespace
{
	const u32 MAX_GEOM_IDS = 4096;
	ID3DVertexBuffer*   s_vb[MAX_GEOM_IDS] = {};
	ID3DIndexBuffer*    s_ib[MAX_GEOM_IDS] = {};

	// Real geometry store (filled from level.geom)
	bool                                    s_geomLoaded = false;
	xr_vector<xr_vector<D3DVERTEXELEMENT9>> s_dcl;       // declarators (main)
	xr_vector<ID3DVertexBuffer*>            s_vbList;    // vertex buffers (main)
	xr_vector<ID3DIndexBuffer*>             s_ibList;    // index buffers (main)
	xr_vector<xr_vector<D3DVERTEXELEMENT9>> s_fastDcl;   // fast geometry (.geomx)
	xr_vector<ID3DVertexBuffer*>            s_fastVbList;
	xr_vector<ID3DIndexBuffer*>             s_fastIbList;
	xr_vector<FSlideWindowItem>             s_swis;      // slide-window items

	ID3DVertexBuffer*& vbSlot(int ID) { return s_vb[ID % MAX_GEOM_IDS]; }
	ID3DIndexBuffer*&  ibSlot(int ID) { return s_ib[ID % MAX_GEOM_IDS]; }

	void ensureVB(int ID)
	{
		if (!vbSlot(ID))
			vbSlot(ID) = bgfxCreateVertexBufferEmpty(1, 4);   // 1 vertex, 4 bytes
	}
	void ensureIB(int ID)
	{
		if (!ibSlot(ID))
			ibSlot(ID) = bgfxCreateIndexBufferEmpty(1);
	}

	void clearGeometryStore()
	{
		for (ID3DVertexBuffer* b : s_vbList)     if (b) b->Release();
		for (ID3DVertexBuffer* b : s_fastVbList) if (b) b->Release();
		for (ID3DIndexBuffer*  b : s_ibList)     if (b) b->Release();
		for (ID3DIndexBuffer*  b : s_fastIbList) if (b) b->Release();
		s_vbList.clear();  s_fastVbList.clear();
		s_ibList.clear();  s_fastIbList.clear();
		s_dcl.clear();     s_fastDcl.clear();
		for (FSlideWindowItem& swi : s_swis) xr_free(swi.sw);
		s_swis.clear();
		s_geomLoaded = false;
	}
}

ID3DVertexBuffer* CRender::getVB(int ID, bool fast)
{
	if (fast)
	{
		if (s_geomLoaded && ID >= 0 && ID < (int)s_fastVbList.size()) return s_fastVbList[ID];
		if (s_geomLoaded && ID >= 0 && ID < (int)s_vbList.size())     return s_vbList[ID];
	}
	else if (s_geomLoaded && ID >= 0 && ID < (int)s_vbList.size())
		return s_vbList[ID];
	ensureVB(ID);
	return vbSlot(ID);
}

ID3DIndexBuffer* CRender::getIB(int ID, bool fast)
{
	if (fast)
	{
		if (s_geomLoaded && ID >= 0 && ID < (int)s_fastIbList.size()) return s_fastIbList[ID];
		if (s_geomLoaded && ID >= 0 && ID < (int)s_ibList.size())     return s_ibList[ID];
	}
	else if (s_geomLoaded && ID >= 0 && ID < (int)s_ibList.size())
		return s_ibList[ID];
	ensureIB(ID);
	return ibSlot(ID);
}

D3DVERTEXELEMENT9* CRender::getVB_Format(int ID, bool fast)
{
	const xr_vector<xr_vector<D3DVERTEXELEMENT9>>& list = fast ? s_fastDcl : s_dcl;
	if (s_geomLoaded && ID >= 0 && ID < (int)list.size() && !list[ID].empty())
		return const_cast<D3DVERTEXELEMENT9*>(&list[ID][0]);
	if (fast && s_geomLoaded && ID >= 0 && ID < (int)s_dcl.size() && !s_dcl[ID].empty())
		return const_cast<D3DVERTEXELEMENT9*>(&s_dcl[ID][0]);
	static D3DVERTEXELEMENT9 decl[MAX_FVF_DECL_SIZE];
	decl[0] = D3DVERTEXELEMENT9{0,0,D3DDECLTYPE_FLOAT3,0,D3DDECLUSAGE_POSITION,0};
	decl[1] = D3DVERTEXELEMENT9{0xFF,0xFF,D3DDECLTYPE_UNUSED,0,0,0};
	return decl;
}

ref_shader CRender::getShader(int id)
{
	(void)id;
	return ref_shader();   // shader pipeline stubbed -> empty ref
}

void CRender::add_SkeletonWallmark(const intrusive_ptr<CSkeletonWallmark,intrusive_base>& wm)
{
	bgfxWallMarks::AddSkeletonWallmark(wm);
}

// ============================================================================
// Model pool bridge
// ============================================================================
IRenderVisual* CRender::model_Create(LPCSTR name, IReader* data)
{
	bgfxEnsureModelPool();
	return RImplementation.pool ? RImplementation.pool->Create(name) : nullptr;
}

IRenderVisual* CRender::model_CreateParticles(LPCSTR name)
{
	bgfxEnsureModelPool();
	if (!RImplementation.pool)
		return nullptr;

	CPSLibrary& lib = bgfxPSLibrary();
	PS::CPEDef* SE = lib.FindPED(name);
	if (SE)
		return RImplementation.pool->CreatePE(SE);

	PS::CPGDef* SG = lib.FindPGD(name);
	R_ASSERT3(SG, "Particle effect or group doesn't exist", name);
	if (!SG)
		return nullptr;
	return RImplementation.pool->CreatePG(SG);
}

IRenderVisual* CRender::model_CreateChild(LPCSTR name, IReader* data)
{
	bgfxEnsureModelPool();
	return RImplementation.pool ? RImplementation.pool->CreateChild(name, data) : nullptr;
}

IRenderVisual* CRender::model_Duplicate(IRenderVisual* V)
{
	bgfxEnsureModelPool();
	return RImplementation.pool ? RImplementation.pool->Instance_Duplicate(static_cast<dxRender_Visual*>(V)) : V;
}

void CRender::model_Delete(IRenderVisual*& V, BOOL bDiscard)
{
	bgfxEnsureModelPool();
	if (RImplementation.pool)
	{
		dxRender_Visual* dv = static_cast<dxRender_Visual*>(V);
		RImplementation.pool->Delete(dv, bDiscard);
		V = dv;
	}
}

IRenderVisual* CRender::getVisual(int id)
{
	if (id < 0 || id >= (int)Visuals.size())
		return nullptr;
	return Visuals[id];
}

namespace
{
	void dumpHex(const char* tag, IReader* c, u32 nbytes)
	{
		u32 n = c->length() < nbytes ? c->length() : nbytes;
		char hex[128];
		const u8* p = (const u8*)c->pointer();
		u32 off = 0;
		while (off < n)
		{
			u32 chunk = n - off;
			if (chunk > 60) chunk = 60;
			for (u32 b = 0; b < chunk; b++)
				sprintf(hex + b * 2, "%02X", p[off + b]);
			hex[chunk * 2] = 0;
			LogInfo("%s+%04X: %s", tag, off, hex);
			off += chunk;
			if (off >= 512) break;
		}
	}

	void dumpChunkIterator(const char* tag, IReader* fs, int maxN)
	{
		u32 id = 0;
		IReader* prev = 0;
		int n = 0;
		while (n < maxN && (prev = fs->open_chunk_iterator(id, prev)) != 0)
		{
			if (n < 60)
				LogInfo("%s[%d] id=%u len=%u", tag, n, id, (u32)prev->length());
			++n;
		}
		LogInfo("%s total=%d", tag, n);
	}
}

void CRender::load_visuals(IReader* fs)
{
	// --- bgfxport: dump level packet layout so we can locate the geometry
	IReader* vis = fs->open_chunk(fsL_VISUALS);
	if (!vis)
	{
		LogInfo("VIS: fsL_VISUALS NOT FOUND");
		return;
	}
	dumpHex("VIS3", vis, 512);
	dumpChunkIterator("VIS3i", vis, 400);
	// --- end dump

	bgfxEnsureModelPool();

	IReader* chunk = 0;
	u32 index = 0;
	dxRender_Visual* V = 0;
	ogf_header H;

	while ((chunk = vis->open_chunk(index)) != 0)
	{
		chunk->r_chunk_safe(OGF_HEADER, &H, sizeof(H));
		if (index < 8)
			LogInfo("LVIS[%u] type=%u shader_id=%u", index, (u32)H.type, (u32)H.shader_id);
		if (index < 2)
			dumpChunkIterator("VISOGF", chunk, 40);
		V = pool->Instance_Create((u16)H.type);
		V->Load(0, chunk, 0);
		Visuals.push_back(V);
		LogInfo("LVIS visual[%u] type=%u", index, (u32)H.type);
		chunk->close();
		index++;
	}
	vis->close();
	LogInfo("VIS: visuals loaded=%u", (u32)Visuals.size());
}

// ============================================================================
// level.geom: fsL_VB / fsL_IB containers (mirror of the original R2 LoadBuffers)
// ============================================================================
void CRender::load_buffers(IReader* geomFile, bool fast)
{
	xr_vector<xr_vector<D3DVERTEXELEMENT9>>& _DCL = fast ? s_fastDcl  : s_dcl;
	xr_vector<ID3DVertexBuffer*>&            _VB  = fast ? s_fastVbList : s_vbList;
	xr_vector<ID3DIndexBuffer*>&             _IB  = fast ? s_fastIbList : s_ibList;

	// Vertex buffers
	IReader* fs = geomFile->open_chunk(fsL_VB);
	if (!fs)
	{
		LogInfo("GEOM: fsL_VB NOT FOUND");
		return;
	}
	u32 count = fs->r_u32();
	_DCL.resize(count);
	_VB.resize(count);
	for (u32 i = 0; i < count; i++)
	{
		// decl (probe in place - always terminated by D3DDECL_END)
		const D3DVERTEXELEMENT9* dclp = (const D3DVERTEXELEMENT9*)fs->pointer();
		u32 dcl_len = D3DXGetDeclLength(dclp) + 1;
		_DCL[i].resize(dcl_len);
		fs->r(&_DCL[i][0], dcl_len * sizeof(D3DVERTEXELEMENT9));

		u32 vCount = fs->r_u32();
		u32 vSize  = D3DXGetDeclVertexSize(&_DCL[i][0], 0);
		LogInfo("* [Loading VB] %d verts, %d Kb (stride %d) decl[%d]", vCount, (vCount*vSize)/1024, vSize, dcl_len);

		ID3DVertexBuffer* vb = bgfxCreateVertexBufferEmpty(vCount, vSize);
		if (vb->data.size())
			fs->r(&vb->data[0], (int)vb->data.size());
		_VB[i] = vb;
	}
	fs->close();

	// Index buffers
	fs = geomFile->open_chunk(fsL_IB);
	if (!fs)
	{
		LogInfo("GEOM: fsL_IB NOT FOUND");
		return;
	}
	count = fs->r_u32();
	_IB.resize(count);
	for (u32 i = 0; i < count; i++)
	{
		u32 iCount = fs->r_u32();
		LogInfo("* [Loading IB] %d indices, %d Kb", iCount, (iCount*2)/1024);

		ID3DIndexBuffer* ib = bgfxCreateIndexBufferEmpty(iCount);
		if (ib->data.size())
			fs->r(&ib->data[0], (int)ib->data.size());
		_IB[i] = ib;
	}
	fs->close();

	LogInfo("GEOM: %s VB=%u IB=%u", fast ? "fast" : "main", (u32)_VB.size(), (u32)_IB.size());
}

// ============================================================================
// level.geom: fsL_SWIS container (mirror of the original R2 LoadSWIs)
// ============================================================================
void CRender::load_swis(IReader* geomFile)
{
	IReader* fs = geomFile->open_chunk(fsL_SWIS);
	if (!fs)
	{
		LogInfo("GEOM: fsL_SWIS NOT FOUND");
		return;
	}
	u32 item_count = fs->r_u32();
	for (FSlideWindowItem& swi : s_swis) if (swi.sw) xr_free(swi.sw);
	s_swis.clear();
	s_swis.resize(item_count);
	for (u32 c = 0; c < item_count; c++)
	{
		FSlideWindowItem& swi = s_swis[c];
		swi.reserved[0] = fs->r_u32();
		swi.reserved[1] = fs->r_u32();
		swi.reserved[2] = fs->r_u32();
		swi.reserved[3] = fs->r_u32();
		swi.count      = fs->r_u32();
		swi.sw         = xr_alloc<FSlideWindow>(swi.count);
		fs->r(swi.sw, sizeof(FSlideWindow) * swi.count);
	}
	fs->close();
	LogInfo("GEOM: swis=%u", item_count);
}

FSlideWindowItem* CRender::getSWI(u32 ID)
{
	if (ID < (u32)s_swis.size())
		return &s_swis[ID];
	static FSlideWindowItem s_dummy;
	static FSlideWindow    s_window[1] = {{ 0, 1, 1 }};
	static bool            s_init = (s_dummy.sw = s_window, s_dummy.count = 1, true);
	(void)ID; (void)s_init;
	return &s_dummy;
}

// ============================================================================
// World-render pass.
// The level geometry (s_vbList/s_ibList) is uploaded once into bgfx static
// buffers; the camera already arrives on view 0 through SetCacheXform, so a
// draw call here is submit(view 0, worldProgram) with identity model matrix.
// First iteration: positions only, flat unlit color, depth test+write, no
// culling (avoids relying on winding until normals/culling are added).
// ============================================================================

namespace
{
	const uint64_t WORLD_STATE =
		  BGFX_STATE_WRITE_RGB
		| BGFX_STATE_WRITE_Z
		| BGFX_STATE_DEPTH_TEST_LESS
		| BGFX_STATE_MSAA;

	bgfx_vertex_layout_t              s_worldLayoutDesc = {};
	bgfx_vertex_layout_handle_t       s_worldLayout     = BGFX_INVALID_HANDLE;
	bgfx_vertex_layout_t              s_worldTerrainLayoutDesc = {};
	bgfx_vertex_layout_handle_t       s_worldTerrainLayout     = BGFX_INVALID_HANDLE;
	xr_vector<bgfx_vertex_buffer_handle_t> s_worldVbh;   // index-aligned with s_vbList
	xr_vector<bgfx_index_buffer_handle_t>  s_worldIbh;   // index-aligned with s_ibList
	xr_vector<u8>                        s_worldVbHasUv1; // 1 = buffer includes lightmap UV1
	bgfx_index_buffer_handle_t           s_worldLodIbh = BGFX_INVALID_HANDLE;
	int                                 s_worldUploaded = 0;
	int                                 g_worldDiagLogN = 0;
	bgfx_program_handle_t               s_worldProgram = BGFX_INVALID_HANDLE;
	bgfx_program_handle_t               s_worldDistortProgram = BGFX_INVALID_HANDLE;
	bgfx_program_handle_t               s_worldDecalProgram = BGFX_INVALID_HANDLE;
	bgfx_program_handle_t               s_worldTerrainProgram = BGFX_INVALID_HANDLE;

	// Byte offset of the POSITION float3 in a vertex declaration, or -1.
	int worldPosOffset(const xr_vector<D3DVERTEXELEMENT9>& dcl)
	{
		for (const D3DVERTEXELEMENT9& e : dcl)
		{
			if (e.Stream == 0 && e.Usage == D3DDECLUSAGE_POSITION && e.Type == D3DDECLTYPE_FLOAT3)
				return e.Offset;
		}
		return -1;
	}

	// Byte offset of TEXCOORD0 in a vertex declaration, or -1. The level
	// sector geometry stores UVs packed: FLOAT2, SHORT2, SHORT4 or SHORT4N.
	int worldUvOffset(const xr_vector<D3DVERTEXELEMENT9>& dcl, int& outType)
	{
		for (const D3DVERTEXELEMENT9& e : dcl)
		{
			if (e.Stream == 0 && e.Usage == D3DDECLUSAGE_TEXCOORD && e.UsageIndex == 0)
			{
				if (e.Type != D3DDECLTYPE_FLOAT2 && e.Type != D3DDECLTYPE_FLOAT16_2
					&& e.Type != D3DDECLTYPE_SHORT2 && e.Type != D3DDECLTYPE_SHORT4
					&& e.Type != D3DDECLTYPE_SHORT4N && e.Type != D3DDECLTYPE_SHORT2N)
					continue;
				outType = e.Type;
				return e.Offset;
			}
		}
		return -1;
	}
    int worldUvOffset(const xr_vector<D3DVERTEXELEMENT9>& dcl)
    {
        int t = 0;
        return worldUvOffset(dcl, t);
    }

    // Byte offset and type of the per-vertex normal in a vertex declaration, or
    // -1. The AXR static geometry carries it as a D3DCOLOR: that is the
    // v_static.Nh semantic (common_iostructs.h:267-275, "nx, ny, nz, hemi
    // occlusion"), which the reference reads with unpack_D3DCOLOR() and then
    // unpack_bx2() (common_functions.h:114-115) at deffer_base_flat.vs:13-14.
    // Its .w is the reference hemi, deffer_base_flat.ps:37
    // h = I.position.w = I.Nh.w, and is carried through the repack untouched.
    // Declarations that use a plain float normal (FLOD.cpp:21-22) are converted
    // into the same D3DCOLOR byte layout here so one vertex layout serves all of
    // them. UBYTE4N is already the bx2 packing the shader expects.
    int worldNormalOffset(const xr_vector<D3DVERTEXELEMENT9>& dcl, int& outType)
    {
        for (const D3DVERTEXELEMENT9& e : dcl)
        {
            if (e.Stream != 0 || e.Usage != D3DDECLUSAGE_NORMAL || e.UsageIndex != 0)
                continue;
            switch (e.Type)
            {
            case D3DDECLTYPE_D3DCOLOR:
            case D3DDECLTYPE_FLOAT2:
            case D3DDECLTYPE_FLOAT3:
            case D3DDECLTYPE_FLOAT4:
            case D3DDECLTYPE_UBYTE4N:
                outType = e.Type;
                return e.Offset;
            default:
                continue;
            }
        }
        return -1;
    }

    // Encodes a normalized normal into the D3DCOLOR byte order the reference
    // shader sees: a D3DCOLOR's memory bytes are B, G, R, A and
    // unpack_D3DCOLOR() is the bgra swizzle that turns them into (R, G, B, A)
    // (common_functions.h:114-115), so byte 0 gets B, byte 2 gets R. wByte is
    // the hemi byte, 0..255.
    void packBx2Normal(float x, float y, float z, u32 wByte, u8 out[4])
    {
        const float enc[3] = { z, y, x };
        for (int i = 0; i < 3; ++i)
        {
            const float v = enc[i] * 0.5f + 0.5f;
            const long b = (long)(v * 255.0f + 0.5f);
            out[i] = (u8)(b < 0 ? 0 : (b > 255 ? 255 : b));
        }
        out[3] = (u8)(wByte > 255 ? 255 : wByte);
    }


	// IEEE 754 half -> float (used to expand FLOAT16_2 lightmap UVs).
	float unpackHalf(u16 h)
	{
		const u32 sign = (u32)((h >> 15) & 1u) << 31u;
		const u32 exp  = (u32)((h >> 10) & 0x1Fu);
		u32       man  = (u32)(h & 0x3FFu);
		u32       bits;
		if (exp == 0)
		{
			if (man == 0)
				bits = sign;
			else
			{
				// subnormal half
				int e = -24;
				u32 m = man;
				while ((m & 0x400u) == 0)
				{
					m <<= 1;
					++e;
				}
				m &= 0x3FFu;
				bits = sign | ((u32)(e + 127) << 23u) | (m << 13u);
			}
		}
		else if (exp == 0x1F)
			bits = sign | 0x7F800000u | (man << 13u); // inf/nan
		else
			bits = sign | ((exp + (u32)(127 - 15)) << 23u) | (man << 13u);
		float f;
		memcpy(&f, &bits, sizeof(f));
		return f;
	}

	struct WorldDiag
	{
		int drawn     = 0;
		int total     = 0;
		int skipType  = 0;
		int skipVb    = 0;
		int skipIb    = 0;
		int skipVar   = 0;
		int upSkipVb  = 0;
		int upSkipIb  = 0;
		int byType[32] = { 0 };
	};

	static WorldDiag g_worldDiag;

	// Texture cache for the world pass: diffuse texture name -> bgfx handle.
	// Loaded once via bgfxLoadUITexture (existing DDS/TGA loader), cached by
	// name so repeated meshes share one GPU texture.
	struct WorldTexEntry { xr_string name; bgfx_texture_handle_t handle; };
	xr_vector<WorldTexEntry> g_worldTextures;
	bgfx_uniform_handle_t   g_worldSampler = BGFX_INVALID_HANDLE;
	bgfx_uniform_handle_t   g_worldAlphaCtrl = BGFX_INVALID_HANDLE;
	bgfx_uniform_handle_t   g_worldSunStatic = BGFX_INVALID_HANDLE;
	bgfx_uniform_handle_t   g_worldFogParams = BGFX_INVALID_HANDLE;
	bgfx_uniform_handle_t   g_worldFogColor = BGFX_INVALID_HANDLE;
	bgfx_uniform_handle_t   g_worldMaskSampler = BGFX_INVALID_HANDLE;
	// The level lightmap sampler of the G-buffer writers (world_solid_ps.sc
	// `u_lmap`, the AXR `s_hemi` of deffer_base_flat.ps:23) and the switch that
	// tells them a lightmap is actually bound for this draw. The reference makes
	// the same choice at shader-compile time, per material, by defining
	// USE_LM_HEMI (uber_deffer.cpp:113-117) and picking deffer_*_lmh_*; bgfx
	// compiles one program, so the permutation is carried as a uniform.
	bgfx_uniform_handle_t   g_worldLmapSampler = BGFX_INVALID_HANDLE;
	bgfx_uniform_handle_t   g_worldLmapValid = BGFX_INVALID_HANDLE;
	bgfx_uniform_handle_t   g_worldDtSamplers[4] = { BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE };
	bgfx_uniform_handle_t   g_worldDtScale = BGFX_INVALID_HANDLE;
	bool g_worldTexturesReady = false;

	// Level shader name table from fsL_SHADERS. index 0 is empty, entries are
	// names like "effects\glow/glow\glow_red2" (texture paths, mixed slashes).
	xr_vector<xr_string> g_levelShaders;
	bool s_worldDecalPass = false;
// The distortion walk. r4_R_render.cpp collects bDistort visuals into mapDistort
// during the same build that fills the normal lists, and
// r__dsgraph_render_distort (r__dsgraph_render.cpp:696-702) replays that list
// into the mask target later, from phase_combine
// (r4_rendertarget_phase_combine.cpp:411-437). The port walks the same visual
// tree once per pass, so the mask geometry is its own walk: kDistortView is
// ordered right before the combine that reads the mask, which is what keeps
// "filled before read" true without a second scene submission.
bool s_worldDistortPass = false;
bgfx_uniform_handle_t s_worldDistortSampler = BGFX_INVALID_HANDLE;

	// Children of flora impostors (MT_LOD / FLOD) are present in the level's
	// Visuals array as top-level entries too (referenced by OGF_CHILDREN_L),
	// but the reference submits them only while the impostor is close enough
	// (r__dsgraph_build.cpp, MT_LOD case). Collected once so the top-level walk
	// skips them and bgfxWorldDrawLod decides when they are drawn.
	xr_set<dxRender_Visual*> s_flodChildren;
	bool s_flodChildrenReady = false;

	enum WorldDecalKind
	{
		WDK_NONE = 0,
		WDK_ALPHA,
		WDK_MULTIPLY,
	};

	WorldDecalKind bgfxWorldDecalKind(const char* shaderName)
	{
		if (!shaderName || !shaderName[0])
			return WDK_NONE;
		if (strstr(shaderName, "wallmarkblend"))
			return WDK_ALPHA;
		if (strstr(shaderName, "wallmarkmult"))
			return WDK_MULTIPLY;
		return WDK_NONE;
	}

	const char* bgfxLevelShaderName(u16 shader_id)
	{
		if (shader_id == 0 || shader_id >= (u16)g_levelShaders.size())
			return nullptr;
		return g_levelShaders[shader_id].c_str();
	}

	xr_string bgfxLevelTextureName(const char* shaderName);
	xr_string bgfxLevelTextureNamePart(const xr_string& s);
	xr_string bgfxLevelShaderNameOnly(const char* shaderName);
	xr_string bgfxLevelLmapName(const char* shaderName);
	bool      bgfxWorldIsTerrainShader(const char* shaderName);
	bool      bgfxWorldTerrainDetail(const char* baseName, xr_string& detailName, float& detailScale);
	bgfx_texture_handle_t bgfxWorldTextureGet(const char* name);

	// Detail textures of the BmmD ("implicit detail") level materials, read from
	// the blender library (shaders.xr chunk 2) the same way the reference
	// renderer does it (CResourceManager::OnDeviceCreate + CBlender_BmmD::Load).
	// R2-R/G/B/A are the four detail textures selected by <base>_mask channels.
	struct WorldBmmD
	{
		xr_string det[4];
	};
	xr_map<xr_string, WorldBmmD> s_bmmdDetails;
	bool s_bmmdDetailsReady = false;

	// The MODEL blender class (CBlender_deffer_model, CLSID B_MODEL =
	// MK_CLSID('M','O','D','E','L',' ',' ',' ') = 0x4D4F44454C202020,
	// archive_sourse/Layers/xrRender/blenders/Blender_CLSID.h:30, macro at
	// xrCore/clsid.h:8-9). It is the class that decides whether a model is drawn
	// DEFERRED or FORWARD:
	//     blender_deffer_model.cpp:59-61
	//         BOOL bForward = FALSE;
	//         if (oBlend.value && oAREF.value<16)  bForward = TRUE;
	//         if (oStrictSorting.value)             bForward = TRUE;
	// and a forward one binds r3/model_def_lq (:63-76). CBlender_BmmD - the class
	// the detail-texture walk above reads - has NO oBlend at all
	// (archive_sourse/Layers/xrRender/Blender_BmmD.cpp:30-40), so it is always
	// deferred; only the model class can send a visual forward.
	//
	// Property order after the IBlender base (Blender.cpp:47-56: marker "General",
	// "Priority" integer, "Strict sorting" bool, marker "Base Texture", "Name"
	// texture, "Transform" matrix) is blender_deffer_model.cpp:43-52:
	//     case 1: default:
	//         xrPREAD_PROP (fs, xrPID_BOOL,    oBlend);
	//         xrPREAD_PROP (fs, xrPID_INTEGER, oAREF);
	//     if (version>1) xrPREAD_PROP(fs, xrPID_TOKEN, oTessellation);
	// xrP_Integer is {value, min, max} - three u32 (xrCore/props.h), so the
	// value is the FIRST of the 12 bytes, which is the order bgfxWorldPropSize
	// already accounts for (type 4 -> 12, type 6 -> 4).
	struct WorldModelBlend
	{
		bool blend;        // oBlend.value
		bool strict;       // IBlender::oStrictSorting
		u32  aref;         // oAREF.value
	};
	xr_map<xr_string, WorldModelBlend> s_modelBlends;

	u32 bgfxWorldPropSize(u32 type)
	{
		switch (type)
		{
		case 1: case 2: case 3: case 9: case 10: return 64; // string64 payloads
		case 4: return 12;                                  // xrP_Integer
		case 5: return 12;                                  // xrP_Float
		case 6: return 4;                                   // xrP_BOOL
		default: return 0;                                  // marker
		}
	}

	void bgfxWorldSkipProp(IReader* F)
	{
		const u32 type = F->r_u32();
		F->skip_stringZ();
		switch (type)
		{
		case 7: // xrP_TOKEN: IDselected + Count, Count * (ID + string64)
			F->r_u32();
			F->advance(int(F->r_u32() * (4 + 64)));
			break;
		case 8: // xrP_CLSID: CLASS_ID + Count, Count * CLASS_ID
			F->r_u64();
			F->advance(int(F->r_u32() * 8));
			break;
		default:
			F->advance(int(bgfxWorldPropSize(type)));
			break;
		}
	}

	void bgfxWorldReadPropName(IReader* F, xr_string& out)
	{
		out.clear();
		const u32 type = F->r_u32();
		F->skip_stringZ();
		if (bgfxWorldPropSize(type) != 64)
			return;
		char buf[65] = {};
		F->r(buf, 64);
		buf[64] = 0;
		out = buf;
	}

	void bgfxWorldLoadBlenders()
	{
		if (s_bmmdDetailsReady)
			return;
		s_bmmdDetailsReady = true;

		IReader* F = FS.r_open("$game_data$", "shaders.xr");
		if (!F)
		{
			LogInfo("WORLD blenders: shaders.xr not found");
			return;
		}
		IReader* lib = F->open_chunk(2);
		if (lib)
		{
			const u64 bmmdCls = 0x426D6D446F6C6420ull; // MK_CLSID('B','m','m','D','o','l','d',' ')
			const u64 modelCls = 0x4D4F44454C202020ull; // MK_CLSID('M','O','D','E','L',' ',' ',' ')
			u32 chunkId = 0;
			IReader* ch = nullptr;
			while ((ch = lib->open_chunk_iterator(chunkId, ch)) != nullptr)
			{
				const u64 cls = ch->r_u64();
				char cname[128] = {};
				ch->r(cname, 128);
				cname[127] = 0;
				ch->advance(32 + 4); // cComputer, cTime
				const u16 version = ch->r_u16();
				ch->advance(2);      // struct padding

				if (cls == modelCls)
				{
					// IBlender::Load (Blender.cpp:47-56) then
					// CBlender_deffer_model::Load (:43-52). "Strict sorting" is
					// read rather than skipped here - it is half of bForward -
					// and "Priority" stays skipped because nothing downstream
					// reads it.
					bgfxWorldSkipProp(ch); // marker "General"
					bgfxWorldSkipProp(ch); // "Priority"
					WorldModelBlend mb = { false, false, 32 };
					// "Strict sorting" is a BOOL prop (xrPID_BOOL = 6): the same
					// type/skip-stringZ/payload shape bgfxWorldSkipProp walks.
					{
						const u32 t = ch->r_u32();
						ch->skip_stringZ();
						if (t == 6)
							mb.strict = ch->r_u32() != 0;
						else
							ch->advance(int(bgfxWorldPropSize(t)));
					}
					bgfxWorldSkipProp(ch); // marker "Base Texture"
					bgfxWorldSkipProp(ch); // "Name"
					bgfxWorldSkipProp(ch); // "Transform"
					// oBlend (BOOL) then oAREF (Integer -> value, min, max).
					{
						const u32 t = ch->r_u32();
						ch->skip_stringZ();
						if (t == 6)
							mb.blend = ch->r_u32() != 0;
						else
							ch->advance(int(bgfxWorldPropSize(t)));
					}
					{
						const u32 t = ch->r_u32();
						ch->skip_stringZ();
						if (t == 4)
							mb.aref = ch->r_u32();
						else
							ch->advance(int(bgfxWorldPropSize(t)));
					}
					// oTessellation (TOKEN) is written when version > 1; it does
					// not affect bForward, so it is only stepped over.
					if (version > 1)
						bgfxWorldSkipProp(ch);
					s_modelBlends[cname] = mb;
					continue;
				}

				if (cls != bmmdCls || version < 3)
					continue;

				// IBlender::Load + CBlender_BmmD::Load property order
				bgfxWorldSkipProp(ch); // marker "General"
				bgfxWorldSkipProp(ch); // "Priority"
				bgfxWorldSkipProp(ch); // "Strict sorting"
				bgfxWorldSkipProp(ch); // marker "Base Texture"
				bgfxWorldSkipProp(ch); // "Name"
				bgfxWorldSkipProp(ch); // "Transform"
				bgfxWorldSkipProp(ch); // marker "Detail map"
				bgfxWorldSkipProp(ch); // "Name"      (oT2_Name)
				bgfxWorldSkipProp(ch); // "Transform" (oT2_xform)

				WorldBmmD d;
				bgfxWorldReadPropName(ch, d.det[0]); // R2-R
				bgfxWorldReadPropName(ch, d.det[1]); // R2-G
				bgfxWorldReadPropName(ch, d.det[2]); // R2-B
				bgfxWorldReadPropName(ch, d.det[3]); // R2-A
				s_bmmdDetails[cname] = d;
			}
			lib->close();
		}
		FS.r_close(F);
		LogInfo("WORLD blenders: BmmD materials=%u model blends=%u", (u32)s_bmmdDetails.size(), (u32)s_modelBlends.size());
	}

	// blender_deffer_model.cpp:59-61 - the bForward predicate, verbatim:
	//     if (oBlend.value && oAREF.value<16)  bForward = TRUE;
	//     if (oStrictSorting.value)             bForward = TRUE;
	//
	// Returns FALSE for a shader_id that is not a MODEL blender at all, which is
	// the right answer: only CBlender_deffer_model::Compile has a forward
	// branch, so every other class (BmmD, tree, detail, particle, ...) is
	// deferred by construction.
	bool bgfxWorldModelForward(u16 shader_id)
	{
		const char* shaderName = bgfxLevelShaderName(shader_id);
		if (!shaderName)
			return false;
		// The library key is the shader name only - the same string the level's
		// fsL_SHADERS entry is "<shader>/<textures>", so the part before the
		// first slash is what the blender is registered under.
		xr_string key = bgfxLevelShaderNameOnly(shaderName);
		auto it = s_modelBlends.find(key);
		if (it == s_modelBlends.end())
			return false;
		const WorldModelBlend& mb = it->second;
		return (mb.blend && mb.aref < 16) || mb.strict;
	}

	struct WorldTerrainLayers
	{
		bgfx_texture_handle_t mask;    // <base>_mask, RGBA channels select the 4 details
		bgfx_texture_handle_t det[4];  // detail textures for mask.r / .g / .b / .a
		float detailScale;             // tile scale shared by all 4 details
	};

	bool bgfxWorldLevelTerrain(u16 shader_id, WorldTerrainLayers& out);

	// Resolve the diffuse texture for a level visual by its fsL_SHADERS index,
	// converting the shader name to the db texture path and caching the handle.
	// Bits 31..: resolved flag in bit 31 of the index range; simplest: use a
	// parallel "resolved" vector so failed lookups are cached too.
	struct WorldLevelTex
	{
		bgfx_texture_handle_t handle;   // diffuse base texture
		bgfx_texture_handle_t mask;     // <base>_mask (terrain only), invalid if none
		bgfx_texture_handle_t det[4];   // 4 detail textures (terrain only)
		bgfx_texture_handle_t lmap;     // level lightmap (L_textures[2]), invalid if none
		float detailScale;              // detail tile scale from .thm (0 = none)
		u8 resolved;
	};
	static xr_vector<WorldLevelTex> g_worldLevelTexCache;

	bgfx_texture_handle_t bgfxWorldLevelLmap(u16 shader_id);

	bgfx_texture_handle_t bgfxWorldLevelTexture(u16 shader_id)
	{
		if (shader_id == 0)
			return BGFX_INVALID_HANDLE;
		if (shader_id >= (u16)g_worldLevelTexCache.size())
		{
			g_worldLevelTexCache.resize(g_levelShaders.size());
			for (auto& e : g_worldLevelTexCache)
			{
				e.handle = BGFX_INVALID_HANDLE;
				e.mask = BGFX_INVALID_HANDLE;
				for (int i = 0; i < 4; ++i)
					e.det[i] = BGFX_INVALID_HANDLE;
				e.lmap = BGFX_INVALID_HANDLE;
				e.detailScale = 0.0f;
				e.resolved = 0;
			}
		}
		WorldLevelTex& e = g_worldLevelTexCache[shader_id];
		if (e.resolved)
			return e.handle;

		e.resolved = 1;
		e.handle = BGFX_INVALID_HANDLE;
		e.mask = BGFX_INVALID_HANDLE;
		for (int i = 0; i < 4; ++i)
			e.det[i] = BGFX_INVALID_HANDLE;
		e.lmap = BGFX_INVALID_HANDLE;
		e.detailScale = 0.0f;
		const char* sn = bgfxLevelShaderName(shader_id);
		if (!sn || !sn[0])
			return e.handle;

		xr_string tname = bgfxLevelTextureName(sn);
		unsigned int w = 0, h = 0;
		if (bgfxLoadWorldTexture(tname.c_str(), e.handle, w, h))
		{
			if (bgfxIsValid(e.handle))
				LogInfo("WORLD tex '%s' %ux%u", tname.c_str(), w, h);
		}
		else
		{
			LogInfo("WORLD tex MISS '%s' (%s)", tname.c_str(), sn);
			e.handle = BGFX_INVALID_HANDLE;
		}

		// Terrain blends the (uni-copy) base painting with 4 tiled detail
		// textures selected by <base>_mask (BLENDER: CBlender_BmmD, R2/R3
		// "s_mask" RGBA -> s_dt_r/g/b/a). The 4 detail names are the blender's
		// R2-R/G/B/A properties from shaders.xr; the shared tile scale is the
		// base texture's .thm detail scale (THM_CHUNK_DETAIL_EXT = 0x0815),
		// which is what the reference feeds into dt_params. No lightmap: it is
		// neither loaded nor used (matching R3's s_mask/s_lmap removal).
		if (bgfxWorldIsTerrainShader(sn))
		{
			bgfxWorldLoadBlenders();
			const xr_string shaderName = bgfxLevelShaderNameOnly(sn);
			const auto bi = s_bmmdDetails.find(shaderName);
			xr_string detName;
			float detailScale = 0.0f;
			if (bi != s_bmmdDetails.end() && bgfxWorldTerrainDetail(tname.c_str(), detName, detailScale))
			{
				e.detailScale = detailScale;
				xr_string maskName = tname;
				maskName += "_mask";
				e.mask = bgfxWorldTextureGet(maskName.c_str());
				for (int i = 0; i < 4; ++i)
				{
					const xr_string& dn = bi->second.det[i];
					if (!dn.empty() && dn[0] != '$')
						e.det[i] = bgfxWorldTextureGet(dn.c_str());
				}
				LogInfo("WORLD BmmD '%s': R='%s' G='%s' B='%s' A='%s' scale=%.3f",
					shaderName.c_str(), bi->second.det[0].c_str(), bi->second.det[1].c_str(),
					bi->second.det[2].c_str(), bi->second.det[3].c_str(), detailScale);
			}
			else
			{
				LogInfo("WORLD BmmD '%s': no blender/detail", shaderName.c_str());
			}
		}

		// Level lightmap, the L_textures[2] the reference binds as `s_hemi` for
		// the deffer_*_lmh_* writers (uber_deffer.cpp:182-185 / :211). It is
		// resolved here, next to the diffuse, because both come out of the same
		// fsL_SHADERS entry and the handle lives in the same cache slot.
		const xr_string lmapName = bgfxLevelLmapName(sn);
		if (!lmapName.empty())
		{
			unsigned int lw = 0, lh = 0;
			if (bgfxLoadWorldTexture(lmapName.c_str(), e.lmap, lw, lh))
			{
				if (!bgfxIsValid(e.lmap))
					LogInfo("WORLD lmap MISS '%s' (%s)", lmapName.c_str(), sn);
				else
					LogInfo("WORLD lmap '%s' %ux%u", lmapName.c_str(), lw, lh);
			}
			else
			{
				LogInfo("WORLD lmap MISS '%s' (%s)", lmapName.c_str(), sn);
				e.lmap = BGFX_INVALID_HANDLE;
			}
		}
		else
		{
			LogInfo("WORLD lmap none (%s)", sn);
		}
		return e.handle;
	}

	// The level lightmap of a shader id, cached in the same entry that
	// bgfxWorldLevelTexture resolves. BGFX_INVALID_HANDLE when the level has no
	// lightmap for it - the reference case the non-lm deffer shader is compiled
	// for, which reads the per-vertex hemi instead (deffer_base_flat.ps:41).
	bgfx_texture_handle_t bgfxWorldLevelLmap(u16 shader_id)
	{
		if (shader_id == 0 || shader_id >= (u16)g_worldLevelTexCache.size())
			return BGFX_INVALID_HANDLE;
		if (!g_worldLevelTexCache[shader_id].resolved)
			bgfxWorldLevelTexture(shader_id);
		if (shader_id >= (u16)g_worldLevelTexCache.size())
			return BGFX_INVALID_HANDLE;
		return g_worldLevelTexCache[shader_id].lmap;
	}

	// Mask + 4 detail textures + shared scale for a terrain shader id (cached
	// in the same entry resolved by bgfxWorldLevelTexture). Handles are
	// BGFX_INVALID_HANDLE / scale 0 when the terrain mix is absent.
	bool bgfxWorldLevelTerrain(u16 shader_id, WorldTerrainLayers& out)
	{
		out.mask = BGFX_INVALID_HANDLE;
		for (int i = 0; i < 4; ++i)
			out.det[i] = BGFX_INVALID_HANDLE;
		out.detailScale = 0.0f;
		if (shader_id == 0 || shader_id >= (u16)g_worldLevelTexCache.size())
			return false;
		if (!g_worldLevelTexCache[shader_id].resolved)
			bgfxWorldLevelTexture(shader_id);
		if (shader_id >= (u16)g_worldLevelTexCache.size())
			return false;
		const WorldLevelTex& e = g_worldLevelTexCache[shader_id];
		out.mask = e.mask;
		for (int i = 0; i < 4; ++i)
			out.det[i] = e.det[i];
		out.detailScale = e.detailScale;
		return bgfxIsValid(e.mask) && e.detailScale > 0.0f;
	}

	//
	// Keep the world texture-name cache small; diffusion entries are stored by
	// name, sector textures resolve through the level table.
	//
	// Strip a raw (pre-comma) shader path down to its LAST TWO path segments,
	// e.g. "levels\zaton_asfalt/terrain\terrain_zaton" -> "terrain\terrain_zaton".
	xr_string bgfxLevelTextureNamePart(const xr_string& s)
	{
		xr_vector<xr_string> segs;
		size_t start = 0;
		for (size_t i = 0; i <= s.size(); ++i)
		{
			if (i == s.size() || s[i] == '/' || s[i] == '\\')
			{
				if (i > start)
					segs.push_back(s.substr(start, i - start));
				start = i + 1;
			}
		}
		if (segs.size() <= 1)
			return s; // nothing to strip
		xr_string out = segs[segs.size() - 2];
		out += '\\';
		out += segs[segs.size() - 1];
		return out;
	}

	// fsL_SHADERS entries are shader/material names with mixed slashes, e.g.
	// "def_shaders\def_vertex/mtl\mtl_bochka_01" or
	// "levels\zaton_asfalt/terrain\terrain_zaton,terrain\terrain_zaton_lm".
	// Textures live in the db under the LAST TWO path segments, e.g. "mtl\mtl_bochka_01".
	// Pairs are split at ',' - only the diffuse (first) part is used.
	xr_string bgfxLevelTextureName(const char* shaderName)
	{
		xr_string s = shaderName ? shaderName : "";
		for (size_t i = 0; i < s.size(); ++i)
		{
			if (s[i] == ',')
			{
				s = s.substr(0, i);
				break;
			}
		}
		return bgfxLevelTextureNamePart(s);
	}

	// fsL_SHADERS entries are "<shader>/<textures>"; the blender is registered
	// under the part before '/' (r4_loader.cpp: delim = strchr(n_sh,'/')).
	xr_string bgfxLevelShaderNameOnly(const char* shaderName)
	{
		xr_string s = shaderName ? shaderName : "";
		const size_t p = s.find('/');
		if (p != xr_string::npos)
			s = s.substr(0, p);
		return s;
	}

	// The level lightmap of an fsL_SHADERS entry, i.e. CBlender_Compile::
	// L_textures[2] of the reference (uber_deffer.cpp:16-24), the texture the
	// deferred writers bind as `s_hemi`. The whole entry is
	// "<shader>/<tex0>,<tex1>,<tex2>", so the lightmap is the THIRD
	// comma-separated element, and the reference only treats it as a lightmap
	// when that element exists and its name starts with "lmap" - exactly the
	// test at uber_deffer.cpp:21-24, which is also what selects the
	// deffer_*_lmh_* / USE_LM_HEMI shader variant there. An entry with fewer
	// than three textures (terrain: "terrain\terrain_zaton,terrain\terrain_zaton_lm")
	// has no lightmap and the reference keeps the non-lm shader, so it is
	// reported empty here too.
	xr_string bgfxLevelLmapName(const char* shaderName)
	{
		xr_string out;
		if (!shaderName || !shaderName[0])
			return out;
		// Drop the "<shader>/" prefix first: the texture list starts after it.
		const size_t slash = xr_string(shaderName).find('/');
		xr_string s = (slash == xr_string::npos) ? xr_string(shaderName) : xr_string(shaderName).substr(slash + 1);

		// Collect the comma-separated elements; index 2 is the lightmap slot.
		int index = 0;
		size_t start = 0;
		for (size_t i = 0; i <= s.size(); ++i)
		{
			if (i == s.size() || s[i] == ',')
			{
				if (index == 2)
				{
					xr_string e = s.substr(start, i - start);
					if (e.size() >= 4 && e[0] == 'l' && e[1] == 'm' && e[2] == 'a' && e[3] == 'p')
						out = bgfxLevelTextureNamePart(e);
					return out;
				}
				++index;
				start = i + 1;
			}
		}
		return out;
	}

	// Terrain materials are the fsL_SHADERS entries whose diffuse (first)
	// part carries a "terrain" path segment, e.g. ".../terrain\terrain_zaton,...".
	bool bgfxWorldIsTerrainShader(const char* shaderName)
	{
		if (!shaderName)
			return false;
		xr_string baseName = bgfxLevelTextureName(shaderName);
		for (size_t i = 0; i + 8 <= baseName.size(); ++i)
		{
			if (baseName.compare(i, 8, "terrain\\") == 0)
				return true;
		}
		return false;
	}

	// Parse the base texture's .thm for the terrain detail (name + scale):
	// THM_CHUNK_DETAIL_EXT = 0x0815 holds r_stringZ(detail_name) + r_float(scale).
	// Called with the base texture path, e.g. "terrain\terrain_zaton"; the .thm
	// lives next to the seed geographic folder ($game_textures$\<base>.thm).
	bool bgfxWorldTerrainDetail(const char* baseName, xr_string& detailName, float& detailScale)
	{
		detailName.clear();
		detailScale = 0.0f;
		if (!baseName || !baseName[0])
			return false;

		xr_string thmPath = baseName;
		thmPath += ".thm";
		IReader* F = FS.r_open("$game_textures$", thmPath.c_str());
		if (!F)
		{
			LogInfo("WORLD thm MISS '%s'", thmPath.c_str());
			return false;
		}
		bool ok = false;
		if (F->find_chunk(0x0815))
		{
			F->r_stringZ(detailName);
			detailScale = F->r_float();
			ok = !detailName.empty() && detailScale > 0.0f;
		}
		FS.r_close(F);
		LogInfo("WORLD thm '%s' -> detail '%s' scale=%.3f ok=%d",
			thmPath.c_str(), detailName.c_str(), detailScale, ok ? 1 : 0);
		return ok;
	}

	void bgfxWorldEnsureTextures()
	{
		if (g_worldTexturesReady)
			return;
		g_worldSampler = bgfx_create_uniform("u_texture", BGFX_UNIFORM_TYPE_SAMPLER, 1);
		g_worldAlphaCtrl = bgfx_create_uniform("u_alphaCtrl", BGFX_UNIFORM_TYPE_VEC4, 1);
		g_worldSunStatic = bgfx_create_uniform("u_sunStatic", BGFX_UNIFORM_TYPE_VEC4, 1);
		g_worldFogParams = bgfx_create_uniform("u_fogParams", BGFX_UNIFORM_TYPE_VEC4, 1);
		g_worldFogColor = bgfx_create_uniform("u_fogColor", BGFX_UNIFORM_TYPE_VEC4, 1);
		g_worldMaskSampler = bgfx_create_uniform("u_mask", BGFX_UNIFORM_TYPE_SAMPLER, 1);
		g_worldLmapSampler = bgfx_create_uniform("u_lmap", BGFX_UNIFORM_TYPE_SAMPLER, 1);
		g_worldLmapValid = bgfx_create_uniform("u_lmapValid", BGFX_UNIFORM_TYPE_VEC4, 1);
		for (int i = 0; i < 4; ++i)
		{
			char name[16];
			xr_sprintf(name, sizeof(name), "u_dt%d", i);
			g_worldDtSamplers[i] = bgfx_create_uniform(name, BGFX_UNIFORM_TYPE_SAMPLER, 1);
		}
		g_worldDtScale = bgfx_create_uniform("u_dtScale", BGFX_UNIFORM_TYPE_VEC4, 1);
		g_worldTexturesReady = true;
	}

	// Vanilla X-Ray distance fog (screenspace_fog.h SSFX_CALC_FOG): view-space
	// distance feeds fog_params = (-n*r, n, f, r), r = 1/(f-n), and the shader
	// lerps towards fog_color by saturate(d*r - n*r). Both are pushed per submit
	// because BGFX_DISCARD_ALL resets bindings after every draw.
	void bgfxSetFogUniforms()
	{
		float params[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
		float fogColor[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
		if (g_pGamePersistent)
		{
			CEnvDescriptorMixer* env = g_pGamePersistent->Environment().CurrentEnv;
			if (env)
			{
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
			}
		}
		if (bgfxIsValid(g_worldFogParams))
			bgfx_set_uniform(g_worldFogParams, params, 1);
		if (bgfxIsValid(g_worldFogColor))
			bgfx_set_uniform(g_worldFogColor, fogColor, 1);
	}

	// Returns the bgfx texture handle for a diffuse texture name (0xFFFF if
	// unknown/load-failed). Loaded and cached lazily.
	bgfx_texture_handle_t bgfxWorldTextureGet(const char* name)
	{
		if (!name || !name[0] || (0 == _strnicmp(name, "null", 4)))
			return BGFX_INVALID_HANDLE;

		for (auto& e : g_worldTextures)
			if (e.name == name)
				return e.handle;

		bgfx_texture_handle_t tex = BGFX_INVALID_HANDLE;
		unsigned int w = 0, h = 0;
		bool ok = bgfxLoadWorldTexture(name, tex, w, h);

		WorldTexEntry e;
		e.name = name;
		e.handle = tex;
		g_worldTextures.push_back(e);
		if (ok && bgfxIsValid(tex))
			LogInfo("WORLD tex '%s' %ux%u h=%u", name, w, h, tex.idx);
		else
			LogInfo("WORLD tex MISS '%s'", name);
		return e.handle;
	}

	void bgfxWorldUploadBuffers()
	{
		if (s_worldUploaded)
			return;

        bgfx_vertex_layout_begin(&s_worldLayoutDesc, BGFX_RENDERER_TYPE_DIRECT3D11);
        bgfx_vertex_layout_add(&s_worldLayoutDesc, BGFX_ATTRIB_POSITION, 3, BGFX_ATTRIB_TYPE_FLOAT, false, false);
        // D3DCOLOR normal (nx, ny, nz packed bx2, w = hemi), the vertex format
        // the AXR deffer shaders read as v_static.Nh (common_iostructs.h:267-275).
        // WorldProgram's world_solid_vs.sc / world_decal_vs.sc unpack it with the
        // reference's unpack_bx2() and hand the eye-space normal to the packed
        // G-buffer attachment.
        bgfx_vertex_layout_add(&s_worldLayoutDesc, BGFX_ATTRIB_NORMAL, 4, BGFX_ATTRIB_TYPE_UINT8, true, false);
        bgfx_vertex_layout_add(&s_worldLayoutDesc, BGFX_ATTRIB_TEXCOORD0, 2, BGFX_ATTRIB_TYPE_FLOAT, false, false);
        bgfx_vertex_layout_end(&s_worldLayoutDesc);
        s_worldLayout = bgfx_create_vertex_layout(&s_worldLayoutDesc);

        bgfx_vertex_layout_begin(&s_worldTerrainLayoutDesc, BGFX_RENDERER_TYPE_DIRECT3D11);
        bgfx_vertex_layout_add(&s_worldTerrainLayoutDesc, BGFX_ATTRIB_POSITION, 3, BGFX_ATTRIB_TYPE_FLOAT, false, false);
        bgfx_vertex_layout_add(&s_worldTerrainLayoutDesc, BGFX_ATTRIB_NORMAL, 4, BGFX_ATTRIB_TYPE_UINT8, true, false);
        bgfx_vertex_layout_add(&s_worldTerrainLayoutDesc, BGFX_ATTRIB_TEXCOORD0, 2, BGFX_ATTRIB_TYPE_FLOAT, false, false);
        bgfx_vertex_layout_add(&s_worldTerrainLayoutDesc, BGFX_ATTRIB_TEXCOORD1, 2, BGFX_ATTRIB_TYPE_FLOAT, false, false);
        bgfx_vertex_layout_end(&s_worldTerrainLayoutDesc);
        s_worldTerrainLayout = bgfx_create_vertex_layout(&s_worldTerrainLayoutDesc);


		s_worldVbh.assign(s_vbList.size(), bgfx_vertex_buffer_handle_t{ 0xFFFF });
		s_worldIbh.assign(s_ibList.size(), bgfx_index_buffer_handle_t{ 0xFFFF });
		s_worldVbHasUv1.assign(s_vbList.size(), 0);

		for (u32 i = 0; i < (u32)s_vbList.size(); ++i)
		{
			ID3DVertexBuffer* vb = s_vbList[i];
			if (!vb || vb->data.empty() || vb->vCount == 0 || vb->vStride == 0)
				continue;

		int posOff = (i < (u32)s_dcl.size()) ? worldPosOffset(s_dcl[i]) : -1;
		int uvType = 0;
		int uvOff = (i < (u32)s_dcl.size()) ? worldUvOffset(s_dcl[i], uvType) : -1;
		int nrmType = 0;
		int nrmOff = (i < (u32)s_dcl.size()) ? worldNormalOffset(s_dcl[i], nrmType) : -1;


			// Diag: dump the declaration elements for this vertex buffer.
			{
				char dstr[512];
				int dp = 0;
				if (i >= (u32)s_dcl.size())
					dp = sprintf_s(dstr, sizeof(dstr), " (no decl)");
				else
				{
					for (const D3DVERTEXELEMENT9& e : s_dcl[i])
						dp += sprintf_s(dstr + dp, sizeof(dstr) - dp, " [%u:%u:%u:%u]", e.Offset, e.Type, e.Usage, e.UsageIndex);
				}
				LogInfo("WORLD VB[%u] stride=%u pos=%d uv0=%d(%d)%s", i, vb->vStride, posOff, uvOff, uvType, dstr);
			}

			int uvOff1 = -1;
			int uvType1 = 0;
			if (i < (u32)s_dcl.size())
			{
				for (const D3DVERTEXELEMENT9& e : s_dcl[i])
				{
					if (e.Stream == 0 && e.Usage == D3DDECLUSAGE_TEXCOORD && e.UsageIndex == 1)
					{
						uvOff1 = e.Offset;
						uvType1 = e.Type;
						break;
					}
				}
			}

			int tOff = -1;
			int bOff = -1;
			if (i < (u32)s_dcl.size())
			{
				for (const D3DVERTEXELEMENT9& e : s_dcl[i])
				{
					if (e.Stream != 0 || e.Type != D3DDECLTYPE_D3DCOLOR)
						continue;
					if (e.Usage == D3DDECLUSAGE_TANGENT && e.UsageIndex == 0)
						tOff = e.Offset;
					else if (e.Usage == D3DDECLUSAGE_BINORMAL && e.UsageIndex == 0)
						bOff = e.Offset;
				}
			}
			LogInfo("WORLD VB[%u] uv1=%d(%d) hasUv1=%d", i, uvOff1, uvType1, (uvOff1 >= 0) ? 1 : 0);

			// Original decode (shaders\shared\common.h): base uv is ALWAYS
			// TEXCOORD0: unpack_tc_base(tc, T.w, B.w) = (tc + frac) * 32/32768
			// (= /1024); TEXCOORD1 is the lightmap uv (unpack_tc_lmap = /32768)
			// and must never be used as diffuse coordinates.

			if (posOff < 0)
			{
				++g_worldDiag.upSkipVb;
				continue;
			}

			const bool hasUv1GT = (uvOff1 >= 0);
			const bool uv1TypeOk = (uvType1 == D3DDECLTYPE_FLOAT2 || uvType1 == D3DDECLTYPE_SHORT2 || uvType1 == D3DDECLTYPE_FLOAT16_2);
		const bool hasUv1 = hasUv1GT && uv1TypeOk;
		LogInfo("WORLD VB[%u] uv1typeOk=%d", i, uv1TypeOk ? 1 : 0);
		// Repacked stride: position(12) + packed D3DCOLOR normal(4) + uv0(8)
		// [+ lightmap uv1(8)], matching s_worldLayoutDesc / s_worldTerrainLayoutDesc.
		const u32 vstride = hasUv1 ? 32 : 24;
		s_worldVbHasUv1[i] = hasUv1 ? 1 : 0;
		// Declarations without a normal (the stock R2 FVF level geometry) fall
		// back to world up with a saturated hemi byte, matching what the grass /
		// wallmark G-buffer writers do for the same reason (see gbuf_pack.h).
		const bool nrmD3DCOLOR = (nrmOff >= 0) && (nrmType == D3DDECLTYPE_D3DCOLOR);
		const bool nrmUByte4N = (nrmOff >= 0) && (nrmType == D3DDECLTYPE_UBYTE4N);
		const bool nrmFloat = (nrmOff >= 0) && !nrmD3DCOLOR && !nrmUByte4N;
		LogInfo("WORLD VB[%u] normal=%d(%d) d3dcolor=%d float=%d", i, nrmOff, nrmType,
			nrmD3DCOLOR ? 1 : 0, nrmFloat ? 1 : 0);

		const u32 vcount = vb->vCount;
		const u32 stride = vb->vStride;
		const bgfx_memory_t* mem = bgfx_alloc(vcount * vstride);
		const u8* src = &vb->data[0];
		u8* dst = (u8*)mem->data;
		const bool uvFloat = (uvType == D3DDECLTYPE_FLOAT2);
		const bool uv1Float = (uvType1 == D3DDECLTYPE_FLOAT2);
		const bool uv1Half = (uvType1 == D3DDECLTYPE_FLOAT16_2);
		for (u32 v = 0; v < vcount; ++v)
		{
			memcpy(dst + v * vstride, src + v * stride + posOff, 12);
			// Packed D3DCOLOR normal, the AXR v_static.Nh the deffer shaders read
			// (deffer_base_flat.vs:13-14, common_iostructs.h:267-275). A
			// D3DCOLOR source is already in the exact byte order the shader wants
			// after unpack_D3DCOLOR(), so it is copied verbatim - its alpha byte
			// is the reference hemi I.Nh.w and rides along for stage 2.
			if (nrmD3DCOLOR)
				memcpy(dst + v * vstride + 12, src + v * stride + nrmOff, 4);
			else if (nrmUByte4N)
				memcpy(dst + v * vstride + 12, src + v * stride + nrmOff, 4);
			else if (nrmFloat)
			{
				const float* s = (const float*)(src + v * stride + nrmOff);
				packBx2Normal(s[0], s[1], s[2], 255, dst + v * vstride + 12);
			}
			else
				packBx2Normal(0.0f, 0.0f, 1.0f, 255, dst + v * vstride + 12);
			if (uvOff >= 0 && uvFloat)
				memcpy(dst + v * vstride + 16, src + v * stride + uvOff, 8);
			else if (uvOff >= 0)
			{
				const s16* s = (const s16*)(src + v * stride + uvOff);
				float*      f = (float*)(dst + v * vstride + 16);

					float du = 0.0f;
					float dv = 0.0f;
					if (uvType == D3DDECLTYPE_SHORT2)
					{
						if (tOff >= 0)
							du = (float)src[v * stride + tOff + 3] * (1.0f / 255.0f);
						if (bOff >= 0)
							dv = (float)src[v * stride + bOff + 3] * (1.0f / 255.0f);
						f[0] = ((float)s[0] + du) * (32.0f / 32768.0f);
						f[1] = ((float)s[1] + dv) * (32.0f / 32768.0f);
					}
					else if (uvType == D3DDECLTYPE_SHORT4)
					{
						// v_tree (FTreeVisual): tc is int4 (u, v, frac, unused)
						// and the shader scales it by consts.x = 1/FTreeVisual_quant
						// (= 1/2048, tree textures tile 16x16 per mesh).
						f[0] = (float)s[0] * (1.0f / 2048.0f);
						f[1] = (float)s[1] * (1.0f / 2048.0f);
					}
					else
					{
						f[0] = (float)s[0] * (32.0f / 32768.0f);
						f[1] = (float)s[1] * (32.0f / 32768.0f);
					}
				}
			else
				memset(dst + v * vstride + 16, 0, 8);

			// Lightmap uv (TEXCOORD1): unpack_tc_lmap = /32768 for the
			// packed types, raw float for FLOAT2.
			if (!hasUv1)
				continue;
			if (uv1Float)
				memcpy(dst + v * vstride + 24, src + v * stride + uvOff1, 8);
			else if (uv1Half)
			{
				// FLOAT16_2: expand half floats to full float.
				const u16* s = (const u16*)(src + v * stride + uvOff1);
				float*      f = (float*)(dst + v * vstride + 24);
				f[0] = unpackHalf(s[0]);
				f[1] = unpackHalf(s[1]);
			}
			else
			{
				const s16* s = (const s16*)(src + v * stride + uvOff1);
				float*      f = (float*)(dst + v * vstride + 24);
				f[0] = (float)s[0] * (1.0f / 32768.0f);
				f[1] = (float)s[1] * (1.0f / 32768.0f);
			}

			}

			const bgfx_vertex_layout_t* dcl = hasUv1 ? &s_worldTerrainLayoutDesc : &s_worldLayoutDesc;
			s_worldVbh[i] = bgfx_create_vertex_buffer(mem, dcl, 0);
		}

		for (u32 i = 0; i < (u32)s_ibList.size(); ++i)
		{
			ID3DIndexBuffer* ib = s_ibList[i];
			if (!ib || ib->data.empty())
			{
				++g_worldDiag.upSkipIb;
				continue;
			}
			const bgfx_memory_t* mem = bgfx_alloc((u32)ib->data.size());
			memcpy(mem->data, &ib->data[0], ib->data.size());
			s_worldIbh[i] = bgfx_create_index_buffer(mem, 0);
		}

		// Shared quad index buffer for flora impostors (X-Ray QuadIB order:
		// 0,1,2, 3,2,1 per 4 vertices).
		{
			static const u16 quadIdx[6] = { 0, 1, 2, 3, 2, 1 };
			const bgfx_memory_t* mem = bgfx_alloc(sizeof(quadIdx));
			memcpy(mem->data, quadIdx, sizeof(quadIdx));
			s_worldLodIbh = bgfx_create_index_buffer(mem, 0);
		}

		s_worldUploaded = 1;
		LogInfo("WORLD: uploaded VB=%u IB=%u",
			(u32)s_worldVbh.size(), (u32)s_worldIbh.size());
	}

	// Reports a draw that had to take the white/magenta fallback because its
	// diffuse texture is not in the level's texture table. Each (kind, shader)
	// pair is reported once so a single frame yields the whole list of offending
	// meshes instead of one line per draw call.
	void bgfxWorldLogMissingTex(const char* kind, int vb, const char* shader, u16 shaderId)
	{
		static xr_vector<u64> s_seen;
		// FNV-1a over the two names, so the key never needs a wide string copy.
		auto hashOf = [](const char* s) -> u32
		{
			u32 h = 2166136261u;
			for (const char* p = s; p && *p; ++p)
				h = (h ^ (u8)*p) * 16777619u;
			return h;
		};
		const u64 key = ((u64)hashOf(kind) << 32) | (u64)hashOf(shader ? shader : "");
		for (const u64 k : s_seen)
			if (k == key)
				return;
		s_seen.push_back(key);
		LogInfo("WORLD NO_TEX: kind=%s vb=%d shader='%s' id=%u", kind, vb, shader ? shader : "(null)", shaderId);
	}

	// Sun shadow caster draw, the bgfx twin of the SE_R2_SHADOW pass of the
	// reference blenders. The vertex buffer and its layout are the same ones the
	// camera pass uses, and so is the model transform (FTreeVisual::GetTreeXform
	// arrives through bgfx_set_transform, which is the AXR xform_world slot);
	// only the program, the view and the state differ.
	//   state    AXR renders the depth with no colour output at all
	//            (shadow_direct_base.ps:8-9 returns 0 under USE_HWSMAP, the
	//            colour write mask of r_Pass(..., FALSE, TRUE, TRUE, FALSE) is
	//            off); the port writes the light-space depth into the R32F target
	//            instead, so the RGB write is on and the A channel is left alone.
	//            The depth test is LESS with depth writes on, which is the
	//            "nearest caster wins" the D32F map gets from its own buffer.
	//   program  shadow_vs.sc / shadow_ps.sc, i.e. shadow_direct_base.
	void bgfxWorldDrawMeshShadow(IRender_Mesh* _mesh, int _vi, int _ii, const float* _treeXform, WorldDiag& dg,
		bgfx_view_id_t _view = bgfxHDR::kShadowView)
	{
		const bgfx_program_handle_t prog = bgfxHDR::GetShadowProgram();
		if (!bgfxIsValid(prog))
			return;
		const bgfx_vertex_layout_handle_t layout = s_worldVbHasUv1[_vi] ? s_worldTerrainLayout : s_worldLayout;
		bgfx_set_vertex_buffer_with_layout(0, s_worldVbh[_vi], _mesh->vBase, _mesh->vCount, layout);
		bgfx_set_index_buffer(s_worldIbh[_ii], _mesh->iBase, _mesh->iCount);
		bgfx_set_state(BGFX_STATE_WRITE_RGB | BGFX_STATE_DEPTH_TEST_LESS | BGFX_STATE_WRITE_Z, 0);
		if (_treeXform)
			bgfx_set_transform(_treeXform, 1);
		bgfx_submit(_view, prog, 0, BGFX_DISCARD_ALL);
		// The two extra cascade maps. r2_R_sun.cpp:1023-1024 renders the caster pass once
		// per cascade, into the same r2_RT_smap_depth it clears in between; bgfx binds a
		// framebuffer per view and submits the whole frame up front, so the one walk here
		// feeds all three maps - the same casters, the same program, three view transforms
		// (the three cull_xforms of r2_R_sun.cpp:1242).
		if (_view == bgfxHDR::kShadowView && bgfxHDR::SunCascadesActive())
		{
			bgfx_submit(bgfxHDR::kShadowMidView, prog, 0, BGFX_DISCARD_ALL);
			bgfx_submit(bgfxHDR::kShadowFarView, prog, 0, BGFX_DISCARD_ALL);
		}
		if (_treeXform)
		{
			static const float s_identityXform[16] =
			{
				1.0f, 0.0f, 0.0f, 0.0f,
				0.0f, 1.0f, 0.0f, 0.0f,
				0.0f, 0.0f, 1.0f, 0.0f,
				0.0f, 0.0f, 0.0f, 1.0f,
			};
			bgfx_set_transform(s_identityXform, 1);
		}
		++dg.drawn;
	}

	// Space-warp models. In the reference this is a flag on the shader element,
	// not on its name: r__dsgraph_build.cpp:70-71 reads the l_special element
	// (E[4]) and files the visual into mapDistort when
	//   RImplementation.o.distortion && sh_d && sh_d->flags.bDistort
	//                            && pmask[sh_d->flags.iPriority/2]
	// The port has no shader-flag table, so the materials that declare
	// ": distort (true)" in l_special are matched by name. That set is closed and
	// small - r3/models_xdistort.s, models_xdistortinv.s, models_xdistortcolor.s,
	// models_xdistortcolorl.s, models_xdistortcolorlinv.s, plus the two particle
	// scripts the particle module claims (particles_xadd.s, particles_xdistort.s) -
	// and the level carries the bare "models\xdistort*" spellings, so a substring
	// test on "xdistort" covers every one of them regardless of path separator.
	static bool bgfxWorldIsDistortShader(const char* sh)
	{
		return sh && sh[0] && strstr(sh, "xdistort") != nullptr;
	}

	void bgfxWorldDrawMesh(IRender_Mesh* mesh, u16 shaderId, WorldDiag& dg, bool isTree, const float* treeXform = nullptr)
	{
		if (!mesh || !mesh->p_rm_Vertices || !mesh->p_rm_Indices)
			return;
		if (!mesh->vCount || !mesh->iCount)
			return;

		int vi = -1, ii = -1;
		for (u32 i = 0; i < s_worldVbh.size(); ++i)
			if (s_vbList[i] == mesh->p_rm_Vertices && s_worldVbh[i].idx != 0xFFFF) { vi = (int)i; break; }
		for (u32 i = 0; i < s_worldIbh.size(); ++i)
			if (s_ibList[i] == mesh->p_rm_Indices && s_worldIbh[i].idx != 0xFFFF)  { ii = (int)i; break; }
		if (vi < 0)
		{
			++dg.skipVb;
			return;
		}
		if (ii < 0)
		{
			++dg.skipIb;
			return;
		}

	const char* sh = bgfxLevelShaderName(shaderId);
	// Space-warp models never touch the G-buffer. In the reference the l_special
	// element is pulled out into mapDistort at build time (r__dsgraph_build.cpp:70-77)
	// and the normal selection below then never sees that visual again; the sun
	// shadow map likewise only walks the ordinary lists, so a distortion model
	// casts no shadow there either.
	const bool isDistort = bgfxWorldIsDistortShader(sh);
	if (isDistort != s_worldDistortPass)
		return;
	if (isDistort && (bgfxHDR::ShadowPassActive() || bgfxHDR::SpotSmapActive()))
		return;
	const WorldDecalKind decalKind = bgfxWorldDecalKind(sh);
        const bool isDecal = (decalKind != WDK_NONE);
        if (isDecal != s_worldDecalPass)
            return;
        // Sun shadow caster. AXR renders the sun's shadow map from the same visual
        // walk it uses for the frame: phase_smap_direct (r2_R_sun.cpp:728) followed by
        // r_dsgraph_render_graph (r2_R_sun.cpp:732) run the dsgraph with
        // xform_project = fuckingsun->X.D.combine, i.e. the identical tree with a
        // different projection, and the per-blender SE_R2_SHADOW passes
        // (Blender_BmmD.cpp:183, Blender_Model_EbB.cpp:166, Blender_tree.cpp:156) pick
        // shadow_direct_base / shadow_direct_model / shadow_direct_tree. Here the same
        // walk runs a third time with the shadow program and the shadow view, so the
        // caster set is the frame's own opaque set and cannot drift from it.
        // Not casters here, matching the reference's own pass selection
        // (r2_R_sun.cpp:725-726 keys the pass on mapNormalPasses / mapMatrixPasses /
        // mapSorted): projected decals (a separate blend pass on the camera view),
        // particles (mapSorted, and the reference renders them with
        // shadow_direct_base only as the bSpecial / phase_smap_direct_tsh follow-up),
        // grass and the other detail objects (R2FLAG_SUN_DETAILS is not consulted by
        // r2_R_sun.cpp at all) and the wall marks. MT_LOD is also left out: it draws
        // an 8-facet impostor quad (bgfxWorldDrawLod), not the tree geometry AXR casts
        // from Blender_tree.cpp:156.
        if (bgfxHDR::ShadowPassActive() || bgfxHDR::SpotSmapActive())
        {
            bgfxWorldDrawMeshShadow(mesh, vi, ii, treeXform, dg,
                bgfxHDR::SpotSmapActive() ? bgfxHDR::kSpotSmapView : bgfxHDR::kShadowView);
            return;
        }
		const bool isTerrain = !isDecal && bgfxWorldIsTerrainShader(sh);
		const bool vbHasUv1 = (vi < (int)s_worldVbHasUv1.size()) && (s_worldVbHasUv1[vi] != 0);
		if (isTree)
		{
			static bool s_treeDiag = false;
			if (!s_treeDiag)
			{
				s_treeDiag = true;
				char dstr[256] = {};
				u32 dp = (u32)sprintf_s(dstr, sizeof(dstr), "VB[%d] hasUv1=%d shader=%s", vi, vbHasUv1 ? 1 : 0, sh ? sh : "(null)");
				if (vi >= 0 && vi < (int)s_vbList.size() && s_vbList[vi] && s_vbList[vi]->vCount > 0)
				{
					const ID3DVertexBuffer* tvb = s_vbList[vi];
					const s16* tc = (const s16*)(&tvb->data[0] + 24);
					dp += (u32)sprintf_s(dstr + dp, sizeof(dstr) - dp, " tc=%d,%d,%d,%d uv=%f,%f",
						tc[0], tc[1], tc[2], tc[3], (float)tc[0] * (1.0f / 2048.0f), (float)tc[1] * (1.0f / 2048.0f));
				}
				LogInfo("WORLD TREE: %s", dstr);
			}
		}
		{
			static bool s_terrainDiag = false;
			if (isTerrain && !s_terrainDiag)
			{
				s_terrainDiag = true;
				char dstr[256] = {};
				u32 dp = (u32)sprintf_s(dstr, sizeof(dstr), "VB[%d] hasUv1=%d", vi, vbHasUv1 ? 1 : 0);
				if (vi >= 0 && vi < (int)s_vbList.size() && s_vbList[vi])
				{
					const ID3DVertexBuffer* tvb = s_vbList[vi];
					const int uo = 28;
					if (tvb->vCount > 0)
					{
						const u8* p0 = &tvb->data[0];
						const u8* p1 = (tvb->vCount > 1) ? &tvb->data[tvb->vStride] : p0;
						const s16* u00 = (const s16*)(p0 + 24);
						const s16* u10 = (const s16*)(p0 + uo);
						const s16* u01 = (const s16*)(p1 + 24);
						const s16* u11 = (const s16*)(p1 + uo);
						const u8* t0 = p0 + 16;
						const u8* b0 = p0 + 20;
						dp += (u32)sprintf_s(dstr + dp, sizeof(dstr) - dp, " uv0[0]=%d,%d uv1[0]=%d,%d uv0[1]=%d,%d uv1[1]=%d,%d",
							u00[0], u00[1], u10[0], u10[1], u01[0], u01[1], u11[0], u11[1]);
						dp += (u32)sprintf_s(dstr + dp, sizeof(dstr) - dp, " T=[%03d,%03d,%03d,%03d] B=[%03d,%03d,%03d,%03d]",
							t0[0], t0[1], t0[2], t0[3], b0[0], b0[1], b0[2], b0[3]);
					}
				}
				float dscale = 0.0f;
				WorldTerrainLayers tl;
				bgfxWorldLevelTerrain(shaderId, tl);
				dscale = tl.detailScale;
				dp += (u32)sprintf_s(dstr + dp, sizeof(dstr) - dp, " mask=%s dt0=%s dt1=%s dt2=%s dt3=%s scale=%.3f prog=%s",
					bgfxIsValid(tl.mask) ? "ok" : "bad",
					bgfxIsValid(tl.det[0]) ? "ok" : "bad",
					bgfxIsValid(tl.det[1]) ? "ok" : "bad",
					bgfxIsValid(tl.det[2]) ? "ok" : "bad",
					bgfxIsValid(tl.det[3]) ? "ok" : "bad",
					dscale,
					bgfxIsValid(s_worldTerrainProgram) ? "ok" : "bad");
				LogInfo("WORLD TERR: %s", dstr);
			}
		}
		// Buffers that carry a lightmap slot (TEXCOORD1 SHORT2/FLOAT2) were
		// repacked to a 28-byte stride; those without stay at 20 bytes. The
		// draw layout must match the upload repacking, NOT derive from the
		// shader kind (non-terrain world VBs also carry uv1).
		const bgfx_vertex_layout_handle_t layout = vbHasUv1 ? s_worldTerrainLayout : s_worldLayout;
		bgfx_set_vertex_buffer_with_layout(0, s_worldVbh[vi], mesh->vBase, mesh->vCount, layout);
		bgfx_set_index_buffer(s_worldIbh[ii], mesh->iBase, mesh->iCount);
		const bool hasValidTerrain = isTerrain && vbHasUv1 && bgfxIsValid(s_worldTerrainProgram);
		bgfx_texture_handle_t tex = BGFX_INVALID_HANDLE;if (g_worldTexturesReady && bgfxIsValid(g_worldSampler))
		{
			tex = bgfxWorldLevelTexture(shaderId);
			if (!bgfxIsValid(tex))
			{
				bgfxWorldLogMissingTex("mesh", vi, sh, shaderId);
				tex = bgfxUIFallbackTextureGet();
			}
		}
		if (bgfxIsValid(g_worldSampler))
			bgfx_set_texture(0, g_worldSampler, tex, UINT32_MAX);
		// A space-warp model reads its own base texture as the mask source:
		// r3/models_xdistort.s l_special binds BOTH s_base and s_distort to
		// t_base, so the distortion field is the model's own texture, not a
		// separate sampler slot. The uniform name still has to differ, because
		// bgfx binds a texture by the uniform the program declares - the distort
		// pixel stage declares s_distort (particle_distort.ps:19), not s_base.
		if (isDistort && bgfxIsValid(s_worldDistortSampler))
			bgfx_set_texture(0, s_worldDistortSampler, tex, UINT32_MAX);
		// Level lightmap (the reference `s_hemi`). The G-buffer writer needs
		// BOTH halves of the reference's USE_LM_HEMI split: a lightmap texture
		// and the lightmap uv to sample it with, which is the vertex TEXCOORD1
		// the repack already carries (bgfxWorldUploadBuffers, unpack_tc_lmap
		// = /32768). A buffer without that slot cannot be lit the reference way,
		// so the flag stays 0 and the writer keeps its non-lm hemi - the same
		// outcome the reference gets from compiling the non-lm shader.
		bgfx_texture_handle_t lmap = BGFX_INVALID_HANDLE;
		float lmapValid[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
		if (g_worldTexturesReady && bgfxIsValid(g_worldLmapSampler) && vbHasUv1 && !isTerrain)
		{
			lmap = bgfxWorldLevelLmap(shaderId);
			if (bgfxIsValid(lmap))
			{
				bgfx_set_texture(1, g_worldLmapSampler, lmap, UINT32_MAX);
				lmapValid[0] = 1.0f;
			}
		}
		if (bgfxIsValid(g_worldLmapValid))
			bgfx_set_uniform(g_worldLmapValid, lmapValid, 1);
		if (hasValidTerrain && bgfxIsValid(g_worldMaskSampler))
		{
			WorldTerrainLayers tl;
			const bool haveMix = bgfxWorldLevelTerrain(shaderId, tl);
			float dscale = haveMix ? tl.detailScale : 0.0f;
			bgfx_texture_handle_t mask = haveMix ? tl.mask : bgfxUIWhiteTextureGet();
			bgfx_set_texture(1, g_worldMaskSampler, mask, UINT32_MAX);
			for (int i = 0; i < 4; ++i)
			{
				bgfx_texture_handle_t det = bgfxIsValid(tl.det[i]) ? tl.det[i] : bgfxUIWhiteTextureGet();
				bgfx_set_texture(2 + i, g_worldDtSamplers[i], det, UINT32_MAX);
			}
			if (bgfxIsValid(g_worldDtScale))
			{
				float dtScale[4] = { dscale, dscale, 0.0f, 0.0f };
				bgfx_set_uniform(g_worldDtScale, dtScale, 1);
			}
		}
		const bool isAref = sh && strstr(sh, "def_aref");
		const bool isTrans = sh && strstr(sh, "def_trans");
		const bool alphaTest = isAref || isDecal || isTree;
		// deffer_base_aref_flat.ps clip(D.w - def_aref): def_aref is aref_params.x
		// (common_defines.h:7), which the engine drives from ps_r2_aref_strength
		// / 500 (Blender_Recorder_StandartBinding.cpp:821-827; local copy at the
		// top of this file, default 300 -> 0.6). Bisect-verified: not the cause
		// of the 25.5->16.3 inter-run delta (revert measured 16.46).
		const float alphaRef = (isAref || isTree) ? ps_r2_aref_strength / 500.0f : 0.001f;
		float alphaCtrl[4] = { alphaRef, alphaTest ? 1.0f : 0.0f, 0.0f, 0.0f };
		if (bgfxIsValid(g_worldAlphaCtrl))
			bgfx_set_uniform(g_worldAlphaCtrl, alphaCtrl, 1);
		// o.sunstatic (r4.cpp:279): the G-buffer mtl-or-sun channel packs sun
		// occlusion in static mode (deffer_base_flat.ps ms branch).
		if (bgfxIsValid(g_worldSunStatic))
		{
			float sunStatic[4] = { r2_sun_static ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f };
			bgfx_set_uniform(g_worldSunStatic, sunStatic, 1);
		}

		uint64_t st = 0;

		if (isDistort)
		{
			// r3/models_xdistort.s l_special:
			//   : blend (true, blend.srccolor, blend.invsrcalpha)
			//   : zb    (true, false)   - depth test on, depth write off
			// The mask is a field, not a surface: writing depth would occlude the
			// overlapping anomalies, and the reference pairs the blend with
			// z-write off for exactly that reason. CULL_CCW is set by the pass
			// itself (r4_rendertarget_phase_combine.cpp:430), not per material.
			st = BGFX_STATE_WRITE_RGB
				| BGFX_STATE_WRITE_A
				| BGFX_STATE_DEPTH_TEST_LEQUAL
				| BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_SRC_COLOR, BGFX_STATE_BLEND_INV_SRC_ALPHA)
				| BGFX_STATE_CULL_CCW
				| BGFX_STATE_MSAA;
		}
		else if (decalKind == WDK_ALPHA)
		{
			st = BGFX_STATE_WRITE_RGB
				| BGFX_STATE_DEPTH_TEST_LEQUAL
				| BGFX_STATE_BLEND_ALPHA
				| BGFX_STATE_MSAA;
		}
		else if (decalKind == WDK_MULTIPLY)
		{
			st = BGFX_STATE_WRITE_RGB
				| BGFX_STATE_DEPTH_TEST_LEQUAL
				| BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_DST_COLOR, BGFX_STATE_BLEND_SRC_COLOR)
				| BGFX_STATE_MSAA;
		}
		else if (isTrans)
		{
			st = BGFX_STATE_WRITE_RGB
				| BGFX_STATE_DEPTH_TEST_LESS
				| BGFX_STATE_BLEND_ALPHA
				| BGFX_STATE_MSAA;
		}
		bgfx_set_state(st, 0);
	bgfx_program_handle_t prog = s_worldProgram;
	if (isDistort)
		prog = s_worldDistortProgram;
	else if (isDecal && bgfxIsValid(s_worldDecalProgram))
		prog = s_worldDecalProgram;
	else if (hasValidTerrain)
		prog = s_worldTerrainProgram;
		if (treeXform)
			bgfx_set_transform(treeXform, 1);
		bgfxSetFogUniforms();
		bgfx_submit(isDistort ? bgfxHDR::kDistortView : bgfxHDR::kSceneView, prog, 0, BGFX_DISCARD_ALL);
		if (treeXform)
		{
			static const float s_identityXform[16] =
			{
				1.0f, 0.0f, 0.0f, 0.0f,
				0.0f, 1.0f, 0.0f, 0.0f,
				0.0f, 0.0f, 1.0f, 0.0f,
				0.0f, 0.0f, 0.0f, 1.0f,
			};
			bgfx_set_transform(s_identityXform, 1);
		}
		++dg.drawn;
	}

	// LOD selection thresholds for flora impostors, computed like the reference
	// (xrRender_R2/r2_R_calculate.cpp): g_fSCREEN = W*H*(90/FOV)^2*(EPS_S+lod),
	// r_ssaLOD_A = (ps_r2_ssaLOD_A/3)^2 / g_fSCREEN (and likewise for B/DISCARD).
	// ssa = (sphere.R / distSQ) * lod_factor (r__dsgraph_build.cpp MT_LOD case).
	float s_lodSsaA       = 0.0002f;
	float s_lodSsaB       = 0.0001f;
	float s_lodSsaDiscard = 0.000005f;
	u32   s_lodSsaW       = 0;
	u32   s_lodSsaH       = 0;
	float s_lodSsaFov     = 0.0f;

	void bgfxWorldUpdateLodThresholds()
	{
		const u32 w = Device.dwWidth;
		const u32 h = Device.dwHeight;
		const float fov = Device.fFOV;
		if (w == s_lodSsaW && h == s_lodSsaH && fov == s_lodSsaFov)
			return;
		s_lodSsaW = w;
		s_lodSsaH = h;
		s_lodSsaFov = fov;
		if (w == 0 || h == 0 || fov < 1.0f)
			return;

		const float geometryLod = 0.75f; // ps_r__LOD default (r__geometry_lod)
		const float fovFactor = (90.0f / fov) * (90.0f / fov);
		const float fscreen = float(w) * float(h) * fovFactor * (EPS_S + geometryLod);
		if (fscreen <= 1.0f)
			return;

		const float lodA = 64.0f;   // ps_r2_ssaLOD_A
		const float lodB = 48.0f;   // ps_r2_ssaLOD_B
		const float discard = 3.5f; // ps_r__ssaDISCARD
		s_lodSsaA = (lodA / 3.0f) * (lodA / 3.0f) / fscreen;
		s_lodSsaB = (lodB / 3.0f) * (lodB / 3.0f) / fscreen;
		s_lodSsaDiscard = discard * discard / fscreen;
		LogInfo("WORLD LOD thresholds: A=%.7f B=%.7f discard=%.7f (screen %ux%u fov %.1f lod %.2f)",
			s_lodSsaA, s_lodSsaB, s_lodSsaDiscard, w, h, fov, geometryLod);
	}

	void bgfxWorldDrawVisual(dxRender_Visual* v, WorldDiag& dg);

	// Level flora (MT_LOD / FLOD) renders as 8-facet impostors: pick the facet
	// whose normal faces the camera, emit its 4 corners shifted half a radius
	// towards the viewer, and draw with the regular world program. Reference:
	// r__dsgraph_render_lods.cpp (single-facet approximation, no fade blend).
	void bgfxWorldDrawLod(FLOD* lod, WorldDiag& dg)
	{
		if (!lod)
			return;
		if (s_worldDecalPass)
			return;
		// The sun shadow map takes the tree geometry, not this impostor: AXR's
		// shadow pass draws the tree with Blender_tree.cpp:156 (shadow_direct_tree),
		// and the 8-facet quad below is a camera-distance stand-in for it, so
		// casting it would drop a square where the canopy is.
		if (bgfxHDR::ShadowPassActive() || bgfxHDR::SpotSmapActive())
			return;

		const u16 shaderId = lod->shader_id;
		const char* sh = bgfxLevelShaderName(shaderId);

		Fvector Ldir;
		Ldir.sub(lod->vis.sphere.P, Device.vCameraPosition);
		const float len = Ldir.magnitude();
		if (len > 0.0001f)
			Ldir.div(len);
		else
			Ldir.set(0.0f, 0.0f, 1.0f);

		bgfxWorldUpdateLodThresholds();

		const float distSQ = Device.vCameraPosition.distance_to_sqr(lod->vis.sphere.P) + EPS;
		const float ssa = (lod->vis.sphere.R / distSQ) * lod->lod_factor;
		const bool hasChildren = !lod->children.empty();

		if (ssa < s_lodSsaDiscard)
			return;

		// Reference (r__dsgraph_build.cpp MT_LOD): children are submitted when
		// ssa > r_ssaLOD_B and the impostor only while ssa < r_ssaLOD_A. The
		// [B, A] overlap is a fade in the reference; here the impostor is drawn
		// only below A so it cannot cover the detail geometry.
		if (hasChildren && ssa >= s_lodSsaA)
		{
			for (dxRender_Visual* ch : lod->children)
				bgfxWorldDrawVisual(ch, dg);
			return;
		}

		u32 best = 0;
		float bestDot = Ldir.dotproduct(lod->facets[0].N);
		for (u32 s = 1; s < 8; ++s)
		{
			const float d = Ldir.dotproduct(lod->facets[s].N);
			if (d > bestDot)
			{
				bestDot = d;
				best = s;
			}
		}

		Fvector shift;
		shift.mul(Ldir, -0.5f * lod->vis.sphere.R);

		bgfx_transient_vertex_buffer_t tvb;
		bgfx_alloc_transient_vertex_buffer(&tvb, 4, &s_worldLayoutDesc);

		static const int vid[4] = { 3, 0, 2, 1 };
		const FLOD::_face& F = lod->facets[best];
		// s_worldLayoutDesc is position(3x float) + packed normal(4x ubyte) +
		// uv(2x float), so TEXCOORD0 starts at byte 16, not 12. Writing the uv at
		// float index 3/4 left a_normal holding the uv and a_texcoord0 holding
		// whatever the transient pool held, which painted every impostor with a
		// flat grey texel. The facet normal is a world-space direction, so it goes
		// through the same bx2 packing the level repack uses (packBx2Normal).
		for (int i = 0; i < 4; ++i)
		{
			const FLOD::_vertex& sv = F.v[vid[i]];
			u8* vdst = (u8*)tvb.data + i * tvb.stride;
			float* dst = (float*)vdst;
			dst[0] = sv.v.x + shift.x;
			dst[1] = sv.v.y + shift.y;
			dst[2] = sv.v.z + shift.z;
			packBx2Normal(F.N.x, F.N.y, F.N.z, 255, vdst + 12);
			dst[4] = sv.t.x;
			dst[5] = sv.t.y;
		}

		{
			static bool s_lodDiag = false;
			if (!s_lodDiag)
			{
				s_lodDiag = true;
				LogInfo("WORLD LOD: shader=%s R=%.3f children=%u ssa=%.7f dist=%.2f A=%.7f discard=%.7f best=%u",
					sh ? sh : "(null)", lod->vis.sphere.R, (u32)lod->children.size(),
					ssa, len, s_lodSsaA, s_lodSsaDiscard, best);
			}
		}

		if (g_worldTexturesReady && bgfxIsValid(g_worldSampler))
		{
			bgfx_texture_handle_t tex = bgfxWorldLevelTexture(shaderId);
			if (!bgfxIsValid(tex))
			{
				bgfxWorldLogMissingTex("lod", -1, sh, shaderId);
				tex = bgfxUIFallbackTextureGet();
			}
			bgfx_set_texture(0, g_worldSampler, tex, UINT32_MAX);
		}
		if (bgfxIsValid(g_worldAlphaCtrl))
		{
			float alphaCtrl[4] = { 0.33f, 1.0f, 0.0f, 0.0f };
			bgfx_set_uniform(g_worldAlphaCtrl, alphaCtrl, 1);
		}

		bgfx_set_state(WORLD_STATE, 0);
		bgfx_set_transient_vertex_buffer(0, &tvb, 0, 4);
		bgfx_set_index_buffer(s_worldLodIbh, 0, 6);
		bgfxSetFogUniforms();
		bgfx_submit(bgfxHDR::kSceneView, s_worldProgram, 0, BGFX_DISCARD_ALL);
		++dg.drawn;
	}

	// Frame stamp used to draw each visual at most once per pass: the level's
	// Visuals array holds hierarchy children as top-level entries too (they are
	// referenced by OGF_CHILDREN_L), so a plain walk + recursion draws them twice.
	static u32 s_worldFrameMarker = 1;

	void bgfxWorldDrawVisual(dxRender_Visual* v, WorldDiag& dg)
	{
		if (!v)
			return;
		if (v->vis.marker == s_worldFrameMarker)
			return;
		v->vis.marker = s_worldFrameMarker;
		if (v->Type < 32)
			++dg.byType[v->Type];
		++dg.total;
		switch (v->Type)
		{
		case MT_NORMAL:
			bgfxWorldDrawMesh(static_cast<Fvisual*>(v), v->shader_id, dg, false);
			break;
		case MT_LOD:
			bgfxWorldDrawLod(static_cast<FLOD*>(v), dg);
			break;
		case MT_PROGRESSIVE:
		{
			FProgressive* pm = static_cast<FProgressive*>(v);
			FSlideWindow sw;
			if (pm->GetCurrentSlideWindow(sw))
			{
				const u32 oldVBase  = pm->vBase;
				const u32 oldVCount = pm->vCount;
				const u32 oldIBase  = pm->iBase;
				const u32 oldICount = pm->iCount;

				pm->vBase  = oldVBase;
				pm->vCount = sw.num_verts;
				pm->iBase  = oldIBase + sw.offset;
				pm->iCount = u32(sw.num_tris) * 3u;
				bgfxWorldDrawMesh(pm, v->shader_id, dg, false);

				pm->vBase  = oldVBase;
				pm->vCount = oldVCount;
				pm->iBase  = oldIBase;
				pm->iCount = oldICount;
			}
			else
			{
				bgfxWorldDrawMesh(pm, v->shader_id, dg, false);
			}
			break;
		}
		case MT_TREE_ST:
		{
			FTreeVisual* tv = static_cast<FTreeVisual*>(v);
			bgfxWorldDrawMesh(tv, v->shader_id, dg, true, tv->GetTreeXform());
			break;
		}
		case MT_TREE_PM:
		{
			FTreeVisual_PM* tp = static_cast<FTreeVisual_PM*>(v);
			FSlideWindow sw;
			if (tp->GetCurrentSlideWindow(sw))
			{
				const u32 oldVBase  = tp->vBase;
				const u32 oldVCount = tp->vCount;
				const u32 oldIBase  = tp->iBase;
				const u32 oldICount = tp->iCount;

				tp->vCount = sw.num_verts;
				tp->iBase  = oldIBase + sw.offset;
				tp->iCount = u32(sw.num_tris) * 3u;
				bgfxWorldDrawMesh(tp, v->shader_id, dg, true, tp->GetTreeXform());

				tp->vBase  = oldVBase;
				tp->vCount = oldVCount;
				tp->iBase  = oldIBase;
				tp->iCount = oldICount;
			}
			else
			{
				bgfxWorldDrawMesh(tp, v->shader_id, dg, true, tp->GetTreeXform());
			}
			break;
		}
		case MT_HIERRARHY:
		{
			FHierrarhyVisual* hv = static_cast<FHierrarhyVisual*>(v);
			for (dxRender_Visual* ch : hv->children)
				bgfxWorldDrawVisual(ch, dg);
			break;
		}
		case MT_PARTICLE_EFFECT:
		case MT_PARTICLE_GROUP:
			// Particles submit into the HDR scene FX view (kView=6). Draw them only in
			// the base pass: the decal pass re-walks the visuals with a fresh
			// frame marker and would otherwise submit them twice. The sun shadow pass
			// re-walks them a third time, and the reference keeps particles out of
			// mapNormalPasses (r2_R_sun.cpp:725-726), so they are skipped there too.
			if (!s_worldDecalPass && !bgfxHDR::ShadowPassActive() && !bgfxHDR::SpotSmapActive())
			{
				bgfxDrawParticleVisual(v);
		++dg.drawn;
	}

			break;
		default:
			++dg.skipType;
			break;
		}
	}
}

// ============================================================================
// C bridge used by the (non-port) bgfxRenderInterface
// ============================================================================
extern ENGINE_API float psHUD_FOV;

extern "C"
{
	void* bgfxModelCreate(const char* name)
	{
		bgfxEnsureModelPool();
		return RImplementation.model_Create(name);
	}
	void* bgfxModelCreateChild(const char* name, IReader* data)
	{
		bgfxEnsureModelPool();
		return RImplementation.model_CreateChild(name, data);
	}
	void* bgfxModelDuplicate(void* V)
	{
		bgfxEnsureModelPool();
		return RImplementation.model_Duplicate(static_cast<IRenderVisual*>(V));
	}
	void bgfxModelDelete(void** V, int bDiscard)
	{
		IRenderVisual* v = static_cast<IRenderVisual*>(*V);
		bgfxCROSErase(v);
		RImplementation.model_Delete(v, bDiscard);
		*V = v;
	}
	void* bgfxGetVisual(int id)
	{
		bgfxEnsureModelPool();
		return RImplementation.getVisual(id);
	}
	void bgfxLoadVisuals(IReader* fs)
	{
		bgfxEnsureModelPool();

		g_levelShaders.clear();
		IReader* r = fs->open_chunk(fsL_SHADERS);
		LogInfo("SHADERS chunk=%d len=%u", fsL_SHADERS, r ? (u32)r->length() : 0);
		if (r)
		{
			u32 sz = r->r_u32();
			g_levelShaders.reserve(sz);
			char sbuf[256];
			for (u32 i = 0; i < sz && !r->eof(); ++i)
			{
				memset(sbuf, 0, sizeof(sbuf));
				r->r_stringZ(sbuf, sizeof(sbuf));
				g_levelShaders.push_back(sbuf);
			}
			LogInfo("SHDR parsed=%u", (u32)g_levelShaders.size());
			r->close();
		}

		// Preload level textures here (during level load, outside the first
		// render frame). Loading ~400 DDS textures synchronously inside the
		// first frame used to stall it for tens of seconds.
		u32 preloadOk = 0, preloadMiss = 0;
		for (u32 si = 1; si < (u32)g_levelShaders.size(); ++si)
		{
			if (bgfxIsValid(bgfxWorldLevelTexture((u16)si)))
				++preloadOk;
			else
				++preloadMiss;
		}
		LogInfo("SHDR preload ok=%u miss=%u", preloadOk, preloadMiss);

		RImplementation.load_visuals(fs);

		// AXR CPuddles::Load (r3_puddles.cpp:16) reads $level$/level.puddles at
		// level load and returns immediately when the file is absent, which is
		// the case for every level in the game. Called after load_visuals so the
		// model pool that loads ogse_puddles.ogf is the same one the level uses.
		bgfxPuddlesLoad();
	}
	void bgfxLoadGeometry()
	{
		// parse shared geometry (VB/IB/SWI) from level.geom; must run BEFORE
		// load_visuals so visuals resolve real buffer ids.
		IReader* g = FS.r_open("$level$", "level.geom");
		if (!g)
		{
			LogInfo("GEOM: level.geom NOT FOUND");
			return;
		}
		clearGeometryStore();
		LogInfo("GEOM: total=%u bytes", (u32)g->length());
		RImplementation.load_buffers(g, false);
		RImplementation.load_swis(g);
		FS.r_close(g);
		s_geomLoaded = true;

		// upload the parsed geometry to bgfx once (lazy - program compiled at
		// first Render() call)
		bgfxWorldUploadBuffers();
	}
	void bgfxWorldCollectFlodChildren(dxRender_Visual* v, int depth)
	{
		if (!v || depth > 8)
			return;
		if (v->Type == MT_LOD)
		{
			FLOD* lod = static_cast<FLOD*>(v);
			for (dxRender_Visual* ch : lod->children)
			{
				s_flodChildren.insert(ch);
				bgfxWorldCollectFlodChildren(ch, depth + 1);
			}
		}
		else if (v->Type == MT_HIERRARHY)
		{
			FHierrarhyVisual* hv = static_cast<FHierrarhyVisual*>(v);
			for (dxRender_Visual* ch : hv->children)
				bgfxWorldCollectFlodChildren(ch, depth + 1);
		}
	}

	void bgfxRenderWorld()
	{
		if (!s_geomLoaded || !s_worldUploaded || RImplementation.Visuals.empty())
			return;

		static int s_buildTagLogged = 0;
		if (!s_buildTagLogged)
		{
			LogInfo("WORLD build tag: ui-clamp+scene-no-alpha-2026-09-09");
			s_buildTagLogged = 1;
		}

		bgfxWorldEnsureTextures();

		if (s_worldProgram.idx == 0xFFFF)
		{
			s_worldProgram = bgfxWorldProgramGet();
			if (s_worldProgram.idx == 0xFFFF)
				return;
		}
		if (s_worldDecalProgram.idx == 0xFFFF)
			s_worldDecalProgram = bgfxWorldDecalProgramGet();
		if (s_worldTerrainProgram.idx == 0xFFFF)
			s_worldTerrainProgram = bgfxWorldTerrainProgramGet();
		if (s_worldDistortProgram.idx == 0xFFFF)
		{
			s_worldDistortProgram = bgfxWorldDistortProgramGet();
			// The distortion pixel stage samples s_distort (particle_distort.ps:19)
			// while the static path binds s_base at the same slot, so the warp pass
			// needs its own uniform handle. Created lazily so a level with no
			// space-warp geometry never allocates one.
			if (bgfxIsValid(s_worldDistortProgram) && s_worldDistortSampler.idx == 0xFFFF)
				s_worldDistortSampler = bgfx_create_uniform("s_distort", BGFX_UNIFORM_TYPE_SAMPLER, 1);
		}

		if (!s_flodChildrenReady)
		{
			s_flodChildrenReady = true;
			for (IRenderVisual* V0 : RImplementation.Visuals)
				bgfxWorldCollectFlodChildren(static_cast<dxRender_Visual*>(V0), 0);
			LogInfo("WORLD FLOD children=%u", (u32)s_flodChildren.size());
		}

		// pass 0: sun shadow map, the bgfx twin of r2_R_sun.cpp:722-741
		//   Target->phase_smap_direct(fuckingsun, SE_SUN_FAR);
		//   RCache.set_xform_world(Fidentity); set_xform_view(Fidentity);
		//   RCache.set_xform_project(fuckingsun->X.D.combine);
		//   r_dsgraph_render_graph(0);
		// i.e. the frame's own opaque visual set re-walked with the sun projection.
		// ShadowBegin() binds the view, the transform and the clear, and the walk
		// itself swaps program and state per mesh (bgfxWorldDrawMeshShadow). It runs
		// before pass 1 so the map exists by the time the resolve samples it, and
		// kShadowView is ordered below kSceneView, which is what bgfx needs for that.
		if (bgfxHDR::ShadowBegin())
		{
			++s_worldFrameMarker;
			for (IRenderVisual* V0 : RImplementation.Visuals)
			{
				dxRender_Visual* v = static_cast<dxRender_Visual*>(V0);
				if (s_flodChildren.find(v) != s_flodChildren.end())
					continue;
				bgfxWorldDrawVisual(v, g_worldDiag);
			}
			bgfxHDR::ShadowEnd();
		}

		// pass 0b: spot shadow-map atlas, the bgfx twin of the r2_R_lights.cpp:118-180
		// loop (phase_smap_spot_clear + phase_smap_spot + r_dsgraph_render_graph(0)
		// per light). SpotSmapCollect() packs the slots, SpotSmapSpot() points the
		// atlas view at the slot with the light's X.S.combine, and the same world
		// walk casts with the shadow program into that viewport - one walk per
		// light, exactly like the reference's per-light render_graph.
		{
			const u32 n_spot = bgfxHDR::SpotSmapCollect();
			if (n_spot > 0 && bgfxHDR::SpotSmapBegin())
			{
				for (u32 si = 0; si < n_spot; ++si)
				{
					struct light* L = bgfxHDR::SpotSmapLight(si);
					if (!L)
						continue;
					bgfxHDR::SpotSmapSpot(L);
					++s_worldFrameMarker;
					for (IRenderVisual* V0 : RImplementation.Visuals)
					{
						dxRender_Visual* v = static_cast<dxRender_Visual*>(V0);
						if (s_flodChildren.find(v) != s_flodChildren.end())
							continue;
						bgfxWorldDrawVisual(v, g_worldDiag);
					}
				}
				bgfxHDR::SpotSmapEnd();
			}
		}

		// pass 1: opaque / alpha-tested / transparent world geometry
		// The G-buffer pass stamps the coverage mask into the scene depth's stencil
		// plane, 1:1 with r4_rendertarget_phase_scene.cpp:105 -
		// set_Stencil(TRUE, D3DCMP_ALWAYS, 0x01, 0xff, 0x7f, D3DSTENCILOP_KEEP,
		// D3DSTENCILOP_REPLACE, D3DSTENCILOP_KEEP) - which is what the lighting
		// resolve and the accumulators then gate on ("stencil >= 1",
		// r4_rendertarget_phase_combine.cpp:178). The write mask is widened 0x7f ->
		// 0xff because this port has no light-marker pass to reserve bit 7 for.
		// Pass 2 below draws into the distortion mask instead and must not stamp,
		// hence the one call per pass rather than a frame-wide one.
		bgfxHDR::StencilWriteScene();
		s_worldDecalPass = false;
		++s_worldFrameMarker;
		for (IRenderVisual* V0 : RImplementation.Visuals)
		{
			dxRender_Visual* v = static_cast<dxRender_Visual*>(V0);
			if (s_flodChildren.find(v) != s_flodChildren.end())
				continue;
			bgfxWorldDrawVisual(v, g_worldDiag);
		}

		// pass 2: space-warp models into the distortion mask.
		//   r4_rendertarget_phase_combine.cpp:411-437 fills rt_Generic_1 (cleared
		//   to 127,127,0,127) by replaying mapDistort, which r__dsgraph_build.cpp:70-77
		//   filled during the same walk that built the ordinary lists. kDistortView
		//   is ordered immediately before the combine that samples the mask, so the
		//   mask is always filled before it is read - the same ordering guarantee
		//   the reference gets from running the pass inside phase_combine.
		//   Skipped entirely when the level has no space-warp geometry, which is
		//   the common case and costs one shader-name test per visual.
		{
			bgfxHDR::StencilOff();
			s_worldDistortPass = true;
			++s_worldFrameMarker;
			for (IRenderVisual* V0 : RImplementation.Visuals)
			{
				dxRender_Visual* v = static_cast<dxRender_Visual*>(V0);
				if (s_flodChildren.find(v) != s_flodChildren.end())
					continue;
				bgfxWorldDrawVisual(v, g_worldDiag);
			}
			s_worldDistortPass = false;
		}

		// pass 3: projected decals (wallmark blend/multiply), on top of base surfaces
		// Decals are drawn onto base surfaces that pass 1 already stamped, and they
		// pass the same depth test, so they re-stamp the same 0x01 the reference
		// would - harmless and consistent with the pass-1 state.
		bgfxHDR::StencilWriteScene();
		s_worldDecalPass = true;
		++s_worldFrameMarker;
		for (IRenderVisual* V0 : RImplementation.Visuals)
		{
			dxRender_Visual* v = static_cast<dxRender_Visual*>(V0);
			if (s_flodChildren.find(v) != s_flodChildren.end())
				continue;
			bgfxWorldDrawVisual(v, g_worldDiag);
		}
		s_worldDecalPass = false;
		// Everything past this point is either a G-buffer writer that must not stamp
		// (the sky, the particles) or a full-screen pass over the finished scene. The
		// lighting resolve re-arms the mask itself in BindLightingView.
		bgfxHDR::StencilOff();

		static u32 s_worldFrames = 0;
		++s_worldFrames;
		if (g_worldDiag.drawn > 0 && (s_worldFrames == 1 || (s_worldFrames % 900) == 0))
		{
			char tb[512];
			int tp = 0;
			for (int t = 0; t < 32; ++t)
				if (g_worldDiag.byType[t])
					tp += sprintf_s(tb + tp, sizeof(tb) - tp, " %d=%d", t, g_worldDiag.byType[t]);
			LogInfo("WORLD: submitted=%d total=%d drawn=%d"
				" skipType=%d skipVb=%d skipIb=%d upSkipVb=%d upSkipIb=%d byType:%s",
				g_worldDiag.drawn, g_worldDiag.total, g_worldDiag.drawn,
				g_worldDiag.skipType, g_worldDiag.skipVb, g_worldDiag.skipIb,
				g_worldDiag.upSkipVb, g_worldDiag.upSkipIb, tb);
			LogInfo("VIEW: camPos=%.2f,%.2f,%.2f proj=%.2f,%.2f,%.2f,%.2f view=%.2f,%.2f,%.2f",
				Device.vCameraPosition.x, Device.vCameraPosition.y, Device.vCameraPosition.z,
				Device.mProject.m[0][0], Device.mProject.m[1][1], Device.mProject.m[2][2], Device.mProject.m[3][2],
				Device.mView.m[3][0], Device.mView.m[3][1], Device.mView.m[3][2]);
		}
		bgfx_set_state(BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A | BGFX_STATE_WRITE_Z, 0);
	}

	// ========================================================================
	// Reference dynamic pass (CRender::render_main, r4_R_render.cpp:147-201):
	// every renderable object asks the renderer for its visual. The port has no
	// portal/HOM traversal yet, so all level objects are asked; visuals are
	// accumulated by ::Render->add_Visual and drawn by bgfxRenderDynamic after
	// the world pass.
	// ========================================================================
	void bgfxRenderSceneObjects()
	{
		if (!g_pGameLevel)
			return;

		CObjectList& objects = g_pGameLevel->Objects;
		for (u32 i = 0; i < objects.o_count(); ++i)
		{
			CObject* O = objects.o_get_by_iterator(i);
			if (!O)
				continue;
			if (!(O->spatial.type & STYPE_RENDERABLE))
				continue;
			if (O->H_Parent())
				continue;
			IRenderable* R = O->dcast_Renderable();
			if (!R || !R->renderable.visual)
				continue;
			R->renderable_Render();
		}

		// Reference r__dsgraph_render.cpp:757-783 additionally walks
		// g_SpatialSpace for dynamic renderables. Particle objects
		// (CParticlesObject : CPS_Instance) are registered there, not in the
		// level's Objects list, so without this pass they never reach
		// add_Visual and are silently dropped from the frame. CObjects are
		// skipped here - the loop above already submitted them.
		if (g_SpatialSpace)
		{
			static xr_vector<ISpatial*> s_renderables;
			g_SpatialSpace->q_sphere(s_renderables, ISpatial_DB::O_ORDERED,
				STYPE_RENDERABLE, Device.vCameraPosition, 100000.f);
			for (u32 i = 0; i < s_renderables.size(); ++i)
			{
				ISpatial* spatial = s_renderables[i];
				if (!spatial || spatial->dcast_CObject())
					continue;
				IRenderable* R = spatial->dcast_Renderable();
				if (!R || !R->renderable.visual)
					continue;
				R->renderable_Render();
			}
		}
	}

	// ========================================================================
	// HUD pass (hands + weapon of the actor). Mirrors the reference sequence:
	// CHUDManager::Render_Last (HUDManager.cpp:227) collects the visuals through
	// g_player_hud with set_HUD(TRUE), then they are drawn with a dedicated
	// view/projection (hud_transform_helper, r__dsgraph_render.cpp:490). bgfx
	// resolves view transforms at frame end, so the HUD gets its own view with a
	// depth clear. The game UI is submitted into a later view (see
	// bgfxRenderDeviceRender::Begin) since CLevel::OnRender draws it after
	// Render->Render() and it belongs on top of the HUD.
	// ========================================================================
	const bgfx_view_id_t kHudViewId = bgfxHDR::kHudView;

	extern "C" void bgfxRenderHudPass()
	{
		if (!g_pGameLevel || !g_hud)
			return;

		g_hud->Render_Last();

		Fmatrix hudView, hudProj;
		hudView.build_camera_dir(Fvector().set(0.f, 0.f, 0.f), Device.vCameraDirection, Device.vCameraTop);

		const float fNear = -Device.mProject._43 / Device.mProject._33;
		float fFar = 100.f;
		if (_abs(Device.mProject._33 - 1.f) > EPS_L)
		{
			const float fFarDerived = fNear * Device.mProject._33 / (Device.mProject._33 - 1.f);
			if (fFarDerived > fNear + 1.f)
				fFar = fFarDerived;
		}
		hudProj.build_projection(psHUD_FOV, Device.fASPECT, HUD_VIEWPORT_NEAR, fFar);

		bgfx_set_view_rect(kHudViewId, 0, 0, (uint16_t)Device.dwWidth, (uint16_t)Device.dwHeight);
		bgfx_set_view_clear(kHudViewId, BGFX_CLEAR_DEPTH, 0, 1.0f, 0);
		bgfx_set_view_mode(kHudViewId, BGFX_VIEW_MODE_SEQUENTIAL);
		bgfx_set_view_transform(kHudViewId, hudView.m, hudProj.m);
		bgfx_touch(kHudViewId);

		bgfxRenderDynamic(1);
	}

	// ========================================================================
	// Skin-handoff implementation (hook declared in bgfxModelBridge.h:62, called
	// by the bridge's CPU pass on bgfxModelBridge.cpp:67).
	// ========================================================================
	// ========================================================================
	// Skinned dynamic models (CKinematics / CKinematicsAnimated, MT_SKELETON_*).
	//
	// CSkeletonX_ext::_Load_hw (FSkinned.cpp:591) already repacked the mesh into
	// the vertHW_1W..4W streams, whose bone references are pre-multiplied
	// indices (bone*3) - exactly what the reference CSkeletonX::_Render feeds
	// into sbones_array (SkeletonX.cpp:74-83). We bind those model buffers and
	// upload the same packing (3 rows per bone: M._11,M._21,M._31,M._41 / ...)
	// into u_bones; the vertex shader rebuilds the object-space skinned
	// position, u_modelViewProj applies the visual matrix.
	// ========================================================================
	bgfx_vertex_layout_t         s_skinLayoutDesc[4];
	bool                         s_skinLayoutInit[4] = { false, false, false, false };
	bgfx_vertex_layout_handle_t  s_skinLayout[4] = { BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE,
							 BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE };
	xr_map<const void*, bgfx_vertex_buffer_handle_t> s_modelVbh;
	xr_map<const void*, bgfx_index_buffer_handle_t>  s_modelIbh;
	bgfx_uniform_handle_t s_skinBones = BGFX_INVALID_HANDLE;
	bgfx_uniform_handle_t s_skinSampler = BGFX_INVALID_HANDLE;
	bgfx_uniform_handle_t s_hemiCubePos = BGFX_INVALID_HANDLE;
	bgfx_uniform_handle_t s_hemiCubeNeg = BGFX_INVALID_HANDLE;
	// Forward-pair extras (r3/model_def_lq.vs / .ps). u_fogColor, u_ambient,
	// u_hemiColor, u_sunColor and u_sunDirW already exist in this module
	// (bgfxSetFogUniforms at :1398-1399 and the per-frame environment block in
	// port/bgfxHDR.cpp), so only the two with no binder here are created:
	bgfx_uniform_handle_t s_fogPlane = BGFX_INVALID_HANDLE;
	bgfx_uniform_handle_t s_lMaterial = BGFX_INVALID_HANDLE;

	// cl_fog_plane (Blender_Recorder_StandartBinding.cpp:138-162), the binder
	// behind calc_fogging (r2/common.h:84-85, dot(w_pos, fog_plane)). The plane
	// is built from the full transform in VIEW space, exactly as the reference
	// does; note that model_def_lq.vs:34 feeds it a WORLD position
	// (calc_fogging(float4(pos_w, 1))), which is the reference's own mismatch
	// and is reproduced rather than corrected - it is the same "Anomaly" the
	// port records at skin_ps.sc:23 ("Forward fog removed: single fog layer in
	// combine"), and changing it here would change the alpha the pixel stage
	// multiplies by (model_def_lq.ps:24, I.fog*I.fog*t_base.a).
	void bgfxBindFogPlane()
	{
		if (!bgfxIsValid(s_fogPlane))
			s_fogPlane = bgfx_create_uniform("u_fogPlane", BGFX_UNIFORM_TYPE_VEC4, 1);
		if (!bgfxIsValid(s_fogPlane))
			return;
		float plane[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
		float result[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
		Fmatrix& M = Device.mFullTransform;
		plane[0] = -(M._14 + M._13);
		plane[1] = -(M._24 + M._23);
		plane[2] = -(M._34 + M._33);
		plane[3] = -(M._44 + M._43);
		const float denom = -1.0f / _sqrt(_sqr(plane[0]) + _sqr(plane[1]) + _sqr(plane[2]));
		for (int i = 0; i < 4; ++i)
			plane[i] *= denom;
		if (g_pGamePersistent && g_pGamePersistent->Environment().CurrentEnv)
		{
			CEnvDescriptorMixer* env = g_pGamePersistent->Environment().CurrentEnv;
			const float A = env->fog_near;
			const float B = 1.0f / (env->fog_far - A);
			result[0] = -plane[0] * B;
			result[1] = -plane[1] * B;
			result[2] = -plane[2] * B;
			result[3] = 1.0f - (plane[3] - A) * B;
		}
		bgfx_set_uniform(s_fogPlane, result, 1);
	}

	// r4.h:264-266 / :281 - the L_material the model class applies per object:
	//     o_hemi = 0.75f*LT.get_hemi();  o_sun = 0.75f*LT.get_sun();
	//     RCache.hemi.set_material(o_hemi, o_sun, 0, (mtl+.5f)/4.f);
	// CROS_impl's unscaled get_hemi()/get_sun() are 1.0, so the reference's
	// effective weights are 0.75/0.75 - which is what calc_model_lq_lighting
	// multiplies the hemi and the sun terms by (r2/common.h:87). The port's
	// bgfxCROS carries the hemi CUBE only, not these two scalars, so the
	// reference's own default light balance is bound. .w (xmaterial) is unused
	// by this pair.
	void bgfxBindLMaterial()
	{
		if (!bgfxIsValid(s_lMaterial))
			s_lMaterial = bgfx_create_uniform("u_lMaterial", BGFX_UNIFORM_TYPE_VEC4, 1);
		if (bgfxIsValid(s_lMaterial))
		{
			const float lm[4] = { 0.75f, 0.75f, 0.0f, 0.0f };
			bgfx_set_uniform(s_lMaterial, lm, 1);
		}
	}

	bgfx_vertex_layout_handle_t bgfxSkinLayoutGet(u32 mode)
	{
		if (mode > 3)
			return BGFX_INVALID_HANDLE;
		if (s_skinLayoutInit[mode])
			return s_skinLayout[mode];

		bgfx_vertex_layout_t& d = s_skinLayoutDesc[mode];
		bgfx_vertex_layout_begin(&d, BGFX_RENDERER_TYPE_DIRECT3D11);
		bgfx_vertex_layout_add(&d, BGFX_ATTRIB_POSITION, 4, BGFX_ATTRIB_TYPE_FLOAT, false, false);
		bgfx_vertex_layout_add(&d, BGFX_ATTRIB_NORMAL, 4, BGFX_ATTRIB_TYPE_UINT8, true, false);
		bgfx_vertex_layout_add(&d, BGFX_ATTRIB_TANGENT, 4, BGFX_ATTRIB_TYPE_UINT8, true, false);
		bgfx_vertex_layout_add(&d, BGFX_ATTRIB_BITANGENT, 4, BGFX_ATTRIB_TYPE_UINT8, true, false);
		bgfx_vertex_layout_add(&d, BGFX_ATTRIB_TEXCOORD0, 2, BGFX_ATTRIB_TYPE_FLOAT, false, false);
		if (mode == 3) // vertHW_4W: indices as px4 color
			bgfx_vertex_layout_add(&d, BGFX_ATTRIB_TEXCOORD2, 4, BGFX_ATTRIB_TYPE_UINT8, true, false);
		else if (mode == 1 || mode == 2) // vertHW_2W/3W: tc.zw = bone indices
			bgfx_vertex_layout_add(&d, BGFX_ATTRIB_TEXCOORD2, 2, BGFX_ATTRIB_TYPE_FLOAT, false, false);
		bgfx_vertex_layout_end(&d);

		s_skinLayout[mode] = bgfx_create_vertex_layout(&d);
		s_skinLayoutInit[mode] = true;
		LogInfo("DYN skin layout mode=%u stride=%u id=%u", mode,
			(u32)bgfx_vertex_layout_get_stride(&d), s_skinLayout[mode].idx);
		return s_skinLayout[mode];
	}

	bgfx_vertex_buffer_handle_t bgfxModelVertexBuffer(ID3DVertexBuffer* vb, u32 mode)
	{
		if (!vb || vb->data.empty() || mode > 3)
			return BGFX_INVALID_HANDLE;
		const void* key = vb;
		auto it = s_modelVbh.find(key);
		if (it != s_modelVbh.end())
			return it->second;
		bgfxSkinLayoutGet(mode);
		const bgfx_memory_t* mem = bgfx_copy(&vb->data[0], (u32)vb->data.size());
		bgfx_vertex_buffer_handle_t h = bgfx_create_vertex_buffer(mem, &s_skinLayoutDesc[mode], 0);
		s_modelVbh[key] = h;
		return h;
	}

	bgfx_index_buffer_handle_t bgfxModelIndexBuffer(ID3DIndexBuffer* ib)
	{
		if (!ib || ib->data.empty())
			return BGFX_INVALID_HANDLE;
		const void* key = ib;
		auto it = s_modelIbh.find(key);
		if (it != s_modelIbh.end())
			return it->second;
		const bgfx_memory_t* mem = bgfx_copy(&ib->data[0], (u32)ib->data.size());
		bgfx_index_buffer_handle_t h = bgfx_create_index_buffer(mem, 0);
		s_modelIbh[key] = h;
		return h;
	}

	bool bgfxSkinDrawMesh(CSkeletonX* sk, CKinematics* K, const float* xform, u32 viewId = 0)
	{
		Fvisual* fv = dynamic_cast<Fvisual*>(sk);
		if (!fv)
			return false;
		const u32 rm = sk->SkinMode();
		if (rm > 4)
			return false;
		// RM_SINGLE meshes carry the single bone index in the vertex stream too,
		// so they render through the 1W program; only its bone count differs.
		const u32 mode = (rm == 0) ? 0u : (rm - 1u);
		const u32 boneCount = (rm == 0) ? (sk->SkinSingleBone() + 1u) : sk->SkinBoneCount();
		if (boneCount == 0 || boneCount > 85)
			return false;

		ID3DVertexBuffer* vb = fv->p_rm_Vertices;
		ID3DIndexBuffer*  ib = fv->p_rm_Indices;
		if (!vb || !ib)
			return false;

		u32 vCount = fv->vCount;
		u32 iBase  = fv->iBase;
		u32 iCount = fv->iCount;
		if (fv->Type == MT_SKELETON_GEOMDEF_PM)
		{
			FProgressive* pm = dynamic_cast<FProgressive*>(fv);
			FSlideWindow sw;
			if (!pm || !pm->GetCurrentSlideWindow(sw))
				return false;
			vCount = sw.num_verts;
			iBase += sw.offset;
			iCount = u32(sw.num_tris) * 3u;
		}
		if (!vCount || !iCount)
			return false;

		bgfx_vertex_layout_handle_t layout = bgfxSkinLayoutGet(mode);
		// blender_deffer_model.cpp:59-61 - the bForward predicate. A model whose
		// blender is (blend && aref < 16) || strictSorting is drawn with
		// r3/model_def_lq into the FORWARD view over the combined LDR image,
		// not deferred into the G-buffer:
		//     C.r_Pass(vsname, psname, TRUE, TRUE, FALSE, TRUE,
		//              D3DBLEND_SRCALPHA, D3DBLEND_INVSRCALPHA, TRUE, oAREF.value);
		// Everything else keeps the deferred deffer_model_flat / skin_ps pair.
		const bool forward = bgfxWorldModelForward(fv->shader_id);
		bgfx_program_handle_t prog = forward ? bgfxForwardProgramGet(mode)
		                                     : bgfxSkinProgramGet(mode);
		if (!bgfxIsValid(layout) || !bgfxIsValid(prog))
			return false;

		bgfx_vertex_buffer_handle_t vbh = bgfxModelVertexBuffer(vb, mode);
		bgfx_index_buffer_handle_t  ibh = bgfxModelIndexBuffer(ib);
		if (!bgfxIsValid(vbh) || !bgfxIsValid(ibh))
			return false;

		if (!bgfxIsValid(s_skinBones))
			s_skinBones = bgfx_create_uniform("u_bones", BGFX_UNIFORM_TYPE_VEC4, 255);
		if (!bgfxIsValid(s_skinSampler))
			s_skinSampler = bgfx_create_uniform("u_texture", BGFX_UNIFORM_TYPE_SAMPLER, 1);
		if (!bgfxIsValid(s_skinBones))
			return false;

		static xr_vector<float> boneRows;
		boneRows.clear();
		if (rm == 0)
		{
			const Fmatrix& M = K->LL_GetTransform_R(sk->SkinSingleBone());
			boneRows.reserve(85 * 12);
			for (u32 b = 0; b < 85; ++b)
			{
				boneRows.push_back(M._11); boneRows.push_back(M._21); boneRows.push_back(M._31); boneRows.push_back(M._41);
				boneRows.push_back(M._12); boneRows.push_back(M._22); boneRows.push_back(M._32); boneRows.push_back(M._42);
				boneRows.push_back(M._13); boneRows.push_back(M._23); boneRows.push_back(M._33); boneRows.push_back(M._43);
			}
			bgfx_set_uniform(s_skinBones, boneRows.data(), 255);
		}
		else
		{
			boneRows.reserve(boneCount * 12);
			for (u32 b = 0; b < boneCount; ++b)
			{
				const Fmatrix& M = K->LL_GetTransform_R(u16(b));
				boneRows.push_back(M._11); boneRows.push_back(M._21); boneRows.push_back(M._31); boneRows.push_back(M._41);
				boneRows.push_back(M._12); boneRows.push_back(M._22); boneRows.push_back(M._32); boneRows.push_back(M._42);
				boneRows.push_back(M._13); boneRows.push_back(M._23); boneRows.push_back(M._33); boneRows.push_back(M._43);
			}
			bgfx_set_uniform(s_skinBones, boneRows.data(), (uint16_t)(boneCount * 3u));
		}

		bgfx_texture_handle_t tex = bgfxWorldTextureGet(fv->diffuse_name.c_str());
		if (!bgfxIsValid(tex))
		{
			bgfxWorldLogMissingTex("dynamic", -1, fv->diffuse_name.c_str(), 0xFFFF);
			tex = bgfxUIFallbackTextureGet();
		}
		if (bgfxIsValid(s_skinSampler))
			bgfx_set_texture(0, s_skinSampler, tex, UINT32_MAX);

		if (!bgfxIsValid(s_hemiCubePos))
			s_hemiCubePos = bgfx_create_uniform("hemi_cube_pos_faces", BGFX_UNIFORM_TYPE_VEC4, 1);
		if (!bgfxIsValid(s_hemiCubeNeg))
			s_hemiCubeNeg = bgfx_create_uniform("hemi_cube_neg_faces", BGFX_UNIFORM_TYPE_VEC4, 1);
		Fmatrix objectXform;
		CopyMemory(&objectXform, xform, sizeof(objectXform));
		const float* hemiCube = bgfxCROSForSubmit(K, objectXform, K->getVisData(), (CObject*)K);
		if (hemiCube)
		{
			const float pos[4] = { hemiCube[BGFX_CROS_POS_X], hemiCube[BGFX_CROS_POS_Y], hemiCube[BGFX_CROS_POS_Z], 0.f };
			const float neg[4] = { hemiCube[BGFX_CROS_NEG_X], hemiCube[BGFX_CROS_NEG_Y], hemiCube[BGFX_CROS_NEG_Z], 0.f };
			if (bgfxIsValid(s_hemiCubePos))
				bgfx_set_uniform(s_hemiCubePos, pos, 1);
			if (bgfxIsValid(s_hemiCubeNeg))
				bgfx_set_uniform(s_hemiCubeNeg, neg, 1);
		}

		bgfx_set_vertex_buffer_with_layout(0, vbh, fv->vBase, vCount, layout);
		bgfx_set_index_buffer(ibh, iBase, iCount);
		bgfx_set_transform(xform, 1);
		uint64_t st = BGFX_STATE_WRITE_RGB
			| BGFX_STATE_WRITE_A
			| BGFX_STATE_WRITE_Z
			| BGFX_STATE_DEPTH_TEST_LESS
			| BGFX_STATE_MSAA;
		if (forward)
		{
			// blender_deffer_model.cpp:71 - D3DBLEND_SRCALPHA / D3DBLEND_INVSRCALPHA.
			// R4 sets that pair through C.r_Pass and the alpha test against
			// oAREF through the same call's last two arguments; the alpha test is
			// NOT applied here - the port's transparent models keep the G-buffer
			// path's ordering and the reference's forward alpha is computed in
			// the pixel stage (model_def_lq.ps:24, I.fog*I.fog*t_base.a), which is
			// what SRC_ALPHA/INV_SRC_SRC_ALPHA then multiplies.
			st |= BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_SRC_ALPHA, BGFX_STATE_BLEND_INV_SRC_ALPHA)
				| BGFX_STATE_BLEND_ALPHA;
			bgfxBindFogPlane();
			bgfxBindLMaterial();
		}
		bgfx_set_state(st, 0);
		bgfxSetFogUniforms();
		// The forward pair draws over the combined, tone-mapped LDR image:
		// r4_rendertarget_phase_combine.cpp:374-388 render_forward() into
		// rt_Generic_0 with the scene depth attached, which is the port's
		// kForwardView slot in order[] (port/bgfxHDR.h:222).
		bgfx_submit(forward ? bgfxHDR::kForwardView : viewId, prog, 0, BGFX_DISCARD_ALL);
		return true;
	}

	extern "C" bool bgfxSubmitSkinnedVisual(const void* visual, const float* transform,
						int hud)
	{
		if (!visual || !transform)
			return false;

		dxRender_Visual* v = static_cast<dxRender_Visual*>(const_cast<void*>(visual));
		switch (v->Type)
		{
		case MT_SKELETON_ANIM:
		case MT_SKELETON_RIGID:
		{
			CKinematics* K = static_cast<CKinematics*>(v);
			K->CalculateBones(TRUE);

			u32 drawn = 0, skipped = 0, modes = 0;
			for (dxRender_Visual* ch : K->children)
			{
				CSkeletonX* sk = dynamic_cast<CSkeletonX*>(ch);
				if (sk)
					modes |= 1u << sk->SkinMode();
				if (sk && bgfxSkinDrawMesh(sk, K, transform, hud != 0 ? kHudViewId : 0u))
					++drawn;
				else
					++skipped;
			}

			static u32 s_logged = 0;
			if (s_logged < 8)
			{
				++s_logged;
				LogInfo("DYN SKEL: '%s' children=%u drawn=%u skipped=%u bones=%u modes=0x%x",
					v->dbg_name.c_str(), (u32)K->children.size(), drawn, skipped,
					(u32)K->LL_BoneCount(), modes);
			}
			return drawn > 0;
		}
		default:
			// rigid/progressive dynamics (own FVF streams) are not ported yet
			return false;
		}
	}

	void bgfxDumpLevelGeom()
	{
		// --- bgfxport: inventory of level.geom (shared static geometry)
		IReader* g = FS.r_open("$level$", "level.geom");
		if (!g)
		{
			LogInfo("GEOM: level.geom NOT FOUND");
			return;
		}
		LogInfo("GEOM: total=%u bytes", (u32)g->length());
		dumpChunkIterator("GEOM", g, 64);
		// probe key chunks by id: 9=VB 10=IB 11=SWIS
		static const u32 ids[] = { 9, 10, 11 };
		for (int p = 0; p < 3; p++)
		{
			IReader* c = g->open_chunk(ids[p]);
			if (!c) continue;
			LogInfo("GEOM id=%u len=%u", ids[p], (u32)c->length());
			dumpHex("GEOMh", c, 128);
			c->close();
		}
		FS.r_close(g);
	}
}

// ============================================================================
// Console/global variables that used to live in xrRender_console.cpp
// ============================================================================
int		g_bRendering			= 0;
float	ps_r__Tree_w_rot	= 10.0f;
float	ps_r__Tree_w_speed	= 1.00f;
float	ps_r__Tree_w_amp	= 0.005f;
Fvector	ps_r__Tree_Wave		= {0.1f, 0.01f, 0.11f};
float	ps_r__Tree_SBC		= 1.5f;

// ============================================================================
// Environment pass (sky wiring): called from bgfxRenderInterface::Render().
// Order mirrors R2: RenderSky/RenderClouds before the world (combine :83/86),
// RenderFlares over the scene (combine :398) + RenderLast after sorted
// (forward :446). Guarded for menu (no level) вЂ” CEnvironment also guards
// internally, but eff_* may be null before the first level load.
// ============================================================================
extern "C" void bgfxRenderEnvironmentSky()
{
	if (!g_pGameLevel || !g_pGamePersistent)
		return;
	CEnvironment& env = g_pGamePersistent->Environment();
	env.RenderSky();
	env.RenderClouds();
}

extern "C" void bgfxRenderEnvironmentFx()
{
	if (!g_pGameLevel || !g_pGamePersistent)
		return;
	CEnvironment& env = g_pGamePersistent->Environment();
	env.RenderFlares();
	env.RenderLast();
}
