$input v_texcoord0
#include <bgfx_shader.sh>

// AXR r3/nightvision_gen_main.ps, 1:1 - the night-vision selector, with the three
// generations inlined from nightvision_gen_1.h / _2.h / _3.h.
//
//   #include "common.h"
//   #include "night_vision.h"
//   #include "nightvision_gen_1.h"
//   #include "nightvision_gen_2.h"
//   #include "nightvision_gen_3.h"
//   uniform float4 night_vision_type;
//   float4 main(p_screen I) : SV_Target
//   {
//       if      (night_vision_type.x == 1) return process_night_vision_1(I);
//       else if (night_vision_type.x == 2) return process_night_vision_2(I);
//       else if (night_vision_type.x == 3) return process_night_vision_3(I);
//       else                              return process_night_vision_1(I);
//   }
//
// All three generations are ported from ShaderToy by Dance Maniac for Advanced
// X-Ray and G.S.W.R. (nightvision_gen_1.h:2-5 and the same header in _2/_3);
// the URLs are reproduced in each block below.
//
// They are three near-identical bodies - same jitter, same warp-line sweep, same
// radial blur - differing only in six numeric constants, which is why they are
// transcribed as one function with a small parameter struct rather than as three
// copies. The constants, side by side, because the DIFFERENCE between them is the
// whole content of the effect:
//
//              gen 1        gen 2        gen 3
//   period    0.5          0.1          0.1        NVG_WARP_LINE_PERIOD
//   intensity 10.0          5.0          0.0        NVG_WARP_LINE_INTENSITY
//   psy mult  15           10            5          the *15 / *10 / *5 terms
//   rad mult  15           10            5          ditto
//   colouring (0.5,2.0,0.5)(1.0,2.0,1.3)(0.7,2.0,1.5)  the green-channel push
//   gain      1.5          2.0          2.5        the pre-colour multiply
//   noise     0.1 / 2.0    0.075 / 3.0   0.05 / 4.0  amplitude and divisor
//   line half 1/100        1/250        (none)     device_influence.x in the
//                                                  line-noise width test
//
// Gen 1 is the "clean" tube: slow warp sweep (period 0.5), strong distortion
// (intensity 10), pinkish green (0.5, 2.0, 0.5) and the lowest gain. Gen 3 has
// intensity 0.0, i.e. NO warp distortion at all - only the scanline noise and the
// vignette - which is the "modern flat panel" look. Gen 2 sits between them.
//
// All three share the same three-part structure:
//
// 1. jitter (nightvision_gen_1.h:15-19 and the _2/_3 twins) - four independently
//    seeded `frac(sin(dot(tc0, float2(12,78) + timers.x)) * K)` values. ONLY
//    .y is used (the noise add); .x/.z/.w are computed and discarded in the
//    reference too, and are carried here so the file matches statement for
//    statement.
//
// 2. The warp line. warpLine is a sawtooth sweeping down the screen at
//    `frac(timers.x * (period + (device_influence.x + psy + rad) * k))`, and the
//    sample coordinate is displaced horizontally near it by
//        offset = sin(warpArg01 * (intensity + (psy + rad + device) * k)) * f1(warpArg01)
//    where warpArg01 is the vertical distance from the line remapped to [0,1] over
//    a 0.1-tall band (nightvision_gen_1.h:64-65) and f1 is the parabolic window
//        f1(x) = -4*(x-0.5)^2 + 1     (night_vision.h)
//    - a smooth 1-at-the-line, 0-at-the-edges window. The displacement itself is
//    only `offset * 0.02` in uv at :78, i.e. 2% of the screen width at most.
//
// 3. The vignette (nightvision_gen_1.h:33-35):
//        distanceFromCenter = length(uv - 0.5);  vignetteAmount = smoothstep(0.1, 1.0, 1 - distance)
//    and the line-noise test (:74-78) which darkens one scanline whenever it lands
//    within `0.0005 + device_influence.x / (100 or 250 or nothing)` of uv.y.
//
// The `uv` those all use is `I.hpos.xy * screen_res.zw` - SV_Position in PIXELS
// scaled by the RECIPROCAL resolution, which is what turns the pixel centre back
// into [0,1]. In this port SV_Position is gl_FragCoord and .zw of the uniform is
// bound as the reciprocal, so the expression is preserved verbatim; note that
// gl_FragCoord.xy is the pixel CENTRE (+0.5) while SV_Position is the same value,
// so the two agree and the 0.5 offset needs no compensation here.
//
// device_influence (night_vision.h:4) is the R4 global per-device psy state:
//   .x = device global psy factor, .y = device psy-zone factor,
//   .z = device radiation-zone factor, .w = 0
// Both the psy-zone (.y) and radiation (.z) terms are smoothstepped into
// 0..1 "zone intensities" first (nightvision_gen_1.h:41-42), and those drive the
// warp rate and intensity - so a psy zone or a radiation zone makes the tube
// distort harder, which is the intent.
//
// remap / rand / f1 come from night_vision.h. `rand` and the Circle struct are
// DEAD in this pass - rand has no caller among the three generations and the only
// Circle uses are commented out at nightvision_gen_1.h:36-40 - and are carried as
// dead code for the same reason the dead `adc` is carried in hud_bleeding_ps.sc.

