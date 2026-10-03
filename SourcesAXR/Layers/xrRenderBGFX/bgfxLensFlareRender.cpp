#include "stdafx.h"
#include "bgfxLensFlareRender.h"

#include "bgfxShaderCompiler.h"
#include "bgfxUIShader.h"
#include "port/bgfxHDR.h"

#include "../../xrEngine/xr_efflensflare.h"
// device.h pulls pure.h, which defines pureAppStart/pureFrame - IGame_Persistent.h
// derives from them, so it has to be included first (same order constraint
// port/stdafx.h:58-61 documents for the ported TUs).
#include "../../xrEngine/device.h"
#include "../../xrEngine/Environment.h"
#include "../../xrEngine/IGame_Persistent.h"
#include "../../xrEngine/IGame_Level.h"
#include "../../xrEngine/xr_object.h"
// bgfxRenderCompat.h is the CRender twin and it carries port/light.h, which needs
// device.h + IGame_Persistent.h + xrRender_console.h already in place - hence last.
#include "../../xrRender/xrRender_console.h"
#include "port/bgfxRenderCompat.h"

#include <cctype>
#include <map>
#include <string>
#include <vector>

// Port of Layers/xrRender/dxLensFlareRender.cpp. The whole CPU-side pipeline is
// shared and already ported: CEnvironment::RenderSky / RenderFlares call
// CLensFlare::Render (Environment_render.cpp:73 and :133), which forwards to
// CLensFlare::m_pRender->Render (xr_efflensflare.cpp:471-477). Both call sites are
// already wired in this port (bgfxEnvironmentRender.cpp:513 and
// bgfxRenderCompat.cpp:2789), so the only thing missing was this GPU submit.
//
// dxLensFlareRender.h kept one ref_shader per element because R4 binds a distinct
// shader object per flare. All three shader names the weather config can carry
// collapse to ONE program, so this port keeps a single program plus a texture per
// element - see EnsureProgram() for the config trace.

#define MAX_Flares 24

// dxLensFlareRender.cpp:7
#define FAR_DIST g_pGamePersistent->Environment().CurrentEnv->far_plane

namespace
{
    // FVF::LIT, the vertex format hGeom is created with
    // (dxLensFlareRender.cpp:119 hGeom.create(FVF::F_LIT, ...)). Same layout and the
    // same COLOR0 convention bgfxWallMarks.cpp:69 uses for a lit world-space quad.
    struct FlareVertex
    {
        Fvector      pos;
        u32          color;
        Fvector2     uv;
    };

    bgfx_program_handle_t   s_program     = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t   s_sampler     = BGFX_INVALID_HANDLE;
    bgfx_vertex_layout_t    s_layout      = {};
    bool                    s_layoutReady = false;

    // Name -> texture, so the same fx\*.tga shared by several elements of several
    // descriptors is read once (same reasoning as bgfxParticleRender.cpp:412).
    std::map<std::string, bgfx_texture_handle_t> s_textures;

    const float s_identity[16] =
    {
        1.f, 0.f, 0.f, 0.f,
        0.f, 1.f, 0.f, 0.f,
        0.f, 0.f, 1.f, 0.f,
        0.f, 0.f, 0.f, 1.f,
    };

    void EnsureLayout()
    {
        if (s_layoutReady)
            return;
        bgfx_vertex_layout_begin(&s_layout, bgfx_get_renderer_type());
        bgfx_vertex_layout_add(&s_layout, BGFX_ATTRIB_POSITION, 3, BGFX_ATTRIB_TYPE_FLOAT, false, false);
        bgfx_vertex_layout_add(&s_layout, BGFX_ATTRIB_COLOR0, 4, BGFX_ATTRIB_TYPE_UINT8, true, false);
        bgfx_vertex_layout_add(&s_layout, BGFX_ATTRIB_TEXCOORD0, 2, BGFX_ATTRIB_TYPE_FLOAT, false, false);
        bgfx_vertex_layout_end(&s_layout);
        s_layoutReady = true;
    }

