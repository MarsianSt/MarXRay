#include "stdafx.h"
#include "bgfxThunderboltRender.h"

#include "bgfxShaderCompiler.h"
#include "bgfxUIShader.h"
#include "bgfxLensFlareRender.h"
#include "port/bgfxHDR.h"

// Port of Layers/xrRender/dxThunderboltRender.cpp:26-111 plus the model loader of
// dxThunderboltDescRender.cpp:9-20.
//
// Call chain (unchanged, already wired): CEnvironment::RenderLast
// (Environment_render.cpp, eff_Thunderbolt->Render) <- bgfxRenderEnvironmentFx()
// (port/bgfxRenderCompat.cpp:2795). In R4 that call sits in phase_combine between
// combine_1 and render_forward with rt_Generic_0 + HW.pBaseZB bound
// (r4_rendertarget_phase_combine.cpp:355-366), which is exactly the target pair
// bgfxHDR::kRainView + GetForwardFrameBuffer() is: the same slot the rain streaks
// already use, the same reason.
//
// Both geometries need no new shader:
//   - the bolt model: .dm carries shader "effects\lightning" (verified by dumping
//     game_unpacked\meshes\dm\dm_lightning-01.dm), and
//     game_unpacked\shaders\r3\effects_lightning.s:2-9 resolves it to
//     stub_default.vs + stub_default.ps - the pair already compiled for the rain
//     streaks (stub_default_vs.sc / stub_default_ps.sc).
//   - the gradients: dxThunderboltRender.cpp:83/:97 take the shader off the flare
//     element (m_GradientTop/Center->m_pFlare); effects_flare.s / effects_sun.s both
//     begin with the same stub_default/stub_default pair, which is the same program.
#include "../../xrEngine/thunderbolt.h"
// device.h pulls pure.h, which is what defines pureAppStart / pureFrame / pureRender -
// IGame_Persistent.h and IGame_Level.h derive from those, so it has to come first. Same
// include-order constraint port/stdafx.h:58-61 and bgfxLensFlareRender.cpp:9-11 document.
#include "../../xrEngine/device.h"
#include "../../xrEngine/Environment.h"
#include "../../xrEngine/IGame_Persistent.h"
#include "../../xrEngine/IGame_Level.h"
// FS / IReader for the "$game_meshes$" .dm open of CreateModel, the same pair
// bgfxDetails.h drags in through gamemtllib.h - there is no xr_levels.h in this tree.
#include "../../xrEngine/gamemtllib.h"

#include <cctype>
#include <string>
#include <vector>

namespace
{
    // FVF::TL2uv-free lit-texture vertex. hGeom_model is created with
    // D3DFVF_XYZ|D3DFVF_DIFFUSE|D3DFVF_TEX1 (dxThunderboltRender.cpp:11), i.e. the
    // same position/colour/uv triple as FVF::LIT, which is what hGeom_gradient uses
    // (:12) and what bgfxLensFlareRender.cpp:43-47 already declares.
    struct BoltVertex
    {
        Fvector      pos;
        u32          color;
        Fvector2     uv;
    };

    bgfx_program_handle_t   s_program     = BGFX_INVALID_HANDLE;
    bgfx_uniform_handle_t   s_sampler     = BGFX_INVALID_HANDLE;
    bgfx_vertex_layout_t    s_layout      = {};
    bool                    s_layoutReady = false;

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

    // stub_default vs + ps, i.e. the exact pair effects_lightning.s:2 and
    // effects_sun.s:2 / effects_flare.s:2 name, and the pair the port already ships
    // for the rain streaks (bgfxRainRender.cpp:117-118).
    bool EnsureProgram()
    {
        if (bgfxIsValid(s_program))
            return true;

        EnsureLayout();

        std::vector<u8> vsBlob, psBlob;
        if (!bgfxShaderCompileFile("stub_default_vs.sc", 'v', vsBlob) ||
            !bgfxShaderCompileFile("stub_default_ps.sc", 'f', psBlob))
        {
            LogError("[BGFX] Thunderbolt program build failed");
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
            LogError("[BGFX] Thunderbolt program creation failed");
            return false;
        }

        s_sampler = bgfx_create_uniform("s_base", BGFX_UNIFORM_TYPE_SAMPLER, 1);
        LogInfo("[BGFX] Thunderbolt program created: %u", s_program.idx);
        return true;
    }

    // dxLensFlareRender.cpp:87-104 normalisation, for the same reason: the config /
    // .dm name carries the extension and the reference hands it to the texture
    // manager lowercased and without one.
    void NormalizeTextureName(LPCSTR in, std::string& out)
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

