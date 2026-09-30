$input a_position, a_texcoord0, a_texcoord1, a_texcoord2, a_color0, a_color1
$output v_texcoord0, v_texcoord1, v_texcoord2, v_color0, v_color1

#include <bgfx_shader.sh>

// Post-process quad VS (r4_rendertarget_phase_PP.cpp:146-151 TL_2c3uv):
// a_texcoord0/1/2 are the duality-R / duality-L / noise TCs, a_color0/1 the
// base and gray colors (normalized 0..1, D3DCOLOR-style). Pass-through.
void main()
{
    gl_Position = vec4(a_position, 1.0);
    v_texcoord0 = a_texcoord0;
    v_texcoord1 = a_texcoord1;
    v_texcoord2 = a_texcoord2.xy;
    v_color0 = a_color0;
    v_color1 = a_color1;
}