    // The name the reference hands to the texture manager
    // (archive_sourse\Layers\xrRender\ResourceManager_Resources.cpp:418-420): one
    // lowercased element, no extension, backslash separators. bgfxLoadWorldTexture
    // appends ".dds" then ".tga" itself (bgfxUIShader.cpp:437-442) and recovers the
    // bare file name with strrchr(texName, '\\') (:456), so leaving the extension the
    // config carries ("fx\fx_sun.tga") would look up "fx\fx_sun.tga.dds", and folding
    // the separators to '/' would break the bare-name retry. Same normalisation, same
    // reason as bgfxParticleRender.cpp:119-143.
    void NormalizeFlareTextureName(LPCSTR in, std::string& out)
    {
        out.clear();
        if (!in)
            return;
        for (const char* p = in; *p; ++p)
            out.push_back((char)std::tolower((unsigned char)*p));

        size_t dot = out.find_last_of('.');
        if (dot == std::string::npos || dot + 1 >= out.size())
            return;
        std::string ext = out.substr(dot + 1);
        for (char& c : ext)
            c = (char)std::tolower((unsigned char)c);
        if (ext == "tga" || ext == "dds" || ext == "bmp")
            out.erase(dot);
    }

    bgfx_texture_handle_t LoadFlareTexture(LPCSTR name)
    {
        if (!name || !name[0])
            return BGFX_INVALID_HANDLE;

        std::string key;
        NormalizeFlareTextureName(name, key);
        if (key.empty())
            return BGFX_INVALID_HANDLE;

        std::map<std::string, bgfx_texture_handle_t>::iterator it = s_textures.find(key);
        if (it != s_textures.end())
            return it->second;

        bgfx_texture_handle_t tex = BGFX_INVALID_HANDLE;
        unsigned int w = 0, h = 0;
        if (bgfxLoadWorldTexture(key.c_str(), tex, w, h) && bgfxIsValid(tex))
            LogInfo("[BGFX] Lens flare texture '%s' %ux%u", key.c_str(), w, h);
        else
        {
            tex = BGFX_INVALID_HANDLE;
            LogError("[BGFX] Lens flare: failed to load '%s'", key.c_str());
        }
        s_textures[key] = tex;
        return tex;
    }

    bool EnsureProgram()
    {
        if (bgfxIsValid(s_program))
            return true;

        // The three shader names in configs/environment/suns.ltx and
        // configs/weathers/flares.ltx are `effects\sun` (sun_shader), `effects\flare`
        // (flare_shader and gradient_shader) and `effects\moon` (source_shader). All of
        // them open a .s script whose begin() names the SAME pair:
        //   r3/effects_sun.s:2   shader:begin("effects_sun","stub_default")
        //   r3/effects_flare.s:2 shader:begin("effects_sun","stub_default")
        // so every element of every descriptor runs effects_sun.vs + stub_default.ps.
        // stub_default.vs:9-12 is what the two .sc stages already in the tree carry
        // (stub_default_vs.sc / stub_default_ps.sc, ported for the rain pass).
        EnsureLayout();

        std::vector<u8> vsBlob, psBlob;
        if (!bgfxShaderCompileFile("stub_default_vs.sc", 'v', vsBlob) ||
            !bgfxShaderCompileFile("stub_default_ps.sc", 'f', psBlob))
        {
            LogError("[BGFX] Lens flare program build failed");
            return false;
        }
        if (vsBlob.empty() || psBlob.empty())
            return false;

        bgfx_shader_handle_t vsh = bgfx_create_shader(bgfx_copy(vsBlob.data(), (u32)vsBlob.size()));
        bgfx_shader_handle_t fsh = bgfx_create_shader(bgfx_copy(psBlob.data(), (u32)psBlob.size()));
        if (!bgfxIsValid(vsh) || !bgfxIsValid(fsh))
            return false;

        s_program = bgfx_create_program(vsh, fsh, true);
        if (!bgfxIsValid(s_program))
        {
            LogError("[BGFX] Lens flare program creation failed");
            return false;
        }

        s_sampler = bgfx_create_uniform("s_base", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        LogInfo("[BGFX] Lens flare program created: %u", s_program.idx);
        return true;
    }

    // One quad, one draw, one element - the loop of dxLensFlareRender.cpp:106-114
    // submits one RCache.Render per entry of _2render precisely because every entry
    // has its own shader/texture.
    void SubmitQuad(const Fvector& center, const Fvector& sx, const Fvector& sy, u32 color,
        bgfx_texture_handle_t tex, bgfx_view_id_t view)
    {
        if (!bgfxIsValid(tex))
            return;

        FlareVertex verts[4];
        // dxLensFlareRender.cpp:53-56 (the sun/gradient and flare blocks are
        // vertex-for-vertex the same four corners, only center/sx/sy/color differ).
        verts[0].pos.set(center.x + sx.x - sy.x, center.y + sx.y - sy.y, center.z + sx.z - sy.z);
        verts[0].uv.set(0.f, 0.f); verts[0].color = color;
        verts[1].pos.set(center.x + sx.x + sy.x, center.y + sx.y + sy.y, center.z + sx.z + sy.z);
        verts[1].uv.set(0.f, 1.f); verts[1].color = color;
        verts[2].pos.set(center.x - sx.x - sy.x, center.y - sx.y - sy.y, center.z - sx.z - sy.z);
        verts[2].uv.set(1.f, 0.f); verts[2].color = color;
        verts[3].pos.set(center.x - sx.x + sy.x, center.y - sx.y + sy.y, center.z - sx.z + sy.z);
        verts[3].uv.set(1.f, 1.f); verts[3].color = color;

        bgfx_transient_vertex_buffer_t tvb;
        bgfx_transient_index_buffer_t tib;
        if (!bgfx_alloc_transient_buffers(&tvb, &s_layout, 4, &tib, 6, false))
            return;
        memcpy(tvb.data, verts, sizeof(verts));

        // FVF::QuadIB, the index buffer dxLensFlareRender.cpp:119 pairs with F_LIT and
        // the one RCache.Render(..., 0, 4, 0, 2) at :112 indexes.
        static const u16 indices[6] = { 0, 1, 2, 2, 1, 3 };
        memcpy(tib.data, indices, sizeof(indices));

        // Material state, r3/effects_sun.s:6-7 and r3/effects_flare.s:6-7:
        //   blend(true, blend.srcalpha, blend.one)  -> src_alpha / one, additive
        //   zb(true,false) [sun] / zb(false,false) [flare, gradient] -> no depth write
        // The intensity is NOT an extra factor here: the reference pre-multiplies it
        // into the vertex colour on the CPU (color.mul_rgba(cl) at
        // dxLensFlareRender.cpp:74 and :91), and stub_default.ps multiplies the texture
        // by that colour, so what reaches src_alpha is exactly LightColor.a * cl.
        const uint64_t st = BGFX_STATE_WRITE_RGB
            | BGFX_STATE_DEPTH_TEST_ALWAYS
            | BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_SRC_ALPHA, BGFX_STATE_BLEND_ONE);
        bgfx_set_transform(s_identity, 1);
        bgfx_set_state(st, 0);
        bgfx_set_transient_vertex_buffer(0, &tvb, 0, 4);
        bgfx_set_transient_index_buffer(&tib, 0, 6);
        bgfx_set_texture(0, s_sampler, tex, UINT32_MAX);
        bgfx_submit(view, s_program, 0, BGFX_DISCARD_ALL);
    }

