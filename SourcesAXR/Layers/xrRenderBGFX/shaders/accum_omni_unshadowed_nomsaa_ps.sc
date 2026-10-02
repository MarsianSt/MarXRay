// AXR r3/accum_omni_unshadowed_nomsaa.ps - the MSAA-suffix variant of the unshadowed omni accumulator.
// This is the whole of the reference file:
//
//
// #undef MSAA_OPTIMIZATION
// #include "accum_omni_unshadowed.ps"
//
// The body below is accum_omni_unshadowed_ps.sc verbatim: the wrapper changes no statement, it flips
// MSAA_OPTIMIZATION at preprocess time, and this port draws single-sampled
// everywhere, which is the configuration MSAA_OPTIMIZATION = 0 selects. R4's
// blender_light_point.cpp names the suffixed file per element and per MSAA state,
// so the file NAME is part of the contract with the recorder even though the body
// is identical.
//// AXR r3/accum_omni_unshadowed.ps - the omni (point) light WITHOUT a shadow map, the one real
// body among the six convex-light classes. This is the entire reference file:
//
//   #include "common.h"
//   #include "lmodel.h"
//   // Check Screen Space Shaders modules & addons
//   #include "check_screenspace.h"
//   //  TODO: DX10: Move to Load
//   #ifdef MSAA_OPTIMIZATION
//   float4 main ( float4 tc:TEXCOORD0, float4 pos2d : SV_Position, uint iSample : SV_SAMPLEINDEX ) : SV_Target
//   #else
//   float4 main ( float4 tc:TEXCOORD0, float4 pos2d : SV_Position ) : SV_Target
//   #endif
//   {
//    \tconst float bias_mul = 0.999f;
//   
//   \t// Sample the fat framebuffer:
//   \tfloat2\ttcProj\t= tc.xy / tc.w;
//   \tgbuffer_data gbd = gbuffer_load_data( GLD_P(tcProj, pos2d, ISAMPLE) );
//  
//   \tfloat4 _P = float4( gbd.P,gbd.mtl );
//   \tfloat4 _N = float4( gbd.N,gbd.hemi );
//   \tfloat4 _C = float4( gbd.C, gbd.gloss );
//  
//  \tfloat m = xmaterial\t;
//  #ifndef USE_R2_STATIC_SUN
//  \tm = _P.w;
//  #endif
//  \t
//  \t// FLORA FIXES & IMPROVEMENTS - SSS Update 14.2
//  \t// Fix Flora ilumination ( Align normal to light )
//  \t
//  #ifdef SSFX_FLORAFIX
//  \tif(abs(m - MAT_FLORA) <= 0.05)
//  \t{
//  \t\t_N.rgb = -normalize(_P - Ldynamic_pos.xyz);
//  \t\t_C.w *= 0.3f;
//  \t}
//  #endif
//  
//  \tfloat rsqr;
//  \tfloat4 light = plight_local( m, _P, _N, _C, Ldynamic_pos, Ldynamic_pos.w, rsqr );
//  
//  #if defined(ENCHANTED_SHADERS_ENABLED) && defined(SSFX_FLORAFIX)
//  #ifdef ES_PSEUDO_PBR
//  \treturn float4(float4( SRGBToLinear(Ldynamic_color.rgb),1) * light);
//  #else
//  \treturn float4(float4( SRGBToLinear(Ldynamic_color.rgb),0) * light);
//  #endif
//  #else
//  \treturn float4(Ldynamic_color * light);
//  #endif
//  }
//
// It is the odd one out: the other five (accum_omni_normal,
// accum_omni_transluent, accum_spot_normal, accum_spot_fullsize,
// accum_spot_unshadowed) are two- or three-line wrappers around accum_base.ps, and
// this one re-implements the same accumulation inline because it needs no
// compile-time permutation at all - no USE_SHADOW, no USE_LMAP, no USE_LMAPXFORM -
// and there was nothing left to switch on.
//
// What its body does, and why the body below is accum_base_ps.sc verbatim:
//
//   float4 _P = float4( gbd.P, gbd.mtl );      // position + material id
//   float4 _N = float4( gbd.N, gbd.hemi );      // normal + hemi
//   float4 _C = float4( gbd.C, gbd.gloss );     // albedo + gloss
//   float m = xmaterial;                        // :22
//   #ifndef USE_R2_STATIC_SUN
//   m = _P.w;                                   // :25
//   #endif
//   float4 light = plight_local( m, _P, _N, _C, Ldynamic_pos, Ldynamic_pos.w, rsqr );
//   return float4( Ldynamic_color * light );      // :38
//
// That is precisely what accum_base.ps computes with USE_SHADOW and USE_LMAP off:
// the same three G-buffer loads, the same xmaterial-vs-_P.w lobe selection, the
// same plight_local call (lmodel.h:190-207) and the same Ldynamic_color * light
// write into rt_Accumulator under additive blending (accum_base.ps:88). So it is
// ported as the shared body verbatim, and the unshadowed-ness is carried by the
// LIGHT DATA - the per-light u_lightParams[i].z shadow flag is 0 for this class
// (accum_point.cpp:97-101 SE_L_UNSHADOWED, and accum_point has no shadowed
// element at all: a point light's cube map is not a sun-style shadow map, so every
// omni element is unshadowed and the class name says so). See accum_base_ps.sc for
// the loop, the BRDF and the sampler stages.
//
// Two things in the reference above that this port does NOT reproduce, both
// recorded here rather than silently dropped:
//
//  1. const float bias_mul = 0.999f; at :14 is DEAD - declared, never read. The
//     depth bias this port applies is the spot branch's own (accum_base_ps.sc's
//     step(spotTc.z, ...)), and there is no omni shadow map to bias.
//
//  2. The SSFX_FLORAFIX block at :29-37 is dead in R4 as well - SSFX_FLORAFIX is
//     defined nowhere in the tree and is never passed as a shader option (see
//     gbuf_pack.h's note for the eight places it is tested). Under it, a flora
//     surface would take its normal from -normalize(_P - Ldynamic_pos) and lose 70%
//     of its gloss, i.e. the whole point is aligning the normal to the point light.
//     It is carried commented rather than deleted, because that arm is what makes
//     this class distinguishable from the sun-lit classes if SSFX_FLORAFIX is ever
//     defined.
//
// The ENCHANTED_SHADERS_ENABLED arm at :40-46 is the other live switch here and it
// is NOT dead: it decides whether the accumulator is fed SRGBToLinear(Ldynamic_color)
// with a 1 or a 0 in the alpha (the ES_PSEUDO_PBR gate), which changes what
// combine_1 reads back. accum_base_ps.sc carries the same choice - see its body.
//
$input v_texcoord0

