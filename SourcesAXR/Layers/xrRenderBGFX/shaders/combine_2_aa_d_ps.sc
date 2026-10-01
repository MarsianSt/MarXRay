// AXR r3/combine_2_aa_d.ps - the MSAA-suffix variant of combine_2_aa.ps.ps. This is
// the whole of the reference file:
//
// #define USE_DISTORT	//- shader defined
// 
// #include "combine_2_AA.ps"
//
// The body below is combine_2_aa_ps.sc - the port of r3/combine_2_aa.ps.ps - byte for byte,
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
// disappear; see combine_2_aa_ps.sc for the per-file note.

$input v_texcoord0

#include <bgfx_shader.sh>
#include <gbuf_pack.h>

// AXR r3/combine_2_aa.ps, 1:1 - the MSAA-era edge-detecting antialiasing resolve, element 1
// of CBlender_combine (archive_sourse/Layers/xrRenderPC_R4/blender_combine.cpp:56,
// r_Pass "stub_notransform_aa_AA" / "combine_2_AA", the comment at :53 reading
// "aa-edge-detection + AA :)"). Element 3 is the same shader with MSAA off and D3DDEBUG
// naming (combine_2_AA_D, blender_combine.cpp:114).
//
// This is the PREDECESSOR of combine_2_naa.ps, not a variant of it: the port's
// combine_2_naa_ps.sc is combine_2_aa.ps after the DX11 rewrite - it has the SSFX
// fog/deband/LUT arms, the tonemap, the flares add and img_corrections, none of which
// exist here. combine_2_naa_ps.sc's header already cites this file for the two shared
// steps it kept ("combine_2_aa.ps:123" for combine_bloom and ":81" for blend_soft), so
// the two are the same lineage. With dx10_msaa off, R4 drives element 2
// (combine_2_NAA, blender_combine.cpp:85) and this shader is not the one in the frame.
//
// The seven tap coordinates I.Tex0..I.Tex6 (v_aa_AA, common_iostructs.h) are not carried
// as varyings: bgfx rasterizes a screen-space triangle already in clip space, so the
// HPos half of stub_notransform_aa_aa.vs is the identity and the taps are rebuilt from
// u_texel, the same substitution stub_notransform_build_vs.sc, stub_notransform_filter_vs.sc
// and bloom_filter_ps.sc document. That stub itself is not ported as a separate file
// because under this substitution its body is the passthrough combine_1_vs.sc already is
// (and R4 binds that exact VS with it, blender_combine.cpp:56); the rebuild below is
// what stands in for its seven texcoords.
//
// The CPU half of the contract, r4_rendertarget_phase_combine.cpp:589-597, packs them as
//
//   dd = (1/_w, 1/_h)                                    (:587-588)
//   p0 = ( .5/_w, .5/_h)      p1 = ( (_w+.5)/_w, (_h+.5)/_h )      (:589-590)
//   uv0 = ( X, Y )        uv1 = ( X-dd.x, Y-dd.y )   uv2 = ( X+dd.x, Y+dd.y )
//   uv3 = ( X+dd.x, Y-dd.y )  uv4 = ( X-dd.x, Y+dd.y )
//   uv5 = ( X-dd.x, Y, Y, X+dd.x )                   uv6 = ( X, Y-dd.y, Y+dd.y, X )
//
// with X/Y the p0/p1 blend across the quad, so per pixel every tap is the pixel centre
// displaced by +/- one texel on each axis, and Tex5 / Tex6 carry the two opposite-
// neighbour pairs the depth filter needs.

// s_image, r2_RT_generic0 (blender_combine.cpp:63) - the LDR image combine_1 wrote.
SAMPLER2D(s_image, 0);
// r2_RT_P, the packed G-buffer (blender_combine.cpp:60). The reference reads both
// gbd.P and gbd.mtl out of it and splits them (gbuffer_stage.h:7/:88-93).
SAMPLER2D(s_gbuf, 2);
// The view-space position, i.e. the gbd.P gbuffer_load_data() rebuilds at
// gbuffer_stage.h:124 - the port stores that vector verbatim in its own attachment, so
// every fetch of it here is a plain read (the substitution ssao_calc_ps.sc documents).
SAMPLER2D(s_viewpos, 1);
// r2_RT_bloom1 (blender_combine.cpp:64).
SAMPLER2D(s_bloom, 3);
// r2_RT_generic1, the distortion mask (blender_combine.cpp:65). Bound, but not read:
// USE_DISTORT is defined nowhere in the R4 shader tree and nowhere among r4.cpp's
// shader defines (the only nearby one is GBUFFER_OPTIMIZATION at :1427-1432), so the
// `#ifdef USE_DISTORT` arm at combine_2_aa.ps:96-101 does not compile and centre is the
// plain Tex0 - which is why this stage carries no s_distort read below.
SAMPLER2D(s_distort, 4);