    // dxThunderboltRender.cpp:104 + :96/:110 - both draws are RCache.Render of a
    // triangle list into the currently bound target with Fidentity world xform, so
    // m_WVP is m_vp and one transient buffer per draw is the whole geometry.
    void PrepareView()
    {
        const bgfx_view_id_t view = bgfxHDR::kRainView;
        bgfx_set_view_rect(view, 0, 0, (u16)Device.dwWidth, (u16)Device.dwHeight);
        bgfx_set_view_clear(view, BGFX_CLEAR_NONE, 0, 1.0f, 0);
        bgfx_set_view_mode(view, BGFX_VIEW_MODE_SEQUENTIAL);
        bgfx_set_view_transform(view, Device.mView.m, Device.mProject.m);
        const bgfx_frame_buffer_handle_t fb = bgfxHDR::GetForwardFrameBuffer();
        if (bgfxIsValid(fb))
            bgfx_set_view_frame_buffer(view, fb);
        bgfx_touch(view);
    }

    }

// bgfxThunderboltDescRender
void bgfxThunderboltDescRender::Copy(IThunderboltDescRender &_in) {}
void bgfxThunderboltDescRender::DestroyModel()
{
    // dxThunderboltDescRender.cpp:18-19 -> CRender::model_Delete ->
    // CDetail::Unload (DetailModel.cpp:9-14), which frees vertices, indices and drops
    // the shader; the texture here is owned by the world-texture cache, so only the
    // reference is dropped.
    xr_free(vertices);   vertices = nullptr;
    xr_free(indices);    indices = nullptr;
    number_vertices = 0;
    number_indices = 0;
    texture = BGFX_INVALID_HANDLE;
}

void bgfxThunderboltDescRender::CreateModel(LPCSTR m_name)
{
    // CDetail::Load, DetailModel.cpp:77-94. fnS (the shader name) is read and dropped:
    // effects_lightning.s, effects_sun.s and effects_flare.s all resolve to the one
    // stub_default pair this port compiles (EnsureProgram), so there is nothing to bind
    // per element - the same collapse bgfxLensFlareRender.cpp:130-146 documents.
    //
    // dxThunderboltDescRender.cpp:11-14 opens $game_meshes$, hands the reader to
    // CDetail::Load and closes it; the reads below are that Load inlined, one open.
    IReader* F = FS.r_open("$game_meshes$", m_name);
    R_ASSERT2(F, "Empty 'lightning_model'.");
    if (!F)
        return;

    string256 fnT, fnS;
    F->r_stringZ(fnS, sizeof(fnS));      // :78
    F->r_stringZ(fnT, sizeof(fnT));      // :79

    const u32 flags = F->r_u32();        // :83  m_Flags - no reader in R4
    (void)flags;
    F->r_float();                         // :84  m_fMinScale
    F->r_float();                         // :85  m_fMaxScale
    number_vertices = F->r_u32();         // :86
    number_indices  = F->r_u32();         // :87
    R_ASSERT(0 == (number_indices % 3));  // :88

    if (number_vertices && number_indices)
    {
        vertices = xr_alloc<Vertex>(number_vertices);
        F->r(vertices, number_vertices * sizeof(Vertex));   // :91-92
        indices = xr_alloc<u16>(number_indices);
        F->r(indices, number_indices * sizeof(u16));       // :95-96
    }
    FS.r_close(F);                         // :14

    std::string texName;
    NormalizeTextureName(fnT, texName);
    unsigned int w = 0, h = 0;
    if (!texName.empty() && bgfxLoadWorldTexture(texName.c_str(), texture, w, h) && bgfxIsValid(texture))
        LogInfo("[BGFX] Thunderbolt model '%s': %u verts, %u indices, tex '%s' %ux%u",
            m_name, number_vertices, number_indices, texName.c_str(), w, h);
    else
    {
        LogError("[BGFX] Thunderbolt model '%s': texture '%s' load failed", m_name, texName.c_str());
        texture = BGFX_INVALID_HANDLE;
    }
}

// bgfxThunderboltRender
void bgfxThunderboltRender::Copy(IThunderboltRender &_in) {}