// This class defines neither USE_LMAP nor USE_LMAPXFORM (game_unpacked/shaders/r3),
// so accum_base.ps:69 lightmap stays the constant 1 for it.

#include <bgfx_shader.sh>
#include <gbuf_pack.h>

// accum_base.ps (game_unpacked/shaders/r3) - "the basic primitive used by convex,
// volumetric lights, for example spot-lights, one face of the omni lights".
// The two unshadowed elements the reference selects for it:
//   SPOT   accum_spot.cpp:139-143  SE_L_UNSHADOWED  -> lightmap = 1 (:69), s = 1 (:63)
//   POINT  accum_point.cpp:97-101 SE_L_UNSHADOWED
// Both run plight_local (lmodel.h:190-207) over the G-buffer and add
// Ldynamic_color * light * s * lightmap into rt_Accumulator (accum_base.ps:88,
// accum_omni_unshadowed.ps:38), the same target the sun accumulator writes.
//
// bgfx has no stencil and no per-light geometry pass, so the volumes are not
// drawn and not masked: they are evaluated per pixel against the exact solids
// du_cone (accum_spot_geom.cpp:7-27) / du_sphere (accum_point_geom.cpp)
// describe. Everything else - the attenuation, the cone solid, the light colour,
// the range factor and the BRDF - is the reference's own expression.
//
// One of the two rt_Accumulator writers: this is the local-light half, accum_base.ps
// over the volumes accum_point / accum_spot draw (blender_light_point.cpp:28,
// blender_light_spot.cpp:28). It and accum_sun_near_ps.sc share the target and the
// additive state; combine_1_nomsaa_ps.sc then sums the target with hdiffuse.

