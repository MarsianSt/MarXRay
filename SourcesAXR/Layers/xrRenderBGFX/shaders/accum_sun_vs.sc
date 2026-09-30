$input a_position

$output v_texcoord0, v_texcoord1

#include <bgfx_shader.sh>

uniform mat4 u_texgen;
uniform mat4 u_texgen_J;

void main()
{
    gl_Position = mul(u_modelViewProj, float4(a_position, 1.0));
    v_texcoord0 = mul(u_texgen, float4(a_position, 1.0)).xy;
    v_texcoord1 = mul(u_texgen_J, float4(a_position, 1.0)).xy;
}