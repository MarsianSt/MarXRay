#pragma once

// World (static level geometry) shader programs.
// Shaders are precompiled off-line with shaderc into backend-specific blobs
// (dxbc/dxil/glsl/spirv) embedded as arrays; the active backend is picked
// at runtime. Exposed through extern "C" so the port TU (bgfxRenderCompat.cpp)
// can use them.

#include "bgfx_capi.h"

extern "C"
{
	bgfx_program_handle_t bgfxWorldProgramGet();
	bgfx_program_handle_t bgfxWorldDecalProgramGet();
	bgfx_program_handle_t bgfxWorldTerrainProgramGet();

	// Distortion models (AXR r3/models_xdistort.s l_special: the "model_distort"
	// vertex stage with the shared "particle_distort" pixel stage). These never
	// reach the G-buffer: r__dsgraph_build.cpp:69-78 files them into mapDistort
	// and r__dsgraph_render_distort (r__dsgraph_render.cpp:696-702) draws them
	// into the mask target instead.
	bgfx_program_handle_t bgfxWorldDistortProgramGet();

	// Skinned (CKinematics) programs; mode: 0=1W, 1=2W, 2=3W, 3=4W weights.
	bgfx_program_handle_t bgfxSkinProgramGet(uint32_t mode);
}
