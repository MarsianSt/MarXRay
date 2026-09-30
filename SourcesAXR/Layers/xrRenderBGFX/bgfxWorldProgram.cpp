// World shader programs: flat-shaded static geometry for the BGFX port's
// world-render pass. Level camera matrices are placed on view 0 by the
// render device every frame (SetCacheXform), so the vertex shader only needs
// the built-in u_modelViewProj uniform (pre-multiplied proj*view*model,
// model = identity for level geometry).
//
// Shaders (.sc) are compiled at startup by the bgfx shaderc tool loaded as
// shaderc.dll (see bgfxShaderCompiler.cpp) for the active backend. The source
// files live in $game_shaders$ (deffer_base_flat_vs.*, deffer_base_aref_flat.vs,
// deffer_terrain_flat_d.vs, deffer_terrain_mid_flat.ps). Uniform entries (u_modelViewProj, u_alphaCtrl,
// u_detailCtrl, samplers) are baked into the compiled blobs.

#include "stdafx.h"
#include "bgfxWorldProgram.h"
#include "bgfxShaderCompiler.h"

#include <cstring>
#include <vector>

static bgfx_program_handle_t s_worldProgram = BGFX_INVALID_HANDLE;
static bgfx_program_handle_t s_worldDecalProgram = BGFX_INVALID_HANDLE;
static bgfx_program_handle_t s_worldTerrainProgram = BGFX_INVALID_HANDLE;
static bgfx_program_handle_t s_worldDistortProgram = BGFX_INVALID_HANDLE;
static bgfx_program_handle_t s_skinProgram[4] = { BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE,
						  BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE };

static bool s_valid(bgfx_program_handle_t h) { return h.idx != 0xFFFF; }

namespace
{
    struct ShaderBlob
    {
        std::vector<uint8_t> bytes;
    };

    // Compiles the given .sc source for the active backend.
    ShaderBlob CompileStage(const char* _scFile, char _type)
    {
        ShaderBlob blob;
        bgfxShaderCompileFile(_scFile, _type, blob.bytes);
        return blob;
    }

    bgfx_shader_handle_t CreateStage(const ShaderBlob& _blob)
    {
        if (_blob.bytes.empty())
            return { 0xFFFF };
        const bgfx_memory_t* mem = bgfx_copy(_blob.bytes.data(), (u32)_blob.bytes.size());
        if (!mem)
            return { 0xFFFF };
        return bgfx_create_shader(mem);
    }

    bgfx_program_handle_t BuildProgram(ShaderBlob _vs, ShaderBlob _ps)
    {
        bgfx_shader_handle_t vsh = CreateStage(_vs);
        bgfx_shader_handle_t fsh = CreateStage(_ps);
        if (!s_valid(vsh) || !s_valid(fsh))
            return BGFX_INVALID_HANDLE;

        return bgfx_create_program(vsh, fsh, true);
    }
}

bgfx_program_handle_t bgfxWorldProgramGet()
{
    if (s_valid(s_worldProgram))
        return s_worldProgram;

    ShaderBlob vs = CompileStage("deffer_base_flat_vs.sc", 'v');
    ShaderBlob ps = CompileStage("deffer_base_flat_ps.sc", 'f');
    s_worldProgram = BuildProgram(vs, ps);
    if (s_valid(s_worldProgram))
        LogInfo("[BGFX] World program created: %u", s_worldProgram.idx);
    return s_worldProgram;
}

bgfx_program_handle_t bgfxWorldDecalProgramGet()
{
    if (s_valid(s_worldDecalProgram))
        return s_worldDecalProgram;

    ShaderBlob vs = CompileStage("deffer_model_flat_d_vs.sc", 'v');
    ShaderBlob ps = CompileStage("deffer_base_flat_ps.sc", 'f');
    s_worldDecalProgram = BuildProgram(vs, ps);
    if (s_valid(s_worldDecalProgram))
        LogInfo("[BGFX] World decal program created: %u", s_worldDecalProgram.idx);
    return s_worldDecalProgram;
}