    // ---- CRenderTarget::render_flare (r4_rendertarget_phase_lens_flares.cpp:43-155) ----
    //
    // The light flare is a different shader from the weather one above: s_flare.create
    // ("effects\\lensflare", "shaders\\lensflare") at r4_rendertarget.cpp:625 pairs
    // r3/effects_lensflare.vs + r3/effects_lensflare.ps, and effects_lensflare.s:8-10
    // gives it blend SRCALPHA/ONE, aref, zb(false,false), distort(false), fog(false).
    // Both stages are already in the tree as effects_lensflare_vs.sc /
    // effects_lensflare_ps.sc (whose headers name this very function).
#define BLEND_INC_SPEED 8.0f
#define BLEND_DEC_SPEED 4.0f

    bgfx_program_handle_t s_lightFlareProgram = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_lightFlareGlow = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_lightFlareFlare = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_lightFlareDirt = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_lightFlarePosition = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_lightFlareParams = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t s_lightFlareColor = BGFX_INVALID_HANDLE;
    bgfx_texture_handle_t s_lightFlareGlowTex = BGFX_INVALID_HANDLE;
    bgfx_texture_handle_t s_lightFlareFlareTex = BGFX_INVALID_HANDLE;
    bgfx_texture_handle_t s_lightFlareDirtTex = BGFX_INVALID_HANDLE;
    bgfx_vertex_layout_t s_lightFlareLayout = {};
    bool s_lightFlareLayoutReady = false;

