// Skinned models: one source for the four vertHW_1W..vertHW_4W specialisations,
// exactly as the reference does it in
// game_unpacked/shaders/r3/deffer_model_flat.vs - one shared body plus a #ifdef
// block per bone-weight count (SKIN_0..SKIN_3, :43-57) picking skinning_0..
// skinning_3 from skin.h, all feeding the same eye-space position / normal /
// hemi cube. AXR compiles that single file once per define and
// bgfxShaderCompileFile takes the defines, so this is that one file.
// Nothing here reads a tangent frame: this is v2p_flat, which has no
// M1/M2/M3 and no RDrops. deffer_model_bump* owns the tangent-space variant.
//
// The reference splits the per-mode part into skinning_N() helpers and the rest
// into _main(); shaderc injects the $input attributes and the _varying_ struct
// inside main() only, so a helper function can reach neither. The per-mode part
// therefore becomes a block inside main() that leaves the three blended bone
// rows m0/m1/m2 behind, and the shared _main() body follows it in the same
// scope - the same shared/selected split, one scope level down.
#if !defined(SKIN_0) && !defined(SKIN_1) && !defined(SKIN_2) && !defined(SKIN_3)
#error deffer_model_flat_vs.sc requires exactly one of SKIN_0 / SKIN_1 / SKIN_2 / SKIN_3
#endif

// $input follows the define, because the vertex layouts differ per mode
// (bgfxSkinLayoutGet, bgfxRenderCompat.cpp:2514-2532): 1W has no index stream,
// 2W/3W carry two bone slots in the z/w of the texcoord and 4W four of them as a
// packed D3DCOLOR, while only 3W/4W have the TANGENT/BITANGENT D3DCOLORs. The
// pixel stage is mode independent - skin_ps.sc declares the same
// v_texcoord0/v_viewPos/v_viewNormal/v_hemi for all four - and a bgfx program
// only pairs stages whose attribute sets line up, so the define has to select
// the vertex inputs as well as the arithmetic.
#if defined(SKIN_1)
$input a_position, a_normal, a_texcoord0, a_texcoord2
#elif defined(SKIN_2) || defined(SKIN_3)
$input a_position, a_normal, a_tangent, a_bitangent, a_texcoord0, a_texcoord2
#else
$input a_position, a_normal, a_texcoord0
#endif
$output v_texcoord0, v_viewPos, v_viewNormal, v_hemi
#include <bgfx_shader.sh>
#include <gbuf_pack.h>

uniform vec4 u_bones[255];
uniform vec4 hemi_cube_pos_faces;
uniform vec4 hemi_cube_neg_faces;

// common_functions.h:109 unpack_normal() == unpack_bx2 (2*v-1); skin.h:63.
// Every skinning_dir() unpacks with unpack_normal after the .zyx D3DCOLOR
// swizzle (skin.h:86 1W, :122 2W, :157 3W, :207 4W).
vec3 unpack_normal(vec3 v)
{
    return 2.0 * v - 1.0;
}

