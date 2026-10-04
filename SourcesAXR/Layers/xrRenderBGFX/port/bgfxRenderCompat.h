#ifndef bgfxRenderCompat_included
#define bgfxRenderCompat_included
#pragma once

// ============================================================================
// BGFX port: CRender compat layer (the global `::RImplementation`).
// The ported xrRender visual classes reference `::RImplementation` for
// geometry/shader retrieval and model management. Rendering itself is stubbed.
//
// CModelPool (ModelPool.cpp) owns the actual visual lifecycle; CRender exposes
// a thin set of helpers routed to it / to the CPU-side buffer store.
// ============================================================================

#include "../../../xrEngine/vis_common.h"
#include "../../../xrCore/intrusive_ptr.h"
#include "Shader.h"	// ref_shader, IBlender (forward)
#include "../../../xrEngine/Render.h"	// IRender_Light, ViewPort, ref_light
#include "../../../xrcdb/xrXRC.h"		// xrXRC (CRender::Sectors_xrc)
// Real R4 light database (CLight_DB Lights by value, r4.h:179). This block is
// self-sufficient and ORDER IS LOAD-BEARING: engine headers first (Device,
// g_pGamePersistent, g_pGameLevel for light.h inline code), then the forward
// declaration that breaks the light.h<->Light_Package.h include cycle (one
// file on case-insensitive filesystems; see port/stdafx.h). Needed here and
// not only in port/stdafx.h because this header is reached through the root
// stdafx chain before port/stdafx.h gets past its own line 33. Guards make
// repeats from other TUs free.
#include "../../../xrEngine/device.h"
#include "../../../xrEngine/IGame_Persistent.h"
#include "../../../xrEngine/IGame_Level.h"
class light_Package;
#include "Light_Package.h"
#include "light.h"
#include "Light_DB.h"

#include <vector>
class IReader;
class dxRender_Visual;
class IRenderVisual;
class CModelPool;
struct FSlideWindowItem;
class CSkeletonWallmark;

// Minimal render-target stand-in: only the blender slots light::set_texture
// reads (port/light.cpp:84,99-100). The full CRenderTarget is not ported.
struct CLightTarget
{
	IBlender*	b_accum_spot = nullptr;
	IBlender*	b_accum_spot_msaa[8] = {};
	IBlender*	b_accum_volumetric_msaa[8] = {};

	// CRenderTarget::draw_volume (r4_rendertarget.cpp), the one call light::vis_prepare
	// makes between occq_begin and occq_end (light_vis.cpp:67) - the volume draw whose
	// surviving fragments the occlusion query counts. See the note on CRender::occq_begin.
	void	draw_volume(light* L);
};

class CRender
{
public:
	// concrete renderer phases used by the ported visuals
	enum ERenderPhase
	{
		PHASE_NONE = 0,
		PHASE_NORMAL,
		PHASE_SMAP,
	};

	CRender();
	~CRender();

	u32			phase;				// written by FVisual::Render
	CModelPool*	pool;				// installed lazily on first model access
	xr_vector<IRenderVisual*>	Visuals;	// indexed visuals (game content)
	// ---- level geometry (visuals + hierarchical links) ----
	void				load_visuals	(IReader* fs);
	void				load_buffers	(IReader* geomFile, bool fast);
	void				load_swis		(IReader* geomFile);

