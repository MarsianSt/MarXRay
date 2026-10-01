// AXR r3/copy_p_nomsaa.ps - the MSAA-suffix variant of copy_p.ps.ps. This is
// the whole of the reference file:
//
// #undef MSAA_OPTIMIZATION
// #include "copy_p.ps"
//
// The body below is copy_p_ps.sc - the port of r3/copy_p.ps.ps - byte for byte,
// because the wrapper changes no statement: it only flips MSAA_OPTIMIZATION (and,
// where the wrapper says so, USE_MINMAX_SM) at preprocess time, and the port
// draws single-sampled everywhere, which is the same configuration MSAA_OPTIMIZATION
// = 0 selects. Keeping the pair as two files rather than one #ifdef-ed file is the
// point: R4's own blender_* C++ names them separately (the _msaa name when
// o.dx10_msaa && o.dx10_msaa_opt, the _nomsaa name otherwise), so the C++ half of
// the contract needs both file names to exist, and a single ported file cannot
// answer to both.
//
// USE_MSAA / MSAA_OPTIMIZATION in the body: the reference spells the multisampled
// fetch as Texture.Load(..., iSample) with an SV_SAMPLEINDEX pixel-input, which
// does not exist on this backend. The port's single-sampled
// texture2D is the identical fetch for the configuration these permutations are
// compiled for - one sample, no filtering - so the Load arms collapse rather than
// disappear; see copy_p_ps.sc for the per-file note.

$input v_texcoordW

#include <bgfx_shader.sh>

// AXR r3/copy_p.ps, 1:1. The pixel stage of elements 1 and 3 of CBlender_light_mask
// (archive_sourse/Layers/xrRenderPC_R4/blender_light_mask.cpp:46 and :120,
// r_Pass "accum_volume" / "copy_p_nomsaa" and "copy_p_msaa"): the projected
// twin of copy.ps.
//
// Reference body, r3/copy_p.ps:12-31, the non-MSAA branch:
//
//   float4 main ( float4 tc : TEXCOORD0 ) : SV_Target
//   {
//       tc.xy /= tc.w;                                  // texture coordinate projection
//       return s_generic.Sample( smp_nofilter, tc );
//   }
//
// The USE_MSAA / MSAA_OPTIMIZATION arms are again the Load() spelling of the
// same fetch and the port draws single-sampled (see copy_ps.sc).
//
// The .w divisor is not a leftover: the VS is accum_volume.vs (r3/accum_volume.vs,
// byte-identical to r3/accum_sun.vs - same MD5), whose v2p_volume (common_iostructs.h,
// the "Volume" struct) writes the whole float4 into TEXCOORD0 with .w = the clip w of
// the projected light volume. copy.ps reads the same semantic as a float2, which is why
// the reference needs two pixel shaders for one vertex shader; here the projected form
// rides v_texcoordW (the vec4 varying, TEXCOORD9) and copy_ps.sc takes v_texcoord0.
//
// WIRING NOTE: accum_volume_vs.sc does not exist in this port because it is byte-for-byte
// r3/accum_sun.vs, which accum_sun_vs.sc already is. To drive this pass the VS has to
// emit v_texcoordW in addition to v_texcoord0 / v_texcoord1 - i.e. accum_sun_vs.sc needs
// one extra output line. That edit belongs to whoever wires the light-mask phase; it is
// deliberately not made here.
SAMPLER2D(s_generic, 0);

void main()
{
    gl_FragColor = texture2D(s_generic, v_texcoordW.xy / v_texcoordW.w);
}