// r2_RT_image, the scene. Sampler stage 0. smp_base (common_samplers.h) - WRAP /
// ANISOTROPIC, which is what the reference asks for and is unusual for a
// fullscreen read: the warped coordinate can leave [0,1], and with a WRAP sampler
// the edge of the frame shows the opposite edge of the tube instead of a clamped
// smear. That is a deliberate property of this effect, not an accident.
SAMPLER2D(s_image, 0);

// screen_res - the R4 viewport size uniform (r_Constant("screen_res")). xy = the
// resolution in pixels (wide, :25), zw = its RECIPROCAL, which is the multiplier
// on SV_Position at :21 that produces the normalized uv.
uniform vec4 u_screenRes;

// timers.x - game time in seconds (r_Constant("timers")), driving the jitter, the
// warp-line sweep and the scanline crawl.
uniform vec4 u_timers;

// device_influence - night_vision.h:4. .x global psy, .y psy zone, .z radiation
// zone, .w unused.
uniform vec4 u_deviceInfluence;

// night_vision_type.x - nightvision_gen_main.ps:9. 1/2/3 select the generation;
// anything else falls through to gen 1 (the `else` at :17), which is also why
// gen 1 must stay the default rather than gen 3.
uniform vec4 u_nightVisionType;

// night_vision.h:29-32
float remap(float value, float inputMin, float inputMax, float outputMin, float outputMax)
{
    return (value - inputMin) * ((outputMax - outputMin) / (inputMax - inputMin)) + outputMin;
}

// night_vision.h:34-37 - DEAD in this pass (no caller among the three
// generations), carried verbatim.
float rand(vec2 n, float time)
{
    return 0.5 + 0.5 * frac(sin(dot(n.xy, vec2(12.9898, 78.233))) * 43758.5453 + time);
}

// night_vision.h:51-54
float f1(float x)
{
    return -4.0 * pow(x - 0.5, 2.0) + 1.0;
}

// The six constants that distinguish the generations - nightvision_gen_1.h:8-9,
// nightvision_gen_2.h:8-9, nightvision_gen_3.h:8-9, plus the multipliers and
// gains from the bodies. Passed explicitly rather than #define'd, because the three
// bodies are one function here and the reference's NVG_WARP_LINE_* macros are
// exactly that: three names for the same two slots.
struct NightVisionGen
{
    float period;        // NVG_WARP_LINE_PERIOD_NVG_n
    float intensity;     // NVG_WARP_LINE_INTENSITY_NVG_n
    float psyScale;      // the *15 / *10 / *5 on the psy + radiation sum
    float gain;          // the 1.5 / 2.0 / 2.5 pre-colour multiply
    float noiseAmp;      // the 0.1 / 0.075 / 0.05 noise amplitude
    float noiseDiv;      // the /2.0 / /3.0 / /4.0 divisor on the influence sum
    vec4 coloring;       // the RGB push; .w is unused (always 1.0)
    float lineWidth;     // device_influence.x / this in the scanline test
};

