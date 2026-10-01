// AXR r3/accum_sun_mask_nomsaa.ps - the MSAA-suffix variant of accum_sun_mask.ps.ps. This is
// the whole of the reference file:
//
// #undef MSAA_OPTIMIZATION
// #include "accum_sun_mask.ps"
//
// The body below is accum_sun_mask_ps.sc - the port of r3/accum_sun_mask.ps.ps - byte for byte,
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
// disappear; see accum_sun_mask_ps.sc for the per-file note.

$input v_texcoord0

#include <bgfx_shader.sh>
#include <gbuf_pack.h>

// AXR r3/accum_sun_mask.ps, 1:1. The pixel stage of elements SE_MASK_SPOT and
// SE_MASK_POINT of CBlender_light_mask (archive_sourse/Layers/xrRenderPC_R4/
// blender_light_mask.cpp:36 and :110, r_Pass "stub_notransform_t" /
// "accum_sun_mask_nomsaa" and "accum_sun_mask_msaa") and of the direct-sun
// masker, s_accum_mask->E[SE_MASK_DIRECT] driven by
// r4_rendertarget_accum_direct.cpp:85-92 (and :368 for the shadowed variant,
// :806/:916 for the accumulated spots).
//
// Reference body, r3/accum_sun_mask.ps:1-31:
//
//   #define EPS            (0.9f/255.f)
//   #define CLIP_THRESHOLD (1.0f/255.f)
//   float4 main ( p_TL I ) : SV_Target
//   {
//       gbuffer_data gbd = gbuffer_load_data( GLD_P(I.Tex0, pos2d, ISAMPLE) );
//       float4 NH    = float4( gbd.N, gbd.hemi );
//       float  L     = NH.w * dot( Ldynamic_dir, (float3)NH ) + EPS;
//       clip( L - CLIP_THRESHOLD );
//       return float4( L, L, L, L );
//   }
//
// The MSAA_OPTIMIZATION / GBUFFER_OPTIMIZATION / USE_SHOC_MODE arms are all off in
// the live configuration: USE_SHOC_MODE is defined nowhere in the R4 shader tree
// (so the clip() at :22-24 runs), and the GBUFFER_OPTIMIZATION arm only changes
// gbuffer_load_data's spelling (gbuffer_load_data(I.Tex0, pos2d) vs
// GLD_P(I.Tex0, pos2d, ISAMPLE) - gbuffer_stage.h:114-141 and common_policies.h:17),
// both of which fetch the same texel. SV_SAMPLEINDEX is absent from the non-MSAA
// build, which is what the port draws (see copy_ps.sc), so iSample is 0.
//
// gbuffer_load_data's view-space reconstruction
//
//   gbd.P = float3( P.z * ( pos2d * pos_decompression_params.zw
//                                  - pos_decompression_params.xy ), P.z )
//
// (gbuffer_stage.h:124) has no counterpart here: the port already stores that
// reconstructed view position verbatim in attachment 1 of the scene FB, so gbd.P
// is a fetch rather than a rebuild. That is the same substitution ssao_calc_ps.sc
// and ssfx_ao_ps.sc make, and it is exact for everything this shader reads.
// gbd.N (gbuf_unpack_normal(P.xy)) and gbd.hemi (gbuf_unpack_hemi(P.w)) both come
// out of attachment 2 with the reference's own decoders, which gbuf_pack.h carries.

// Attachment 2 of the scene FB, f_deffer::position (gbuffer_stage.h:7): .xy the
// packed normal, .w the packed hemi/material pair.
SAMPLER2D(s_position, 2);
// Ldynamic_dir, r4_rendertarget_accum_direct.cpp:85-92. The reference normalises the
// sun direction and scales it by -sqrt(intensity + EPS), so the .w slot the C++ writes
// as 0 is unused; the vector is not unit length in general and dot() below relies on
// that, exactly as in the reference.
uniform vec4 u_Ldynamic_dir;

void main()
{
    vec4 P = texture2D(s_position, v_texcoord0);

    // accum_sun_mask.ps:22-23
    vec4 NH = vec4(gbuf_unpack_normal(P.xy), gbuf_unpack_hemi(P.w));

    // accum_sun_mask.ps:25. The hemi multiplies the N.L term as the reference's own
    // approximation of the maximum light the surface can receive ("Use hemisphere as
    // approximation of max light"), so a surface facing away is masked out below
    // CLIP_THRESHOLD even where it is lit.
    float L = NH.w * dot(u_Ldynamic_dir, NH.xyz) + (0.9 / 255.0);

    // accum_sun_mask.ps:28, clip(L - CLIP_THRESHOLD) with CLIP_THRESHOLD 1/255.
    // clip() has no fixed-function counterpart, so it is the discard the rest of the
    // port uses (effects_lensflare_ps.sc:78-81, world_solid_ps.sc).
    if (L - (1.0 / 255.0) < 0.0)
        discard;

    // accum_sun_mask.ps:30
    gl_FragColor = vec4(L, L, L, L);
}