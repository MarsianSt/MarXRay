$input v_texcoord0

#include <bgfx_shader.sh>
#include <gbuf_pack.h>

// AXR r3/accum_sun_near_nomsaa_minmax.ps, 1:1:
//
//   #undef MSAA_OPTIMIZATION
//   #define USE_MINMAX_SM
//   #include "accum_sun_near.ps"
//
// That is the whole of the file, and it is the whole of the difference:
// accum_sun.ps / accum_sun_far.ps / accum_sun_mask.ps / copy.ps / copy_p.ps /
// ssao_calc.ps have no second _nomsaa spelling that changes a single statement,
// because MSAA_OPTIMIZATION is only ever defined when o.dx10_msaa &&
// o.dx10_msaa_opt (r4.cpp:1771-1793) and the _nomsaa files' sole job is to
// #undef it. USE_MINMAX_SM, however, is a real behaviour switch: it defines
// SM_MINMAX (accum_sun_near.ps:3-5), which selects cheap_reject() inside
// shadow_hw_hq() (shadow.h:263-277). Hence this file.
//
// Reference chain for the element this is: SE_SUN_NEAR in
// CBlender_accum_direct::Compile (archive_sourse/Layers/xrRenderPC_R4/
// blender_light_direct.cpp:24, r_Pass "accum_sun" /
// "accum_sun_near_nomsaa_nominmax") is rewritten to SE_SUN_NEAR_MINMAX at
// r4_rendertarget_accum_direct.cpp:41-42 whenever use_minmax_sm_this_frame(),
// and that is the element compiled at blender_light_direct.cpp:110 with
// "accum_sun_near_nomsaa_minmax" plus s_smap_minmax = r2_RT_smap_depth_minmax
// (:121). The producer is CBlender_createminmax (dx11MinMaxSMBlender.cpp:11-18,
// "create_minmax_sm", ported as create_minmax_sm_ps.sc), submitted from
// r2_R_sun.cpp:980-984 / :1305-1308 / :752-756.
SAMPLER2D(s_diffuse, 0);
SAMPLER2D(s_position, 1);
SAMPLER2D(s_gbuf, 2);
SAMPLER2D(s_smap, 5);
SAMPLER2D(s_smap_minmax, 6);

uniform vec4 u_sunDir;
uniform vec4 u_sunColor;
uniform vec4 u_sunSpec;
uniform mat4 u_shadowMat;
uniform vec4 u_shadowParams;

const vec3 LUMINANCE = vec3(0.2125, 0.7154, 0.0721);

float SRGBToLinearF(float x) { return pow(max(0.0, x), 2.2); }
vec3 SRGBToLinearC(vec3 x) { return vec3(SRGBToLinearF(x.r), SRGBToLinearF(x.g), SRGBToLinearF(x.b)); }

vec3 compute_lighting_lmodel(vec3 N, vec3 V, vec3 L, vec4 alb_gloss, float mat_id, float lightW)
{
    vec3 albedo = SRGBToLinearC(alb_gloss.rgb);
    float spec = SRGBToLinearF(alb_gloss.a * lightW);

    vec3 H = normalize(L + V);
    float NdotL = saturate(dot(N, L));
    float NdotH = saturate(dot(N, H));
    float HdotL = saturate(dot(H, L));

    float metalness = ceil(mat_id - 0.75);
    float gloss = saturate(mat_id / 0.75);
    gloss -= 0.5 * metalness;
    float exponent = ((gloss * 0.5) * 0.8) + 0.6;

    vec3 diffuse = pow(NdotL, exponent) * ((exponent + 1.0) * 0.5);

    float glossiness = exp2(pow(gloss, 1.5) * 14.0);
    float specular = pow(NdotH, glossiness) * (glossiness + 2.0 / 8.0) * saturate(4.0 * NdotL);

    float f0 = lerp(0.04, 0.75, metalness);
    specular *= lerp(f0, 1.0, pow(1.0 - HdotL, 5.0));

    specular *= spec;

    vec3 metaltint = mix(vec3(1.0), albedo / max(dot(LUMINANCE, albedo), 0.01), metalness);

    return diffuse * albedo + specular * metaltint;
}