    void EnsureLightFlareLayout()
    {
        if (s_lightFlareLayoutReady)
            return;
        // FVF::LIT, the format g_flare is created with (r4_rendertarget.cpp:902) and the
        // one dxLensFlareRender.cpp:119 pairs with F_LIT for the weather flares - the
        // same layout bgfxWallMarks.cpp:69 uses for a lit world-space quad.
        bgfx_vertex_layout_begin(&s_lightFlareLayout, bgfx_get_renderer_type());
        bgfx_vertex_layout_add(&s_lightFlareLayout, BGFX_ATTRIB_POSITION, 3, BGFX_ATTRIB_TYPE_FLOAT, false, false);
        bgfx_vertex_layout_add(&s_lightFlareLayout, BGFX_ATTRIB_COLOR0, 4, BGFX_ATTRIB_TYPE_UINT8, true, false);
        bgfx_vertex_layout_add(&s_lightFlareLayout, BGFX_ATTRIB_TEXCOORD0, 2, BGFX_ATTRIB_TYPE_FLOAT, false, false);
        bgfx_vertex_layout_end(&s_lightFlareLayout);
        s_lightFlareLayoutReady = true;
    }

    bool EnsureLightFlareProgram()
    {
        if (bgfxIsValid(s_lightFlareProgram))
            return true;
        EnsureLightFlareLayout();
        std::vector<u8> vsBlob, psBlob;
        if (!bgfxShaderCompileFile("effects_lensflare_vs.sc", 'v', vsBlob) ||
            !bgfxShaderCompileFile("effects_lensflare_ps.sc", 'f', psBlob))
        {
            LogError("[BGFX] Light flare shader build failed");
            return false;
        }
        if (vsBlob.empty() || psBlob.empty())
            return false;
        bgfx_shader_handle_t vsh = bgfx_create_shader(bgfx_copy(vsBlob.data(), (u32)vsBlob.size()));
        bgfx_shader_handle_t fsh = bgfx_create_shader(bgfx_copy(psBlob.data(), (u32)psBlob.size()));
        if (!bgfxIsValid(vsh) || !bgfxIsValid(fsh))
            return false;
        s_lightFlareProgram = bgfx_create_program(vsh, fsh, true);
        if (!bgfxIsValid(s_lightFlareProgram))
        {
            LogError("[BGFX] Light flare program creation failed");
            return false;
        }
        // r3/effects_lensflare.s:13-16 - the three sheet textures and the position
        // G-buffer the shader reads the depth from (CLIP_DISTANCE, effects_lensflare.ps:6).
        s_lightFlareGlow = bgfx_create_uniform("s_glow", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_lightFlareFlare = bgfx_create_uniform("s_flare", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_lightFlareDirt = bgfx_create_uniform("s_dirt_mask", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        s_lightFlarePosition = bgfx_create_uniform("s_position", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        // effects_lensflare.ps:22-23, bound at r4_rendertarget_phase_lens_flares.cpp:152-153.
        s_lightFlareParams = bgfx_create_uniform("flare_params", BGFX_UNIFORM_TYPE_VEC4, 1);
        s_lightFlareColor = bgfx_create_uniform("flare_color", BGFX_UNIFORM_TYPE_VEC4, 1);
        LogInfo("[BGFX] Light flare program created: %u", s_lightFlareProgram.idx);
        return true;
    }

    bool EnsureLightFlareTextures()
    {
        struct Entry
        {
            bgfx_texture_handle_t* tex;
            const char* name;
        };
        // r3/effects_lensflare.s:1-3 - t_glow/t_flare/t_dirt. The names go through the
        // same lowercasing the weather flares use, because bgfxLoadWorldTexture wants
        // the bare name without extension (see NormalizeFlareTextureName).
        Entry entries[3] =
        {
            { &s_lightFlareGlowTex, "shaders\\glow_white" },
            { &s_lightFlareFlareTex, "shaders\\lensflare" },
            { &s_lightFlareDirtTex, "shaders\\lensdirt" },
        };
        for (int i = 0; i < 3; i++)
        {
            if (bgfxIsValid(*entries[i].tex))
                continue;
            std::string key;
            NormalizeFlareTextureName(entries[i].name, key);
            unsigned int w = 0, h = 0;
            if (!bgfxLoadWorldTexture(key.c_str(), *entries[i].tex, w, h) || !bgfxIsValid(*entries[i].tex))
            {
                LogError("[BGFX] Light flare: failed to load '%s'", key.c_str());
                *entries[i].tex = BGFX_INVALID_HANDLE;
                return false;
            }
        }
        return true;
    }

    // RayPick_LF, r4_rendertarget_phase_lens_flares.cpp:10-21.
    bool RayPickLightFlare(const Fvector& s, const Fvector& d, float& range)
    {
        if (!g_pGameLevel)
            return false;
        collide::rq_result RQ;
        CObject* E = g_pGameLevel->CurrentViewEntity();
        const BOOL bRes = g_pGameLevel->ObjectSpace.RayPick(s, d, range, collide::rqtBoth, RQ, E);
        if (bRes)
            range = RQ.range;
        return bRes == TRUE;
    }
}

// CRenderTarget::render_flare, r4_rendertarget_phase_lens_flares.cpp:43-155, 1:1 for
// everything the function computes on the CPU: the billboard axes off the effective
// camera basis, the object-space visibility ray with the same 0.2f slack, the eased
// L->fBlend, the sun-gradient falloff (kx/ky, sun_blend 0.5, sun_max 2.5), the distance
// scaling of the quad and the smoothstep intensity that goes into flare_params.
void bgfxRenderLightFlare(light* L)
{
    if (!L)
        return;
    // :48-49 - MAIN_VIEWPORT only, and the phase target has to be up. The port has no
    // rt_flares of its own (see below), so the target check collapses into "the HDR
    // chain is up", which kResolveView is part of.
    if (RImplementation.currentViewPort != MAIN_VIEWPORT)
        return;
    // r4_rendertarget_accum_spot.cpp:257-259, the call gate:
    //   bool HudGlassEnabled = g_pGamePersistent->GetHudGlassEnabled();
    //   if (L->flags.bFlare && ((HudGlassEnabled && ps_r2_postscreen_flags.test(R_FLAG_HUD_MASK)
    //                           && ps_r2_flares == 2) || ps_r2_flares == 1))
    //       render_flare(L);
    if (!L->flags.bFlare)
        return;
    if (!g_pGamePersistent)
        return;
    const bool hudGlass = g_pGamePersistent->GetHudGlassEnabled();
    const bool gate = (hudGlass && ps_r2_postscreen_flags.test(R_FLAG_HUD_MASK) && ps_r2_flares == 2) ||
        ps_r2_flares == 1;
    if (!gate)
        return;
    if (!EnsureLightFlareProgram() || !EnsureLightFlareTextures())
        return;

    // :53-55 - the vector from the camera to the light and its length.
    Fvector vLightDir, vecX, vecY, vecSx, vecSy;
    vLightDir.sub(L->position, Device.vCameraPosition);
    const float fDistance = vLightDir.magnitude();

    // :59-69 - the effective camera basis: right / top / direction columns.
    Fmatrix matEffCamPos;
    matEffCamPos.identity();
    matEffCamPos.i.set(Device.vCameraRight);
    matEffCamPos.j.set(Device.vCameraTop);
    matEffCamPos.k.set(Device.vCameraDirection);
    Fvector vecDir = { 0.0f, 0.0f, 1.0f };
    matEffCamPos.transform_dir(vecDir);
    vecDir.normalize();

    // :72-78 - the screen X axis and the screen Y axis off it.
    vecX.set(1.0f, 0.0f, 0.0f);
    matEffCamPos.transform_dir(vecX);
    vecX.normalize();
    vecY.crossproduct(vecX, vecDir);

    // :80-92 - visibility: one ray from the camera to the light, and the light fades in
    // with BLEND_DEC_SPEED when nothing is in the way, out with BLEND_INC_SPEED when
    // something is. blend_lerp(cur, tgt, speed, dt) moves cur toward tgt at
    // speed*dt per second.
    vLightDir.normalize();
    float cur_dist = fDistance;
    RayPickLightFlare(Device.vCameraPosition, vLightDir, cur_dist);
    const float vis = ((fDistance - cur_dist) > 0.2f) ? 0.0f : 1.0f;
    {
        const float tgt = vis;
        const float speed = (tgt > L->fBlend) ? BLEND_INC_SPEED : BLEND_DEC_SPEED;
        L->fBlend += (tgt - L->fBlend) * (speed * Device.fTimeDelta);
    }
    clamp(L->fBlend, 0.0f, 1.0f);
    vLightDir.normalize();
    if (L->fBlend <= EPS_L)
        return;

    // :95-100 - behind the camera, nothing to draw.
    const Fvector vecLight = L->position;
    const float fDot = vLightDir.dotproduct(vecDir);
    if (fDot <= 0.01f)
        return;

    // :102-120 - the sun gradient: the quad fades out between 0.5 and 2.5 of the
    // half-screen coordinate, and grows with the distance to the light.
    Fvector scr_pos;
    Device.mFullTransform.transform(scr_pos, vecLight);
    float kx = 1, ky = 1;
    const float sun_blend = 0.5f;
    const float sun_max = 2.5f;
    scr_pos.y *= -1.0;
    if (_abs(scr_pos.x) > sun_blend)
        kx = ((sun_max - (float)_abs(scr_pos.x))) / (sun_max - sun_blend);
    if (_abs(scr_pos.y) > sun_blend)
        ky = ((sun_max - (float)_abs(scr_pos.y))) / (sun_max - sun_blend);
    float fGradientValue = 0;
    if (!((_abs(scr_pos.x) > sun_max) || (_abs(scr_pos.y) > sun_max)))
        fGradientValue = kx * ky * L->fBlend;
    vecSx.mul(vecX, fGradientValue * (1.f + 0.02f * fDistance) * 3.f);
    vecSy.mul(vecY, fGradientValue * (1.f + 0.02f * fDistance) * 3.f);

    // :121-123 - the vertex colour is the light colour premultiplied by the gradient and
    // by fBlend a second time, exactly as the reference writes it.
    Fcolor color = L->color;
    color.mul_rgba(fGradientValue * L->fBlend);
    const u32 c = color.get();

    FlareVertex verts[4];
    // :127-134 - the four corners, FVF::LIT's (position, color, tc). The reference
    // locks 4 vertices of g_flare.stride() and renders 2 triangles (:154); the index
    // pattern is FVF::QuadIB, the one dxLensFlareRender.cpp:204 uses for the same
    // geometry.
    verts[0].pos.set(vecLight.x + vecSx.x - vecSy.x, vecLight.y + vecSx.y - vecSy.y, vecLight.z + vecSx.z - vecSy.z);
    verts[0].uv.set(0.f, 0.f); verts[0].color = c;
    verts[1].pos.set(vecLight.x + vecSx.x + vecSy.x, vecLight.y + vecSx.y + vecSy.y, vecLight.z + vecSx.z + vecSy.z);
    verts[1].uv.set(0.f, 1.f); verts[1].color = c;
    verts[2].pos.set(vecLight.x - vecSx.x - vecSy.x, vecLight.y - vecSx.y - vecSy.y, vecLight.z - vecSx.z - vecSy.z);
    verts[2].uv.set(1.f, 0.f); verts[2].color = c;
    verts[3].pos.set(vecLight.x - vecSx.x + vecSy.x, vecLight.y - vecSx.y + vecSy.y, vecLight.z - vecSx.z + vecSy.z);
    verts[3].uv.set(1.f, 1.f); verts[3].color = c;

    bgfx_transient_vertex_buffer_t tvb;
    bgfx_transient_index_buffer_t tib;
    if (!bgfx_alloc_transient_buffers(&tvb, &s_lightFlareLayout, 4, &tib, 6, false))
        return;
    memcpy(tvb.data, verts, sizeof(verts));
    static const u16 indices[6] = { 0, 1, 2, 2, 1, 3 };
    memcpy(tib.data, indices, sizeof(indices));

    // :144-149 - the intensity that becomes flare_params.x: full strength between 5 and
    // 100 units, fading out as the light comes within 5 of the camera.
    float intensity = 0.0f;
    if (cur_dist > 5.0f)
        intensity = smoothstep(5.0f, 100.0f, cur_dist);
    else
        intensity = 1.0f - smoothstep(2.0f, 5.0f, cur_dist);

    // Target. The reference binds rt_flares here (r4_rendertarget.h, cleared once per
    // frame by phase_flares at r4_rendertarget_phase_combine.cpp:683) and combine_2
    // adds it: `img += flares.xyz * flares.a` (r3/combine_2_naa.ps:147-152, bound as
    // s_flares in blender_combine.cpp:74). This port has no s_flares input in
    // combine_2 - the shaders are read-only - so the billboard is drawn additively into
    // the lit HDR target instead, i.e. into the same accumulator the accum_spot volume
    // it shadows has just written, which then goes through the identical tonemap. The
    // blend is the effects_lensflare.s:8 SRCALPHA/ONE either way and zb(false,false)
    // (:10) is BGFX_STATE_DEPTH_TEST_ALWAYS with no depth write.
    const bgfx_view_id_t view = bgfxHDR::kAccumView;
    bgfx_set_view_transform(view, Device.mView.m, Device.mProject.m);
    const uint64_t st = BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A |
        BGFX_STATE_DEPTH_TEST_ALWAYS |
        BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_SRC_ALPHA, BGFX_STATE_BLEND_ONE);
    bgfx_set_transform(s_identity, 1);
    bgfx_set_state(st, 0);
    bgfx_set_transient_vertex_buffer(0, &tvb, 0, 4);
    bgfx_set_transient_index_buffer(&tib, 0, 6);
    bgfx_set_texture(0, s_lightFlareGlow, s_lightFlareGlowTex, 0);
    bgfx_set_texture(1, s_lightFlareFlare, s_lightFlareFlareTex, 0);
    bgfx_set_texture(2, s_lightFlareDirt, s_lightFlareDirtTex, 0);
    // The shader clips on the depth at tc2 (:49), so the position G-buffer has to be
    // bound - effects_lensflare.s:16 "$user$position".
    bgfx_set_texture(3, s_lightFlarePosition, bgfxHDR::GetPositionTexture(), 0);
    const float params[4] = { intensity, L->flags.bFlare ? 1.f : 0.f, 0.f, 0.f };
    bgfx_set_uniform(s_lightFlareParams, params, 1);
    const float flareColor[4] = { L->color.r, L->color.g, L->color.b, L->color.a };
    bgfx_set_uniform(s_lightFlareColor, flareColor, 1);
    bgfx_submit(view, s_lightFlareProgram, 0, BGFX_DISCARD_ALL);
}

// bgfxFlareRender
void bgfxFlareRender::Copy(IFlareRender &_in) {}
void bgfxFlareRender::CreateShader(LPCSTR sh_name, LPCSTR tex_name)
{
    // dxLensFlareRender.cpp:14-18 creates the per-element shader; here the program is
    // shared and only the texture is per element. sh_name is accepted and ignored: the
    // three config names all resolve to the one program (EnsureProgram).
    sh_name;
    hTexture = LoadFlareTexture(tex_name);
}
void bgfxFlareRender::DestroyShader()
{
    // The cache owns the texture (bgfxLoadWorldTexture may hand back a shared handle),
    // so only the reference is dropped here; the cache is flushed on device destroy.
    hTexture = BGFX_INVALID_HANDLE;
}

// bgfxLensFlareRender
void bgfxLensFlareRender::Copy(ILensFlareRender &_in) {}

void bgfxLensFlareRender::Render(CLensFlare &owner, BOOL bSun, BOOL bFlares, BOOL bGradient)
{
    // dxLensFlareRender.cpp:41 locks MAX_Flares*4 vertices up front and bails out of
    // nothing, so there is no early-out to copy; the only guard the reference has is
    // inside the blocks below.
    if (!EnsureProgram())
        return;
    if (!owner.m_Current)
        return;

    // Target. R4 draws the flare additively into the composed HDR colour: RenderSky
    // runs with rt_Generic_0 / rt_Generic_1 bound
    // (r4_rendertarget_phase_combine.cpp:143-145, :166, :170) and RenderFlares with
    // rt_Color bound (:398), both of them fed by rt_Accumulator
    // (r4_rendertarget_accum_direct.cpp:685) and both still BEFORE bloom
    // (:448-452) and before combine_2's tonemap. In this port the resolve writes the
    // lit image in place, and kResolveView is the framebuffer that holds exactly that
    // HDR, pre-tonemap image (port/bgfxHDR.cpp:3981 BindLightingView(kResolveView,
    // s_hdrLitFb)), with bloom (kBloomBuildView) and the combine after it in the order
    // (bgfxRenderDeviceRender.cpp:744-750). So the flare lands in the HDR chain and is
    // tonemapped with everything else, as in R4.
    const bgfx_view_id_t view = bgfxHDR::kResolveView;

    // The quads are world-space (dxLensFlareRender.cpp:104 RCache.set_xform_world
    // (Fidentity)), so m_WVP there is m_vp. bgfx_set_view_transform is what no other
    // pass gives this view, and stub_default_vs.sc multiplies u_modelViewProj.
    bgfx_set_view_transform(view, Device.mView.m, Device.mProject.m);

    Fcolor       dwLight;
    Fcolor       color;
    Fvector      vec, vecSx, vecSy;
    Fvector      vecDx, vecDy;

    dwLight.set(owner.LightColor);

    const float fDistance = FAR_DIST * 0.75f;	// :43

    if (bSun)
    {
        if (owner.m_Current->m_Flags.is(CLensFlareDescriptor::flSource))
        {
            vecSx.mul(owner.vecX, owner.m_Current->m_Source.fRadius * fDistance);	// :47
            vecSy.mul(owner.vecY, owner.m_Current->m_Source.fRadius * fDistance);	// :48
            if (owner.m_Current->m_Source.ignore_color) color.set(1.f, 1.f, 1.f, 1.f);	// :49
            else                                      color.set(dwLight);				// :50
            color.a *= owner.m_StateBlend;											// :51
            SubmitQuad(owner.vecLight, vecSx, vecSy, color.get(),
                ((bgfxFlareRender*)&*owner.m_Current->m_Source.m_pRender)->hTexture, view);	// :57
        }
    }

    if (owner.fBlend >= EPS_L)
    {
        if (bFlares)
        {
            vecDx.normalize(owner.vecAxis);											// :63
            vecDy.crossproduct(vecDx, owner.vecDir);								// :64
            if (owner.m_Current->m_Flags.is(CLensFlareDescriptor::flFlare))
            {
                for (CLensFlareDescriptor::FlareIt it = owner.m_Current->m_Flares.begin();
                    it != owner.m_Current->m_Flares.end(); ++it)
                {
                    CLensFlareDescriptor::SFlare& F = *it;
                    vec.mul(owner.vecAxis, F.fPosition);							// :68
                    vec.add(owner.vecCenter);											// :69
                    vecSx.mul(vecDx, F.fRadius * fDistance);							// :70
                    vecSy.mul(vecDy, F.fRadius * fDistance);							// :71
                    const float cl = F.fOpacity * owner.fBlend * owner.m_StateBlend;	// :72
                    color.set(dwLight);												// :73
                    color.mul_rgba(cl);												// :74
                    SubmitQuad(vec, vecSx, vecSy, color.get(),
                        ((bgfxFlareRender*)&*it->m_pRender)->hTexture, view);		// :80
                }
            }
        }

        // gradient
        if (bGradient && (owner.fGradientValue >= EPS_L))
        {
            if (owner.m_Current->m_Flags.is(CLensFlareDescriptor::flGradient))
            {
                const float r = owner.m_Current->m_Gradient.fRadius * owner.fGradientValue * fDistance;
                vecSx.mul(owner.vecX, r);											// :87
                vecSy.mul(owner.vecY, r);											// :88
                color.set(dwLight);													// :90
                color.mul_rgba(owner.fGradientValue * owner.m_StateBlend);			// :91
                SubmitQuad(owner.vecLight, vecSx, vecSy, color.get(),
                    ((bgfxFlareRender*)&*owner.m_Current->m_Gradient.m_pRender)->hTexture, view);	// :98
            }
        }
    }
}

void bgfxLensFlareRender::OnDeviceCreate()
{
    // dxLensFlareRender.cpp:117-120 creates hGeom, the FVF::F_LIT geometry the four
    // corners are written into. This port has no persistent vertex buffer: every quad
    // goes into a bgfx transient buffer built in SubmitQuad, so there is nothing to
    // keep alive across frames.
    EnsureProgram();
}

void bgfxLensFlareRender::OnDeviceDestroy()
{
    // dxLensFlareRender.cpp:122-124 destroys hGeom; the matching teardown here is the
    // program and the texture cache.
    if (bgfxIsValid(s_sampler))
    {
        bgfx_destroy_uniform(s_sampler);
        s_sampler = BGFX_INVALID_HANDLE;
    }
    if (bgfxIsValid(s_program))
    {
        bgfx_destroy_program(s_program);
        s_program = BGFX_INVALID_HANDLE;
    }
    for (std::map<std::string, bgfx_texture_handle_t>::iterator it = s_textures.begin();
        it != s_textures.end(); ++it)
        if (bgfxIsValid(it->second))
            bgfx_destroy_texture(it->second);
    s_textures.clear();
    s_layoutReady = false;

    // The light flare pair (CRenderTarget::render_flare).
    if (bgfxIsValid(s_lightFlareProgram))
        bgfx_destroy_program(s_lightFlareProgram);
    s_lightFlareProgram = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t* flareUniforms[6] = { &s_lightFlareGlow, &s_lightFlareFlare,
        &s_lightFlareDirt, &s_lightFlarePosition, &s_lightFlareParams, &s_lightFlareColor };
    for (int i = 0; i < 6; i++)
    {
        if (bgfxIsValid(*flareUniforms[i]))
            bgfx_destroy_uniform(*flareUniforms[i]);
        *flareUniforms[i] = BGFX_INVALID_HANDLE;
    }
    bgfx_texture_handle_t* flareTextures[3] = { &s_lightFlareGlowTex, &s_lightFlareFlareTex,
        &s_lightFlareDirtTex };
    for (int i = 0; i < 3; i++)
    {
        if (bgfxIsValid(*flareTextures[i]))
            bgfx_destroy_texture(*flareTextures[i]);
        *flareTextures[i] = BGFX_INVALID_HANDLE;
    }
    s_lightFlareLayoutReady = false;
}
