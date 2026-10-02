// AXR r3/accum_sun_far_nomsaa.ps - the MSAA-suffix variant of accum_sun_far.ps.ps. This is
// the whole of the reference file:
//
// #undef MSAA_OPTIMIZATION
// 
// #include "accum_sun_far.ps"
//
// The body below is accum_sun_far_ps.sc - the port of r3/accum_sun_far.ps.ps - byte for byte,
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
// disappear; see accum_sun_far_ps.sc for the per-file note.

$input v_texcoord0

#include <bgfx_shader.sh>
#include <gbuf_pack.h>

SAMPLER2D(s_diffuse, 0);
SAMPLER2D(s_position, 1);
SAMPLER2D(s_gbuf, 2);
SAMPLER2D(s_smap, 5);
// s_lmap, the texture shadow.h:316-322's sunmask() samples:
//     return s_lmap.SampleLevel(smp_linear, tc, 0).w;   // Hemi map - AO
// r3/common.h:15 defines USE_SUNMASK, so this is the real arm of shadow.h:316-322,
// not the constant 1.0 of the #else at :324. Stage 8 is the first free one in the
// accumulator pass: 0/1/2 are the G-buffer, 5 the sun smap, 6 the min/max
// reduction, 7 the spot atlas (bgfxHDR.cpp AccumPass). NOT BOUND YET.
SAMPLER2D(s_lmap, 8);

uniform vec4 u_sunDir;
uniform vec4 u_sunColor;
uniform vec4 u_sunSpec;
uniform mat4 u_shadowMat;
uniform vec4 u_shadowParams;
// m_sunmask, the float3x4 ortho projection of shadow.h:317. bgfx has no float3x4,
// so it arrives as three vec4 rows; tc = mul(m_sunmask, P) is then the two dot
// products that matrix product already is (row 0 and row 1 - the .z row is what
// the third slot carries and sunmask() never reads it). NOT BOUND YET.
uniform vec4 u_sunmask[3];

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

    // lmodel.h:150-151. The reference spells the second factor (glossiness+2/8),
    // but 2/8 is an int/int division in HLSL, so it is 0 and the factor is the
    // bare exponent. Written as float division here it used to add 0.25 to every
    // glossiness in the frame.
    float glossiness = exp2(pow(gloss, 1.5) * 14.0);
    float specular = pow(NdotH, glossiness) * glossiness * saturate(4.0 * NdotL);

    float f0 = lerp(0.04, 0.75, metalness);
    specular *= lerp(f0, 1.0, pow(1.0 - HdotL, 5.0));

    specular *= spec;

    vec3 metaltint = mix(vec3(1.0), albedo / max(dot(LUMINANCE, albedo), 0.01), metalness);

    return diffuse * albedo + specular * metaltint;
}

vec4 plight_infinity(float m, vec3 pnt, vec3 normal, vec4 c_tex, vec3 light_direction)
{
    vec3 N = normalize(normal);
    vec3 V = -normalize(pnt);
    vec3 L = -normalize(light_direction);

    vec4 light = vec4(compute_lighting_lmodel(N, V, L, c_tex, m, u_sunSpec.x), 0.0);

    return light;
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

float shadow_smap_pcss(vec3 tc)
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

// shadow.h:316-325, sunmask, the USE_SUNMASK arm:
//     float3x4 m_sunmask;
//     float sunmask(float4 P) { float2 tc = mul(m_sunmask, P);
//                               return s_lmap.SampleLevel(smp_linear, tc, 0).w; }
// accum_sun_far.ps:92 calls it "Clouds. Don't fade clouds."
float sunmask(vec4 P)
{
    vec2 tc = vec2(dot(u_sunmask[0], P), dot(u_sunmask[1], P));
    return texture2DLod(s_lmap, tc, 0.0).w;
}

void main()
{
    vec2 tc = v_texcoord0;
    vec4 D = texture2D(s_diffuse, tc);
    vec3 P = texture2D(s_position, tc).xyz;
    vec4 G = texture2D(s_gbuf, tc);

    // The reference accumulates the sun only where the stencil
    // r4_rendertarget_phase_accumulator.cpp:53 sets to D3DCMP_LESSEQUAL 0x01
    // admits it, i.e. only pixels some G-buffer writer covered; sky and clouds
    // never write attachment 1 (bgfxHDR::BindScene), which leaves P at the clear
    // value 0. Zero is the identity of the BLEND ADD this pass accumulates with,
    // and the early out also keeps -normalize(P) inside plight_infinity from
    // turning into a NaN that the additive blend would spread over the frame.
    // The same guard, for the same reason, as accum_sun_near_ps.sc.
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

    float s = shadow_smap_pcss(PS.xyz / PS.w);

    vec2 fadeUV = PS.xy / PS.w;
    vec4 fade = smoothstep(vec4(0.0), vec4(0.1), vec4(fadeUV.x, 1.0 - fadeUV.x, fadeUV.y, 1.0 - fadeUV.y));
    float f = fade.x * fade.y * fade.z * fade.w;
    s += (1.0 - s) * (1.0 - f);

    // accum_sun_far.ps:88-97, in the reference own order: s = shadow(PS), then the
    // far-edge fade widens it towards the map border, and only then
    // shadows = sunmask(P4); shadows *= s. The order is the point - the fade must
    // not reach the clouds, which is what the comment at accum_sun_far.ps:92 says.
    float shadows = sunmask(P4) * s;

    gl_FragColor = vec4(u_sunColor.rgb * light.rgb * shadows, u_sunColor.w * light.w * shadows);
}