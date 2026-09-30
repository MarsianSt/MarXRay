// accum_mask.vs - 1:1 port of game_unpacked/shaders/r3/accum_mask.vs
//
// Reference, complete (7 lines):
//     #include "common.h"
//     float4 main ( float4 P: POSITION ) : SV_Position
//     { return mul ( m_WVP, P ); }
//     FXVS;
//
// The reference VS is a pure world*view*project transform: POSITION in, SV_Position
// out, no varyings at all. It is the VS of the mask pass - bound by
// blender_light_mask.cpp:17 / :25 for SE_MASK_SPOT / SE_MASK_POINT (paired with the
// "dumb" PS) and by r4_rendertarget_accum_direct.cpp:92 / :119 for SE_MASK_DIRECT
// (paired with accum_sun_mask_nomsaa).
//
// The accumulated mask runs over the light's own geometry (accum_volume / accum_mask
// with m_WVP already carrying the light transform), which the bgfx port does not draw:
// see accum_sun_mask_ps.sc for where the volume test moved. What survives here is the
// transform and the screen texcoord the reference PS recovers from SV_Position through
// GLD_P (common_policies.h:17 -> gbuffer_stage.h:115-143), which the port's fullscreen
// pass already carries in a_texcoord0 the way bloom_vs.sc:13-14 and sunshafts_vs.sc:14-15
// do. u_modelViewProj is bgfx's m_WVP.

$input a_position, a_texcoord0

$output v_texcoord0

#include <bgfx_shader.sh>

void main()
{
    gl_Position = mul(u_modelViewProj, float4(a_position, 1.0));
    v_texcoord0 = a_texcoord0;
}