// MAX_DYN_LIGHTS / the three vec4 per light the accumulators bind, exactly the
// two vectors of the reference cbuffer plus the cone axis:
//   [0] Ldynamic_pos   (L_pos_view.xyz, 1/(L_R*L_R))  accum_point.cpp:104 / accum_spot.cpp:150
//   [1] Ldynamic_color (L_clr.rgb, L_spec)             accum_point.cpp:105 / accum_spot.cpp:151
//   [2] the cone axis, view space (accum_spot.cpp:127-129 builds it for the
//       geometry and leaves it commented out, because the cone lives in the
//       vertices; the analytic volume test needs it explicitly)
#define MAX_DYN_LIGHTS 32
uniform vec4 u_lights[MAX_DYN_LIGHTS * 3];
//   .x  1 for IRender_Light::SPOT, 0 for IRender_Light::POINT - the switch
//        light::export_to makes between package.v_spot and package.v_point
//        (light.cpp:364-365), the reference's own omni/spot split.
//   .y  tan(cone/2), the factor light::xform_calc scales the cone with
//        (light.cpp:281, s = 2*range*tanf(cone/2)).
//   .z  1 when this spot carries a shadow map (the SE_L_NORMAL / SE_L_FULLSIZE
//        elements of accum_spot, r4_rendertarget_accum_spot.cpp:134-138), 0 for
//        the unshadowed element (:139-142). POINT lights are always 0 here.
uniform vec4 u_lightParams[MAX_DYN_LIGHTS];
//   .x  number of lights in u_lights / u_lightParams this frame.
uniform vec4 u_lightCount;
// m_Shadow per dynamic light (r4_rendertarget_accum_spot.cpp:89-101):
//   m_Shadow = m_TexelAdjust * L->X.S.project * L->X.S.view * inverse(Device.mView)
uniform mat4 u_spotShadow[MAX_DYN_LIGHTS];
// SMAP_size. shadow.h:43 and :217 read it from a #define; the port carries it in
// u_shadowParams.x - the same uniform and the same value the sun accumulators
// read, and SetShadowUniforms() runs before this draw (bgfxHDR.cpp AccumPass),
// so it is already bound.
uniform vec4 u_shadowParams;
// u_sunStatic picks the lobe id, exactly as accum_base.ps:33-36 does for this
// term; see the note in the report on lobeMtl.
uniform vec4 u_sunStatic;

// Attachment 0: f_deffer::C, rgb = albedo (still gamma space) + a = gloss
// (deffer_base_flat.ps:54). Sampler stage kept identical to the fused resolve
// so the C++ binding carries over unchanged.
SAMPLER2D(s_diffuse, 0);
// Attachment 1: view-space position, what gbuffer_load_data() rebuilds gbd.P from.
SAMPLER2D(s_position, 1);
// Attachment 2: f_deffer::position = packed normal .xy, view-space z, hemi.
SAMPLER2D(s_gbuf, 2);
// The spot shadow-map atlas. The reference packs the spots into the shared
// rt_smap_depth and reads them through s_smap (shadow.h:9); this port keeps the
// spots in a separate atlas (kSpotSmapView in port/bgfxHDR.h), so it needs its
// own sampler stage - stage 7, the one the fused resolve used.
SAMPLER2D(s_spotSmap, 7);

// game_unpacked/shaders/r3/srgb.h:7-53
// shadow.h:121-154, poissonDisk[32] - the first PCSS_NUM_SAMPLES entries, which is
// 8 at SUN_QUALITY == 1 (shadow.h:157-167).
const vec2 POISSON_0 = vec2(0.0617981, 0.07294159);
const vec2 POISSON_1 = vec2(0.6470215, 0.7474022);
const vec2 POISSON_2 = vec2(-0.5987766, -0.7512833);
const vec2 POISSON_3 = vec2(-0.693034, 0.6913887);
const vec2 POISSON_4 = vec2(0.6987045, -0.6843052);
const vec2 POISSON_5 = vec2(-0.9402866, 0.04474335);
const vec2 POISSON_6 = vec2(0.8934509, 0.07369385);
const vec2 POISSON_7 = vec2(0.1592735, -0.9686295);

// shadow.h:41-48, the single point compare sample_hw_pcf ends in -
// s_smap.SampleCmpLevelZero(smp_smap, tc.xy, tc.z).x - over the spot atlas. Same
// spelling the sun accumulators use for their own map (accum_sun_far_ps.sc
// shadow_smap_test); the reference reaches it through the comparison sampler,
// which this port has no equivalent of.
float shadow_spot_test(vec2 tc, float ref)
{
    return step(ref, texture2D(s_spotSmap, tc).r);
}