// e_barrier, e_weights, e_kernel - the three AA tuning float4s (combine_2_aa.ps:19-21,
// fed by the e_barrier / e_weights / e_kernel constants, Blender_Recorder_StandartBinding.cpp).
// x is the norm / depth / clr split respectively; the reference reads e_barrier.x, .y,
// e_weights.x, .y and e_kernel.x only.
uniform vec4 u_eBarrier;
uniform vec4 u_eWeights;
uniform vec4 u_eKernel;
// u_texel = (1/_w, 1/_h, ...), the inverse screen size - the same uniform
// bloom_filter_ps.sc, bloom_luminance_{1,2,3}_ps.sc and ssfx_ao_ps.sc use.
uniform vec4 u_texel;
// m_current / m_previous / m_blur, r3/mblur.h:9-11 (x=scale_x/12, y=scale_y/12).
// USE_MBLUR is defined from o.mblur (r4.cpp:1136-1141).
uniform mat4 u_mCurrent;
uniform mat4 u_mPrevious;
uniform vec4 u_mBlur;
// r_color_drag = ps_color_grading + weather color_grading, default (1,1,1,0)
// (xrRender_console.cpp:355).
uniform vec4 u_colorDrag;

// r3/mblur.h:14-37, with USE_MBLUR on. The 11 additional taps are the reference's own.
float mblur_apply(vec2 UV, vec3 pos, vec3 c_original)
{
    // mblur.h:18-19 - the sky depth is 0 because it is rendered without a z-test.
    if (pos.z < 0.00001)
        pos.z = 10000.0; // SKY_DEPTH, common_defines.h:20

    vec4 pos4 = vec4(pos, 1.0);
    vec4 p_current = mul(u_mCurrent, pos4);
    vec4 p_previous = mul(u_mPrevious, pos4);
    vec2 p_velocity = u_mBlur.xy * ((p_current.xy / p_current.w) - (p_previous.xy / p_previous.w));
    p_velocity = clamp(p_velocity, -0.001, 0.001); // MBLUR_CLAMP, mblur.h:12

    // mblur.h:29-31, MBLUR_WPN (mblur.h:4): the HUD is not blurred.
    if (pos.z < 2.0)
        p_velocity = vec2(0.0, 0.0);

    // mblur.h:35-37
    vec3 blurred = c_original;
    for (int i = 1; i < 12; ++i)
        blurred += texture2D(s_image, p_velocity * float(i) + UV).xyz;
    return blurred / 12.0; // MBLUR_SAMPLES, mblur.h:11
}

// common_functions.h:49-75 blend_soft, the same three steps combine_2_naa_ps.c carries
// (its own header notes it is the 1:1 of that reference block).
vec3 blend_soft(vec3 low, vec3 high)
{
    float luma = dot(high, vec3(0.2125, 0.7154, 0.0721)); // LUMINANCE_VECTOR, anomaly_shaders.h:9
    luma = pow(luma, 0.22); // gamma 2.2 approximation
    float softness = clamp(luma, 0.0, 1.0);
    softness = 0.3 + 0.7 * pow(softness, 0.5);
    return (1.0 - softness) * low + softness * high;
}

// common_functions.h:77-82 combine_bloom: the bloom's alpha is folded into its colour
// and the two are screened onto the low channel.
vec4 combine_bloom(vec3 low, vec4 high)
{
    high.rgb *= high.a;
    return vec4(blend_soft(low.rgb, high.rgb), 1.0);
}

