// v_tcdbump, v_M1, v_M2, v_M3 and v_RDrops are the five members
// deffer_terrain_flat_d_vs.sc gained in this port (v2p_bumped::tcdbump/M1/M2/
// M3/RDrops, common_iostructs.h:302-309 and :305). bgfx refuses a program whose
// vertex outputs and fragment inputs differ ("Vertex shader output doesn't
// match fragment shader input"), so the pixel stage has to declare them even
// though deffer_terrain_mid_flat.ps reads none of them: the detail blend below
// is the reference's own mid-writer blend (deffer_terrain_mid_flat.ps), which
// derives its detail uv from tc/dt_params itself rather than from I.tcdbump,
// and the mid writer is the un-bumped one - I.M1..I.M3 and I.RDrops belong to
// deffer_impl_flat.ps / deffer_base_hud_flat.ps, the bumped and HUD arms.
// The bumped terrain pixel stage is deffer_impl_flat_ps.sc (still missing).
$input v_texcoord0, v_texcoord1, v_viewPos, v_viewNormal, v_hemi, v_tcdbump, v_M1, v_M2, v_M3, v_RDrops

#include <bgfx_shader.sh>
#include <gbuf_pack.h>

uniform vec4 u_alphaCtrl;
uniform vec4 u_dtScale;
uniform vec4 u_fogParams;
uniform vec4 u_fogColor;

SAMPLER2D(u_texture, 0);
SAMPLER2D(u_mask,   1);
SAMPLER2D(u_dt0,    2);
SAMPLER2D(u_dt1,    3);
SAMPLER2D(u_dt2,    4);
SAMPLER2D(u_dt3,    5);

// Terrain material id, the literal the reference's own terrain writers pass as
// the mtl of pack_gbuffer: deffer_terrain_low_flat.ps:24
// (float4(I.position.xyz + Ne.xyz*def_virtualh/2.h, 0.95f)),
// deffer_terrain_mid_flat.ps:57 (the same literal), deffer_impl_flat.ps:210.
// It is the value hmodel.h:27-30 keys its terrain override off -
//     bool m_terrain = abs(m - 0.95) <= 0.04f;
//     if (m_terrain) m = 0;
// - so with it actually in the G-buffer the resolve now reads a terrain pixel as
// a terrain pixel instead of as the 0.25 static class, and that override becomes
// live where before it could never fire.
const float GBUF_MTL = 0.95;

void main()
{
    vec4 base = texture2D(u_texture, v_texcoord0);
    vec3 color = base.rgb;
    if (u_dtScale.x > 0.5)
    {
        vec4 mask = texture2D(u_mask, v_texcoord0);
        mask /= max(mask.r + mask.g + mask.b + mask.a, 0.00001);
        vec2 uv = v_texcoord0 * u_dtScale.xy;
        vec3 det = texture2D(u_dt0, uv).rgb * mask.r
                 + texture2D(u_dt1, uv).rgb * mask.g
                 + texture2D(u_dt2, uv).rgb * mask.b
                 + texture2D(u_dt3, uv).rgb * mask.a;
        color = 2.0 * base.rgb * det;
    }
    // Forward fog removed: single fog layer in combine (Anomaly).
    // deffer_impl_flat.ps:210 float4(D.rgb, G): the albedo alpha is the gloss
    // byte, G = 0.001 on every path without USE_4_BUMP (the 4-bump gloss comes
    // out of the s_dn_* detail normals, which needs dn textures - PORT).
    gl_FragData[0] = vec4(color, 0.001);
    // Position G-buffer (Anomaly gbuf position): view-space position shifted by
    // half the virtual height along the pixel normal, deffer_impl_flat.ps:210
    // I.position.xyz + Ne.xyz*def_virtualh/2.h (common_defines.h:9, 0.05/2).
    gl_FragData[1] = vec4(v_viewPos + normalize(v_viewNormal) * 0.025, 1.0);
    // Packed G-buffer, AXR f_deffer::position (gbuffer_stage.h:7). The reference
    // reads the terrain hemi from D.w, i.e. the diffuse alpha
    // (deffer_impl_flat.ps:208 float4 Ne = float4(normalize(N), D.w),
    // deffer_terrain_mid_flat.ps:53), not the vertex I.Nh.w.
    // Bisect-verified: not the cause of the 25.5->16.3 inter-run delta.
    gl_FragData[2] = gbuf_pack_gbuffer(normalize(v_viewNormal), v_viewPos.z, base.a, GBUF_MTL);
}
