$input v_texcoord0

#include <bgfx_shader.sh>

SAMPLER2D(s_emissive, 0);
SAMPLER2D(s_lenscolors, 1);
uniform vec4 screen_res;

void main()
{
    float Fisheye_FOV = 5.0;
    float Fisheye_Tan = tan(Fisheye_FOV / 2.0);

    vec2 uv = v_texcoord0 * 2.0 - 1.0;
    uv.y /= screen_res.x / screen_res.y;

    float xy_len = length(uv);
    float k = 2.0 * atan2(xy_len, 1.0 / Fisheye_Tan) / (xy_len * Fisheye_FOV);
    vec2 Fisheye_UV = (uv.xy / k + 1.0) / 2.0;

    vec2 base = Fisheye_UV - 0.5;

    vec2 offset0 = base * -0.5;
    vec2 offset1 = base * -1.0;
    vec2 offset2 = base *  1.0;
    vec2 offset3 = base *  0.5;

    float fade0 = smoothstep(-0.02, 0.15, length(offset0));
    float fade1 = smoothstep(-0.02, 0.15, length(offset1));
    float fade2 = smoothstep(-0.02, 0.15, length(offset2));
    float fade3 = smoothstep(-0.02, 0.15, length(offset3));

    vec3 Flares = vec3(0.0);

    Flares = max(Flares, texture2D(s_emissive, offset0 + 0.5).rgb) * fade0;
    Flares = max(Flares, texture2D(s_emissive, offset1 + 0.5).rgb) * fade1;
    Flares = max(Flares, texture2D(s_emissive, offset2 + 0.5).rgb) * fade2;
    Flares = max(Flares, texture2D(s_emissive, offset3 + 0.5).rgb) * fade3;

    Flares *= texture2D(s_lenscolors, v_texcoord0).rgb;

    gl_FragColor = vec4(Flares, 1.0);
}
