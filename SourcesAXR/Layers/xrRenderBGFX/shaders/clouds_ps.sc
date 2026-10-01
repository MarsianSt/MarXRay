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
    // clouds.ps:31 reads the very same s_tonemap the vertex stage does. That
    // single scale is applied in clouds_vs.sc (clouds.vs:39-41), so it must not
    // be repeated here; this port has no ENCHANTED tonemap of its own and lets
    // the combine do that.
    vec4 col = v_color1 * (s0 + s1);
    gl_FragColor = col;
}
