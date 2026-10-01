// AXR r3/accum_sun_nomsaa.ps - the MSAA-suffix variant of accum_sun.ps.ps. This is
// the whole of the reference file:
//
// #undef MSAA_OPTIMIZATION
// #include "accum_sun.ps"
//
// The body below is accum_sun_ps.sc - the port of r3/accum_sun.ps.ps - byte for byte,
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
// disappear; see accum_sun_ps.sc for the per-file note.

$input v_texcoord0

#include <bgfx_shader.sh>
#include <gbuf_pack.h>

SAMPLER2D(s_diffuse, 0);
SAMPLER2D(s_position, 1);
SAMPLER2D(s_gbuf, 2);
SAMPLER2D(s_smap, 5);

uniform vec4 u_sunDir;
uniform vec4 u_sunColor;
uniform vec4 u_sunSpec;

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

vec4 plight_infinity(float m, vec3 pnt, vec3 normal, vec4 c_tex, vec3 light_direction)
{
    vec3 N = normalize(normal);
    vec3 V = -normalize(pnt);
    vec3 L = -normalize(light_direction);

    vec3 light = compute_lighting_lmodel(N, V, L, c_tex, m, u_sunSpec.x);

    return vec4(light, 0.0);
}

void main()
{
    vec2 tc = v_texcoord0;

    vec4 D = texture2D(s_diffuse, tc);
    vec3 P = texture2D(s_position, tc).xyz;
    vec4 G = texture2D(s_gbuf, tc);

    vec3 N = gbuf_unpack_normal(G.xy);
    float hemi = gbuf_unpack_hemi(G.w);
    float mtl = gbuf_unpack_mtl(G.w);

    vec4 _P = vec4(P, mtl);
    vec4 _N = vec4(N, hemi);
    vec4 _C = vec4(D.rgb, D.a);

    float m = mtl;

    vec4 light = plight_infinity(m, _P, _N, _C, u_sunDir.xyz);

    vec4 s_sum;
    s_sum.x = texture2D(s_smap, tc).x;
    s_sum.y = texture2D(s_smap, tc).y;
    s_sum.z = texture2D(s_smap, tc).z;
    s_sum.w = texture2D(s_smap, tc).w;

    float s = ((s_sum.x + s_sum.y) + (s_sum.z + s_sum.w)) * (1.0 / 4.0);

    vec3 result = vec3(SRGBToLinearF(s));
    result *= light.rgb * SRGBToLinearC(u_sunColor.rgb);

    gl_FragColor = vec4(result, 0.0);
}