float4 process_night_vision(vec2 tc0, vec2 uv, NightVisionGen g)
{
    // nightvision_gen_1.h:15-19 (and the _2/_3 twins) - four independent jitter
    // hashes. Only .y is consumed, by the noise add; the other three are computed
    // and discarded in the reference too.
    vec4 jitter = vec4(
        frac(sin(dot(tc0, vec2(12.0, 78.0) + u_timers.x)) * 12345.0),
        frac(sin(dot(tc0, vec2(12.0, 78.0) + u_timers.x)) * 67890.0),
        frac(sin(dot(tc0, vec2(12.0, 78.0) + u_timers.x)) * 78372.0),
        frac(sin(dot(tc0, vec2(12.0, 78.0) + u_timers.x)) * 37857.0));

    // nightvision_gen_1.h:21  float2 uv = I.hpos.xy * screen_res.zw;
    // SV_Position in pixels scaled by the RECIPROCAL resolution -> normalized uv.
    // It is passed in from main() rather than computed here: bgfx's preprocessor
    // injects gl_FragCoord as a MAIN PARAMETER, so it is not in scope inside a
    // helper. The value is identical in all three generations, each of which
    // recomputes this one line.

    float wide = u_screenRes.x / u_screenRes.y;
    // `high` is computed and never used in all three generations; carried.
    float high = 1.0;

    // nightvision_gen_1.h:27  float2 position = float2(uv.x * wide, uv.y);
    // The aspect-corrected uv, used ONLY by the warp-band distance below - the
    // warp line must be horizontal on a wide frame, so it is measured in x too.
    vec2 position = vec2(uv.x * wide, uv.y);

    float distanceFromCenter = length(uv - vec2(0.5, 0.5));

    // nightvision_gen_1.h:33-35
    float vignetteAmount = 1.0 - distanceFromCenter;
    vignetteAmount = smoothstep(0.1, 1.0, vignetteAmount);

    // nightvision_gen_1.h:39  float greenness = 0.4;
    // DEAD in all three generations - `coloring` below is what actually tints, and
    // greenness is never read. Carried as a dead local.
    float greenness = 0.4;

    // Calc psy and radiation zones influence. nightvision_gen_1.h:41-42.
    float psy_zone_intensity = smoothstep(0.25, 1.0, u_deviceInfluence.y);
    float rad_zone_intensity = smoothstep(0.5, 1.0, u_deviceInfluence.z);

    // nightvision_gen_1.h:45
    //   float warpLine = frac(+timers.x * (NVG_WARP_LINE_PERIOD_NVG_1
    //                   + ((device_influence.x + psy + rad) * 15)));
    // The unary + on timers.x is a no-op in the reference and is dropped here.
    float warpLine = frac(u_timers.x * (g.period
                    + ((u_deviceInfluence.x + psy_zone_intensity + rad_zone_intensity) * g.psyScale)));

    // The commented-out `warpLine` debug overlay (nightvision_gen_1.h:47-52 and the
    // _2/_3 twins) is left commented, exactly as the reference has it.

    float warpLen = 0.1;
    float warpArg01 = remap(clamp((position.y - warpLine) - warpLen * 0.5, 0.0, warpLen),
                            0.0, warpLen, 0.0, 1.0);
    float offset = sin(warpArg01 * (g.intensity
                    + ((u_deviceInfluence.x + psy_zone_intensity + rad_zone_intensity) * g.psyScale)))
                   * f1(warpArg01);

    // nightvision_gen_1.h:72-78 - the scanline crawl. Gen 1 widens the test window
    // by device_influence.x / 100, gen 2 by / 250, gen 3 not at all (the term is
    // simply absent at nightvision_gen_3.h:73-77, which is why lineWidth is the
    // divisor, not a boolean).
    vec4 lineNoise = vec4(1.0, 1.0, 1.0, 1.0);
    if (abs(uv.y - frac(u_timers.x * (19.0 + ((u_deviceInfluence.x + rad_zone_intensity) * 100))))
        < 0.0005 + (u_deviceInfluence.x / g.lineWidth))
    {
        lineNoise = vec4(0.5, 0.5, 0.5, 3.0);
    }

    // nightvision_gen_1.h:80. smp_base = WRAP/ANISOTROPIC; the `SampleLevel(...,0)`
    // of the reference is an explicit-LOD fetch, which inside otherwise-uniform
    // control flow is the same as the derivative-based texture2D at LOD 0.
    vec3 color = texture2D(s_image, tc0 + vec2(offset * 0.02, 0.0)).xyz;

    // APPLY NOISE.
    color += jitter.y * (g.noiseAmp + ((u_deviceInfluence.x + psy_zone_intensity + rad_zone_intensity) / g.noiseDiv));

    // vignetting.
    color *= vignetteAmount * 0.75;

    return vec4(color * g.gain * g.coloring * lineNoise, 1.0);
}

