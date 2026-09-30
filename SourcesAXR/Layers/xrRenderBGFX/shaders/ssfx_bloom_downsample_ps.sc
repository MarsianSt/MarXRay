$input v_texcoord0

#include <bgfx_shader.sh>

SAMPLER2D(s_bloom, 0);
uniform vec4 blur_setup;

void main()
{
    vec2 tc = v_texcoord0;
    vec2 HalfPixel = ((1.0 / blur_setup.xy) * 0.5) * blur_setup.w;

    vec4 Color = texture2D(s_bloom, tc) * 4.0;

    Color += texture2D(s_bloom, tc + vec2(-HalfPixel.x,  HalfPixel.y));
    Color += texture2D(s_bloom, tc + vec2( HalfPixel.x,  HalfPixel.y));
    Color += texture2D(s_bloom, tc + vec2( HalfPixel.x, -HalfPixel.y));
    Color += texture2D(s_bloom, tc + vec2(-HalfPixel.x, -HalfPixel.y));

    gl_FragColor = Color / 8.0;
}
