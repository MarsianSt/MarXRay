$input v_texcoord0

#include <bgfx_shader.sh>

// 1:1 with game_unpacked/shaders/r3/ogse_sunshafts_mask.ps, non-USE_MSAA branch,
// element 0 of CBlender_sunshafts (blender_ss_sunshafts.cpp:15-23: s_position =
// r2_RT_P, s_image = r2_RT_generic0, smp_nofilter / smp_rtlinear). The port has no
// MSAA G-buffer, so the Load() branch does not exist here. s_image is bound by the
// reference blender but never sampled by this pixel shader, so it is not bound.
// SKY_WITH_DEPTH is on (ogse_functions.h:4): SKY_DEPTH 10000, SKY_EPS 0.001,
// normalize_depth saturates depth/100 (common_functions.h:193-216).
SAMPLER2D(s_position, 0);
// .xy = 1/width, 1/height (screen_res.zw), .zw = width, height.
uniform vec4 u_texel;

void main()
{
    vec3 depth;
    depth.x = texture2D(s_position, v_texcoord0 + vec2(0.0, 1.0) * u_texel.xy).z;
    depth.y = texture2D(s_position, v_texcoord0 + vec2(1.0, 0.65) * u_texel.xy).z;
    depth.z = texture2D(s_position, v_texcoord0 + vec2(-1.0, 0.65) * u_texel.xy).z;

    vec3 sceneDepth = saturate(depth / 100.0) * step(0.001, abs(depth - 10000.0));

    float sceneAvg = (sceneDepth.x + sceneDepth.y + sceneDepth.z) * 0.333;
    float mask = saturate(1.0 - sceneAvg * 1000.0);

    gl_FragColor = vec4(mask, mask, mask, sceneAvg);
}
