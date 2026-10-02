$input a_position, a_texcoord0
$output v_texcoord0, v_color0, v_fog
#include <bgfx_shader.sh>

// AXR r3/wmark.vs (30 lines), 1:1. This is the vertex stage of the reference
// wallmark pair shader:begin("wmark", "simple") - the VS is r3/wmark.vs, the PS
// is r3/simple.ps, which the port carries as simple_ps.sc and binds at
// bgfxWallMarks.cpp:77-78.
//
// Restored here, lost by the earlier passthrough: unpack_normal + wmark_shift
// (r3/wmark.vs:16-17, r3/shared/wmark.h:12-23), the coplanar bias that wins the
// depth test against the base geometry. The port had replaced it with a
// clip-space z nudge (the world_decal_vs.sc:12 trick), which biases the mark
// toward the camera in NDC instead of along the view ray in world space, so it
// moved with the projection and scaled with gl_Position.w.
//
// Restored as well, and both are live writes in the reference: o.c0 = 0 and
// o.fog = saturate(calc_fogging(v.P)) (r3/wmark.vs:26-27). Nothing downstream
// reads them - the reference's paired PS is r3/simple.ps, which reads tc0 and
// nothing else, so they are dead in R4 too - but the reference WRITES them, and
// a vertex stage that omits two of the reference's four outputs is not 1:1.
//
// bgfx does not tolerate the dead pair the way D3D does: bgfx_p.h:6218 rejects a
// program whose vertex outputs and fragment inputs differ, which is the same
// reason varying.def.sc dropped v_fogDepth. The fix is on the pixel side, not
// here: wmark_ps.sc is r3/simple.ps verbatim with the two extra varyings
// DECLARED (declaring an input a stage does not read is legal, omitting the
// match is not). bgfxWallMarks.cpp:77-78 still pairs this file with simple_ps.sc,
// so C++ has to switch that pair to wmark_ps.sc - reported, not done here
// (shader-only task).

// r3/common_functions.h:109, unpack_normal, verbatim. It is the D3DCOLOR
// 2*v-1 form (NOT the azimuth/elevation gbuf_unpack_normal of gbuffer_stage.h:
// 40), and it is fed v.Nh - a D3DCOLOR byte quadruple.
//
// That input is ZERO here, and it is zero in the reference as well: the wallmark
// batch is built as FVF::F_LIT = D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX1
// (FVF.h:34, wallmarksengine.cpp:56), and F_LIT carries no NORMAL, so the input
// layout declares none and the missing semantic reads as 0. Hence N is the
// constant vec3(-1,-1,-1) the decoder yields, and the P += N.xyz*NORMAL_SHIFT
// line of wmark_shift is a constant -0.007 world offset on all three axes in the
// reference too. It is reproduced as it is, not folded away.

// r3/common_functions.h:109
vec3 unpack_normal(vec3 v)
{
    return 2.0 * v - 1.0;
}

// r3/shared/wmark.h:5-8, verbatim.
#define NORMAL_SHIFT 0.007
#define MIN_SHIFT 0.003
#define MAX_SHIFT 0.011
#define RANGE 100.0

// r3/shared/wmark.h:12-23, wmark_shift, verbatim.
//
// The two engine uniforms it reads are taken from bgfx's predefined per-view
// matrices rather than declared separately:
//
//   eye_position  - RDEVICE.vCameraPosition (Blender_Recorder_StandartBinding.cpp:
//     315-322, r_Constant at :956). u_invView is world-from-view, so its
//     translation column IS the camera position in world space.
//   eye_direction - RDEVICE.vCameraDirection (Blender_Recorder_StandartBinding.cpp:
//     325-332, r_Constant at :957). That is the third row of the view matrix;
//     u_view is that matrix and AXR's view space looks down +z (the depth every
//     screen-space shader reads as P.z), so the row is (u_view[0][2],
//     u_view[1][2], u_view[2][2]).
//
// Note `s` is lerp(MIN_SHIFT, MAX_SHIFT, d) - the raw distance d in metres, not
// the clamped w right above it. wmark.h:19 spells it that way and wmark.h:18-19
// never uses w at all; that is the reference's own doing and it is kept.
vec4 wmark_shift(vec3 pos, vec3 norm)
{
    vec3 P = pos;
    vec3 N = norm;
    vec3 sd = u_invView[3].xyz - P;
    float d = length(sd);
    float w = min(d / RANGE, 1.0);
    float s = lerp(MIN_SHIFT, MAX_SHIFT, d);
    P += N.xyz * NORMAL_SHIFT;
    P -= normalize(vec3(u_view[0][2], u_view[1][2], u_view[2][2]) + normalize(P - u_invView[3].xyz)) * s;
    return vec4(P, 1.0);
}

// r2/common.h:72, calc_fogging - dot(w_pos, fog_plane) against the cl_fog_plane
// binder (Blender_Recorder_StandartBinding.cpp:138-162). The same uniform name
// the forward particle pair uses (particle_vs.sc:27).
uniform vec4 u_fogPlane;

float calc_fogging(vec4 w_pos)
{
    return dot(w_pos, u_fogPlane);
}

void main()
{
    // r3/wmark.vs:16-17
    vec3 N = unpack_normal(vec3(0.0, 0.0, 0.0));
    // r3/wmark.vs:17
    vec4 P = wmark_shift(a_position, N);

    // r3/wmark.vs:26 - o.c0 = 0. r3/wmark.vs:22-25 computes L_final from the
    // commented-out rgb / hemi / sun lines and the assignment to it is commented
    // out with them, so the whole channel is the scalar 0 in R4. The reference
    // member is float3 (COLOR0), so the alpha the bgfx varying carries has no
    // counterpart; the scalar broadcast is written as vec4(0.0).
    v_color0 = vec4(0.0);

    // r3/wmark.vs:27 - o.fog = saturate(calc_fogging(v.P)), fog from the world
    // coordinate. calc_fogging is r2/common.h:72, dot(w_pos, fog_plane) against
    // the cl_fog_plane binder (Blender_Recorder_StandartBinding.cpp:138-162); the
    // same uniform name the forward particle pair uses (particle_vs.sc:27).
    v_fog = saturate(calc_fogging(vec4(a_position, 1.0)));

    // r3/wmark.vs:18 - xform, input in world coords.
    gl_Position = mul(u_modelViewProj, P);

    // r3/wmark.vs:19 - copy tc. The reference's unpack_tc_base(v.tc, v.T.w,
    // v.B.w) scales by the tangent/binormal length; FVF::LIT carries no tangent
    // and no binormal (FVF.h:26-33), and the CPU already bakes the whole
    // projection into the uv (bgfxWallMarks.cpp:166, the (1+UV)*0.5 of
    // wallmarksengine.cpp:132), so a_texcoord0 is that tc verbatim.
    v_texcoord0 = a_texcoord0;
}
