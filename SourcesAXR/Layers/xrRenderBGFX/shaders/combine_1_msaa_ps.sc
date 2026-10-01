// AXR r3/combine_1_msaa.ps - the MSAA-suffix variant of combine_1.ps.ps. This is
// the whole of the reference file:
//
// #include "combine_1.ps"
//
// The body below is combine_1_nomsaa_ps.sc - the port of r3/combine_1.ps.ps - byte for byte,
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
// disappear; see combine_1_nomsaa_ps.sc for the per-file note.

$input v_texcoord0

#include <bgfx_shader.sh>
#include <gbuf_pack.h>

// combine_1.ps (game_unpacked/shaders/r3), the half of the pass that runs BEFORE
// the fog and before tonemap(), i.e. everything from the accumulator tap to the
// gamma correction. The rest of the same reference pass (combine_1.ps:192-217 -
// the distance fog, skyblend and the tonemap() call) is the bgfx combine's own
// pass, combine_1_ps.sc, because this port has to run it after the luminance chain
// (see the ORDER note in port/bgfxHDR.h).
//
// Why the file carries the reference's `_nomsaa` name: blender_combine.cpp:16
// declares the pass pair C.r_Pass("combine_1", "combine_1_nomsaa", ...), and
// combine_1.ps:77-81 picks combine_1_nomsaa over combine_1_msaa when
// MSAA_OPTIMIZATION is off. This port has no MSAA anywhere, so `combine_1_nomsaa`
// is the variant R4 itself compiles for this configuration. The suffix separates
// this file from combine_1_ps.sc, which is the *other* half of the same pass.
//
// The three accumulator programs are the reference's own, one file each, all
// writing rt_Accumulator with BLEND ADD:
//   accum_sun_near_ps.sc  accum_sun_near.ps   blender_light_direct.cpp:24/49
//   accum_base_ps.sc      accum_base.ps       blender_light_point.cpp:28/:47
//                                         +  blender_light_spot.cpp:28/:48/:77
// and the ambient half is hmodel_ps.sc (hmodel.h), which this pass reads back as
// s_ambient. Nothing of the original fused resolve is left behind: the sun lobe,
// the local-light loop and the hmodel chain live in those three files.

// combine_1.ps:83-88, the three gbuffer_load_data() reads. Only what the sum below
// still needs survives here: the normal and the material id of the static-sun lobe,
// and the albedo the sky early-out returns.
SAMPLER2D(s_diffuse, 0);
SAMPLER2D(s_position, 1);
SAMPLER2D(s_gbuf, 2);
// combine_1.ps:91, `float4 L = s_accumulator.Sample(smp_nofilter, I.tc0)` - the
// rgb is the sun plus every point / spot volume the accumulator pass added, the
// alpha is the reference's "illum" channel (see the note on the emissive term
// below). blender_combine.cpp:34 binds it to r2_RT_accum.
SAMPLER2D(s_accumulator, 3);
// The hmodel half, i.e. what combine_1.ps:166-183 computes and scales by occ. It
// is a target of its own in this port so the ambient is finished before the sum,
// exactly where the reference has it: hmodel() is called at combine_1.ps:166 and
// the SSAO factor is applied at :183, both ahead of the sum at :187 and of
// tonemap() at :213.
SAMPLER2D(s_ambient, 4);

// combine_1.ps:109-116, the static-sun arm, reads the same three the dynamic sun
// does: Ldynamic_dir (u_sunDir), Ldynamic_color (u_sunColor) and the same
// Ldynamic_color.w the light model is handed (u_sunSpec), which
// r4_rendertarget_phase_combine.cpp:306 feeds from the sun.
uniform vec4 u_sunDir;
uniform vec4 u_sunColor;
uniform vec4 u_sunSpec;
// o.sunstatic (r4.cpp:279), the port's stand-in for the reference's
// USE_R2_STATIC_SUN compile-time switch. It picks the xmaterial lobe id
// (combine_1.ps:111) and it is what r4_R_render.cpp:303 keys on to kill the
// dynamic sun, i.e. the C++ skips the accum_sun_near draw in that mode, so
// exactly one of the two arms below runs.
uniform vec4 u_sunStatic;

// common.h:17-18, xmaterial = float(1.0h/4.h) under USE_R2_STATIC_SUN.
const float XMATERIAL = 0.25;

