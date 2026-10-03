#pragma once
#include "..\..\Include\xrRender\ThunderboltRender.h"
#include "..\..\Include\xrRender\ThunderboltDescRender.h"
#include "bgfx_capi.h"

class bgfxThunderboltRender : public IThunderboltRender
{
public:
    virtual void Copy(IThunderboltRender &_in) override;
    virtual void Render(CEffect_Thunderbolt &owner) override;
};

// Port of Layers/xrRender/dxThunderboltDescRender.{h,cpp}. The reference keeps an
// IRender_DetailModel* l_model, built by CDetail::Load (DetailModel.cpp:74-115) out of
// the "$game_meshes$"-relative .dm the `lightning_model` config entry names, and
// destroyed by model_Delete. This solution has no IRender_DetailModel - xrRenderBGFX
// never instantiates one - so the same chunk stream is read straight into this
// translation unit. The layout is CDetail::Load's, unchanged:
//   stringZ fnS, stringZ fnT, u32 flags, f32 fMinScale, f32 fMaxScale,
//   u32 number_vertices, u32 number_indices,
//   number_vertices * {Fvector P; float u, v}, number_indices * u16.
// (The reference's Optimize()/xrStripify pass at DetailModel.cpp:120-143 only permutes
// indices and vertices to improve the post-transform vertex cache, which cannot change
// the rasterised result, so it is not reproduced.)
class bgfxThunderboltDescRender : public IThunderboltDescRender
{
public:
    virtual void Copy(IThunderboltDescRender &_in) override;
    virtual void CreateModel(LPCSTR m_name) override;
    virtual void DestroyModel() override;

    struct Vertex
    {
        Fvector  P;
        float    u, v;
    };

    Vertex*             vertices   = nullptr;
    u16*                indices    = nullptr;
    u32                 number_vertices = 0;
    u32                 number_indices  = 0;
    bgfx_texture_handle_t texture  = BGFX_INVALID_HANDLE;
};