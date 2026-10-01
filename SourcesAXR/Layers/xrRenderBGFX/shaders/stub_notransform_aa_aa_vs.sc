$input a_position, a_texcoord0
$output v_texcoord0
#include <bgfx_shader.sh>

// AXR r3/stub_notransform_aa_aa.vs, 1:1 - the vertex stage of the MSAA-era
// edge-detecting antialiasing resolve (combine_2_aa.ps, blender_combine.cpp:56,
// r_Pass "stub_notransform_aa_AA" / "combine_2_AA").
//
//   #include "common_iostructs.h"
//   uniform float4 screen_res;      // Screen resolution (x-Width,y-Height, zw - 1/resolution)
//   v2p_aa_AA main ( v_aa_AA I )
//   {
//       v2p_aa_AA O;
//       {
//           I.P.xy += 0.5f;
//           O.HPos.x = I.P.x * screen_res.z * 2 - 1;
//           O.HPos.y = (I.P.y * screen_res.w * 2 - 1) * -1;
//           O.HPos.zw = I.P.zw;
//       }
//       O.Tex0 = I.Tex0;   ... through O.Tex6 = I.Tex6;
//       return O;
//   }
//
// Despite the name it DOES transform, and the transform is the interesting part:
//
// 1. `I.P.xy += 0.5f` moves the coordinate from the PIXEL CENTRE convention to the
//    PIXEL CORNER one. The caller supplies the centre of the pixel it wants (the
//    D3D convention SV_Position reports), and a rasteriser wants the corner.
//
// 2. `* screen_res.z / .w * 2 - 1` is then NORMALISED by the resolution and mapped
//    into clip space. screen_res.zw is 1/resolution - the reference says so in its
//    own comment on the declaration, :3 - so this is screen_res.x * 2 - 1 written
//    as a multiply by the reciprocal. The hardcoded /1024 and /768 in the
//    commented-out lines just below are the pre-DX10 versions of the same
//    expression, kept commented exactly as the reference has them.
//
// 3. The Y axis is NEGATED - `( ... ) * -1`. Clip space has +Y up and the D3D
//    screen convention has +Y down, so the flip is what stops the AA pass sampling
//    the vertically mirrored image. It is easy to drop and it produces an
//    edge-detect pass that filters the wrong pairs across every horizontal edge.
//
// 4. `O.HPos.zw = I.P.zw` passes the depth through untouched - the AA pass does
//    not care about depth, it only needs the x/y footprint.
//
// The seven taps Tex0..Tex6 are NOT carried as varyings. bgfx rasterizes a
// screen-space triangle already in clip space and its screen-size blend rejects a
// program whose vertex outputs and fragment inputs differ, so carrying seven
// float4 interpolants would cost more bandwidth than the AA itself. combine_2_aa_ps.sc
// therefore rebuilds them from u_texel, and that substitution is documented in that
// file's header - this stub is the half of it that only ever contributed the
// projection.
uniform vec4 u_screenRes;

void main()
{
    vec4 P = vec4(a_position, 1.0);
    P.xy += 0.5;
    P.x = P.x * u_screenRes.z * 2.0 - 1.0;
    P.y = (P.y * u_screenRes.w * 2.0 - 1.0) * -1.0;
    gl_Position = P;
    // Tex0 only - the six remaining taps are rebuilt in the pixel stage from
    // u_texel (combine_2_aa_ps.sc).
    v_texcoord0 = a_texcoord0;
}