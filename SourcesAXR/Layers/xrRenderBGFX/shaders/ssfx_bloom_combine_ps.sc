$input v_texcoord0

#include <bgfx_shader.sh>

SAMPLER2D(s_ssfx_bloom, 0);
SAMPLER2D(s_starburst, 1);
SAMPLER2D(s_bloom_lens, 2);
SAMPLER2D(s_ssfx_lensdirt, 3);
uniform vec4 ssfx_bloom_1;
uniform vec4 ssfx_bloom_2;
uniform vec4 mask_control;
uniform vec4 screen_res;
uniform vec4 u_camAngle;

vec3 UnchartedToneMapping(vec3 col, float exposure)
{
    const float A = 0.15;
    const float B = 0.50;
    const float C = 0.10;
    const float D = 0.20;
    const float E = 0.02;
    const float F = 0.30;
    const float W = 11.2;
    const float white = 1.0 / (((W * (A * W + C * B) + D * E) / (W * (A * W + B) + D * F)) - E / F);

    col *= exposure;
    col = ((col * (A * col + C * B) + D * E) / (col * (A * col + B) + D * F)) - E / F;
    col *= white;

    return col;
}

float3 blend_soft(float3 low, float3 high)
{
    return 1.0 - (1.0 - saturate(low)) * (1.0 - saturate(high));
}

float3 vibrance(float3 img, float val)
{
    float luminance = dot(img, vec3(0.2125, 0.7154, 0.0721));
    return mix(vec3(luminance), img, val);
}

void main()
{
    vec2 tc = v_texcoord0;
    vec2 res = screen_res.xy;

    vec4 bloom = vec4(0.0);

    bloom.r = texture2D(s_ssfx_bloom, tc + (vec2(4.5, 5.3) / res)).r;
    bloom.ga = texture2D(s_ssfx_bloom, tc).ga;
    bloom.b = texture2D(s_ssfx_bloom, tc - (vec2(3.2, 4.1) / res)).b;

    bloom = pow(abs(bloom), 0.5);

    bloom.rgb = saturate(bloom.rgb * (1.0 + bloom.a));

    bloom.rgb = UnchartedToneMapping(bloom.rgb, ssfx_bloom_1.y);
    bloom.rgb = vibrance(bloom.rgb, ssfx_bloom_2.y);

    float sOffset = u_camAngle.x;

    vec2 cUV = tc - 0.5;
    float cUV_len = length(cUV);
    float radial = acos(cUV.x / cUV_len) * 2.0;
    float starburst = texture2D(s_starburst, vec2(radial, radial) + sOffset).r;
    starburst *= texture2D(s_starburst, vec2(radial, radial) - sOffset).r;

    vec3 Flares = vec3(0.0);

    Flares.r = texture2D(s_bloom_lens, tc + (vec2(18.5, 21.1) / res)).r;
    Flares.g = texture2D(s_bloom_lens, tc).g;
    Flares.b = texture2D(s_bloom_lens, tc - (vec2(12.5, 18.1) / res)).b;

    Flares = saturate(Flares * starburst * ssfx_bloom_2.z);

    Flares *= 0.5 / (0.5 + Flares) * mask_control.x;

    bloom.rgb = blend_soft(bloom.rgb, Flares);

    vec3 MaskDirt = texture2D(s_ssfx_lensdirt, tc) * saturate(bloom.rgb + bloom.aaa);
    MaskDirt *= 2.5 * ssfx_bloom_2.w * saturate(mask_control.x);

    bloom.rgb = blend_soft(bloom.rgb, MaskDirt);

    gl_FragColor = vec4(bloom.rgb, 1.0);
}
