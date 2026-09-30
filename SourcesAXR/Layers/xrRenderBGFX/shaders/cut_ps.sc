$input v_texcoord0

#include <bgfx_shader.sh>

SAMPLER2D(s_base, 0);
uniform vec4 svp_screen_res;

float resize(float input, float factor, float offset)
{
    return (input - 0.5 + offset) / factor + 0.5 - offset;
}

void main()
{
    vec2 Tex0 = v_texcoord0;
    vec4 img = texture2D(s_base, Tex0);
    Tex0.x = resize(Tex0.x, svp_screen_res.x / svp_screen_res.y, 0.0);
    gl_FragColor = img;
}
