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
static bgfx_program_handle_t s_forwardProgram[4] = { BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE,
						  BGFX_INVALID_HANDLE, BGFX_INVALID_HANDLE };
static bgfx_program_handle_t s_puddlesProgram = BGFX_INVALID_HANDLE;

static bool s_valid(bgfx_program_handle_t h) { return h.idx != 0xFFFF; }

namespace
{
    struct ShaderBlob
    {
        std::vector<uint8_t> bytes;
    };

    // Compiles the given .sc source for the active backend. _defines/_numDefines
    // are optional preprocessor macros, so one source can be compiled several
    // times with a different set (the skin vertex stage uses SKIN_0..SKIN_3).
    ShaderBlob CompileStage(const char* _scFile, char _type,
                            const char* const* _defines = nullptr, std::uint32_t _numDefines = 0)
    {
        ShaderBlob blob;
        bgfxShaderCompileFile(_scFile, _type, blob.bytes, _defines, _numDefines);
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
// The four modes are the SKIN_0..SKIN_3 specialisations of the single reference
// game_unpacked/shaders/r3/deffer_model_flat.vs: its body is _main() plus five
// #ifdef blocks (:43-61) picking skinning_1..skinning_4 (skin.h), one per bone
// weight, all feeding the same eye-space position / normal / hemi cube. AXR
// compiles that one source once per define and bgfxShaderCompileFile takes the
// defines, so deffer_model_flat_vs.sc keeps the same shape: one shared _main()
// and one #ifdef per weight count, with $input selected by the same define
// because the four modes have different vertex layouts.
bgfx_program_handle_t bgfxSkinProgramGet(uint32_t mode)
{
    if (mode > 3)
        return BGFX_INVALID_HANDLE;
    if (s_valid(s_skinProgram[mode]))
        return s_skinProgram[mode];

    // Mode N is vertHW_(N+1)W, i.e. the SKIN_N specialisation of the single
    // reference deffer_model_flat.vs, so the define is named after the mode: 0 ->
    // SKIN_0 (vertHW_1W), 1 -> SKIN_1 (vertHW_2W), 2 -> SKIN_2 (vertHW_3W),
    // 3 -> SKIN_3 (vertHW_4W). The mode is also what picks the vertex layout
    // (bgfxSkinLayoutGet, bgfxRenderCompat.cpp:2514-2532), so the define and the
    // layout mode are two views of the same number and must stay in step: 1W has
    // no a_texcoord2 at all, 2W/3W have it as float2, 4W as a packed D3DCOLOR,
    // and only 3W/4W carry a_tangent / a_bitangent. The .sc selects $input from
    // the same define, which is what lets one program per mode pair with the
    // single mode-independent skin_ps.sc.
    static const char* const defs[4][1] = { { "SKIN_0" }, { "SKIN_1" }, { "SKIN_2" }, { "SKIN_3" } };
    ShaderBlob vs = CompileStage("deffer_model_flat_vs.sc", 'v', defs[mode], 1);
    ShaderBlob ps = CompileStage("skin_ps.sc", 'f');
    s_skinProgram[mode] = BuildProgram(vs, ps);
    if (s_valid(s_skinProgram[mode]))
        LogInfo("[BGFX] Skin program created: mode=%u id=%u", (u32)mode, s_skinProgram[mode].idx);
    return s_skinProgram[mode];
}
// ---------------------------------------------------------------------------
// FORWARD blended models.
//
// AXR r3/model_def_lq.vs + r3/model_def_lq.ps, the pair
// blender_deffer_model.cpp:63-76 binds for a bForward blender:
//
//     BOOL bForward = FALSE;
//     if (oBlend.value && oAREF.value<16)  bForward = TRUE;
//     if (oStrictSorting.value)             bForward = TRUE;
//     ...
//         case 0: case 1:
//           vsname = psname = "model_def_lq";
//           C.r_Pass(vsname, psname, TRUE, TRUE, FALSE, TRUE,
//                    D3DBLEND_SRCALPHA, D3DBLEND_INVSRCALPHA, TRUE, oAREF.value);
//
// iElement 0 (SE_R2_NORMAL_LQ) and 1 (SE_R2_NORMAL_HQ) spell the SAME pair,
// which is why there is one model_def_lq and not a low/high pair. The four
// vertHW_1W..4W specialisations are the same device as bgfxSkinProgramGet
// above: one source, one define per mode, and the define also picks $input
// because the vertex layouts differ.
bgfx_program_handle_t bgfxForwardProgramGet(uint32_t mode)
{
    if (mode > 3)
        return BGFX_INVALID_HANDLE;
    if (s_valid(s_forwardProgram[mode]))
        return s_forwardProgram[mode];

    static const char* const defs[4][1] = { { "SKIN_0" }, { "SKIN_1" }, { "SKIN_2" }, { "SKIN_3" } };
    ShaderBlob vs = CompileStage("model_def_lq_vs.sc", 'v', defs[mode], 1);
    ShaderBlob ps = CompileStage("model_def_lq_ps.sc", 'f');
    s_forwardProgram[mode] = BuildProgram(vs, ps);
    if (s_valid(s_forwardProgram[mode]))
        LogInfo("[BGFX] Forward program created: mode=%u id=%u", (u32)mode, s_forwardProgram[mode].idx);
    return s_forwardProgram[mode];
}

// ---------------------------------------------------------------------------
// Rain puddles.
//
// AXR r2/water_puddles.vs + r2/water_puddles.ps. Both reference files are
// wrappers: the vertex stage is `#define NEED_PUDDLES` + `#include "water.vs"`
// and the pixel stage is the same define over `waterd.ps`, so the pair IS
// water.vs/waterd.ps with the puddle blocks live. Neither NEED_SOFT_WATER nor
// USE_SOFT_WATER is defined, which is what keeps the soft-water depth fade out
// of the pixel stage.
//
// There is ONE variant, not four: the puddle mesh is a static disc
// (ogse_puddles.ogf), never skinned, so no SKIN_x define applies.
bgfx_program_handle_t bgfxPuddlesProgramGet()
{
    if (s_valid(s_puddlesProgram))
        return s_puddlesProgram;

    ShaderBlob vs = CompileStage("water_puddles_vs.sc", 'v');
    ShaderBlob ps = CompileStage("water_puddles_ps.sc", 'f');
    s_puddlesProgram = BuildProgram(vs, ps);
    if (s_valid(s_puddlesProgram))
        LogInfo("[BGFX] Puddles program created: id=%u", s_puddlesProgram.idx);
    return s_puddlesProgram;
}