// anomaly_shaders.h:9
const vec3 LUMINANCE = vec3(0.2125, 0.7154, 0.0721);

// game_unpacked/shaders/r3/srgb.h:7-53
float SRGBToLinearF(float x) { return pow(max(0.0, x), 2.2); }
vec3 SRGBToLinearC(vec3 x) { return vec3(SRGBToLinearF(x.r), SRGBToLinearF(x.g), SRGBToLinearF(x.b)); }
float LinearTosRGBF(float x) { return pow(max(0.0, x), 0.45454545); }
vec3 LinearTosRGB(vec3 x) { return vec3(LinearTosRGBF(x.r), LinearTosRGBF(x.g), LinearTosRGBF(x.b)); }

// lmodel.h:110-176 compute_lighting, the non-ES_PSEUDO_PBR branch, byte for byte
// the copy accum_sun_near_ps.sc and accum_base_ps.sc carry. It is repeated here
// rather than shared because the static sun is the one arm the accumulator family
// does not own: the reference compiles it into combine_1 (combine_1.ps:108-119),
// not into accum_sun_near.
//
// The return is vec3, not the reference's float4, and that is not a loss: the
// reference's own float4 is `float4(light.rgb, 0)` (lmodel.h:175) - the specular
// has already been folded into .rgb at :173, so the .w is a hardcoded zero
// everywhere in the chain. The sibling port keeps the same split, and the float4
// that reaches the caller is rebuilt by plight_infinity below exactly as
// accum_sun_near_ps.sc:60 does.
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

    // lmodel.h:166-175, the reference's own order and its own final fold: the
    // colour is the diffuse lobe premultiplied by the albedo, the specular is added
    // on top tinted by the metal mask, and the alpha is the literal 0 of
    // `return float4(light.rgb, 0)` - the reference kept the specular in a .w only
    // until :173 folded it into the colour. Reading the pair as a plain sum is the
    // same value.
    return diffuse * albedo + specular * metaltint;
}

// lmodel.h:178-188 plight_infinity: L = -normalize(light_direction) with
// light_direction = Ldynamic_dir, V = -normalize(pnt) with pnt the view-space
// position. combine_1.ps:114 hands it P.xyz and N.xyz; the .w of the two float4s
// is not read by the lobe.
//
// float4 return, 1:1 with lmodel.h:178 and with the sibling port
// accum_sun_near_ps.sc:52. The .w is NOT a shadow or visibility term: it is
// compute_lighting's own zero, lmodel.h:175 `return float4(light.rgb, 0)` - the
// specular is folded into .rgb one line earlier at :173
// (`light.rgb += light.www * metaltint`) and the alpha is then hardcoded to 0. So
// the .w is provably constant and carrying it is what the reference does; the
// static sun at :181 multiplies this by a float4 (combine_1.ps:114
// `L += float4(..., 0) * plight_infinity(...)`) and a vec3 here makes that product
// ill-typed, which shaderc reports as "could not create assignment" on the
// assignment rather than as a type error.
//
// The light vector is called Ldir, not L: main() below holds the accumulator in a
// `vec4 L` (combine_1.ps:91 calls it L too). That rename is deliberate and matches
// accum_sun_near_ps.sc's own local - it is not the cause of the parse failure
// above, but it keeps the two Ls from being confusable.
float4 plight_infinity(float m, vec3 pnt, vec3 normal, vec4 c_tex, vec3 light_direction)
{
    vec3 N = normalize(normal);
    vec3 V = -normalize(pnt);
    vec3 Ldir = -normalize(light_direction);

    return float4(compute_lighting_lmodel(N, V, Ldir, c_tex, m, u_sunSpec.x), 0.0);
}

