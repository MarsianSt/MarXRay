#ifndef	xrD3DDefs_included
#define	xrD3DDefs_included
#pragma once

// BGFX port: replace the original xrD3DDefs.h (which picked D3D9/DX11 types)
// with lightweight CPU-side buffer holder classes + D3D-compatible constants.

#include "bgfxVisualTypes.h"

// The aliases below match names that real d3d11.h also uses. If that header
// was already pulled in (e.g. by non-port TUs), keep its definitions instead.
#ifndef __d3d11_h__

// ---- ID3D vertex/pixel shader stubs (needed by sh_atomic) ----
typedef ID3DVertexShader	IDirect3DVertexShader9;
typedef ID3DPixelShader		IDirect3DPixelShader9;
typedef ID3DBlob			ID3DBlob;

// ---- texture object aliases ----
typedef IDirect3DTexture9			ID3DTexture2D;
typedef IDirect3DVolumeTexture9		ID3DTexture3D;
typedef IDirect3DBaseTexture9		ID3DBaseTexture;

// ---- other convenience typedefs ----
typedef ID3DVertexBuffer	ID3DVertexBuffer;
typedef ID3DIndexBuffer		ID3DIndexBuffer;

// ---- comparison functions (_D3DCMPFUNC, d3d.h, values load-bearing) ----
// CBackend::set_Stencil takes one of these as its second argument, exactly as
// r4.h does - the ported call sites (light_vis.cpp:82 D3DCMP_LESSEQUAL,
// r4_rendertarget_phase_scene.cpp:105 D3DCMP_ALWAYS,
// r4_rendertarget_accum_direct.cpp:608 D3DCMP_LESSEQUAL / :615 D3DCMP_EQUAL)
// pass the enum, not a bool.
enum _D3DCMPFUNC : unsigned int
{
	D3DCMP_NEVER			= 1,
	D3DCMP_LESS				= 2,
	D3DCMP_EQUAL			= 3,
	D3DCMP_LESSEQUAL		= 4,
	D3DCMP_GREATER			= 5,
	D3DCMP_NOTEQUAL		= 6,
	D3DCMP_GEQUAL			= 7,
	D3DCMP_ALWAYS			= 8,
	D3DCMP_FORCE_DWORD		= 0x7fffffff
};

// ---- stencil operations (_D3DSTENCILOP, d3d.h, values load-bearing) ----
// The three trailing set_Stencil arguments are the fail-stencil, fail-depth and
// pass-depth op, in that order (D3DStencilOp extends D3DRenderOp).
enum _D3DSTENCILOP : unsigned int
{
	D3DSTENCILOP_KEEP		= 1,
	D3DSTENCILOP_ZERO		= 2,
	D3DSTENCILOP_REPLACE	= 3,
	D3DSTENCILOP_INCRSAT	= 4,
	D3DSTENCILOP_DECRSAT	= 5,
	D3DSTENCILOP_INVERT		= 6,
	D3DSTENCILOP_INCR		= 7,
	D3DSTENCILOP_DECR		= 8,
	D3DSTENCILOP_FORCE_DWORD= 0x7fffffff
};

// ---- fixed-function light types (d3d9types.h _D3DLIGHTTYPE, values 1:1) ----
// Read by Light_DB.cpp out of "$level$/build.lights", so the values are
// load-bearing against the baked level format, not just names.
enum _D3DLIGHTTYPE : unsigned int
{
	D3DLIGHT_POINT			= 1,
	D3DLIGHT_SPOT			= 2,
	D3DLIGHT_DIRECTIONAL	= 3,
	D3DLIGHT_FORCE_DWORD	= 0x7fffffff
};

#endif // !__d3d11_h__

#endif	//	xrD3DDefs_included