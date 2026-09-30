$input v_texcoord0

#include <bgfx_shader.sh>

// 1:1 with game_unpacked/shaders/r3/create_minmax_sm.ps, element 0 of
// CBlender_createminmax (archive_sourse/Layers/xrRenderPC_R4/dx11MinMaxSMBlender.cpp:
//11-18: r_Pass "stub_notransform_2uv" / "create_minmax_sm", r_dx10Texture
// "s_smap" = r2_RT_smap_depth, r_dx10Sampler "smp_nofilter", PassSET_ZB all
// false). The RT is rt_smap_depth_minmax, D3DFMT_R32F at smapsize/4
// (r4_rendertarget.cpp:640); the pass is CRenderTarget::create_minmax_SM
// (r4_rendertarget_create_minmaxSM.cpp:3-28), submitted from
// r2_R_sun.cpp:755 / :983 / :1308 under use_minmax_sm_this_frame().
//
// The reduction itself: sm_gather() is 9 taps over the light-space depth, the
// three planes through (topleft, topright, bottomleft) are fitted, and every
// other tap of the 3x3 support region is tested against its plane. A fully
// planar neighbourhood - a lit surface facing the light - yields the exact
// depth s3.x and shadows nothing; anything else yields -maxz, which makes the
// consumer treat the texel as fully occluded. The consumer is
// cheap_reject() in r3/shadow.h (SM_MINMAX) reading through
// sm_minmax_gather() in r3/gather.ps, and shadow_dx10_1_sunshafts() for the
// umbra test; both read s_smap_minmax, bound at r2_RT_smap_depth_minmax by
// blender_light_direct.cpp:36 / :121 / :292.
//
// The reference takes tc from SV_Position - pos2d.xy / (SMAP_size / 4) - not
// from an interpolated varying, so the port reads gl_FragCoord the same way.
// SMAP_size is the light-space map size (r2_smap_size), which u_shadowParams.x
// already carries in this port (deferred_light_ps.sc:605 spells the same
// quantity out as float(SMAP_size) inside shadow_smap_pcss).
SAMPLER2D(s_smap, 0);
uniform vec4 u_shadowParams;

// r3/gather.ps:3-17, sm_gather, the non-SM_4_1 arm: the reference compiles
// without SM_4_1 (gather.ps:1 has the #define commented out) and so builds the
// quad out of four SampleLevel taps at an integer offset from the texel-snapped
// coordinate, returning them as (top-left, top-right, bottom-right,
// bottom-left) - note the order, which is not the reading order the plane fit
// then assumes. smp_nofilter is a point sampler, so the level is a formality.
float4 sm_gather(vec2 tc, vec2 offset)
{
    float scale = u_shadowParams.x;
    vec2 fc = frac(tc * scale);
    tc -= fc / scale;

    float s0 = texture2DLod(s_smap, tc, 0.0, offset + vec2(0.0, 1.0)).r;
    float s1 = texture2DLod(s_smap, tc, 0.0, offset + vec2(1.0, 1.0)).r;
    float s2 = texture2DLod(s_smap, tc, 0.0, offset + vec2(1.0, 0.0)).r;
    float s3 = texture2DLod(s_smap, tc, 0.0, offset + vec2(0.0, 0.0)).r;

    return vec4(s0, s1, s2, s3);
}

