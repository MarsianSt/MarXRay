#pragma once

// AXR r4 CPuddles - the rain-puddle surface, ported for the bgfx world pass.
//
// Reference (archive_sourse/Layers/xrRenderPC_R4):
//   r2_puddles.h                    - SPuddle / CPuddles, MAX_PUDDLES 30
//   r3_puddles.cpp                  - SPuddle::make_xform, CPuddles::Load/Unload
//   r2_rendertarget_phase_puddles.cpp - CRenderTarget::phase_puddles, the draw
//
// WHAT THIS PORT DOES AND DOES NOT DO
//
// The DATA half is complete and is the part the reference actually depends on
// at load time: Load() reads $level$/level.puddles, and it returns immediately
// - leaving m_bLoaded false and size 0 - when that file does not exist, which is
// the case for every level in the game (the puddles feature ships no data).
// That early-out is the reference's own first line (r3_puddles.cpp:18-19) and
// it is preserved verbatim.
//
// The DRAW half is implemented down to the per-puddle state the reference sets
// (visibility test, world xform, c_depth), but the submit itself is gated on a
// vertex layout the port does not have: the reference decodes the puddle mesh's
// FVF at load time with D3DXDeclaratorFromFVF (r3_puddles.cpp:59) and builds a
// D3DVERTEXELEMENT9 declaration from it, while port/FVF.h models only the flat
// X-Ray FVF set (F_L / F_V / F_LIT / the TL billboard formats) and has no entry
// for the bumped layout water.vs reads (POSITION, NORMAL, TANGENT, BINORMAL,
// COLOR0, TEXCOORD0 - game_unpacked/shaders/r2/water.vs:5-13). The gate reads
// the OGF's FVF word and refuses anything it cannot name exactly, rather than
// uploading a stream under a guessed layout.
//
// A second, independent reason the submit stays off is the pixel stage's output
// contract: r2/waterd.ps:47 returns half4(faded, 0.0, alpha) - a RAW normal, in
// the R4 G-buffer encoding - while this port packs its G-buffer through
// gbuf_pack.h (shaders/gbuf_pack.h, gbuf_pack_gbuffer). Drawing the reference
// output into the port's packed attachments would write a normal where a packed
// position+normal+hemi+material lives. See the ORDER/DISABLED note on
// bgfxHDR::kPuddlesView.

struct SPuddle
{
	Fvector P;
	float   max_depth;
	float   radius;
	Fmatrix xform;

	SPuddle() { P.set(0, 0, 0); max_depth = 0.f; radius = 30.f; xform.identity(); }
	void    make_xform();
};

class CPuddles
{
public:
	// r2_puddles.h:3 - #define MAX_PUDDLES 30
	static const u32 MAX_PUDDLES = 30;

	SPuddle points[MAX_PUDDLES];
	u32     size;
	bool    m_bLoaded;
	// r2_puddles.h:22 - IRender_Mesh* mesh. The port keeps the port model pool's
	// visual here instead of a hand-rolled IRender_Mesh, because the reference
	// builds that mesh with dx10BufferUtils + D3DXDeclaratorFromFVF, neither of
	// which exists on this side (see the header note).
	void* mesh;

	CPuddles() : size(0), m_bLoaded(false), mesh(nullptr) {}

	void Load();
	void Unload();

	bool IsLoaded() const { return m_bLoaded; }
};

// bgfxDrawPuddles() - the bgfx twin of CRenderTarget::phase_puddles
// (r2_rendertarget_phase_puddles.cpp:10-35). Called from the world pass; returns
// the number of puddles that passed the visibility test.
u32 bgfxDrawPuddles();

// bgfxPuddlesLoad() / bgfxPuddlesUnload() - level lifetime hooks.
void bgfxPuddlesLoad();
void bgfxPuddlesUnload();