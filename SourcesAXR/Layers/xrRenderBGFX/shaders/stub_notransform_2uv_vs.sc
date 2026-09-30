$input a_position, a_texcoord0
$output v_texcoord0

#include <bgfx_shader.sh>

// 1:1 with game_unpacked/shaders/r3/stub_notransform_2uv.vs, the vertex stage of
// every CBlender_createminmax / CBlender_msaa / CBlender_rain element
// (archive_sourse/Layers/xrRenderPC_R4/dx11MinMaxSMBlender.cpp:11,
// dx10MSAABlender.cpp:11). The reference body is a straight passthrough -
//
//   O.HPos = I.P; O.Tex0 = I.Tex0; O.Tex1 = I.Tex1; O.Color = I.Color.bgra;
//
// - and the port already submits the NDC fullscreen triangle with the uv in the
// vertex, the same arrangement sunshafts_vs.sc documents (sunshafts_vs.sc:6-11),
// so the passthrough below yields the same interpolated tc0/tc1. The vertex
// colour is not written here: no pairing pixel shader of this stub reads it -
// create_minmax_sm.ps ignores its col input, and the port has no
// BGFX_STATE_WRITE_A-consuming consumer of it in this pass.
void main()
{
    gl_Position = vec4(a_position, 1.0);
    v_texcoord0 = a_texcoord0;
}