void main()
{
    vec4 m0;
    vec4 m1;
    vec4 m2;

    /////////////////////////////////////////////////////////////////////////
    // skinning_0..3 (skin.h:107-245) - one #ifdef per weight count, matching
    // the reference blocks at deffer_model_flat.vs:43-57. Each leaves the three
    // blended rows of the bone transform in m0/m1/m2, which the shared body
    // below then applies to the position and the normal alike.
#ifdef SKIN_0
    // skin.h:107  int mid = v.N.w * 255 + 0.3;
    // a_normal.w is the alpha byte of the vertHW_1W D3DCOLOR, which FSkinned
    // fills with the pre-multiplied bone slot (FSkinned.cpp:83).
    int i = int(a_normal.w * 255.0 + 0.3);
    // A single bone leaves nothing to blend: skinning_0 (skin.h:107-115) reads
    // the three rows of that bone straight out of u_bones and hands them to
    // skinning_pos/skinning_dir as m0/m1/m2.
    m0 = u_bones[i + 0];
    m1 = u_bones[i + 1];
    m2 = u_bones[i + 2];
#endif

#ifdef SKIN_1
    // skin.h:139  float w = v.N.w;  - the alpha byte of the vertHW_2W
    // D3DCOLOR (FSkinned.cpp:131).
    float w = a_normal.w;
    // skin.h:129,133  int id_0 = v.tc.z;  int id_1 = v.tc.w;  - the bone slots
    // ride in the z/w of the texcoord as plain integers (FSkinned.cpp:136-137).
    int i0 = int(a_texcoord2.x);
    int i1 = int(a_texcoord2.y);
    // skin.h:140-144: the two bone matrices are lerped row by row and the
    // blended rows are then used for both the position and the normal.
    m0 = u_bones[i0 + 0] + (u_bones[i1 + 0] - u_bones[i0 + 0]) * w;
    m1 = u_bones[i0 + 1] + (u_bones[i1 + 1] - u_bones[i0 + 1]) * w;
    m2 = u_bones[i0 + 2] + (u_bones[i1 + 2] - u_bones[i0 + 2]) * w;
#endif

#ifdef SKIN_2
    // skin.h:175-177: w0 from the NORMAL D3DCOLOR alpha, w1 from the TANGENT
    // one, the third weight is what is left (FSkinned.cpp:188-190). a_tangent
    // is a TANGENT/BINORMAL color, never a TBN vector - v2p_flat has no tangent
    // frame and nothing here reads a_tangent.xyz.
    float w0 = a_normal.w;
    float w1 = a_tangent.w;
    float w2 = 1.0 - w0 - w1;
    // skin.h:161,165  int id_0 = v.tc.z;  int id_1 = v.tc.w;  and :169
    // int id_2 = v.B.w*255+0.3;  - the third slot rides in the alpha byte of
    // the vertHW_3W BINORMAL D3DCOLOR (FSkinned.cpp:190).
    int i0 = int(a_texcoord2.x);
    int i1 = int(a_texcoord2.y);
    int i2 = int(a_bitangent.w * 255.0 + 0.3);
    // skin.h:178-188: the three bone matrices are accumulated row by row with
    // the same weights, then used for position and normal alike.
    m0 = u_bones[i0 + 0] * w0 + u_bones[i1 + 0] * w1 + u_bones[i2 + 0] * w2;
    m1 = u_bones[i0 + 1] * w0 + u_bones[i1 + 1] * w1 + u_bones[i2 + 1] * w2;
    m2 = u_bones[i0 + 2] * w0 + u_bones[i1 + 2] * w1 + u_bones[i2 + 2] * w2;
#endif

#ifdef SKIN_3
    // skin.h:225-228: w0/w1/w2 from the NORMAL, TANGENT and BINORMAL alpha
    // bytes, the fourth weight is the remainder (FSkinned.cpp:270-272).
    float w0 = a_normal.w;
    float w1 = a_tangent.w;
    float w2 = a_bitangent.w;
    float w3 = 1.0 - w0 - w1 - w2;
    // skin.h:209  v.ind.xyz = v.ind.zyx;  then :217  id[i] = v.ind[i]*255+0.3.
    // The four indices are packed as one D3DCOLOR (FSkinned.cpp:275
    // color_rgba(index0..3)), whose memory bytes are B, G, R, A, so the
    // attribute reads (index3, index2, index1, index0) and the swizzle
    // reorders it to (index1, index2, index3, index0) - which is the order
    // the .zyx/.y/.x/.w selection below reproduces.
    int i0 = int(a_texcoord2.z * 255.0 + 0.3);
    int i1 = int(a_texcoord2.y * 255.0 + 0.3);
    int i2 = int(a_texcoord2.x * 255.0 + 0.3);
    int i3 = int(a_texcoord2.w * 255.0 + 0.3);
    // skin.h:230-240: the four bone matrices are accumulated row by row with
    // the same weights, then used for position and normal alike.
    m0 = u_bones[i0 + 0] * w0 + u_bones[i1 + 0] * w1 + u_bones[i2 + 0] * w2 + u_bones[i3 + 0] * w3;
    m1 = u_bones[i0 + 1] * w0 + u_bones[i1 + 1] * w1 + u_bones[i2 + 1] * w2 + u_bones[i3 + 1] * w3;
    m2 = u_bones[i0 + 2] * w0 + u_bones[i1 + 2] * w1 + u_bones[i2 + 2] * w2 + u_bones[i3 + 2] * w3;
#endif

    /////////////////////////////////////////////////////////////////////////
    // The shared _main() body (deffer_model_flat.vs:5-36), identical for all
    // four modes: the blended rows drive the object-space position and the
    // normal, then the same eye-space / hemi-cube output is written.
    // skin.h:52  float4 u_position(float4 v) { return float4(v.xyz, 1.f); }
    // (-12..+12 is the art bound; the short quant u_P/q_P lives on the CPU,
    // FSkinned.cpp:27-35, and skin streams are FLOAT4, FSkinned.cpp:60, so the
    // shader takes xyz verbatim like the reference).
    vec4 p = vec4(a_position.xyz, 1.0);
    // skin.h:71-81 skinning_pos()
    vec3 sk = vec3(dot(m0, p), dot(m1, p), dot(m2, p));
    vec4 viewPos = mul(u_modelView, vec4(sk, 1.0));
    gl_Position = mul(u_modelViewProj, vec4(sk, 1.0));
    v_texcoord0 = a_texcoord0;
    // Position G-buffer: view-space position, consumed by combine_ps (AXR gbuf P.xyz).
    v_viewPos = viewPos.xyz;
    // The normal follows the same path as the position in the reference:
    //   skin.h:86 / :122 / :157 / :207  v.N.xyz = v.N.zyx;   a D3DCOLOR's memory
    //   bytes are B, G, R, A (color_rgba -> color_argb, xrCore/_color.h:5-6), so
    //   the attribute is (Nz, Ny, Nx)
    //   skin.h:63-69  float3 U = unpack_normal(dir); (common_functions.h:109)
    //   skin.h:115 / :141 / :192 / :245  o.N = skinning_dir(v.N, m0, m1, m2);
    //   deffer_model_flat.vs:13  O.N = mul((float3x3)m_WV, (float3)I.N);
    // so the object normal is unpacked, rotated by the bone rows and only then
    // taken to eye space. Nothing is normalized in the vertex stage - the
    // reference normalizes in the pixel stage (deffer_base_flat.ps:44
    // normalize((float3)I.N.xyz)), and so does skin_ps.sc.
    vec3 U = unpack_normal(a_normal.xyz.zyx);
    vec3 objN = vec3(dot(m0.xyz, U), dot(m1.xyz, U), dot(m2.xyz, U));
    v_viewNormal = mul((mat3)u_modelView, objN);
    // deffer_model_flat.vs:18-25 - hemi cube lighting from the world normal.
    vec3 Nw = mul((mat3)u_model[0], objN);
    vec3 hc_mixed = vec3(
        Nw.x < 0.0 ? hemi_cube_neg_faces.x : hemi_cube_pos_faces.x,
        Nw.y < 0.0 ? hemi_cube_neg_faces.y : hemi_cube_pos_faces.y,
        Nw.z < 0.0 ? hemi_cube_neg_faces.z : hemi_cube_pos_faces.z);
    v_hemi = clamp(dot(hc_mixed, abs(Nw)), 0.0, 1.0);
}
