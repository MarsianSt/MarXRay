// AXR r3/accum_volumetric_sun_nomsaa.ps - the MSAA-suffix variant of the base accumulator. This is the
// whole of the reference file:
//
// #undef MSAA_OPTIMIZATION
// #include "accum_volumetric_sun.ps"
//
// The body below is accum_volumetric_sun_ps.sc - the port of the file this wrapper includes - byte for
// byte. The wrapper changes no statement: it flips MSAA_OPTIMIZATION (and, for
// the _msaa0.._msaa7 forms, ISAMPLE) at preprocess time, and this port draws
// single-sampled everywhere, which is the configuration MSAA_OPTIMIZATION = 0 selects.
// R4's own blender_* C++ names the suffixed file per element and per MSAA state, so
// the file NAMES are half of the contract with the recorder even though the bodies
// are identical - see accum_volumetric_sun_ps.sc for the per-class note.
//
$input v_texcoord0

#include <bgfx_shader.sh>

SAMPLER2D(s_smap, 0);
SAMPLER2D(s_position, 1);
SAMPLER2D(jitter0, 2);

uniform mat4 u_shadowMat;
uniform vec4 u_shadowParams;
uniform vec4 u_sunShaftsIntensity;
uniform vec4 u_sunDir;
uniform vec4 u_sunColor;
uniform vec4 u_screenRes;
uniform vec4 u_fogParams;
uniform vec4 u_raySamples;

float sample_hw_pcf(vec4 tc, vec4 shift)
{
    const float ts = 0.6 / u_shadowParams.x;

    tc.xyz /= tc.w;
    tc.xy += shift.xy * ts;

    return step(tc.z, texture2D(s_smap, tc.xy).r);
}

void main()
{
    float2 tc = v_texcoord0;
    float3 P = texture2D(s_position, tc).xyz;

    float4 J0 = texture2D(jitter0, tc * (u_screenRes.x / 1.0) * 1.0 / 64.0);
    float coeff = (u_raySamples.x - 1.0 * J0.x) / (u_raySamples.x * u_raySamples.x);
    float3 direction = P * coeff;

    float depth = P.z;
    float deltaDepth = direction.z;

    float4 current = mul(u_shadowMat, vec4(P, 1.0));
    float4 delta = mul(u_shadowMat, vec4(direction, 0.0));

    float res = 0.0;
    float max_density = u_sunShaftsIntensity.x;
    float density = max_density / u_raySamples.x;

    current.z += 0.001f;

    density *= saturate(depth * 0.8f);

    if (depth < 0.0001)
        res = max_density;

    int n = int(u_raySamples.x);
    for (int i = 0; i < n; ++i)
    {
        if (current.x >= 0 && current.x <= 1 && current.y >= 0 && current.y <= 1)
        {
            if (depth > 0.1f)
                res += density * sample_hw_pcf(current, vec4(0.0, 0.0, 0.0, 0.0));
        }

        depth -= deltaDepth;
        current -= delta;
    }

    float fSturation = -u_sunDir.z;

    fSturation = 0.5 * fSturation + 0.5;
    fSturation = 0.80 * fSturation + 0.20;

    res *= fSturation;

    float fog = saturate(length(P) * u_fogParams.w + u_fogParams.x);

    vec3 SunColor = u_sunColor.rgb;

    vec3 result = lerp(SunColor * max_density * fSturation, SunColor * res, 1.0 - fog * fog);
    gl_FragColor = vec4(result, 0.0);
}