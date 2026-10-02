$input v_texcoord0
#include <bgfx_shader.sh>

////////////////////////////////////
// ForserX to X-Ray Oxygen Project

// AXR r3/dlaa_main.ps, 1:1:
//   ////////////////////////////////////
//   // ForserX to X-Ray Oxygen Project
//   #include "common.h"
//   #define PIXEL_SIZE screen_res.zw
//   #include "dlaa.h"
//   float4 main( p_screen I ) : SV_Target
//   {
//       return DLAAPixelShader( I.tc0 );
//   }
//
// The reference's PIXEL_SIZE is `screen_res.zw`, the reciprocal resolution, which is
// the same convention as stub_notransform_aa_aa.vs; u_screenRes carries it here.
// dlaa.h is ported in full next door (dlaa.h, from r3/dlaa.h), so the body below is
// the reference's one call into the DLAA kernel - the directional, temporally
// coherent AA of the neighborhood search in dlaa.h:29-157.
//
// What the pass is, for the record:
//  1. DLAAPixelShader reads the CURRENT frame only (dlaa.h:36-40, :51-54, :78-79);
//     it is a directional edge-blur, not a history blend. The comment that used to
//     sit here claimed it read a previous frame and did a 9x9 search over a history
//     target; r3/dlaa.h has no sampler but s_image and no 9x9 loop - those claims
//     described DLAA as its own author described it, not as this file implements it.
//     The pass's target history does live outside this shader (the AA chain's ping-pong
//     colour target is the pass's real input), so the port still binds a second
//     sampler for it at stage 1, the next free stage after s_image.
//  2. The four accumulators' worth of short- and long-axis taps (:42-43, :78-79) give
//     two edge masks and two blur directions; clr is blended toward the horizontal
//     blur by the vertical edge mask and toward the vertical blur by the horizontal
//     one scaled by 0.5 (:72-73) - the 0.5 is TFU2's 1.0, per the reference's own note.
//  3. The long-edge arm (:87-141) then finds where the pixel's own intensity falls
//     between its neighbours along each axis and reconstructs the colour from that
//     side, which is what keeps thin geometry sharp instead of blurred on both sides.
uniform vec4 u_screenRes;
SAMPLER2D(s_image, 0);
SAMPLER2D(s_hist, 1);

#include <dlaa.h>

void main()
{
    gl_FragColor = DLAAPixelShader(s_image, v_texcoord0, u_screenRes.zw);
}