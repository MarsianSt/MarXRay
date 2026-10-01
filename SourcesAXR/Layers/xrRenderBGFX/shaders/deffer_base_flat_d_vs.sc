// AXR r3/deffer_base_flat_d.vs - USE_TDETAIL recompile of deffer_base_flat.vs.
//
//   #define USE_TDETAIL
//   #include "deffer_base_flat.vs"
//
// The reference is a 3-line wrapper: one define plus the include. The include
// is the whole flat static-geometry writer, and USE_TDETAIL is the only thing
// the wrapper turns on - `O.tcdbump = O.tcdh * dt_params` at
// deffer_base_flat.vs:32-34, the single line deffer_base_flat.vs carries and
// this permutation does not. bgfx compiles one .sc per program, so the wrapper
// expands to a standalone vertex stage here; the body is deffer_base_flat_vs.sc
// verbatim plus that one line.
//
// R4 passes the same option set to the pixel stage, so the pixel half of this
// permutation is deffer_base_flat.ps with USE_TDETAIL defined: the same
// deffer_base_flat_ps.sc, whose `#ifdef USE_TDETAIL` block
// (deffer_base_flat.ps:15-18) samples s_detail at this coordinate and folds it
// into the diffuse with `D.rgb = 2*D.rgb * s_detail.Sample(smp_base,
// I.tcdbump).rgb`. See the detail sampler at stage 2 there.

$input a_position, a_normal, a_texcoord0, a_texcoord1
$output v_texcoord0, v_texcoord1, v_viewPos, v_viewNormal, v_hemi, v_tcdbump
#include <bgfx_shader.sh>
#include <gbuf_pack.h>

// deffer_base_flat.vs:33  O.tcdbump = O.tcdh * dt_params;
// `dt_params` has no declaration anywhere in the r3 tree - it is an implicitly
// bound R4 global, r_Constant("dt_params", detail_scaler) at
// Blender_Recorder_StandartBinding.cpp:1035, fed from CEngineDevice
// ::detail_scaler, the per-frame xy repeat the detail texture is tiled at. The
// value is xy; .zw are unused and the swizzle below drops them, which is what
// the reference's implicit float4-times-float4 does when the result lands in
// tcdbump's float2.
uniform vec4 u_dtParams;

void main()
{
    vec4 viewPos = mul(u_modelView, vec4(a_position, 1.0) );
    gl_Position = mul(u_modelViewProj, vec4(a_position, 1.0) );
    v_texcoord0 = a_texcoord0;
    // Lightmap uv, the AXR p_flat::lmh (deffer_base_flat.vs:22 O.lmh = I.tc1) -
    // see deffer_base_flat_vs.sc for the unpack_tc_lmap note. The CPU repack has
    // already applied /32768 (common_functions.h:112).
    v_texcoord1 = a_texcoord1;
    // Position G-buffer: view-space position, consumed by combine_ps (AXR gbuf P.xyz).
    v_viewPos = viewPos.xyz;
    // Eye-space normal. a_normal carries the D3DCOLOR bytes verbatim from the
    // source vertex declaration in BGRA order, so the .zyx swizzle IS the
    // reference's unpack_D3DCOLOR (common_functions.h:114) and only unpack_bx2
    // is left to do - deffer_base_flat.vs:12/:20
    //   I.Nh = unpack_D3DCOLOR(I.Nh);
    //   O.N  = mul( (float3x3)m_WV, unpack_bx2(I.Nh) );
    vec3 Nw = normalize(unpack_bx2(a_normal.zyx));
    v_viewNormal = mul((mat3)u_modelView, Nw);
    // Hemi, the reference I.Nh.w the static class takes per vertex:
    //   deffer_base_flat.vs:12  I.Nh = unpack_D3DCOLOR(I.Nh);
    //   deffer_base_flat.vs:25  O.position = float4(Pe, I.Nh.w);
    //   deffer_base_flat.ps:41  float h = I.position.w;
    // unpack_D3DCOLOR is a bgra swizzle (common_functions.h:114), so .w passes
    // through untouched; a_normal arrives as 4xUINT8 normalized
    // (bgfxRenderCompat.cpp:1178), i.e. the byte is already 0..1.
    v_hemi = a_normal.w;
    // deffer_base_flat.vs:32-34, the line this whole file exists for:
    //   #ifdef USE_TDETAIL
    //       O.tcdbump = O.tcdh * dt_params;    // dt tc
    //   #endif
    // O.tcdh is float4(tc.xyyy) (deffer_base_flat.vs:24) built from
    // unpack_tc_base(I.tc, I.T.w, I.B.w), i.e. the base-map uv with the
    // du/dv half-texel offset - and the port's own CPU repack has already
    // applied that scaling to a_texcoord0, so the two are the same uv here.
    // The x and y components are what tcdbump's float2 takes; .z/.w of the
    // reference product are simply dropped by the assignment.
    v_tcdbump = v_texcoord0 * u_dtParams.xy;
}