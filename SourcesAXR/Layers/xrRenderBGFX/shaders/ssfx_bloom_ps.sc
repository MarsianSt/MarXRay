$input v_texcoord0

#include <bgfx_shader.sh>

SAMPLER2D(s_position, 0);
SAMPLER2D(s_scene, 1);
SAMPLER2D(s_emissive, 2);
uniform vec4 ssfx_bloom_1;

void main()
{
    vec3 P = texture2D(s_position, v_texcoord0).xyz;

    vec3 Result = texture2D(s_scene, v_texcoord0).rgb;

    Result *= P.z <= 0.001 ? ssfx_bloom_1.w : 1.0;

    Result = pow(abs(Result), ssfx_bloom_1.x);

    vec3 Emissive = texture2D(s_emissive, v_texcoord0).rgb;

    Result = saturate(Result + Emissive);

    gl_FragColor = vec4(saturate(Result), dot(Emissive, 1.0));
}
