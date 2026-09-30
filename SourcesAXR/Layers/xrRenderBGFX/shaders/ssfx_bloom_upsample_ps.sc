$input v_texcoord0

#include <bgfx_shader.sh>

SAMPLER2D(s_bloom, 0);
SAMPLER2D(s_downsample, 1);
uniform vec4 blur_setup;

void main()
{
    vec2 tc = v_texcoord0;
    vec2 PixelSize = (1.0 / blur_setup.xy) * blur_setup.w;

    vec4 Color = vec4(0.0);

    Color += texture2D(s_bloom, tc + vec2(-PixelSize.x,  PixelSize.y));
    Color += texture2D(s_bloom, tc + vec2( 0.0,          PixelSize.y));
    Color += texture2D(s_bloom, tc + vec2( PixelSize.x,  PixelSize.y));
    Color += texture2D(s_bloom, tc + vec2(-PixelSize.x,  0.0));
    Color += texture2D(s_bloom, tc + vec2( 0.0,          0.0));
    Color += texture2D(s_bloom, tc + vec2( PixelSize.x,  0.0));
    Color += texture2D(s_bloom, tc + vec2(-PixelSize.x, -PixelSize.y));
    Color += texture2D(s_bloom, tc + vec2( 0.0,         -PixelSize.y));
    Color += texture2D(s_bloom, tc + vec2( PixelSize.x, -PixelSize.y));

    Color += texture2D(s_downsample, tc + vec2( 0.0,          PixelSize.y));
    Color += texture2D(s_downsample, tc + vec2(-PixelSize.x,  0.0));
    Color += texture2D(s_downsample, tc + vec2( PixelSize.x,  0.0));
    Color += texture2D(s_downsample, tc + vec2( 0.0,         -PixelSize.y));

    gl_FragColor = saturate(Color / 13.0);
}