bgfx_program_handle_t bgfxWorldTerrainProgramGet()
{
    if (s_valid(s_worldTerrainProgram))
        return s_worldTerrainProgram;

    ShaderBlob vs = CompileStage("deffer_terrain_flat_d_vs.sc", 'v');
    ShaderBlob ps = CompileStage("deffer_terrain_mid_flat_ps.sc", 'f');
    s_worldTerrainProgram = BuildProgram(vs, ps);
    if (s_valid(s_worldTerrainProgram))
        LogInfo("[BGFX] World terrain program created: %u", s_worldTerrainProgram.idx);
    return s_worldTerrainProgram;
}

// Distortion models. r3/models_xdistort.s l_special declares
// shader:begin ("model_distort","particle_distort"), so the vertex stage is the
// model's own and the pixel stage is the distortion one the particles use too.
// The pixel stage is a second file rather than the shared particle_distort_ps.sc
// only because of the port's shader linker: model_distort.vs publishes no fog
// varying and particle_fwd_vs.sc does, and bgfx_create_program refuses a pair
// whose varying sets differ. Both files hold the same arithmetic as
// r3/particle_distort.ps and neither reads fog, so the mask is identical to the
// reference on both paths.
//
// The pair writes one SV_Target: the mask, not a surface. r__dsgraph_build.cpp:69-78
// never lets a bDistort visual reach the normal G-buffer walk; it goes to
// mapDistort and is drawn by r_dsgraph_render_distort into rt_Generic_1
// (r4_rendertarget_phase_combine.cpp:411-437).
bgfx_program_handle_t bgfxWorldDistortProgramGet()
{
    if (s_valid(s_worldDistortProgram))
        return s_worldDistortProgram;

    ShaderBlob vs = CompileStage("model_distort_vs.sc", 'v');
    ShaderBlob ps = CompileStage("model_distort_ps.sc", 'f');
    s_worldDistortProgram = BuildProgram(vs, ps);
    if (s_valid(s_worldDistortProgram))
        LogInfo("[BGFX] World distort program created: %u", s_worldDistortProgram.idx);
    return s_worldDistortProgram;
}

// Skinned models (vertHW_1W..4W, SkeletonX._Load_hw) index their bones through
// u_bones (3 rows per bone, see SkeletonX::_Render matrix packing).
// The four files are the SKIN_1..SKIN_4 specializations of the single reference
// game_unpacked/shaders/r3/deffer_model_flat.vs: its body is _main() plus five
// #ifdef blocks (:43-61) picking skinning_1..skinning_4 (skin.h), one per bone
// weight, all feeding the same eye-space position / normal / hemi cube. AXR
// compiles that one source once per define; bgfxShaderCompileFile takes no
// defines, so the port keeps one .sc per weight and names them after the
// reference plus the define that selects them.
bgfx_program_handle_t bgfxSkinProgramGet(uint32_t mode)
{
    if (mode > 3)
        return BGFX_INVALID_HANDLE;
    if (s_valid(s_skinProgram[mode]))
        return s_skinProgram[mode];

    // Mode 0 is vertHW_1W, i.e. the SKIN_0 specialisation of deffer_model_flat.vs,
    // which is what deffer_model_flat_vs.sc holds. Modes 1..3 are SKIN_1..SKIN_3
    // and still carry their own files: they have a different $input (a_texcoord2,
    // plus a_tangent / a_bitangent on mode 2 and 3) and therefore a different
    // vertex layout, so they cannot be served by this one until a compile can
    // select the skinning with a define. See the note above.
    static const char* vsNames[4] = { "deffer_model_flat_vs.sc", "deffer_model_flat_2w_vs.sc",
                                      "deffer_model_flat_3w_vs.sc", "deffer_model_flat_4w_vs.sc" };
    ShaderBlob vs = CompileStage(vsNames[mode], 'v');
    ShaderBlob ps = CompileStage("skin_ps.sc", 'f');
    s_skinProgram[mode] = BuildProgram(vs, ps);
    if (s_valid(s_skinProgram[mode]))
        LogInfo("[BGFX] Skin program created: mode=%u id=%u", (u32)mode, s_skinProgram[mode].idx);
    return s_skinProgram[mode];
}