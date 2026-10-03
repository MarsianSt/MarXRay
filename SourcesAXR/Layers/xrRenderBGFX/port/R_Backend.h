#ifndef r_backendH
#define r_backendH
#pragma once

// ============================================================================
// BGFX port: minimal CBackend stub.
// The original R_Backend.h wired the render backend to actual D3D state
// (shaders, buffers, render targets). BGFX does its own state management, so
// every backend method is a NO-OP here - ported visual classes keep all of
// their RCache.* calls, but they simply do nothing.
//
// RImplementation (CRender) is provided by bgfxRenderCompat.h
// ============================================================================

#include "Shader.h"
#include "r_constants.h"
#include "xrD3DDefs.h"
#include "../bgfx_capi.h"
#include "../../../xrEngine/fmesh.h"

#include "bgfxRenderCompat.h"

// ----------------------------------------------------------------------------
// Detailed statistic (rendering is stubbed, counters are inert)
// ----------------------------------------------------------------------------
struct R_statistics_element
{
	u32		verts, dips;
	ICF void	add(u32 _verts)		{ verts += _verts; dips++; }
};
struct R_statistics
{
	R_statistics_element	s_static;
	R_statistics_element	s_flora;
	R_statistics_element	s_flora_lods;
	R_statistics_element	s_details;
	R_statistics_element	s_ui;
	R_statistics_element	s_dynamic;
	R_statistics_element	s_dynamic_sw;
	R_statistics_element	s_dynamic_inst;
	R_statistics_element	s_dynamic_1B;
	R_statistics_element	s_dynamic_2B;
	R_statistics_element	s_dynamic_3B;
	R_statistics_element	s_dynamic_4B;
};

// ----------------------------------------------------------------------------
// CPU-side dynamic geometry streams (no GPU backing in the BGFX port)
// ----------------------------------------------------------------------------
class _VertexStream
{
public:
	ID3DVertexBuffer*		Buffer	()					{ return 0; }
	void*					Lock	(u32 cnt, u32 str, u32& offset)	{ static u8 fake[4096]; offset = 0; return fake; }
	void					Unlock	(u32 cnt, u32 str)					{}
	void					_clear	()									{}
	void					Destroy	()									{}
};
class _IndexStream
{
public:
	ID3DIndexBuffer*		Buffer	()					{ return 0; }
	void*					Lock	(u32 cnt, D3DFORMAT fmt, u32& offset) { static u8 fake[4096]; offset = 0; return fake; }
	void					Unlock	(u32 cnt, D3DFORMAT fmt)				{}
	void					_clear	()									{}
	void					Destroy	()									{}
};

// ----------------------------------------------------------------------------
// Matrices / hemi / tree backend buckets (inert)
// ----------------------------------------------------------------------------
class R_xforms
{
public:
	Fmatrix		m_w, m_v, m_p, m_xform_v;
	IC void		set		(u32 ID, const Fmatrix& M)		{}
	IC void		set_w	(const Fmatrix& M)				{ m_w = M; }
	IC void		set_v	(const Fmatrix& M)				{ m_v = M; }
	IC const Fmatrix& get	()							{ return m_w; }
	IC const Fmatrix& get_w	()							{ return m_w; }
	IC const Fmatrix& get_v	()							{ return m_v; }
	IC const Fmatrix& get_p	()							{ return m_p; }
};

class R_hemi
{
public:
	u32		scale, bias, sun;
};

class R_tree
{
public:
	IC void set_m_xform_v	(const Fmatrix& m)	{}
	IC void set_m_xform		(const Fmatrix& m)	{}
	IC void set_consts		(float a, float b, float c, float d)	{}
	IC void set_wave		(const Fvector4&)	{}
	IC void set_wind		(const Fvector4&)	{}
	IC void set_c_scale		(float, float, float, float) {}
	IC void set_c_bias		(float, float, float, float) {}
	IC void set_c_sun		(float, float, float, float) {}
};