float4 plight_infinity(float m, vec3 pnt, vec3 normal, vec4 c_tex, vec3 light_direction)
{
    vec3 N = normalize(normal);
    vec3 V = -normalize(pnt);
    vec3 L = -normalize(light_direction);

    vec3 light = compute_lighting_lmodel(N, V, L, c_tex, m, u_sunSpec.x);

    return float4(light, 0.0);
}

const vec2 POISSON_0 = vec2(0.0617981, 0.07294159);
const vec2 POISSON_1 = vec2(0.6470215, 0.7474022);
const vec2 POISSON_2 = vec2(-0.5987766, -0.7512833);
const vec2 POISSON_3 = vec2(-0.693034, 0.6913887);
const vec2 POISSON_4 = vec2(0.6987045, -0.6843052);
const vec2 POISSON_5 = vec2(-0.9402866, 0.04474335);
const vec2 POISSON_6 = vec2(0.8934509, 0.07369385);
const vec2 POISSON_7 = vec2(0.1592735, -0.9686295);

float shadow_smap_test(vec2 tc, float ref)
{
    return step(ref, texture2D(s_smap, tc).r);
}

float shadow_pcss(vec3 tc)
{
    float fRatio = 4.0 / u_shadowParams.x;
    float s = 0.0;
    s += shadow_smap_test(tc.xy + POISSON_0 * fRatio, tc.z);
    s += shadow_smap_test(tc.xy + POISSON_1 * fRatio, tc.z);
    s += shadow_smap_test(tc.xy + POISSON_2 * fRatio, tc.z);
    s += shadow_smap_test(tc.xy + POISSON_3 * fRatio, tc.z);
    s += shadow_smap_test(tc.xy + POISSON_4 * fRatio, tc.z);
    s += shadow_smap_test(tc.xy + POISSON_5 * fRatio, tc.z);
    s += shadow_smap_test(tc.xy + POISSON_6 * fRatio, tc.z);
    s += shadow_smap_test(tc.xy + POISSON_7 * fRatio, tc.z);
    return s * 0.125;
}

// shadow.h:41-49, sample_hw_pcf. The reference compares against the hardware
// comparison sampler (SampleCmpLevelZero); this port has no comparison sampler
// on s_smap and spells the same predicate as the step the non-minmax shaders
// already use, which is what shadow_smap_test above does too (shadow.h:48 is
// likewise a point compare - smp_smap, r4_rendertarget_accum_direct.cpp:42).
float sample_hw_pcf(vec4 tc, vec4 shift)
{
    float ts = 0.6 / u_shadowParams.x; // KERNEL / float(SMAP_size), shadow.h:43
    tc.xy += shift.xy * ts;
    return shadow_smap_test(tc.xy, tc.z);
}

// gather.ps:22-39, sm_minmax_gather, the non-SM_4_1 arm - gather.ps:1 has the
// #define commented out, so the reference builds the quad out of four
// SampleLevel taps at an integer offset from the texel-snapped coordinate,
// returned as (top-left, top-right, bottom-right, bottom-left). smp_nofilter is
// a point sampler, so the level is a formality.
float4 sm_minmax_gather(vec2 tc, ivec2 offset)
{
    float scale = u_shadowParams.x / 4.0; // float(SMAP_size / 4), gather.ps:27
    vec2 fc = fract(tc * scale);
    tc -= fc / scale;

    float s0 = texture2DLodOffset(s_smap_minmax, tc, 0.0, offset + ivec2(0, 1)).x;
    float s1 = texture2DLodOffset(s_smap_minmax, tc, 0.0, offset + ivec2(1, 1)).x;
    float s2 = texture2DLodOffset(s_smap_minmax, tc, 0.0, offset + ivec2(1, 0)).x;
    float s3 = texture2DLodOffset(s_smap_minmax, tc, 0.0, offset + ivec2(0, 0)).x;

    return float4(s0, s1, s2, s3);
}

