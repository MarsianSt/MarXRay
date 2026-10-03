// AXR r3/model_def_lq.ps - the FORWARD pixel stage for blended models, 1:1.
//
// The reference pair is r3/model_def_lq.vs + r3/model_def_lq.ps, bound by
// blender_deffer_model.cpp:70-75 for every bForward blender with iElement 0 or
// 1, with:
//
//     C.r_Pass   (vsname, psname, TRUE, TRUE, FALSE, TRUE,
//                 D3DBLEND_SRCALPHA, D3DBLEND_INVSRCALPHA, TRUE, oAREF.value);
//     C.r_dx10Texture("s_base", C.L_textures[0]);
//     C.r_dx10Sampler("smp_base");
//
// i.e. SRCALPHA / INVSRCALPHA blending into rt_Generic_0 (the LDR colour the
// forward pass draws over, r4_rendertarget_phase_combine.cpp:374-388), alpha
// tested against oAREF, strict sorted. The port pairs this file with
// model_def_lq_vs.sc in bgfxForwardProgramGet / bgfxSkinDrawMesh
// (port/bgfxRenderCompat.cpp) and submits into bgfxHDR::kForwardView.
$input v_texcoord0, v_color0, v_fog
#include <bgfx_shader.sh>

// s_base - model_def_lq.ps:15 `s_base.Sample(smp_base, I.tc0)`, i.e. the level
// shader's first texture. The port binds the model diffuse on slot 0 under this
// name (bgfxSkinDrawMesh's u_texture).
SAMPLER2D(u_texture, 0);

// fog_color - the constant model_def_lq.ps:21 lerps towards. The port binds the
// environment fog colour under this name (u_fogColor, the same uniform
// deffer_base_flat_ps.sc / combine_1_ps.sc read).
uniform vec4 u_fogColor;

void main()
{
    // model_def_lq.ps:14-15. The commented-out tex2D line above it is the
    // DX9 spelling of the same read; only the SM4 form is live.
    vec4 t_base = texture2D(u_texture, v_texcoord0);

    // :17  float3 light = I.c0;   - the vertex stage's calc_model_lq_lighting.
    vec3 light = v_color0.rgb;

    // :18  float3 final = light * t_base * 2;
    // The factor 2 is the reference's own (it compensates the half-precision
    // multiply of the original); the reference multiplies a float3 by the
    // float4 t_base and assigns the product to a float3, i.e. it keeps the rgb
    // product and DISCARDS t_base.a - which is what .rgb spells here.
    vec3 final = light * t_base.rgb * 2.0;

    // :20-21  // Fogging
    //         final = lerp(fog_color, final, I.fog);
    final = mix(u_fogColor.rgb, final, v_fog);

    // :24  return float4(final.rgb, I.fog * I.fog * t_base.a);
    // The alpha is the FOG FACTOR SQUARED times the texture alpha - so a surface
    // deep in the fog fades out even where its texture is opaque, which is what
    // makes this pair usable as a strict-sorted forward surface.
    gl_FragColor = vec4(final.rgb, v_fog * v_fog * t_base.a);
}