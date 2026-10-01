$input v_texcoord0

#include <bgfx_shader.sh>

// 1:1 with game_unpacked/shaders/r3/chromatic_aberration.ps - the pass AXR runs
// after the LUT/DOF block as phase_chrom_aberration
// (rendertarget_phase_chromatic_aberration.cpp:44, s_chromatic_aberration->E[0]),
// scaling the combine low channel in place in rt_Generic_0 (blender_vignette-style
// r_Pass("stub_screen_space","chromatic_aberration"), blender_chromatic_aberration.cpp:16),
// i.e. the same rt_Generic_0 window vignette_ps.sc and film_grain_ps.sc work in.
// The R_FLAG_CHROMATIC_ABERRATION gate lives in the phase
// (r4_rendertarget_phase_combine.cpp:527), not in the shader, and it is ON by
// default (xrRender_console.cpp:366) - unlike vignette and film grain.
//
// game_unpacked/shaders/r3/common.h - s_image = r2_RT_generic0.
SAMPLER2D(s_image, 0);
// chromatic_aberration.ps:6 x = intensity, set to g_pGamePersistent->GetActorIntoxication()
// clamped to 0..1 (rendertarget_phase_chromatic_aberration.cpp:8-9). The phase
// never sets y/z/w, so only .x is live.
uniform vec4 u_chromaticParams;

void main()
{
    // chromatic_aberration.ps:8-11
    vec2 texcoord = v_texcoord0;

    float offset_z = 0.005 * u_chromaticParams.x;
    offset_z = offset_z - offset_z * 2;
    vec3 offset = vec3(0.005 * u_chromaticParams.x, 0.0, offset_z);

    // chromatic_aberration.ps:13, the untouched centre tap. smp_rtlinear.
    vec4 color = texture2D(s_image, texcoord);

    // chromatic_aberration.ps:15-17 - the three per-channel taps. Only the
    // channel of each tap that the shader actually reads is kept, which is
    // what the reference does too (r.r / g.g / b.b at :19-21).
    float r = texture2D(s_image, (texcoord + offset.xx) * 1.0).r;
    float g = texture2D(s_image, (texcoord + offset.yy) * 1.0).g;
    float b = texture2D(s_image, (texcoord + offset.zz) * 1.0).b;

    // chromatic_aberration.ps:19-23 - rgb from the three taps, alpha rides
    // through unchanged from the centre tap (:13).
    color.r = r;
    color.g = g;
    color.b = b;

    gl_FragColor = color;
}