// ----------------------------------------------------------------------------
// Backend stub
// ----------------------------------------------------------------------------
class CBackend
{
public:
	// Dynamic geometry streams
	_VertexStream				Vertex;
	_IndexStream				Index;
	ID3DIndexBuffer*			QuadIB;
	ID3DIndexBuffer*			old_QuadIB;
	ID3DIndexBuffer*			CuboidIB;
	R_xforms					xforms;
	R_hemi						hemi;
	R_tree						tree;

	struct _stats
	{
		u32		polys, verts, calls, vs, ps, xforms, target_rt, target_zb;
		R_statistics		r;
	}	stat;

	CBackend()	{ QuadIB = 0; old_QuadIB = 0; CuboidIB = 0; }

	// xforms
	IC void						set_xform_world		(const Fmatrix& M)		{ xforms.set_w(M); }
	IC void						set_xform_view		(const Fmatrix& M)		{ xforms.set_v(M); }
	IC const Fmatrix&			get_xform_world		()						{ return xforms.m_w; }
	IC const Fmatrix&			get_xform_view		()						{ return xforms.m_v; }

	// shader / geometry
	IC void						set_Shader			(Shader* S, u32 pass = 0)	{}
	IC void						set_Shader			(ref_shader& S, u32 pass = 0)	{ set_Shader(&*S, pass); }
	IC void						set_Geometry		(SGeometry* _geom)			{}
	IC void						set_Geometry		(ref_geom& _geom)			{ set_Geometry(&*_geom); }
	IC bool						is_TessEnabled		()						{ return false; }

	// render
	IC void						Render				(u32 T, u32 baseV, u32 startV, u32 countV, u32 startI, u32 PC)	{}
	IC void						Render				(u32 T, u32 startV, u32 PC)	{}

	// constants
	ICF ref_constant			get_c				(LPCSTR n)								{ return ref_constant(); }
	ICF ref_constant			get_c				(shared_str& n)							{ return ref_constant(); }
	ICF void					set_c				(R_constant* C, const Fmatrix& A)		{}
	ICF void					set_c				(R_constant* C, const Fvector4& A)		{}
	ICF void					set_c				(R_constant* C, float x,float y,float z,float w) {}
	ICF void					set_ca				(R_constant* C, u32 e, const Fmatrix& A) {}
	ICF void					set_ca				(R_constant* C, u32 e, const Fvector4& A) {}
	ICF void					set_ca				(R_constant* C, u32 e, float x,float y,float z,float w) {}
	ICF void					set_c				(LPCSTR n, const Fmatrix& A)		{}
	ICF void					set_c				(LPCSTR n, const Fvector4& A)		{}
	ICF void					set_c				(LPCSTR n, float x,float y,float z,float w) {}
	ICF void					set_ca				(LPCSTR n, u32 e, const Fmatrix& A)	{}
	ICF void					set_ca				(LPCSTR n, u32 e, const Fvector4& A)	{}
	ICF void					set_ca				(LPCSTR n, u32 e, float x,float y,float z,float w) {}
	ICF void					set_c				(shared_str& n, const Fmatrix& A)		{}
	ICF void					set_c				(shared_str& n, const Fvector4& A)		{}
	ICF void					set_c				(shared_str& n, float x,float y,float z,float w)	{}
	ICF void					set_ca				(shared_str& n, u32 e, const Fmatrix& A) {}
	ICF void					set_ca				(shared_str& n, u32 e, const Fvector4& A) {}
	ICF void					set_ca				(shared_str& n, u32 e, float x,float y,float z,float w) {}

	ICF void					get_ConstantDirect	(shared_str& n, u32 DataSize, void** pVData, void* pGData = 0, void* pPData = 0) {}

	// debug draw (inert)
	void dbg_DrawOBB			(Fmatrix& T, Fvector& half_dim, u32 C)	{}
	void dbg_DrawLINE		(Fmatrix& T, Fvector& p1, Fvector& p2, u32 C)	{}

