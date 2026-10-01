$input v_color0, v_texcoord0

#include <bgfx_shader.sh>

SAMPLER2D(s_base, 0);

void main()
{
    vec4 texColor = texture2D(s_base, v_texcoord0);
    gl_FragColor  = vec4(v_color0.rgb, texColor.a * v_color0.a);
}