// shadow.h:63-98, cheap_reject. Reads the four plane coefficients the producer
// wrote and answers two questions: is this fragment fully lit (skip the filter
// altogether) or fully occluded (skip it as zero), and if neither, does the
// fragment even need the filter at all. The [flatten] the reference puts on the
// two inner ifs is what turns the three outcomes into three return values
// without a data dependency between them; the same flattening is spelled here
// by the early returns.
bool cheap_reject(vec3 tc, out bool full_light)
{
    float4 plane0 = sm_minmax_gather(tc.xy, ivec2(-1, -1));
    float4 plane1 = sm_minmax_gather(tc.xy, ivec2( 1, -1));
    float4 plane2 = sm_minmax_gather(tc.xy, ivec2(-1,  1));
    float4 plane3 = sm_minmax_gather(tc.xy, ivec2( 1,  1));

    bool plane = all(greaterThanEqual(plane0, vec4(0.0))) && all(greaterThanEqual(plane1, vec4(0.0))) &&
                 all(greaterThanEqual(plane2, vec4(0.0))) && all(greaterThanEqual(plane3, vec4(0.0)));

    if (!plane) // no proper plane equations in the support region
    {
        bool no_plane = all(lessThan(plane0, vec4(0.0))) && all(lessThan(plane1, vec4(0.0))) &&
                        all(lessThan(plane2, vec4(0.0))) && all(lessThan(plane3, vec4(0.0)));
        vec4 z = vec4(tc.z - 0.0005);
        bool reject = all(greaterThan(z, -plane0)) && all(greaterThan(z, -plane1)) &&
                      all(greaterThan(z, -plane2)) && all(greaterThan(z, -plane3));
        if (no_plane && reject)
        {
            full_light = false;
            return true;
        }
        return false;
    }
    else // plane equation detected
    {
        // compute corrected z for texel pos, shadow.h:90-91
        float scale = u_shadowParams.x / 4.0; // float(SMAP_size / 4)
        vec2 fc = fract(tc.xy * scale);
        float z = mix(mix(plane0.y, plane1.x, fc.x), mix(plane2.z, plane3.w, fc.x), fc.y);

        // do minmax test with new z, shadow.h:94
        full_light = ((tc.z - 0.0001) <= z);

        return true;
    }
}

// shadow.h:261-281, shadow_hw_hq, the SM_MINMAX arm.
float shadow_hw_hq(vec4 tc)
{
    bool full_light = false;
    bool cheap_path = cheap_reject(tc.xyz / tc.w, full_light);

    if (cheap_path)
    {
        if (full_light)
            return 1.0;
        return sample_hw_pcf(tc, vec4(0.0));
    }
    return shadow_pcss(tc.xyz / tc.w);
}

// shadow.h:33-36, modify_light - the USE_ULTRA_SHADOWS shaping, shadow.h:287.
float modify_light(float light)
{
    return (light > 0.7) ? 1.0 : lerp(0.0, 1.0, saturate(light / 0.7));
}

void main()
{
    vec2 tc = v_texcoord0;
    vec4 D = texture2D(s_diffuse, tc);
    vec3 P = texture2D(s_position, tc).xyz;
    vec4 G = texture2D(s_gbuf, tc);

    // Same per-pixel volume test as accum_sun_near_ps.sc, and for the same
    // reason (r4_rendertarget_phase_accumulator.cpp:53's LESSEQUAL 0x01 stencil).
    if (dot(P, P) < 1e-6)
    {
        gl_FragColor = vec4(0.0, 0.0, 0.0, 0.0);
        return;
    }

    vec3 N = gbuf_unpack_normal(G.xy);
    float mtl = gbuf_unpack_mtl(G.w);

    vec4 _P = vec4(P, mtl);
    vec4 _N = vec4(N, 0.0);
    vec4 _C = vec4(D.rgb, D.a);

    float m = mtl;

    vec4 light = plight_infinity(m, _P, _N, _C, u_sunDir.xyz);

    vec4 P4 = vec4(P, 1.0);
    vec4 PS = mul(u_shadowMat, P4);

    // accum_sun_near.ps:78-80. The sunmask() term is the reference's #ifdef
    // USE_SUNMASK off arm, shadow.h:324, i.e. the constant 1.
    float s = shadow_hw_hq(PS);

    // shadow.h:283-294, shadow(): the USE_ULTRA_SHADOWS arm, i.e.
    // USE_ULTRA_SHADOWS is on (accum_sun_near.ps:7-13 needs SUN_QUALITY > 2).
    s = modify_light(s);

    gl_FragColor = vec4(u_sunColor.rgb * light.rgb * s, u_sunColor.w * light.w * s);
}