void main()
{
    float2 tc = gl_FragCoord.xy / (u_shadowParams.x / 4.0);

    const float PLANE_EPS = 0.0001;
    const float S = (1.0 / 3.0);

    vec4 s0 = sm_gather(tc, vec2(-2.0, -2.0));
    float minz = min(min(s0.x, s0.y), min(s0.z, s0.w));
    float maxz = max(max(s0.x, s0.y), max(s0.z, s0.w));

    vec2 dh;
    float topleft = s0.w;

    vec4 s1 = sm_gather(tc, vec2(0.0, -2.0));
    minz = min(minz, min(min(s1.x, s1.y), min(s1.z, s1.w)));
    maxz = max(maxz, max(max(s1.x, s1.y), max(s1.z, s1.w)));

    float topright = s1.z;
    dh.x = topright - topleft;

    vec4 s2 = sm_gather(tc, vec2(-2.0, 0.0));
    minz = min(minz, min(min(s2.x, s2.y), min(s2.z, s2.w)));
    maxz = max(maxz, max(max(s2.x, s2.y), max(s2.z, s2.w)));

    float bottomleft = s2.x;
    dh.y = bottomleft - topleft;

    vec4 h0 = vec4(topleft) + vec4(dot(vec2(0.0, S), dh), dot(vec2(S, S), dh), dot(vec2(S, 0.0), dh), 0.0);
    vec4 s0_on_plane = vec4(lessThanEqual(abs(s0 - h0), vec4(PLANE_EPS)));

    vec4 h1 = vec4(topleft) + vec4(dot(vec2(2.0 * S, S), dh), dot(vec2(1.0, S), dh), dh.x, dot(vec2(2.0 * S, 0.0), dh));
    vec4 s1_on_plane = vec4(lessThanEqual(abs(s1 - h1), vec4(PLANE_EPS)));

    vec4 h2 = vec4(topleft) + vec4(dh.y, dot(vec2(S, 1.0), dh), dot(vec2(S, 2.0 * S), dh), dot(vec2(0.0, 2.0 * S), dh));
    vec4 s2_on_plane = vec4(lessThanEqual(abs(s2 - h2), vec4(PLANE_EPS)));

    vec4 s3 = sm_gather(tc, vec2(0.0, 0.0));
    minz = min(minz, min(min(s3.x, s3.y), min(s3.z, s3.w)));
    maxz = max(maxz, max(max(s3.x, s3.y), max(s3.z, s3.w)));

    vec4 h3 = vec4(topleft) + vec4(dot(vec2(2.0 * S, 1.0), dh), dot(vec2(1.0, 1.0), dh), dot(vec2(1.0, 2.0 * S), dh), dot(vec2(2.0 * S, 2.0 * S), dh));
    vec4 s3_on_plane = vec4(lessThanEqual(abs(s3 - h3), vec4(PLANE_EPS)));

    vec4 s4 = sm_gather(tc, vec2(-2.0, 2.0));
    minz = min(minz, min(min(s4.x, s4.y), min(s4.z, s4.w)));
    maxz = max(maxz, max(max(s4.x, s4.y), max(s4.z, s4.w)));

    vec4 h4 = vec4(topleft) + vec4(dot(vec2(0.0, 1.0 + 2.0 * S), dh), dot(vec2(S, 1.0 + 2.0 * S), dh), dot(vec2(S, 1.0 + S), dh), dot(vec2(0.0, 1.0 + S), dh));
    vec4 s4_on_plane = vec4(lessThanEqual(abs(s4 - h4), vec4(PLANE_EPS)));

    vec4 s5 = sm_gather(tc, vec2(0.0, 2.0));
    minz = min(minz, min(min(s5.x, s5.y), min(s5.z, s5.w)));
    maxz = max(maxz, max(max(s5.x, s5.y), max(s5.z, s5.w)));

    vec4 h5 = vec4(topleft) + vec4(dot(vec2(2.0 * S, 1.0 + 2.0 * S), dh), dot(vec2(1.0, 1.0 + 2.0 * S), dh), dot(vec2(1.0, 1.0 + S), dh), dot(vec2(2.0 * S, 1.0 + S), dh));
    vec4 s5_on_plane = vec4(lessThanEqual(abs(s5 - h5), vec4(PLANE_EPS)));

    vec4 s6 = sm_gather(tc, vec2(2.0, 2.0));
    minz = min(minz, min(min(s6.x, s6.y), min(s6.z, s6.w)));
    maxz = max(maxz, max(max(s6.x, s6.y), max(s6.z, s6.w)));

    vec4 h6 = vec4(topleft) + vec4(dot(vec2(1.0 + S, 1.0 + 2.0 * S), dh), dot(vec2(1.0 + 2.0 * S, 1.0 + 2.0 * S), dh), dot(vec2(1.0 + 2.0 * S, 1.0 + S), dh), dot(vec2(1.0 + S, 1.0 + S), dh));
    vec4 s6_on_plane = vec4(lessThanEqual(abs(s6 - h6), vec4(PLANE_EPS)));

    vec4 s7 = sm_gather(tc, vec2(2.0, 0.0));
    minz = min(minz, min(min(s7.x, s7.y), min(s7.z, s7.w)));
    maxz = max(maxz, max(max(s7.x, s7.y), max(s7.z, s7.w)));

    vec4 h7 = vec4(topleft) + vec4(dot(vec2(1.0 + S, 1.0), dh), dot(vec2(1.0 + 2.0 * S, 1.0), dh), dot(vec2(1.0 + 2.0 * S, 2.0 * S), dh), dot(vec2(1.0 + S, 2.0 * S), dh));
    vec4 s7_on_plane = vec4(lessThanEqual(abs(s7 - h7), vec4(PLANE_EPS)));

    vec4 s8 = sm_gather(tc, vec2(2.0, -2.0));
    minz = min(minz, min(min(s8.x, s8.y), min(s8.z, s8.w)));
    maxz = max(maxz, max(max(s8.x, s8.y), max(s8.z, s8.w)));

    vec4 h8 = vec4(topleft) + vec4(dot(vec2(1.0 + S, S), dh), dot(vec2(1.0 + 2.0 * S, S), dh), dot(vec2(1.0 + 2.0 * S, 0.0), dh), dot(vec2(1.0 + S, 0.0), dh));
    vec4 s8_on_plane = vec4(lessThanEqual(abs(s8 - h8), vec4(PLANE_EPS)));

    vec4 on_plane = s0_on_plane * s1_on_plane;
    on_plane *= s2_on_plane * s3_on_plane;
    on_plane *= s4_on_plane * s5_on_plane;
    on_plane *= s6_on_plane * s7_on_plane;
    on_plane *= s8_on_plane;
    on_plane.x *= on_plane.y * on_plane.z * on_plane.w;

    gl_FragColor = vec4(on_plane.x != 0.0 ? s3.x : -maxz, 0.0, 0.0, 0.0);
}