void bgfxThunderboltRender::Render(CEffect_Thunderbolt &owner)
{
    // VERIFY(owner.current), dxThunderboltRender.cpp:28. CEffect_Thunderbolt::Render
    // only reaches the renderer inside stWorking with `current` set, but the port
    // keeps the reference's guard as a real one because here it is the only thing
    // standing between a null descriptor and a dereference.
    if (!owner.current)
        return;
    if (!owner.current->m_GradientTop || !owner.current->m_GradientCenter)
        return;
    if (!EnsureProgram())
        return;

    PrepareView();

    bgfxThunderboltDescRender* pThRen = (bgfxThunderboltDescRender*)&*owner.current->m_pRender;
    if (!pThRen || !pThRen->vertices || !pThRen->number_vertices || !pThRen->number_indices)
        return;

    // dxThunderboltRender.cpp:31-32. The bolt is drawn at two V offsets: one frame at
    // the smoothed phase, and a hard second frame when the bolt re-strikes.
    float dv = owner.lightning_phase * 0.5f;
    if (owner.lightning_phase > 0.5f)
        dv = Random.randI(2) * 0.5f;

    // ---- lightning model, dxThunderboltRender.cpp:39-52 ----------------------
    // CDetail::transfer(..., du, dv) (DetailModel.cpp:45-72) applies the world xform
    // on the CPU and offsets the V coordinate by dv; C is 0xffffffff, and the indices
    // are copied verbatim because iOffset is 0 (the transfer's 32-bit index fixup adds
    // iOffset to both halves and is a no-op at 0).
    {
        const u32 nV = pThRen->number_vertices;
        const u32 nI = pThRen->number_indices;

        BoltVertex* pv = (BoltVertex*)xr_alloc<BoltVertex>(nV);
        for (u32 i = 0; i < nV; i++)
        {
            owner.current_xform.transform_tiny(pv[i].pos, pThRen->vertices[i].P);
            pv[i].color = 0xffffffff;
            pv[i].uv.set(pThRen->vertices[i].u, pThRen->vertices[i].v + dv);
        }

        // r3/effects_lightning.s:3-7 - zb(true,false) + blend(srcalpha, one) +
        // aref(true,2). aref(true,2) has no effect here: stub_default.ps carries both
        // clip() calls commented out (game_unpacked\shaders\r3\stub_default.ps:5-11), so
        // the reference discards nothing for this shader either - the same reading
        // bgfxRainRender.cpp:205-210 applies to the streaks' aref(true,0).
        const u64 st = BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A
            | BGFX_STATE_DEPTH_TEST_LEQUAL
            | BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_SRC_ALPHA, BGFX_STATE_BLEND_ONE);

        u32 done = 0;
        while (done < nV)
        {
            u32 batch = nV - done;
            if (batch > 8192)
                batch = 8192;

            bgfx_transient_vertex_buffer_t tvb;
            bgfx_transient_index_buffer_t tib;
            if (!bgfx_alloc_transient_buffers(&tvb, &s_layout, batch, &tib, (batch / 3) * 3, false))
                break;

            memcpy(tvb.data, pv + done, (size_t)batch * sizeof(BoltVertex));
            u16* idx = (u16*)tib.data;
            for (u32 q = 0; q + 2 < batch; q += 3)
            {
                idx[q + 0] = (u16)q;
                idx[q + 1] = (u16)(q + 1);
                idx[q + 2] = (u16)(q + 2);
            }

            bgfx_set_transform(s_identity, 1);
            bgfx_set_state(st, 0);
            bgfx_set_transient_vertex_buffer(0, &tvb, 0, batch);
            bgfx_set_transient_index_buffer(&tib, 0, (batch / 3) * 3);
            bgfx_set_texture(0, s_sampler, pThRen->texture, 0);
            bgfx_submit(bgfxHDR::kRainView, s_program, 0, BGFX_DISCARD_ALL);

            done += batch;
        }
        xr_free(pv);
    }

    // ---- gradient, dxThunderboltRender.cpp:54-110 ---------------------------
    // One 8-vertex transient holding BOTH quads (top around current_xform.c, centre
    // around lightning_center), drawn as RCache.Render(...,VS_Offset,0,4,0,2) and
    // (...,VS_Offset+4,0,4,0,2) over RCache.QuadIB in the reference - top first, each
    // with its OWN gradient's texture, which is why this is two submits over one buffer.
    {
        bgfx_transient_vertex_buffer_t tvb;
        bgfx_transient_index_buffer_t tib;
        if (!bgfx_alloc_transient_buffers(&tvb, &s_layout, 8, &tib, 12, false))
            return;

        BoltVertex* pv = (BoltVertex*)tvb.data;
        Fvector vecSx, vecSy;

        u32 c_top = 0, c_center = 0;
        {
            const u32 v_top    = (u32)iFloor(owner.current->m_GradientTop->fOpacity * owner.lightning_phase * 255.f);
            const u32 v_center = (u32)iFloor(owner.current->m_GradientCenter->fOpacity * owner.lightning_phase * 255.f);
            c_top    = color_rgba(v_top, v_top, v_top, v_top);        // :60-61
            c_center = color_rgba(v_center, v_center, v_center, v_center); // :71-72
        }

        const Fvector* centers[2] = { &owner.current_xform.c, &owner.lightning_center };
        SThunderboltDesc::SFlare* grads[2] = { owner.current->m_GradientTop, owner.current->m_GradientCenter };
        u32 colors[2] = { c_top, c_center };

        for (int q = 0; q < 2; q++)
        {
            vecSx.mul(Device.vCameraRight, grads[q]->fRadius.x * owner.lightning_size);   // :62 / :73
            vecSy.mul(Device.vCameraTop, -grads[q]->fRadius.y * owner.lightning_size);    // :63 / :74
            const Fvector& ctr = *centers[q];
            BoltVertex* b = pv + q * 4;
            b[0].pos.set(ctr.x + vecSx.x - vecSy.x, ctr.y + vecSx.y - vecSy.y, ctr.z + vecSx.z - vecSy.z); // :64 / :75
            b[1].pos.set(ctr.x + vecSx.x + vecSy.x, ctr.y + vecSx.y + vecSy.y, ctr.z + vecSx.z + vecSy.z);
            b[2].pos.set(ctr.x - vecSx.x - vecSy.x, ctr.y - vecSx.y - vecSy.y, ctr.z - vecSx.z - vecSy.z);
            b[3].pos.set(ctr.x - vecSx.x + vecSy.x, ctr.y - vecSx.y + vecSy.y, ctr.z - vecSx.z + vecSy.z);
            // uv (0,0) (0,1) (1,0) (1,1), dxThunderboltRender.cpp:64-67 / :75-78
            static const float UV[4][2] = { { 0.f, 0.f }, { 0.f, 1.f }, { 1.f, 0.f }, { 1.f, 1.f } };
            for (int i = 0; i < 4; i++)
            {
                b[i].color = colors[q];
                b[i].uv.set(UV[i][0], UV[i][1]);
            }
        }

        // FVF::QuadIB, the index buffer hGeom_gradient is created with
        // (dxThunderboltRender.cpp:12) and the one both RCache.Render(...,0,4,0,2)
        // calls index: 0,1,2 / 2,1,3, applied to the second quad as 4,5,6 / 6,5,7.
        static const u16 indices[12] = { 0, 1, 2, 2, 1, 3, 4, 5, 6, 6, 5, 7 };
        memcpy(tib.data, indices, sizeof(indices));

        // r3/effects_flare.s:5-6 - blend(srcalpha, one), zb(false,false). The USE_DX11
        // blocks of dxThunderboltRender.cpp:85-95/:99-103/:105-109 override the shader's
        // own zb with RCache.set_Z(TRUE) + set_ZFunc(LESSEQUAL), because the bolt gradient
        // runs on the sun shader; that is depth test on, LEQUAL, z-write still off - the
        // state below. (Without USE_DX11 the reference would keep zb(false,false); this
        // port targets the DX11 configuration, which is the one its .sc stages mirror.)
        const u64 st = BGFX_STATE_WRITE_RGB | BGFX_STATE_WRITE_A
            | BGFX_STATE_DEPTH_TEST_LEQUAL
            | BGFX_STATE_BLEND_FUNC(BGFX_STATE_BLEND_SRC_ALPHA, BGFX_STATE_BLEND_ONE);

        bgfx_set_transform(s_identity, 1);
        bgfx_set_state(st, 0);
        bgfx_set_transient_vertex_buffer(0, &tvb, 0, 8);
        bgfx_set_transient_index_buffer(&tib, 0, 12);

        bgfx_set_texture(0, s_sampler, ((bgfxFlareRender*)&*owner.current->m_GradientTop->m_pFlare)->hTexture, 0);    // :83
        bgfx_submit(bgfxHDR::kRainView, s_program, 0, BGFX_DISCARD_NONE);
        bgfx_set_texture(0, s_sampler, ((bgfxFlareRender*)&*owner.current->m_GradientCenter->m_pFlare)->hTexture, 0); // :97
        bgfx_submit(bgfxHDR::kRainView, s_program, 0, BGFX_DISCARD_ALL);
    }
}