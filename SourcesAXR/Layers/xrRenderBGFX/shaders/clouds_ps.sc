$input v_color1, v_texcoord0, v_texcoord1

#include <bgfx_shader.sh>

SAMPLER2D(s_clouds0, 0);
SAMPLER2D(s_clouds1, 1);
SAMPLER2D(s_tonemap, 2);

void main()
{
    vec4 s0 = texture2D(s_clouds0, v_texcoord0);
    vec4 s1 = texture2D(s_clouds1, v_texcoord1);
    // CoP clouds.ps:17 the input of tonemap() is `I.color*(s0+s1)`, and
    // clouds.ps:24-25 calls it with plain `scale` - the same value the scene
    // path uses. This port lets the combine do that single tonemap, so the
    // s_tonemap lookup must not be repeated here.
    vec4 col = v_color1 * (s0 + s1);
    gl_FragColor = col;
}
