// AXR r3/model_def_lq.vs - the FORWARD vertex stage for blended models, 1:1.
//
// Reference chain (archive_sourse/Layers/xrRenderPC_R4/blender_deffer_model.cpp):
//
//   :59-61   BOOL bForward = FALSE;
//            if (oBlend.value && oAREF.value<16)  bForward = TRUE;
//            if (oStrictSorting.value)             bForward = TRUE;
//   :63-76   if (bForward) {
//                case 0: case 1:
//                  vsname = psname = "model_def_lq";
//                  C.r_Pass(vsname, psname, TRUE, TRUE, FALSE, TRUE,
//                           D3DBLEND_SRCALPHA, D3DBLEND_INVSRCALPHA,
//                           TRUE, oAREF.value);
//
// iElement 0 is SE_R2_NORMAL_LQ and 1 is SE_R2_NORMAL_HQ - both spell the SAME
// pair here, which is why there is one model_def_lq and not a low/high pair.
// The aBoolean flags in that r_Pass call are (bSelected, bDefault,
// bNoLighting=FALSE, bStrictSorting=TRUE): the pass is lit by the shader (so
// calc_model_lq_lighting below is live, not the G-buffer path's placeholder),
// it is alpha-tested against oAREF, and it is strict-sorted.
//
// The four SKIN_x specialisations are the same device as
// deffer_model_flat_vs.sc carries for the deferred pair: one source, one
// #ifdef per bone-weight count, compiled once per define. The port's model
// path is the vertHW_1W..4W streams (bgfxSkinLayoutGet,
// bgfxRenderCompat.cpp), so the modes are SKIN_0..SKIN_3 here too; the
// reference's SKIN_4 block (:61-65) has no port counterpart because the port's
// skeleton path tops out at 4 weights.
#if !defined(SKIN_0) && !defined(SKIN_1) && !defined(SKIN_2) && !defined(SKIN_3)
#error model_def_lq_vs.sc requires exactly one of SKIN_0 / SKIN_1 / SKIN_2 / SKIN_3
#endif

// $input follows the define, for the same reason and with the same four layouts
// as deffer_model_flat_vs.sc:29-35 - the vertex streams differ per mode.
#if defined(SKIN_1)
$input a_position, a_normal, a_texcoord0, a_texcoord2
#elif defined(SKIN_2) || defined(SKIN_3)
$input a_position, a_normal, a_tangent, a_bitangent, a_texcoord0, a_texcoord2
#else
$input a_position, a_normal, a_texcoord0
#endif
$output v_texcoord0, v_color0, v_fog
#include <bgfx_shader.sh>

uniform vec4 u_bones[255];

// L_material - r2/common.h:56 `uniform half4 L_material; // 0,0,0,mid`.
// calc_model_lq_lighting (r2/common.h:87) needs .x (the hemi weight) and .y
// (the sun weight). R4 fills the whole vector per object in
// r4.h:269-288 apply_lmaterial():
//     RCache.hemi.set_material(o_hemi, o_sun, 0, (mtl+.5f)/4.f);
// with, r4.h:264-266,
//     o_hemi = 0.75f*LT.get_hemi();
//     o_sun  = 0.75f*LT.get_sun();
// and CROS_impl's unscaled get_hemi()/get_sun() are 1.0, so the reference's
// effective .x/.y are 0.75/0.75. The port has no per-object o_hemi/o_sun
// (port/bgfxCROS.h carries the hemi CUBE only), so .xy is bound to those
// constants - the reference's own value for an object at the default light
// balance, not an approximation of a different one. .w is xmaterial
// (r2/common.h:47), unused by this pair.
uniform vec4 u_lMaterial;

// L_ambient - r2/common.h:18 `uniform half4 L_ambient; // .w = skynbox-lerp-factor`.
uniform vec4 u_ambient;
// L_hemi_color / L_sun_color / L_sun_dir_w - r2/common.h, the globals the
// common_functions.h helpers below read. The port binds the environment
// descriptor's copies under these names (bgfxHDR.cpp u_hemiColor / u_sunColor,
// u_sunDirW for the world-space sun direction the reference names L_sun_dir_w).
uniform vec4 u_hemiColor;
uniform vec4 u_sunColor;
uniform vec4 u_sunDirW;
// fog_plane - the cl_fog_plane binder behind calc_fogging (r2/common.h:72),
// the same uniform name wmark_vs.sc / particle_vs.sc use.
uniform vec4 u_fogPlane;