	// ---- light database (port/light.cpp, port/Light_DB.cpp, AXR R4 1:1) ----
	// Every member below exists because port/light.cpp, Light_DB.cpp,
	// light_smapvis.cpp or light_GI.cpp reads it; nothing else was added.
	CLight_DB			Lights;				// r4.h:179, level_Load wiring (r4_loader.cpp:325-330)
	xr_vector<light*>	Lights_LastFrame;	// light.cpp:55-60 (~light sweeps it)
	struct COptions								// r4.h:91-102, only fields actually read:
	{											//   noshadows (Light_DB.cpp:224),
		u32 noshadows			: 1;			//   dx10_msaa/opt/samples (light.cpp:90-95,329-334)
		u32 dx10_msaa			: 1;
		u32 dx10_msaa_opt		: 1;
		u32 dx10_msaa_samples	: 4;
	}					o;
	CLightTarget*		Target = nullptr;	// light.cpp:84,99-100 (b_accum_spot* blenders)
	xrXRC				Sectors_xrc;		// light_GI.cpp:19 (GI ray queries)
	ViewPort			currentViewPort = MAIN_VIEWPORT;	// Light_DB.cpp:221,223
	u8					getVP() { return currentViewPort == MAIN_VIEWPORT ? 0 : 1; } // Light_DB.cpp:226,307
	u32					marker = 0;			// smapvis.cpp:66,111-113
	struct _stats							// r4.h:144-150, smapvis.cpp:46,110
	{
		u32		l_total = 0,	l_visible = 0;
		u32		l_shadowed = 0,	l_unshadowed = 0;
		s32		s_used = 0,		s_merged = 0,	s_finalclip = 0;
		u32		o_queries = 0,	o_culled = 0;
		u32		ic_total = 0,	ic_culled = 0;
	}					stats;
	u32					counter_S = 0, counter_D = 0;	// smapvis.cpp:23,46-49
	R_feedback*			val_feedback = nullptr;			// smapvis.cpp:36,49,119
	u32					val_feedback_breakp = 0;
	void				set_Feedback(R_feedback* V, u32 id) { val_feedback_breakp = id; val_feedback = V; }
	void				get_Counters(u32& s, u32& d) { s = counter_S; d = counter_D; }
	void				clear_Counters() { counter_S = counter_D = 0; }
	// occq: hardware occlusion queries through bgfx (bgfx.idl.inl:658 bgfx_create_occlusion_query,
	// :665 bgfx_get_result, :671 bgfx_destroy_occlusion_query, :1280 bgfx_submit_occlusion_query),
	// i.e. the R_occlusion of archive_sourse/Layers/xrRender/r__occlusion.cpp behind the same
	// four CRender entry points r4.h:253-256 forward to it. Definitions in bgfxRenderCompat.cpp.
	//
	// The reported fragment count is deliberately LARGE by default, not 1. Both readers read it
	// as "big = visible" and only the zero end means "culled":
	//   smapvis::flushoccq   light_smapvis.cpp:84-93  `if (0==fragments) invisible`
	//   light::vis_update    light_vis.cpp:82-84      `visible = (fragments > 4)`
	// Returning 1 satisfies the first and fails the second, which would cull every
	// shadowed light in the frame. 0xFFFFFFFF is the reference's own worst case for a fully
	// visible volume (the whole screen) and is also what the port falls back to whenever the
	// query has no answer yet.
	u32					occq_begin(u32& ID);		// r4.h:253
	void				occq_end(u32& ID);			// r4.h:254
	u64					occq_get(u32& ID);			// r4.h:255
	void				occq_free(u32 ID);			// r4.h:256, light.cpp:63
	// dsgraph: smapvis.cpp:67-68, the static-geometry occlusion pass. NO-OP, AND THAT IS
	// 1:1 WITH THE REFERENCE: the only two callers are smapvis::begin / smapvis::end
	// (light_smapvis.cpp:34, :39 and :63-71) and smapvis::flushoccq, and R4 never enters
	// that state machine - archive_sourse/Layers/xrRenderPC_R4 calls no smapvis::begin /
	// ::end anywhere (the per-light L->svis.begin() / ::end() of r2_R_lights.cpp:142 /
	// :178 are a different object, light::svis, and drive the SMAP, not this). The
	// machine starts at state_counting (smapvis.cpp:17) and only end() advances it to
	// state_working (:52-58), so without begin()/end() invisible[] stays empty in R4 too
	// and no static caster is ever culled. light.cpp:210 (invalidate) and light.cpp:58
	// (resetoccq) are the only two entry points R4 uses, and neither submits a query.
	void				r_dsgraph_insert_static(dxRender_Visual* p) { (void)p; }	// smapvis.cpp:67
	void				r_dsgraph_render_graph(u32 prio, bool clr = true) { (void)prio; (void)clr; } // smapvis.cpp:68
	void				LoadLights(IReader* fs);		// r4_loader.cpp:325-330
	IRender_Light*		light_create() { return Lights.Create(); }	// r4.cpp:651
	// ONLY extra member: q_box result (r4.h mirror, LightTrack.cpp:442, r2_R_calculate pattern)
	xr_vector<ISpatial*> lstSpatial;

	// ---- geometry retrieval (returns CPU-side, reference-counted buffers) ----
	class ID3DVertexBuffer* getVB			(int ID, bool fast = false);
	class ID3DIndexBuffer*  getIB			(int ID, bool fast = false);
	struct D3DVERTEXELEMENT9* getVB_Format	(int ID, bool fast = false);
	// ---- shader / misc ----
	ref_shader	getShader	(int id);	// shader pipeline stubbed -> empty
	// CRender::add_SkeletonWallmark (r4.cpp:687-689) -> CWallmarksEngine::
	// AddSkeletonWallmark (WallmarksEngine.cpp:300). Called once per frame per
	// live mark from CKinematics::CalculateWallmarks (SkeletonCustom.cpp:687);
	// the ported engine is port/bgfxWallMarks.cpp.
	void		add_SkeletonWallmark(const intrusive_ptr<CSkeletonWallmark,intrusive_base>& wm);
	bool		occ_visible			(void*) { return true; }
	// ---- model pool bridge (implemented using CModelPool) ----
	IRenderVisual*	model_Create	(LPCSTR name, IReader* data = 0);
	IRenderVisual*	model_CreateParticles(LPCSTR name);
	IRenderVisual*	model_CreateChild(LPCSTR name, IReader* data = 0);
	IRenderVisual*	model_Duplicate	(IRenderVisual* V);
	void			model_Delete	(IRenderVisual*& V, BOOL bDiscard = FALSE);
	IRenderVisual*	getVisual		(int id);
	FSlideWindowItem* getSWI		(u32 ID);
};

// Global instances (defined in bgfxRenderCompat.cpp)
extern CRender		RImplementation;
extern CRender&		ERender;

// Installs the CModelPool on RImplementation (idempotent).
void	bgfxEnsureModelPool();

// Submits a particle visual (effect or group) into the particle view.
void	bgfxDrawParticleVisual(dxRender_Visual* v);

#endif // bgfxRenderCompat_included