void main()
{
    vec2 tc = v_texcoord0;
    vec4 D = texture2D(s_diffuse, tc);
    vec3 P = texture2D(s_position, tc).xyz;
    vec4 G = texture2D(s_gbuf, tc);

    // Nothing wrote the position G-buffer here, i.e. this is sky or cloud: they
    // only ever target attachment 0, so attachment 1 keeps the clear value and
    // P stays 0 (see bgfxHDR::BindScene). Their radiance is already final, so
    // the reference never lights them either - the AXR sky is resolved by the
    // combine's sky blend (combine_1.ps:204) on top of the fogged scene, and in
    // this port it is the sky pass that draws them into the G-buffer, so the
    // resolve has to hand the value through unchanged.
    //
    // This is also the mask the reference applies with the stencil instead
    // (phase_combine.cpp:178, D3DCMP_LESSEQUAL, 0x01 - "stencil should be >= 1",
    // which the accumulator passes wrote at r4_rendertarget_phase_accumulator.cpp
    // :53): a pixel no G-buffer writer touched contributes to neither the
    // accumulator nor the ambient, so the three accumulator programs zero
    // themselves out here too and only this early-out is left.
    if (dot(P, P) < 1e-6)
    {
        gl_FragColor = vec4(D.rgb, 1.0);
        return;
    }

    // gbuffer_stage.h:83-93 - the two channels of the packed position attachment.
    // combine_1.ps:106 `float mtl = P.w` and :87 `float4 N = float4(gbd.N, gbd.hemi)`;
    // only mtl is still needed here, by the static sun's sun_occ and lobe id.
    vec3 N = gbuf_unpack_normal(G.xy);
    float mtl = gbuf_unpack_mtl(G.w);

    // combine_1.ps:91, the accumulator tap at the plain I.tc0 - no distort offset,
    // that lives in combine_2_naa.ps:72-87. This is the whole of the reference's
    // "L" at this point: the sun lobe of accum_sun_near.ps and every point / spot
    // volume accum_point / accum_spot added into the same rt_Accumulator
    // (r4_R_lights.cpp:191-209, :248-271).
    vec4 L = texture2D(s_accumulator, tc);

    // combine_1.ps:108-119, the static sun. It is the `#ifdef USE_R2_STATIC_SUN`
    // arm of the pass, and the reference reaches it with o.sunstatic set - the
    // same switch that makes r4_R_render.cpp:303 kill the dynamic sun, so the C++
    // submits accum_sun_near_ps only in the other mode and the two arms are
    // mutually exclusive exactly as they are in the reference.
    //   sun_occ = P.w*2   the packed mtl-or-sun channel, scaled by 2
    //   mtl = xmaterial   the lobe id override, sun only
    //   L += float4(SRGBToLinear(D.rgb * Ldynamic_color.rgb * sun_occ), 0)
    //            * plight_infinity(mtl, P.xyz, N.xyz, D.xyzw, Ldynamic_dir);
    if (u_sunStatic.x > 0.5)
    {
        float sun_occ = mtl * 2.0;
        L += vec4(SRGBToLinearC(D.rgb * u_sunColor.rgb * sun_occ), 0.0) * plight_infinity(XMATERIAL, P, N, D, u_sunDir.xyz);
    }

    // combine_1.ps:161, `L.rgb += L.a * SRGBToLinear(D.rgb)` - the emissive
    // "illum in alpha" term - is deliberately NOT ported, and the omission is
    // exact rather than a simplification: the accumulator alpha is zero in the
    // reference. phase_accumulator clears rt_Accumulator to {0,0,0,0}
    // (r4_rendertarget_phase_accumulator.cpp:37-38) and the emissive geometry pass
    // that would have written it is commented out in the same file at :41-51, so
    // no R4 build ever produces a non-zero L.a here. The port's accumulators write
    // their own alpha (accum_sun_near.ps:32 returns light.w, which plight_infinity
    // sets to 0; accum_base.ps:88 returns Ldynamic_color * light * s * lightmap, a
    // per-light spec factor, not illum), so porting the line would inject a term
    // the reference does not have.

    // combine_1.ps:166-183, the hemisphere. hmodel() itself and the
    // `hdiffuse *= occ` at :183 both run in hmodel_ps.sc, into s_ambient, so what
    // arrives here is already the reference's finished hdiffuse - the same value
    // the reference has in its local at the sum.
    vec3 hdiffuse = texture2D(s_ambient, tc).rgb;

    // combine_1.ps:187-188, the sum and the gamma:
    //     float3 color = L.rgb + hdiffuse.rgb;
    //              color = LinearTosRGB(color);
    // The bgfx post chain expects the same encoding at this point - the combine
    // hands the value to tonemap(), whose first act is SRGBToLinear - so the
    // resolve closes the same round trip the reference does.
    gl_FragColor = vec4(LinearTosRGB(L.rgb + hdiffuse), 1.0);
}