// common_functions.h:109 unpack_normal() - the D3DCOLOR 2*v-1 form.
vec3 unpack_normal(vec3 v)
{
    return 2.0 * v - 1.0;
}

// common_functions.h:84-87, the three lighting helpers verbatim:
//
//     float calc_fogging   ( float4 w_pos ) { return dot(w_pos,fog_plane); }
//     float3 calc_sun_r1   ( float3 norm_w ) { return L_sun_color*saturate(dot((norm_w),-L_sun_dir_w)); }
//     float3 calc_model_hemi_r1 ( float3 norm_w ) { return max(0,norm_w.y)*L_hemi_color; }
//     float3 calc_model_lq_lighting ( float3 norm_w )
//     { return L_material.x*calc_model_hemi_r1(norm_w) + L_ambient + L_material.y*calc_sun_r1(norm_w); }
//
// (common_functions.h:94-107 in game_unpacked/shaders/r3, :85-87 in r2 - the two
// trees carry the same three helpers at shifted line numbers.)
float calc_fogging(vec4 w_pos)
{
    return dot(w_pos, u_fogPlane);
}

vec3 calc_sun_r1(vec3 norm_w)
{
    return u_sunColor * saturate(dot(norm_w, -u_sunDirW));
}

vec3 calc_model_hemi_r1(vec3 norm_w)
{
    return max(0.0, norm_w.y) * u_hemiColor;
}

vec3 calc_model_lq_lighting(vec3 norm_w)
{
    return u_lMaterial.x * calc_model_hemi_r1(norm_w) + u_ambient
         + u_lMaterial.y * calc_sun_r1(norm_w);
}