	// Stencil. r4.h's CBackend::set_Stencil, the overload pair light_vis.cpp:80-82
	// (light::vis_prepare) and the seven-argument form
	// r4_rendertarget_phase_scene.cpp:105 (the G-buffer pass) /
	// r4_rendertarget_accum_point.cpp:59-69 (the light mask) use.
	//
	// bgfx DOES carry stencil: bgfx_set_stencil (bgfx.idl.inl:1138 ->
	// bgfx::setStencil, bgfx.cpp:6782) feeds Encoder::setStencil
	// (bgfx_p.h:3893), which packs it into m_draw.m_stencil, and every renderer
	// applies it in the depth-stencil block (renderer_d3d11.cpp:3151 setDepthStencilState,
	// StencilEnable = 0 != _stencil at :3183). It is deliberately NOT part of the
	// 64-bit bgfx_set_state word - hence the separate entry point. The attachment
	// behind it has to be a depth-stencil format (D24S8 / D32FS8); with a plain
	// D24 target the state is accepted and has no effect.
	//
	// The second parameter is the reference's _D3DCMPFUNC, not a bool: the ported
	// call sites pass D3DCMP_LESSEQUAL (light_vis.cpp:82) and the reference's own
	// files pass D3DCMP_ALWAYS / D3DCMP_EQUAL / D3DCMP_LESSEQUAL
	// (r4_rendertarget_phase_scene.cpp:105, r4_rendertarget_accum_direct.cpp:608).
	// The seven-argument form's three ops are the reference's fail-stencil,
	// fail-depth and pass-depth triple - every AXR call site spells them
	// D3DSTENCILOP_KEEP / D3DSTENCILOP_REPLACE / D3DSTENCILOP_KEEP in that order.
	struct _Stencil
	{
		BOOL		enable;
		u32			cmp;			// _D3DCMPFUNC
		u32			ref;
		u32			mask;
		u32			writemask;
	};

	// _D3DCMPFUNC -> BGFX_STENCIL_TEST_*. The two enums do NOT share an order -
	// D3DCMP_LESSEQUAL is 4 while BGFX_STENCIL_TEST_LEQUAL is 2, D3DCMP_GEQUAL is
	// 7 while BGFX_STENCIL_TEST_GEQUAL is 4 - hence the explicit table instead of
	// a shift.
	static constexpr u32 kD3DCmpToBgfxStencilTest[9] =
	{
		BGFX_STENCIL_TEST_ALWAYS,	// 0 unused; D3D has no such value
		BGFX_STENCIL_TEST_NEVER,		// D3DCMP_NEVER     = 1
		BGFX_STENCIL_TEST_LESS,		// D3DCMP_LESS      = 2
		BGFX_STENCIL_TEST_EQUAL,	// D3DCMP_EQUAL     = 3
		BGFX_STENCIL_TEST_LEQUAL,	// D3DCMP_LESSEQUAL = 4
		BGFX_STENCIL_TEST_GREATER,	// D3DCMP_GREATER   = 5
		BGFX_STENCIL_TEST_NOTEQUAL,	// D3DCMP_NOTEQUAL  = 6
		BGFX_STENCIL_TEST_GEQUAL,	// D3DCMP_GEQUAL    = 7
		BGFX_STENCIL_TEST_ALWAYS,	// D3DCMP_ALWAYS    = 8
	};

	// _D3DSTENCILOP -> the unshifted BGFX_STENCIL_OP_*_SHIFT code, which is
	// indexed 0..7 in that same order with ZERO at 0. The table holds the bare
	// codes so the three slots can be shifted independently - the *_MASK constants
	// are pre-shifted and would collide across slots.
	static constexpr u32 kD3DStencilOpToBgfxOp[9] =
	{
		0,									// 0 unused
		1,									// D3DSTENCILOP_KEEP    = 1
		0,									// D3DSTENCILOP_ZERO    = 2
		2,									// D3DSTENCILOP_REPLACE = 3
		4,									// D3DSTENCILOP_INCRSAT = 4
		6,									// D3DSTENCILOP_DECRSAT = 5
		7,									// D3DSTENCILOP_INVERT  = 6
		3,									// D3DSTENCILOP_INCR    = 7
		5,									// D3DSTENCILOP_DECR    = 8
	};