void main()
{
    // r4_rendertarget_phase_combine.cpp:589-590 - the pixel centre. The interpolated
    // coordinate the port hands this stage is the plain screen-space uv, so the
    // reference's p0 half-texel is added here exactly as bloom_filter_ps.sc does.
    vec2 X = v_texcoord0 + 0.5 * u_texel.xy;
    vec2 dd = u_texel.xy; // r4_rendertarget_phase_combine.cpp:587-588

    // The seven tap coordinates of stub_notransform_aa_aa.vs.
    vec2 Tex0 = X;
    vec2 Tex1 = X - dd;
    vec2 Tex2 = X + dd;
    vec2 Tex3 = X + vec2(dd.x, -dd.y);
    vec2 Tex4 = X - vec2(dd.x, -dd.y);
    // combine_2_aa.ps:81-82, the two opposite-neighbour pairs and their reversals.
    vec4 Tex5 = vec4(X.x - dd.x, X.y, X.y, X.x + dd.x);
    vec4 Tex6 = vec4(X.x, X.y - dd.y, X.y + dd.y, X.x);
    vec4 tc5r = Tex5.wzyx;
    vec4 tc6r = Tex6.wzyx;

    // combine_2_aa.ps:35-50, the non GBUFFER_OPTIMIZATION arm. Both arms fetch the same
    // texels - GBUFFER_OPTIMIZATION only adds the SV_Position the Load() path needs -
    // so one spelling covers them. The view-space P of gbuffer_load_data is the port's
    // attachment 1 and the normal and material are the decoders of attachment 2.
    vec3 P0 = texture2D(s_viewpos, Tex0).xyz;
    vec3 N0 = gbuf_unpack_normal(texture2D(s_gbuf, Tex0).xy);
    float mtl0 = gbuf_unpack_mtl(texture2D(s_gbuf, Tex0).w);

    vec3 P1 = texture2D(s_viewpos, Tex1).xyz;
    vec3 P2 = texture2D(s_viewpos, Tex2).xyz;
    vec3 P3 = texture2D(s_viewpos, Tex3).xyz;
    vec3 P4 = texture2D(s_viewpos, Tex4).xyz;

    vec3 N1 = gbuf_unpack_normal(texture2D(s_gbuf, Tex1).xy);
    vec3 N2 = gbuf_unpack_normal(texture2D(s_gbuf, Tex2).xy);
    vec3 N3 = gbuf_unpack_normal(texture2D(s_gbuf, Tex3).xy);
    vec3 N4 = gbuf_unpack_normal(texture2D(s_gbuf, Tex4).xy);

    // Normal discontinuity filter, combine_2_aa.ps:52-64. The reference keeps the centre
    // normal in nc and dots each of the four diagonal neighbours against it, thresholds
    // at e_barrier.x and weights the survivors with e_weights.x.
    float4 nd;
    nd.x = dot(N0, N1);
    nd.y = dot(N0, N2);
    nd.z = dot(N0, N3);
    nd.w = dot(N0, N4);
    nd -= u_eBarrier.x;
    nd = step(float4(0.0, 0.0, 0.0, 0.0), nd);
    float ne = saturate(dot(nd, u_eWeights.x));

    // combine_2_aa.ps:83-86
    vec3 P5 = texture2D(s_viewpos, Tex5.xy).xyz;
    vec3 P6 = texture2D(s_viewpos, Tex6.xy).xyz;
    vec3 P5r = texture2D(s_viewpos, tc5r.xy).xyz;
    vec3 P6r = texture2D(s_viewpos, tc6r.xy).xyz;

    // Depth filter, combine_2_aa.ps:88-107: the second difference against the centre
    // depth, thresholded at e_barrier.y and weighted with e_weights.y. Each component
    // is the sum of a neighbour pair along one axis, so dd is a gradient rather than a
    // difference and e_barrier.y has to be twice what it would be for a plain difference.
    float4 dc = float4(P0, mtl0);
    float4 dd4;
    dd4.x = P1.z + P2.z;
    dd4.y = P3.z + P4.z;
    dd4.z = P5.z + P5r.z;
    dd4.w = P6.z + P6r.z;
    dd4 = abs(2.0 * dc.z - dd4) - u_eBarrier.y;
    dd4 = step(dd4, float4(0.0, 0.0, 0.0, 0.0));
    float de = saturate(dot(dd4, u_eWeights.y));

    // combine_2_aa.ps:110 - the AA weight: 0 leaves the pixel alone, 1 fully smooths it.
    float w = (1.0 - de * ne) * u_eKernel.x;

    // combine_2_aa.ps:113-116, the non USE_DISTORT arm.
    vec2 center = Tex0;

    // combine_2_aa.ps:120-124. The four colour taps are pulled towards the centre by
    // (1-w) and pulled out by w, i.e. the (a-c)*w + c = a*w + c*(1-w) smoothing the
    // reference comments on at :117-119.
    vec2 offset = center * (1.0 - w);
    vec4 s0 = texture2D(s_image, offset + Tex1 * w);
    vec4 s1 = texture2D(s_image, offset + Tex2 * w);
    vec4 s2 = texture2D(s_image, offset + Tex3 * w);
    vec4 s3 = texture2D(s_image, offset + Tex4 * w);

    // combine_2_aa.ps:126 - mblur(center, dc, (s0+s1+s2+s3)/4).
    vec3 final_col = mblur_apply(center, dc.xyz, (s0 + s1 + s2 + s3) / 4.0);

    // combine_2_aa.ps:128 - combine_bloom(final, s_bloom.Sample(smp_rtlinear, I.Tex0)).
    vec4 o = combine_bloom(final_col, texture2D(s_bloom, center));

    // combine_2_aa.ps:130-133: vibrance / colour correction, the same last two lines
    // combine_2_naa_ps.sc ends with.
    float oluma = dot(o.xyz, vec3(0.2125, 0.7154, 0.0721));
    o.xyz = lerp(o.xyz, vec3(oluma), -u_colorDrag.w) * u_colorDrag.xyz;

    gl_FragColor = o;
}