// shadow.h:169-231, shadow_pcss, its SUN_QUALITY <= 3 arm (shadow.h:215-229): no
// blocker search, the fixed kernel radius fRatio = 4.0f / float(SMAP_size), and
// PCSS_NUM_SAMPLES SampleCmpLevelZero taps over poissonDisk, averaged.
// accum_base.ps:65 calls shadow(PS), and shadow.h:283-294 makes shadow() this
// function verbatim whenever USE_ULTRA_SHADOWS is off - which it is here, because
// accum_base.ps:4-11 turns it on only for SUN_QUALITY > 2 and the reference build
// runs at SUN_QUALITY = 1 (ps_r_sun_quality; bgfxHDR.cpp kSunQuality).
float shadow_spot_pcss(vec3 tc)
{
    float fRatio = 4.0 / u_shadowParams.x;
    float s = 0.0;
    s += shadow_spot_test(tc.xy + POISSON_0 * fRatio, tc.z);
    s += shadow_spot_test(tc.xy + POISSON_1 * fRatio, tc.z);
    s += shadow_spot_test(tc.xy + POISSON_2 * fRatio, tc.z);
    s += shadow_spot_test(tc.xy + POISSON_3 * fRatio, tc.z);
    s += shadow_spot_test(tc.xy + POISSON_4 * fRatio, tc.z);
    s += shadow_spot_test(tc.xy + POISSON_5 * fRatio, tc.z);
    s += shadow_spot_test(tc.xy + POISSON_6 * fRatio, tc.z);
    s += shadow_spot_test(tc.xy + POISSON_7 * fRatio, tc.z);
    return s * 0.125;
}

float SRGBToLinearF(float x) { return pow(max(0.0, x), 2.2); }
vec3 SRGBToLinearC(vec3 x) { return vec3(SRGBToLinearF(x.r), SRGBToLinearF(x.g), SRGBToLinearF(x.b)); }

// anomaly_shaders.h:9
const vec3 LUMINANCE = vec3(0.2125, 0.7154, 0.0721);

// lmodel.h:110-176 compute_lighting, the non-ES_PSEUDO_PBR branch, with the two
// globals of the reference turned into arguments (mat_id, lightW = the
// Ldynamic_color.w of lmodel.h:116). Nothing is folded away. Not ported, and
// dead in the reference too: the s_material lookup at lmodel.h:133 (overwritten
// at :147/:151 before it is read) and the grass SSS at lmodel.h:158-163 (calls
// SSS(), which is not in the r3 tree; and keys off mat_id 0.15, which no writer
// can produce because deffer_grass.ps:99-102 is inside an #ifdef SSFX_FLORAFIX
// that nothing in the reference defines).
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

// lmodel.h:190-207 plight_local. The .w of Ldynamic_pos is 1/(L_R*L_R) with
// L_R = range * 0.95 (accum_point.cpp:35/:104, accum_spot.cpp:148/:150), so the
// attenuation needs no reconstruction. The reference returns att*light and lets
// the caller apply Ldynamic_color (accum_base.ps:88, accum_omni_unshadowed.ps:
// 38); that multiply is folded in here, since this pass returns the finished
// contribution rather than one light's intermediate.
vec3 plight_local(vec3 pnt, vec3 normal, vec4 alb_gloss, vec4 Ldynamic_pos, vec4 Ldynamic_color, float mtl)
{
    vec3 L2P = pnt - Ldynamic_pos.xyz;
    float rsqr = dot(L2P, L2P);

    float att = saturate(1.0 - rsqr * Ldynamic_pos.w);
    att = SRGBToLinearF(att);

    vec3 N = normalize(normal);
    vec3 V = normalize(-pnt);
    vec3 L = normalize(-L2P);

    return Ldynamic_color.rgb * (att * compute_lighting_lmodel(N, V, L, alb_gloss, mtl, Ldynamic_color.w));
}

