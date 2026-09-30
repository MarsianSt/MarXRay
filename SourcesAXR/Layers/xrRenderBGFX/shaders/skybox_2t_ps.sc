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
    vec3 sky = v_color0.rgb * mix(s0, s1, v_color0.a);
    sky *= 0.33;
    // CoP sky2.ps:27 the input of tonemap() is `I.factor*lerp(s0,s1,I.factor.w)*0.33`
    // and sky2.ps:39-40 calls it with `scale*2.0`, where the scene path
    // (combine_1.ps:206, :213) calls the same tonemap() with plain `tm_scale`.
    // This port writes the sky into the G-buffer and lets the combine do the one
    // and only tonemap (u_exposure.x = 1), so the reference's extra 2.0 belongs
    // here and the s_tonemap lookup must NOT be repeated - that was a second
    // exposure multiply on top of the combine's, which crushed the cube flat.
    sky *= 2.0;
    // CoP sky2.ps:33-34: o.low = sky.xyzz; o.high = o.low/def_hdr (def_hdr=9,
    // common_defines.h:11). MRT, no fog: the sky is never fogged in R4.
    gl_FragData[0] = vec4(sky, sky.b);
    gl_FragData[1] = gl_FragData[0] / 9.0;
}