// nightvision_gen_main.ps:11-18
void main()
{
    // nightvision_gen_1.h:21 / nightvision_gen_2.h:21 / nightvision_gen_3.h:21 -
    // all three generations open with this same line:
    //   float2 uv = I.hpos.xy * screen_res.zw;
    // SV_Position is the pixel centre in pixels and screen_res.zw is the RECIPROCAL
    // resolution, so the product is the normalized screen uv. gl_FragCoord in this
    // port is that same SV_Position value (bgfx injects it as
    // `float4 gl_FragCoord : SV_POSITION`), so the two agree and no half-pixel
    // compensation is needed - note that the sample below is still taken at
    // I.tc0 (the interpolated vertex uv) and NOT at this derived uv; the two are
    // the same value for a fullscreen quad.
    vec2 uv = gl_FragCoord.xy * u_screenRes.zw;

    if (u_nightVisionType.x == 2.0)
    {
        gl_FragColor = process_night_vision(v_texcoord0, uv, NightVisionGen(
            0.1,    // NVG_WARP_LINE_PERIOD_NVG_2    nightvision_gen_2.h:8
            5.0,    // NVG_WARP_LINE_INTENSITY_NVG_2 nightvision_gen_2.h:9
            10.0,   // the *10                        nightvision_gen_2.h:45/:67
            2.0,    // the 2.0 gain                   nightvision_gen_2.h:84
            0.075,  // the 0.075 noise amplitude      nightvision_gen_2.h:87
            3.0,    // the /3.0 divisor               nightvision_gen_2.h:87
            vec4(1.0, 2.0, 1.3, 1.0),  // coloring     nightvision_gen_2.h:39
            250.0));                    // /250 scanline width nightvision_gen_2.h:75
        return;
    }
    else if (u_nightVisionType.x == 3.0)
    {
        gl_FragColor = process_night_vision(v_texcoord0, uv, NightVisionGen(
            0.1,    // NVG_WARP_LINE_PERIOD_NVG_3    nightvision_gen_3.h:8
            0.0,    // NVG_WARP_LINE_INTENSITY_NVG_3 nightvision_gen_3.h:9 - NO warp
            5.0,    // the *5                         nightvision_gen_3.h:45/:67
            2.5,    // the 2.5 gain                   nightvision_gen_3.h:84
            0.05,   // the 0.05 noise amplitude       nightvision_gen_3.h:87
            4.0,    // the /4.0 divisor                nightvision_gen_3.h:87
            vec4(0.7, 2.0, 1.5, 1.0),  // coloring      nightvision_gen_3.h:39
            1.0e9));                               // scanline test has NO device
                                                    // term (gen_3:76) - 1e9 makes
                                                    // the +0 vanish
        return;
    }
    // night_vision_type.x == 1 AND every other value: the `else` at
    // nightvision_gen_main.ps:17 falls back to generation 1.
    gl_FragColor = process_night_vision(v_texcoord0, uv, NightVisionGen(
        0.5,    // NVG_WARP_LINE_PERIOD_NVG_1    nightvision_gen_1.h:8
        10.0,   // NVG_WARP_LINE_INTENSITY_NVG_1 nightvision_gen_1.h:9
        15.0,   // the *15                        nightvision_gen_1.h:45/:67
        1.5,    // the 1.5 gain                   nightvision_gen_1.h:81
        0.1,    // the 0.1 noise amplitude        nightvision_gen_1.h:84
        2.0,    // the /2.0 divisor                nightvision_gen_1.h:84
        vec4(0.5, 2.0, 0.5, 1.0),  // coloring      nightvision_gen_1.h:39
        100.0));                    // /100 scanline width nightvision_gen_1.h:76
}