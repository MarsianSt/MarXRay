// AXR r3/copy_nomsaa.ps - the MSAA-suffix variant of copy.ps.ps. This is
// the whole of the reference file:
//
// #undef MSAA_OPTIMIZATION
// 
// #include "copy.ps"
//
// The body below is copy_ps.sc - the port of r3/copy.ps.ps - byte for byte,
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
// disappear; see copy_ps.sc for the per-file note.

$input v_texcoord0

#include <bgfx_shader.sh>

// AXR r3/copy.ps, 1:1. The pixel stage of element 0 of CBlender_light_mask
// (archive_sourse/Layers/xrRenderPC_R4/blender_light_mask.cpp:56 and :66,
// r_Pass "stub_notransform_t" / "copy_nomsaa") and of element 2 of the same
// blender under MSAA (:130 and :140, "copy_msaa"): a straight fetch of
// s_generic with no filtering.
//
// Reference body, r3/copy.ps:9-24, the non-MSAA branch:
//
//   float4 main ( float2 tc : TEXCOORD0 ) : SV_Target
//   { return s_generic.Sample( smp_nofilter, tc ); }
//
// The USE_MSAA / MSAA_OPTIMIZATION arms of that #if are the Load() spelling of
// the same fetch (r3/copy.ps:12-23, s_generic.Load(int3(tc *
// pos_decompression_params2.xy, 0), ISAMPLE / iSample)). The port draws
// single-sampled everywhere - the same reason ssao_calc_ps.sc takes the
// non-MSAA branch of ssao_calc.ps - so a point-sampled texture2D at the
// interpolated uv is the identical result: one texel, no filtering, which is
// what smp_nofilter gives (stdafx.h:54/:60 create the targets with point
// addressing).
//
// s_generic is bound per call site by blender_light_mask.cpp:58-64 (mask
// accumulate), :69-79, :132-138 and :142-148 - it is r2_RT_generic0 for the
// unmasked mask copies and r2_RT_generic1 / r2_RT_ssfx_prevPos for the masked
// ones. The VS is stub_notransform_t_vs.sc, which is the port of
// r3/stub_notransform_t.vs: O.HPos is the identity there because bgfx already
// rasterizes the pass in clip space.
SAMPLER2D(s_generic, 0);

void main()
{
    gl_FragColor = texture2D(s_generic, v_texcoord0);
}