$input a_position, a_texcoord0, a_texcoord1, a_color0
$output v_texcoord0, v_texcoord1, v_color0

#include <bgfx_shader.sh>

// 1:1 with game_unpacked/shaders/r3/stub_notransform_2uv.vs, the vertex stage of
// element 0 of CBlender_createminmax / CBlender_msaa / CBlender_rain
// (archive_sourse/Layers/xrRenderPC_R4/dx11MinMaxSMBlender.cpp:11,
// dx10MSAABlender.cpp:11). The reference body is a straight passthrough of all
// FOUR members of v_TL2uv (common_iostructs.h:69-75):
//
//   O.HPos  = I.P;          // POSITIONT - passthrough, NOT a projection
//   O.Tex0  = I.Tex0;       // TEXCOORD0
//   O.Tex1  = I.Tex1;       // TEXCOORD1
//   O.Color = I.Color.bgra; // COLOR - swizzle vertex colour
//
// v2p_TL2uv (common_iostructs.h:77-82) declares Tex0/Tex1/Color out and Tex1 is
// NOT optional: several MSAA/rain elements bind two different projections into the
// two uv sets and the pixel stage lerps between them, so dropping it pins those
// passes to one projection.
//
// The bgra swizzle is unpack_D3DCOLOR (common_functions.h:114), not cosmetic: the
// CPU repack copies D3DCOLOR bytes verbatim (bgfxRenderCompat.cpp:1298-1301), so
// skipping it feeds BGRA and every modulated colour comes out channel-swapped.
//
// The varying set carries all three of these: varying.def.sc:14 v_color0 : COLOR0,
// :12 v_texcoord0 : TEXCOORD0, :13 v_texcoord1 : TEXCOORD1 - Tex0 + Tex1 + Color
// is an available combination, so nothing had to be added to the set.
//
// NOTE on the pairing: bgfx rejects a program whose vertex outputs and fragment
// inputs differ (bgfx_p.h:6218), and create_minmax_sm_ps.sc - the reference pair -
// declares v_texcoord0 alone. That pairing therefore has to be spelled with a
// matching pixel stage; the C++ does not use this stub today (bgfxHDR.cpp:1542
// builds the minmax pass from combine_1_vs.sc), so the mismatch is latent.
void main()
{
    // r3/stub_notransform_2uv.vs:9 - O.HPos = I.P. bgfx gives the pass clip-space
    // coordinates directly, so the passthrough is the whole projection.
    gl_Position = vec4(a_position, 1.0);
    v_texcoord0 = a_texcoord0;
    v_texcoord1 = a_texcoord1;
    v_color0 = vec4(a_color0.b, a_color0.g, a_color0.r, a_color0.a);
}