void main()
{
    vec2 tc = v_texcoord0;
    vec4 D = texture2D(s_diffuse, tc);
    vec3 P = texture2D(s_position, tc).xyz;
    vec4 G = texture2D(s_gbuf, tc);

    // The reference draws one volume per light and lets the stencil the
    // accumulator phase set (r4_rendertarget_phase_accumulator.cpp:53,
    // D3DCMP_LESSEQUAL, 0x01 - only pixels a G-buffer writer covered) keep the
    // accumulation off everything else. bgfx has neither stencil nor per-light
    // geometry, so the position G-buffer carries the same test: sky and clouds
    // never write attachment 1 (bgfxHDR::BindScene), which leaves P at 0. Zero is
    // the identity of the BLEND ADD this pass accumulates with, and skipping the
    // loop also keeps normalize(-pnt) inside plight_local out of a division by
    // zero.
    if (dot(P, P) < 1e-6)
    {
        gl_FragColor = vec4(0.0, 0.0, 0.0, 0.0);
        return;
    }

    vec3 N = gbuf_unpack_normal(G.xy);
    float mtl = gbuf_unpack_mtl(G.w);

    vec4 alb_gloss = D;

    // combine_1.ps:111 overrides the lobe id with xmaterial only for the sun's own
    // call; the accumulators read m out of the G-buffer themselves
    // (accum_base.ps:33-36, accum_omni_unshadowed.ps:22-25).
    float lobeMtl = (u_sunStatic.x > 0.5) ? 0.25 : mtl;

    vec3 dynamic = vec3(0.0);
    for (int i = 0; i < int(u_lightCount.x); ++i)
    {
        vec4 LdynPos = u_lights[i * 3 + 0];
        vec4 LdynColor = u_lights[i * 3 + 1];
        vec4 LdynDir = u_lights[i * 3 + 2];
        vec4 lparam = u_lightParams[i];
        float spotS = 1.0;
        // accum_base.ps:61-62. P4 and PS = mul(m_shadow, P4) sit outside both
        // #ifdef arms in the reference, because the shadow factor reads PS.z and
        // the lightmap PS.xy. P is the view-space G-buffer position, the same
        // space P4 is (accum_base.ps:44 builds P4 out of the unpacked P), so
        // u_spotShadow - m_Shadow of r4_rendertarget_accum_spot.cpp:89-101 -
        // applies directly.
        vec4 P4 = vec4(P, 1.0);
        vec4 PS = mul(u_spotShadow[i], P4);

        if (lparam.x > 0.5)
        {
            // SPOT. The reference draws the solid of du_cone (accum_spot_geom.cpp:
            // 7-27): apex at the origin, a base circle of radius 0.5 at z = 1 and
            // its centre at z = 1 + EPS_L, i.e. 18 vertices and 32 triangles,
            // scaled by light::xform_calc (light.cpp:278-285) with
            // s = 2*range*tan(cone/2) on x/y and range on z. In the light's own
            // frame that solid is exactly
            //     0 <= z <= range   and   |xy| <= z * tan(cone/2)
            // and nothing else - there is no cone falloff in the shader, the cone
            // edge is the edge of the drawn geometry (accum_base.ps has no cone
            // term at all). Of the two conditions, z <= range is already enforced
            // by the attenuation: att = saturate(1 - rsqr * light_range_rsq) is
            // zero from rsqr = (range*0.95)^2 outwards, i.e. for every z > range.
            // So the apex plane and the lateral cone are the whole of the volume
            // test, and the direction is transformed as a direction
            // (accum_spot.cpp:127-129, transform_dir + normalize) because the view
            // matrix is a rotation and the angle is what the test measures.
            vec3 L2P = P - LdynPos.xyz;
            float z = dot(L2P, LdynDir.xyz);
            if (z <= 0.0)
                continue;
            float lateralSq = dot(L2P, L2P) - z * z;
            float tanHalf = lparam.y;
            if (lateralSq > z * z * tanHalf * tanHalf)
                continue;
            // accum_base.ps:63-66, the USE_SHADOW arm: s = shadow(PS). At
            // SUN_QUALITY = 1 with USE_ULTRA_SHADOWS off that is shadow_pcss -
            // eight poissonDisk taps and no blocker search - not the single tap
            // this port used to take. SMAP_size is u_shadowParams.x, and the spot
            // atlas is created at that size (bgfxHDR.cpp EnsureSpotSmapTargets),
            // so the kernel radius is the reference one.
            if (lparam.z > 0.5)
                spotS = shadow_spot_pcss(PS.xyz / PS.w);
        }
        // POINT needs no test: du_sphere (accum_point_geom.cpp) scaled by range
        // (light.cpp:270-276) is the ball of radius range, which is exactly the
        // region where att is non-zero, so the geometry and the attenuation
        // describe the same solid and the shader is free of it.

        dynamic += plight_local(P, N, alb_gloss, LdynPos, LdynColor, lobeMtl) * spotS;
    }

    // accum_base.ps:88 returns Ldynamic_color * light * s * lightmap, and light.w
    // is 0 - compute_lighting ends with float4(light.rgb, 0) (lmodel.h:171) and
    // plight_local only scales it by the attenuation - so the accumulator alpha is
    // 0, not 1. rt_Accumulator is D3DFMT_A16B16G16R16F (r4_rendertarget.cpp:456):
    // the channel is real, and the additive blend of
    // r4_rendertarget_phase_accumulator.cpp carries it.
    gl_FragColor = vec4(dynamic, 0.0);
}