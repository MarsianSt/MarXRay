$input v_texcoord0

#include <bgfx_shader.sh>

// The resolve-side read of the SSFX occlusion, 1:1 with the sampling the
// reference's combine does on the AO accumulation target.
//
// The AO phase of the Anomaly "SCREEN SPACE SHADERS - UPDATE 21" set renders
// its occlusion at a reduced resolution: game_unpacked/shaders/r3/ssfx_ao.ps
// :31-32 scales the incoming coordinate by ao_setup.x, and every consumer reads
// the result back with `I.tc0 / setup.x` - combine_1.ps:171 for the companion
// indirect-light term that shares the target and the same convention,
//
//   float3 IL_sample = ssfx_il.Sample(smp_linear, I.tc0 / ssfx_il_setup.x).rgb;
//
// which is the same expression with the AO's own setup. The
// R2FLAGEXT_SSAO_HALF_DATA gate (archive_sourse/Layers/xrRenderPC_R4/r4.cpp:
// 294, r4_rendertarget.cpp:838-842) is the half-resolution instance of it: the
// target is dwWidth/2 x dwHeight/2 (r4_rendertarget_phase_ssao.cpp:175-190) and
// the full-resolution consumer magnifies it back by that same division.
//
// So this pass is the upsample half of the contract: it runs at the full
// resolution, converts its coordinate with tc0 / u_ao_setup.x, and hands the
// resolve a full-resolution texture - which is what the resolve's s_occ slot
// expects. The occlusion factor travels in the .w of the chain's last step
// (ssfx_ao_blur.ps:69) and the disocclusion mask in .r (:69, unchanged from
// ssfx_ao.ps:177); the resolve multiplies one scalar (combine_1.ps:183
// `hdiffuse *= occ`), and the mask is not part of that product, so the factor
// is written to .r where the resolve reads it
// (deferred_light_ps.sc:697, texture2D(s_occ, tc).x).
//
// Sampling is bilinear, which is smp_linear (combine_1.ps:171, the sampler the
// reference declares for these textures), and the target of the reduced
// resolution is read with U/V addressing; both come from how the port creates
// the chain's textures.

// The blurred AO of the reduced-resolution chain, i.e. the reference's
// r2_RT_ssfx_ao accumulation target after its blur steps (blender_blur.cpp:
// 241-261 for the elements, r2_types.h:46 for the name).
SAMPLER2D(ssfx_ao, 0);

// ao_setup, ssfx_ao.ps:16 - Res, Intensity, -, Radius. Only .x, the resolution
// divisor, is read; it is the same value the occlusion pass scales its
// coordinate with (ssfx_ao.ps:31-32).
uniform vec4 u_ao_setup;

void main()
{
    // combine_1.ps:171, the coordinate conversion.
    vec2 tc = v_texcoord0 / u_ao_setup.x;

    // The factor: the chain's .w (ssfx_ao_blur.ps:69), the value the reference's
    // combine multiplies into the ambient term. 1.0 is unoccluded, which is
    // what ssfx_ao.ps:122 produces for a surface with no occlusion.
    float occ = texture2D(ssfx_ao, tc).w;

    // The reference's own saturation on the way out (ssfx_ao.ps:179
    // saturate(float4(...))), kept so the magnification cannot produce a value
    // outside the range the kernel is defined over.
    gl_FragColor = vec4(saturate(occ), 0.0, 0.0, 1.0);
}
