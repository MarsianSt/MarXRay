$input a_position, a_texcoord0
$output v_texcoord0

#include <bgfx_shader.sh>

// 1:1 with game_unpacked/shaders/r3/ogse_ssss_notransform.vs, element of
// CBlender_sunshafts (archive_sourse/Layers/xrRenderPC_R4/blender_ss_sunshafts.cpp,
// all five r_Pass calls). The reference feeds pixel-space g_KD vertices and the VS
// turns them into clip space via screen_res (I.P.xy += 0.5, HPos from screen_res.zw);
// this port submits the NDC fullscreen triangle with the uv already in the vertex,
// so the passthrough below yields the same per-pixel tc0 the reference interpolates.
void main()
{
    gl_Position = vec4(a_position, 1.0);
    v_texcoord0 = a_texcoord0;
}
