#pragma once
#include "..\..\Include\xrRender\LensFlareRender.h"
#include "bgfx_capi.h"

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