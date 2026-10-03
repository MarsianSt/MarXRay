#pragma once

#include "stdafx.h"
#include "Shader.h"				// ref_shader
#include "../bgfx_capi.h"
#include "../../../xrCore/intrusive_ptr.h"

// BGFX wallmarks (bullet holes, blood, explosion marks).
//
// CPU-side port of Layers/xrRender/WallmarksEngine.cpp: the touched level
// faces are gathered through a CDB box query, clipped against a small 3D
// ortho frustum, triangulated and cached with a TTL. The cached quads are
// submitted into their own view (bgfxHDR::kWallmarkView), which sits after the
// scene and scene FX views and before the SSAO view, and multiply into the
// albedo G-buffer alone with depth test on and depth write off - the AXR
// phase_wallmarks (r4_rendertarget_phase_combine.cpp:791-804, called from
// r4_R_render.cpp:464). They therefore take the deferred lighting and the
// height fog of the surface they lie on, exactly like the reference.
//
// Two wallmark families, both from the same reference file:
//   - static   (bullet holes, blood on walls): AddWallmark below.
//   - skeleton (blood on stalkers/monsters):   AddSkeletonWallmark below.
//     The reference produces those on the CPU in CKinematics::AddWallmark /
//     _FillVertices (SkeletonCustom.cpp:577, FSkinned.cpp:1302) and hands the
//     finished CSkeletonWallmark to CWallmarksEngine::AddSkeletonWallmark
//     (WallmarksEngine.cpp:300) once per frame from
//     CKinematics::CalculateWallmarks (SkeletonCustom.cpp:687); the engine
//     streams them back out through CKinematics::RenderWallmark
//     (WallmarksEngine.cpp:430). Both ends of that chain are ported already -
//     only the engine in the middle was missing, and it is here.

class CSkeletonWallmark;

namespace bgfxWallMarks
{
	void AddWallmark(CDB::TRI* pTri, const Fvector* pVerts, const Fvector& contact_point,
		bgfx_texture_handle_t texture, float sz);

	// WallmarksEngine.cpp:300, CWallmarksEngine::AddSkeletonWallmark(wm).
	// `wm` arrives from CKinematics::CalculateWallmarks every frame while the
	// mark is younger than LIFE_TIME (SkeletonCustom.cpp:667,682-687) and is
	// consumed again by Render() below, so nothing is stored beyond the frame.
	void AddSkeletonWallmark(const intrusive_ptr<CSkeletonWallmark>& wm);

	// Type bridge for the skeleton path. R4 passes a ref_shader straight from
	// IWallMarkArray::GenerateWallmark into CKinematics::AddWallmark, and the
	// engine later keys its wm_slot on that ref_shader. This port's
	// GenerateWallmark returns a wm_shader (FactoryPtr<IUIShader>, see
	// Include/xrRender/WallMarkArray.h:5) instead, so the texture NAME is the
	// only thing both sides share. One ref_shader is minted per name and reused,
	// which reproduces the reference's per-texture shader identity:
	// Shader::equal in R4 compares texture lists, so two GenerateWallmark calls
	// that pick the same mark produce equal shaders, and both
	// CSkeletonWallmark::Similar (SkeletonCustom.cpp:634) and
	// CWallmarksEngine::FindSlot (WallmarksEngine.cpp:34-37) rely on exactly that.
	ref_shader RefShaderForTexture(LPCSTR texture_name);

	// ref_shader -> bgfx texture handle. resptrcode_shader::create drops
	// s_textures on the floor in this port (bgfxResourceManagerLite::Create
	// returns a bare `xr_new<Shader>()`, bgfxResourceManager.cpp:60-64), so the
	// name is remembered by RefShaderForTexture and the .dds is read here, once,
	// on first use.
	bgfx_texture_handle_t ShaderTexture(const ref_shader& shader);

	void Clear();
	void Render();
}