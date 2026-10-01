$input a_position, a_texcoord0, a_normal, a_tangent, a_bitangent
$output v_texcoord0
#include <bgfx_shader.sh>

// AXR r3/shadow_direct_base.vs - the reference name of what this port ships as
// shadow_vs.sc. Both files exist and both compile; this one carries the R4 file
// name so the C++ half of the contract (C.r_Pass("shadow_direct_base",
// "shadow_direct_base", FALSE), archive_sourse/Layers/xrRenderPC_R4/
// blender_ssao.cpp's sibling blender_bmmd.cpp:184) resolves by the same names the
// reference uses, and shadow_vs.sc stays as the historical name.
//
// Reference body, r3/shadow_direct_base.vs:11-19:
//
//   struct a2v { float4 P : POSITION; };
//   v2p_shadow_direct main ( a2v I )
//   {
//       v2p_shadow_direct O;
//       O.hpos = mul( m_WVP, I.P );
//   #ifndef USE_HWSMAP
//       O.depth = O.hpos.z;
//   #endif
//       return O;
//   }
//
// The port substitutes u_modelViewProj for m_WVP: AXR feeds this pass
// xform_world = identity, xform_view = identity and
// xform_project = fuckingsun->X.D.combine (r2_R_sun.cpp:729-731), i.e. the sun
// matrix ALONE, and bgfx splits that pair into a view and a projection so the same
// product is reachable as u_modelViewProj (bgfxHDR::ShadowPass). The per-object
// model matrix (FTreeVisual::GetTreeXform) arrives through bgfx's own instance
// transform, which is the AXR xform_world slot.
//
// O.depth (the non-HW branch) is NOT written: the port has no hardware
// depth-comparison sampler, so the depth travels through gl_FragCoord.z in
// shadow_ps.sc, which is the rasteriser's own interpolation of hpos.z/hpos.w -
// the same value a D24X8/D32F shadow map would have stored.
// v_texcoord0 is an unused carrier: bgfx rejects a program whose vertex outputs
// and fragment inputs differ (bgfx_p.h:6218), so a VS with no varying at all
// cannot be paired with a PS (see varying.def.sc:18-20). a_texcoord0, a_normal,
// a_tangent and a_bitangent are declared and unused - the reference's a2v carries
// only POSITION, and the extra attributes are what the aref/twig/terrain siblings
// in this same family read, so the layout is shared.
void main()
{
    gl_Position = mul(u_modelViewProj, vec4(a_position, 1.0));
    v_texcoord0 = vec2(0.0, 0.0);
}