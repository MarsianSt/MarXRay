// AXR r3/accum_indirect_nomsaa.ps - the MSAA-suffix variant of the base accumulator. This is the
// whole of the reference file:
//
// #undef MSAA_OPTIMIZATION
// #include "accum_indirect.ps"
//
// The body below is accum_indirect_ps.sc - the port of the file this wrapper includes - byte for
// byte. The wrapper changes no statement: it flips MSAA_OPTIMIZATION (and, for
// the _msaa0.._msaa7 forms, ISAMPLE) at preprocess time, and this port draws
// single-sampled everywhere, which is the configuration MSAA_OPTIMIZATION = 0 selects.
// R4's own blender_* C++ names the suffixed file per element and per MSAA state, so
// the file NAMES are half of the contract with the recorder even though the bodies
// are identical - see accum_indirect_ps.sc for the per-class note.
//
$input v_texcoord0

#include <bgfx_shader.sh>
#include <gbuf_pack.h>

// accum_indirect.ps (game_unpacked/shaders/r3), the CBlender_accum_reflected
// element (blender_light_reflected.cpp:15, dx10_msaa=0 arm ->
// accum_indirect_nomsaa, which is just `#undef MSAA_OPTIMIZATION` + this file).
//
// It is NOT the light probe / irradiance volume pass and it is NOT a light map:
// the source calls itself "this is a float-sphere", and the whole term is one
// quadratic falloff of the per-photon area lights light::gi_generate() baked
// into light::indirect. The three factors are exactly the reference's:
//   att    saturate(1 - rsqr * Ldynamic_pos.w)      q-linear, as plight_local's
//   light  saturate(dot(-L2P_N, N))                  Lambert against the G-buffer N
//   hemi   saturate(dot( L2P_N, direction))          how much the photon "sees"
//                                                      this surface, the wrap term
//                                                      that makes it a sphere
// so a hemisphere-filling area source reads as a soft round pool of light with no
// directional falloff at all.
//
// The reference has no BRDF here: unlike accum_base / accum_omni_unshadowed it
// does not call compute_lighting, and it never reads the albedo (gbd.C is only
// touched under ENCHANTED_SHADERS_ENABLED). The output is a raw radiance sum
// multiplied into the accumulator by the blend state, not a lit colour.
//
// Where it lands: the same rt_Accumulator the sun and the point/spot volumes
// write (r4_rendertarget.cpp:770 s_accum_reflected -> r2_RT_accum), added with
// BLEND ADD - blendp() at lmodel.h:98 is the identity (`return value;`, the
// DX10 TODO), so the accumulation is the D3DBLEND_ONE/D3DBLEND_ONE pair
// blender_light_reflected.cpp:11-15 declares with blend = o.fp16_blend.
//
// Dead in this configuration, exactly as in the reference. The only caller is
// CRender::render_indirect (r2_R_lights.cpp:277), which returns immediately
// unless ps_r2_ls_flags.test(R2FLAG_GI) - and R2FLAG_GI (xrRender_console.h:204,
// = 1<<6) is NOT in the ps_r2_ls_flags initialiser (xrRender_console.cpp:247-264),
// so the console var r2_gi defaults to 0. Under it the pass is ported and bound,
// and skipped; nothing in this file runs unless the flag is turned on.

#define MAX_INDIRECT 64

// The per-photon area lights, built by the port's CollectIndirectLights() out of
// light::indirect exactly as CRender::render_indirect builds LIGEN
// (r2_R_lights.cpp:277-311) builds it: a synthetic IRender_Light::REFLECTED whose
// position is the photon hit point, whose direction is the reflected direction
// LI.D and whose range comes from the Emax -> Emin linear-falloff solve.
//   [0] Ldynamic_pos   (L_pos_view.xyz, 1/(L_R*L_R))  r4_rendertarget_accum_reflected.cpp:46
//   [1] Ldynamic_color (L_clr.rgb, L_spec)             the same file, :47
//   [2] `direction`    (L_dir_view.xyz, 0)              the same file, :48 - the
//       global the shader's own header declares ("float3 direction;", :8) and the
//       reference builds with mView.transform_dir + normalize (:41-42)
uniform vec4 u_indirect[MAX_INDIRECT * 3];
//   .x number of photons actually accumulated this frame.
uniform vec4 u_indirectCount;

// The G-buffer, on the stages the port's other accumulators use: attachment 1 is
// the view-space position (bgfxHDR::BindScene), attachment 2 is f_deffer::position
// with the packed normal in .xy (gbuffer_stage.h:106-111, gbuf_pack.h:120-123).
// The reference declares s_diffuse / s_normal / s_material / s_accumulator
// (blender_light_reflected.cpp:19-22) but reads only P and N off this file -
// ENCHANTED_SHADERS_ENABLED is off (r4.cpp:1485-1486 gates it on
// o.dx11_es_addon_enabled, the licensed addon, never on in this build), so gbd.C
// is not referenced. s_accumulator is the blend target, not an input.
SAMPLER2D(s_position, 1);
SAMPLER2D(s_gbuf, 2);

void main()
{
    vec2 tc = v_texcoord0;
    vec3 P = texture2D(s_position, tc).xyz;
    vec4 G = texture2D(s_gbuf, tc);

    // The reference masks this element with the same accumulator-phase stencil
    // every other accum_* uses - D3DCMP_LESSEQUAL, 0x01 (blender_light_reflected.cpp
    // draws it through the shared set_Stencil calls; :56 of the accum_reflected pass),
    // i.e. "only pixels some G-buffer writer covered". bgfx has no stencil and no
    // per-photon geometry, so the position G-buffer carries the same test: sky and
    // clouds never write attachment 1, which leaves P at the clear value 0. Zero is
    // the identity of the additive blend, and skipping the loop also keeps the
    // normalize() of a zero L2P out of reach.
    if (dot(P, P) < 1e-6)
    {
        gl_FragColor = vec4(0.0, 0.0, 0.0, 0.0);
        return;
    }

    vec3 N = gbuf_unpack_normal(G.xy);

    vec3 result = vec3(0.0);
    for (int i = 0; i < int(u_indirectCount.x); ++i)
    {
        vec4 LdynPos = u_indirect[i * 3 + 0];
        vec4 LdynColor = u_indirect[i * 3 + 1];
        vec4 direction = u_indirect[i * 3 + 2];

        // accum_indirect.ps:24-27, the four reference lines unchanged.
        vec3 L2P = P - LdynPos.xyz;             // light2point
        vec3 L2P_N = normalize(L2P);            // light2point
        float rsqr = dot(L2P, L2P);             // distance 2 light (squared)
        float att = saturate(1.0 - rsqr * LdynPos.w); // q-linear attenuate
        float light = saturate(dot(-L2P_N, N));
        float hemi = saturate(dot(L2P_N, direction.xyz));

        // accum_indirect.ps:38, the non-enchanted return. blendp() is the identity
        // (lmodel.h:98) and the alpha is written as 0 exactly as the reference does -
        // rt_Accumulator is A16B16G16R16F (r4_rendertarget.cpp:456), so the alpha
        // channel is a real one and the reference really does zero it.
        result += LdynColor.xyz * att * light * hemi;
    }

    gl_FragColor = vec4(result, 0.0);
}