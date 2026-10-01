// AXR r3/accum_spot_normal_nomsaa.ps - the MSAA-suffix variant of the base accumulator. This is the
// whole of the reference file:
//
// #undef MSAA_OPTIMIZATION
// #include "accum_spot_normal.ps"
//
// The body below is accum_spot_normal_ps.sc - the port of the file this wrapper includes - byte for
// byte. The wrapper changes no statement: it flips MSAA_OPTIMIZATION (and, for
// the _msaa0.._msaa7 forms, ISAMPLE) at preprocess time, and this port draws
// single-sampled everywhere, which is the configuration MSAA_OPTIMIZATION = 0 selects.
// R4's own blender_* C++ names the suffixed file per element and per MSAA state, so
// the file NAMES are half of the contract with the recorder even though the bodies
// are identical - see accum_spot_normal_ps.sc for the per-class note.
//
// AXR r3/accum_spot_normal.ps - spot light, shadowed, with a lightmap AND the lightmap xform.
//
// The entire reference file:
//
// #define USE_LMAP
// #define USE_LMAPXFORM
// #define USE_SHADOW
// 
// #include "accum_base.ps"
//
// accum_base.ps is the shared body of the six convex-light classes; this port
// ships it as accum_base_ps.sc, and this file is that body verbatim under the name
// the recorder passes to C.r_Pass for this class (accum_spot.cpp SE_L_NORMALS). The defines in the
// wrapper - USE_SHADOW, USE_LMAP, USE_LMAPXFORM - are compile-time PERMUTATIONS of
// that one body in R4: USE_SHADOW adds the shadow-map lookup (shadow.h's
// shadow_hw / cheap_reject), USE_LMAP takes the hemi and the sun-occlusion terms
// from the level lightmap instead of the G-buffer, USE_LMAPXFORM applies the
// lightmap-space transform. They are folded into the one ported body here
// because bgfx compiles one program per .sc file and the port has a single
// sampled-light implementation; the differences are recorded in the body
// (accum_base_ps.sc) and in the report.
//
$input v_texcoord0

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

    float glossiness = exp2(pow(gloss, 1.5) * 14.0);
    float specular = pow(NdotH, glossiness) * (glossiness + 2.0 / 8.0) * saturate(4.0 * NdotL);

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
            // SE_L_NORMAL / SE_L_FULLSIZE (accum_spot.cpp:134-138):
            // accum_base.ps:62-66, PS = mul(m_shadow, P4) then s = shadow(PS).
            // P here is the view-space G-buffer position, the same space P4 is
            // (accum_base.ps:44 builds P4 out of the unpacked view-space P), so
            // the matrix applies directly. One hand-rolled tap instead of the
            // reference's PCSS - the atlas texel budget is per-spot, not per-sun.
            if (lparam.z > 0.5)
            {
                vec4 spotPS = mul(u_spotShadow[i], vec4(P, 1.0));
                vec3 spotTc = spotPS.xyz / spotPS.w;
                spotS = step(spotTc.z, texture2D(s_spotSmap, spotTc.xy).r);
            }
        }
        // POINT needs no test: du_sphere (accum_point_geom.cpp) scaled by range
        // (light.cpp:270-276) is the ball of radius range, which is exactly the
        // region where att is non-zero, so the geometry and the attenuation
        // describe the same solid and the shader is free of it.

        dynamic += plight_local(P, N, alb_gloss, LdynPos, LdynColor, lobeMtl) * spotS;
    }

    gl_FragColor = vec4(dynamic, 1.0);
}