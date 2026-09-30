$input v_texcoord0

#include <bgfx_shader.sh>

SAMPLER2D(s_vollight, 0);
SAMPLER2D(s_tonemap, 1);
SAMPLER2D(s_position, 2);
SAMPLER2D(s_noise, 3);

uniform vec4 u_ssfxVolumetric;
uniform vec4 u_screenRes;

const float DEF_HDR = 9.0;

float SRGBToLinearF(float x) { return pow(max(0.0, x), 2.2); }
vec3 SRGBToLinearC(vec3 x) { return vec3(SRGBToLinearF(x.r), SRGBToLinearF(x.g), SRGBToLinearF(x.b)); }
float LinearTosRGBF(float x) { return pow(max(0.0, x), 0.45454545); }
vec3 LinearTosRGB(vec3 x) { return vec3(LinearTosRGBF(x.r), LinearTosRGBF(x.g), LinearTosRGBF(x.b)); }

vec3 tonemap_low(vec3 rgb, float scale)
{
    rgb = SRGBToLinearC(rgb);
    rgb = rgb * scale;

    float Contrast_Amount = 0.7;
    const float mid = 0.18;
    rgb = pow(rgb, Contrast_Amount) * mid / pow(mid, Contrast_Amount);

    rgb = max(vec3(0.0, 0.0, 0.0), rgb);

    float Contrast_Boost = 1.42857;
    rgb = pow(rgb, Contrast_Boost) * mid / pow(mid, Contrast_Boost);

    rgb = rgb / (rgb + 1.0);
    rgb /= 11.2 / 12.2;

    rgb = LinearTosRGB(rgb);

    return saturate(rgb);
}

void main()
{
    vec2 tc = v_texcoord0;

    vec4 color = texture2D(s_vollight, tc / u_ssfxVolumetric.w);

    float _depth = texture2D(s_position, tc).z;

    vec2 uv_noise = tc;
    uv_noise.x *= u_screenRes.x / u_screenRes.y;

    color = saturate(color - texture2D(s_noise, uv_noise * 2.5).xxxx * 0.01);

    color *= _depth < 0.001 ? 1.0 : saturate(_depth * 1.5);

    float scale = texture2D(s_tonemap, vec2(0.5, 0.5)).x;

    vec3 rgb = LinearTosRGB(SRGBToLinearC(color.rgb) * scale);

    gl_FragData[0] = vec4(tonemap_low(rgb, 1.0), 0.0);
    gl_FragData[1] = vec4(rgb / DEF_HDR, 0.0);
}
