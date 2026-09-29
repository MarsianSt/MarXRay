$input v_color0, v_dir

#include <bgfx_shader.sh>

SAMPLERCUBE(s_sky0, 0);
SAMPLERCUBE(s_sky1, 1);
SAMPLER2D(s_tonemap, 2);

void main()
{
    vec3 dir = normalize(v_dir);
    vec3 s0 = textureCube(s_sky0, dir);
    vec3 s1 = textureCube(s_sky1, dir);
    float scale = texture2D(s_tonemap, vec2(0.5, 0.5)).x;
    vec3 tint = v_color0.rgb * (scale * 2.0);
    vec3 sky = tint * mix(s0, s1, v_color0.a);
    sky *= 0.33;
    // CoP sky2.ps:33-34: o.low = sky.xyzz; o.high = o.low/def_hdr (def_hdr=9,
    // common_defines.h:11). MRT, no fog: the sky is never fogged in R4.
    gl_FragData[0] = vec4(sky, sky.b);
    gl_FragData[1] = gl_FragData[0] / 9.0;
}
