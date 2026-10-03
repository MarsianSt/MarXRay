// AXR r2/water_puddles.ps - the pixel stage of the rain-puddle surface, 1:1.
//
// The reference wrapper is two lines (archive_sourse/shaders/r2/water_puddles.ps):
//
//     #define NEED_PUDDLES
//     #include "waterd.ps"
//
// so this file is r2/waterd.ps verbatim. NEED_PUDDLES selects nothing in the
// pixel stage: waterd.ps's own conditional block is guarded by
// USE_SOFT_WATER / NEED_SOFT_WATER (:27-35), and the puddle variant defines
// NEED_PUDDLES only. The soft-water depth-fade therefore stays OFF here, and
// the file is the plain deferred-water pixel stage.
//
// The output is a G-buffer NORMAL, not a colour: `return half4(faded, 0.0, alpha)`
// (:47) packs the distortion vector into rg, a hard 0 into b and the alpha
// coverage into a. That is why phase_puddles renders into rt_Generic_0
// (r2_rendertarget_phase_puddles.cpp:12) and not into the colour target.
$input v_waterTBase, v_waterTDist0, v_waterTDist1
#include <bgfx_shader.sh>

// s_base (r2/waterd.ps:18) - the puddle surface texture, bound as s_base by
// blender_water.cpp (C.r_dx10Texture("s_base", C.L_textures[0])), i.e.
// puddles.dds. See port/bgfxPuddles.cpp for what the port binds here.
SAMPLER2D(u_texture, 0);

// s_distort (r2/waterd.ps:12) - the scrolling distortion source, puddles_perlin.dds.
// Declared `uniform sampler2D s_distort;` in the reference at file scope, i.e.
// outside main(), and read twice inside it (:20, :21).
SAMPLER2D(u_distort, 1);

// r2/waterd.ps:13
//     #define POWER .5h
// The distortion remap gain.
#define POWER 0.5

void main()
{
    // r2/waterd.ps:18 - half4 t_base = tex2D(s_base, I.tbase);
    vec4 t_base = texture2D(u_texture, v_waterTBase);

    // r2/waterd.ps:20-21 - the two taps of the SAME distortion texture, at the
    // two scrolled coordinates the vertex stage produced.
    vec2 t_d0 = texture2D(u_distort, v_waterTDist0).xy;
    vec2 t_d1 = texture2D(u_distort, v_waterTDist1).xy;

    // r2/waterd.ps:22 - half2 distort = (t_d0+t_d1)*0.5;  // average
    vec2 distort = (t_d0 + t_d1) * 0.5;

    // r2/waterd.ps:23 - half2 zero = half2(0.5,0.5);
    vec2 zero = vec2(0.5, 0.5);

    // r2/waterd.ps:24 - half2 faded = lerp(distort, zero, t_base.a);
    // The base texture's ALPHA masks the distortion: where the puddle is opaque
    // the distortion goes to the neutral 0.5, where it is transparent the
    // distortion survives. This is the puddle outline, in the diffuse alpha.
    vec2 faded = mix(distort, zero, t_base.a);

    // r2/waterd.ps:37-39 - the three lines the reference then leaves dead:
    //     half2 faded_bx2 = (faded*2-1)*W_DISTORT_POWER;
    //     half  faded_dot = dot(half3(faded_bx2,0), .75);   //0.75
    //     half  alpha      = .5f;                            //abs (faded_dot);
    // `alpha` is the live half of that block - the commented-out `abs` is the
    // author's note that the dot product used to be the alpha - and it is the
    // scalar the return statement writes to .a. `faded_bx2` and `faded_dot`
    // are computed and never read, in R4 as well; they are not reproduced.
    float alpha = 0.5;

    // r2/waterd.ps:42 - faded = faded*POWER - .5*POWER + 0.5;
    // A gain of POWER about the neutral 0.5: the same remap the unused
    // W_DISTORT_POWER constant would have done, expressed through POWER.
    faded = faded * POWER - 0.5 * POWER + 0.5;

    // r2/waterd.ps:47 - return half4(faded, 0.0h, alpha);
    // Order in the reference is (rg = faded, b = 0.0, a = alpha).
    gl_FragColor = vec4(faded, 0.0, alpha);
}