	// Assembles one face's 32-bit stencil word: ref (bits 0-7) and read mask
	// (bits 8-15) over the test function and the three ops, exactly the layout
	// unpackStencil() reads in the renderers.
	static constexpr u32 bgfxStencilOp(u32 _d3dFailS, u32 _d3dFailZ, u32 _d3dPassZ)
	{
		return (kD3DStencilOpToBgfxOp[_d3dFailS <= 8 ? _d3dFailS : 0] << BGFX_STENCIL_OP_FAIL_S_SHIFT)
			| (kD3DStencilOpToBgfxOp[_d3dFailZ <= 8 ? _d3dFailZ : 0] << BGFX_STENCIL_OP_FAIL_Z_SHIFT)
			| (kD3DStencilOpToBgfxOp[_d3dPassZ <= 8 ? _d3dPassZ : 0] << BGFX_STENCIL_OP_PASS_Z_SHIFT);
	}

	// A pass that only reads the stencil leaves all three ops at KEEP, which is
	// what the ref/mask-only overloads do.
	static constexpr u32 kD3DStencilOpKeep = D3DSTENCILOP_KEEP;

	static void bgfxApplyStencil(u32 _face)
	{
		// Front and back get the same word: every AXR call site is a single-face
		// state, and bgfx picks the back word only when it differs from the front
		// one (stencilFrontAndBack, bgfx_p.h:674).
		bgfx_set_stencil(_face, _face);
	}

	static void bgfxSetStencil(u32 _enable, u32 _cmp, u32 _ref, u32 _mask, u32 _writemask,
		u32 _opFailS = kD3DStencilOpKeep, u32 _opFailZ = kD3DStencilOpKeep, u32 _opPassZ = kD3DStencilOpKeep)
	{
		if (!_enable)
		{
			// BGFX_STENCIL_NONE clears the test function, all three ops and the
			// write mask, so renderer_d3d11.cpp:3183 leaves StencilEnable at 0.
			bgfxApplyStencil(BGFX_STENCIL_NONE);
			return;
		}
		const u32 face = BGFX_STENCIL_FUNC_REF(_ref & BGFX_STENCIL_FUNC_REF_MASK)
			| BGFX_STENCIL_FUNC_RMASK(_mask & BGFX_STENCIL_FUNC_RMASK_MASK)
			| kD3DCmpToBgfxStencilTest[_cmp <= 8 ? _cmp : 8]
			| bgfxStencilOp(_opFailS, _opFailZ, _opPassZ);
		bgfxApplyStencil(face);
	}

	IC void						set_Stencil			(BOOL enable)	{ bgfxSetStencil(enable ? 1 : 0, D3DCMP_ALWAYS, 0, 0, 0); }
	IC void						set_Stencil			(BOOL enable, u32 cmp, u32 ref, u32 mask, u32 writemask)
	{
		bgfxSetStencil(enable ? 1 : 0, cmp, ref, mask, writemask);
	}
	IC void						set_Stencil			(BOOL enable, u32 cmp, u32 ref, u32 mask, u32 writemask,
									u32 op_keep, u32 op_keep2, u32 op_replace)
	{
		bgfxSetStencil(enable ? 1 : 0, cmp, ref, mask, writemask, op_keep, op_keep2, op_replace);
	}
	IC void						set_Stencil			(const _Stencil& S)
	{
		bgfxSetStencil(S.enable ? 1 : 0, S.cmp, S.ref, S.mask, S.writemask);
	}
	IC void						set_ColorWriteEnable	()	{}
	IC void						set_ColorWriteEnable	(BOOL)	{}
};

extern CBackend		RCache;

#endif // r_backendH