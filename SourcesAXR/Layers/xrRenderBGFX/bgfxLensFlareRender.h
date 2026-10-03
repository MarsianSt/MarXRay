#pragma once
#include "..\..\Include\xrRender\LensFlareRender.h"
#include "bgfx_capi.h"

// port/light.h declares it as a class; the header below only needs the type to
// declare the parameter, and pulling the whole light definition in here would drag
// IRender_Light / xrRender_console.h into every includer of this header.
class light;

// Port of Layers/xrRender/dxLensFlareRender.h. IFlareRender is instantiated once per
// CLensFlareDescriptor element (CLensFlareDescriptor::OnDeviceCreate,
// xr_efflensflare.cpp:140-143 walks m_Source / m_Gradient / m_Flares and calls
// CreateShader on each), so hTexture is per element - the same role dxFlareRender's
// ref_shader hShader plays, minus the shader: all three names the weather config can
// carry resolve to ONE program (see bgfxLensFlareRender.cpp), which is kept in the
// translation unit instead of per element.
class bgfxFlareRender : public IFlareRender
{
public:
    virtual void Copy(IFlareRender &_in) override;
    virtual void CreateShader(LPCSTR sh_name, LPCSTR tex_name) override;
    virtual void DestroyShader() override;

    bgfx_texture_handle_t	hTexture = BGFX_INVALID_HANDLE;
};

class bgfxLensFlareRender : public ILensFlareRender
{
public:
    virtual void Copy(ILensFlareRender &_in) override;
    virtual void Render(CLensFlare &owner, BOOL bSun, BOOL bFlares, BOOL bGradient) override;
    virtual void OnDeviceCreate() override;
    virtual void OnDeviceDestroy() override;
};

// CRenderTarget::render_flare (archive_sourse/Layers/xrRenderPC_R4/
// r4_rendertarget_phase_lens_flares.cpp:43-155): the billboard a spot light throws
// towards the camera, with the object-space ray visibility and the eased fBlend the
// reference computes on the CPU. Reached from CRenderTarget::accum_spot
// (r4_rendertarget_accum_spot.cpp:257-259) under
//   L->flags.bFlare && ((HudGlassEnabled && R_FLAG_HUD_MASK && ps_r2_flares == 2)
//                       || ps_r2_flares == 1)
// which is what port/bgfxHDR.cpp's spot walk calls this from.
void bgfxRenderLightFlare(light* L);