void main()
{
    vec4 m0;
    vec4 m1;
    vec4 m2;

    /////////////////////////////////////////////////////////////////////////
    // skinning_0..3 (skin.h) - identical to deffer_model_flat_vs.sc:63-134,
    // which is the same reference block; the differences between the two
    // reference vertex stages are all AFTER this point. Each leaves the three
    // blended rows of the bone transform in m0/m1/m2.
#ifdef SKIN_0
    // skin.h:64  int mid = v.N.w * 255 + 0.3;  (a_normal.w, the vertHW_1W
    // D3DCOLOR alpha byte, FSkinned.cpp:83)
    int i = int(a_normal.w * 255.0 + 0.3);
    m0 = u_bones[i + 0];
    m1 = u_bones[i + 1];
    m2 = u_bones[i + 2];
#endif

#ifdef SKIN_1
    // skin.h:139 float w = v.N.w;  and :129/:133 the two slots in the z/w of
    // the texcoord (FSkinned.cpp:136-137), then :140-144 the row-wise lerp.
    float w = a_normal.w;
    int i0 = int(a_texcoord2.x);
    int i1 = int(a_texcoord2.y);
    m0 = u_bones[i0 + 0] + (u_bones[i1 + 0] - u_bones[i0 + 0]) * w;
    m1 = u_bones[i0 + 1] + (u_bones[i1 + 1] - u_bones[i0 + 1]) * w;
    m2 = u_bones[i0 + 2] + (u_bones[i1 + 2] - u_bones[i0 + 2]) * w;
#endif

#ifdef SKIN_2
    // skin.h:175-177 the weights (NORMAL/TANGENT alpha, the third is what is
    // left), :161/:165/:169 the three slots - the third rides in the BINORMAL
    // D3DCOLOR alpha (FSkinned.cpp:190) - and :178-188 the accumulation.
    float w0 = a_normal.w;
    float w1 = a_tangent.w;
    float w2 = 1.0 - w0 - w1;
    int i0 = int(a_texcoord2.x);
    int i1 = int(a_texcoord2.y);
    int i2 = int(a_bitangent.w * 255.0 + 0.3);
    m0 = u_bones[i0 + 0] * w0 + u_bones[i1 + 0] * w1 + u_bones[i2 + 0] * w2;
    m1 = u_bones[i0 + 1] * w0 + u_bones[i1 + 1] * w1 + u_bones[i2 + 1] * w2;
    m2 = u_bones[i0 + 2] * w0 + u_bones[i1 + 2] * w1 + u_bones[i2 + 2] * w2;
#endif

#ifdef SKIN_3
    // skin.h:225-228 the four weights (NORMAL/TANGENT/BINORMAL alpha, the
    // fourth the remainder) and :209/:217 the four indices out of the one
    // packed D3DCOLOR (FSkinned.cpp:275 color_rgba(index0..3)), whose memory
    // bytes are B,G,R,A - hence the (index3,index2,index1,index0) read order
    // and the .zyx/.y/.x/.w reordering the reference does at :209.
    float w0 = a_normal.w;
    float w1 = a_tangent.w;
    float w2 = a_bitangent.w;
    float w3 = 1.0 - w0 - w1 - w2;
    int i0 = int(a_texcoord2.z * 255.0 + 0.3);
    int i1 = int(a_texcoord2.y * 255.0 + 0.3);
    int i2 = int(a_texcoord2.x * 255.0 + 0.3);
    int i3 = int(a_texcoord2.w * 255.0 + 0.3);
    m0 = u_bones[i0 + 0] * w0 + u_bones[i1 + 0] * w1 + u_bones[i2 + 0] * w2 + u_bones[i3 + 0] * w3;
    m1 = u_bones[i0 + 1] * w0 + u_bones[i1 + 1] * w1 + u_bones[i2 + 1] * w2 + u_bones[i3 + 1] * w3;
    m2 = u_bones[i0 + 2] * w0 + u_bones[i1 + 2] * w1 + u_bones[i2 + 2] * w2 + u_bones[i3 + 2] * w3;
#endif

    /////////////////////////////////////////////////////////////////////////
    // The shared _main() body (r3/model_def_lq.vs:23-41).

    // :27  float4  pos     = v.P;
    // skin.h:52 u_position() is the identity on the reference too (the object
    // streams are FLOAT4, FSkinned.cpp:60), and a_position is POSITION only,
    // so the .w is spelled here.
    vec4 pos = vec4(a_position, 1.0);
    // skin.h:71-81 skinning_pos() - the same three blended rows as the deferred
    // stage drives (deffer_model_flat_vs.sc:146).
    vec3 sk = vec3(dot(m0, pos), dot(m1, pos), dot(m2, pos));

    // :28  float3 pos_w = mul(m_W, pos);  - the WORLD position. Only the fog
    // term below reads it (:34).
    vec3 pos_w = (u_model[0] * vec4(sk, 1.0)).xyz;

    // :29  float3 norm_w = normalize(mul(m_W, v.N));
    // The normal takes the same bone rows and the same model matrix as the
    // position, and is normalized here in the vertex stage - unlike the deferred
    // deffer_model_flat.vs, which leaves the normalization to the pixel stage
    // (:163-165 vs this line). The .zyx on the attribute is the same D3DCOLOR
    // byte order skin.h:86 documents.
    vec3 norm_w = normalize((mat3)u_model[0] * vec3(dot(m0.xyz, unpack_normal(a_normal.xyz.zyx)),
                                                   dot(m1.xyz, unpack_normal(a_normal.xyz.zyx)),
                                                   dot(m2.xyz, unpack_normal(a_normal.xyz.zyx))));

    // :31  o.hpos = mul(m_WVP, pos);
    // m_WVP is proj*view*model, which is u_modelViewProj. The skinned position
    // is what goes in, exactly as the deferred pair does.
    gl_Position = mul(u_modelViewProj, vec4(sk, 1.0));

    // :32  o.tc0 = v.tc.xy;  // copy tc
    v_texcoord0 = a_texcoord0;

    // :33  o.c0 = calc_model_lq_lighting(norm_w);
    // The reference member is float3 (COLOR0); the bgfx varying is a float4, so
    // the alpha has no counterpart here and is left at whatever the pixel stage
    // reads - it does not read it (model_def_lq.ps:17 `float3 light = I.c0;`),
    // and alpha is recomputed there from the base texture.
    v_color0 = vec4(calc_model_lq_lighting(norm_w), 0.0);

    // :34  o.fog = saturate(calc_fogging(float4(pos_w, 1)));
    // :36-38 the SSFX_FOG override is NOT reproduced: SSFX_FOG is not defined
    // for this pass, so in R4 the line compiles out too.
    v_fog = saturate(calc_fogging(vec4(pos_w, 1.0)));
}