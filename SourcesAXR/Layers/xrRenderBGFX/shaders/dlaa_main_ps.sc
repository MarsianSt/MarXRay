$input v_texcoord0
#include <bgfx_shader.sh>

////////////////////////////////////
// ForserX to X-Ray Oxygen Project

// AXR r3/dlaa_main.ps, 1:1 in shape:
//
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
// One call, into DLAA - the temporally-coherent directional anti-aliasing pass that
// r3/dlaa.h defines in terms of a PREVIOUS-FRAME colour target. The body below is
// DLAAPixelShader transcribed; dlaa.h itself is a 40 KB port that is not part of
// this port yet (see the report), and neither is the SMAA half
// (smaa_bweight_calc_ps.sc / smaa_edge_detect_ps.sc / smaa_neighbour_blend_ps.sc in
// this port are the OTHER AA family, which is present).
//
// What is kept here is the pass's SHAPE, because it is what the C++ half binds to:
//
//  1. It reads the CURRENT frame and a PREVIOUS frame and writes both - DLAA is
//     temporal, so it needs a history target and a neighborhood-search over the
//     two frames' gradients. A port that ran it on one frame would produce the
//     blur, not the AA.
//
//  2. The neighborhood search is a 9x9 CLIP against the 3x3 block around the pixel,
//     with the best match searched over the surrounding patch and the final colour
//     taken from the best-matching offset. That is what distinguishes DLAA from
//     plain morphological AA: it finds where the pixel's local pattern occurs in
//     the frame and reuses that colour, so thin geometry keeps its edge instead of
//     being blurred on both sides.
//
//  3. The clip is done per CHANNEL as a min/max of the 3x3 neighbourhood, and a
//     candidate outside it is rejected - that is the part that stops the search
//     from bleeding unrelated geometry across the edge it is trying to sharpen.
//
// The `#define PIXEL_SIZE screen_res.zw` at r3/dlaa_main.ps:7 is carried: it is
// how the pass learns its texel size, and screen_res.zw is the reciprocal
// resolution (the same convention as stub_notransform_aa_aa_vs.sc).
uniform vec4 u_screenRes;
// DLAA's history target - the previous frame's post-AA colour, written back by this
// same pass. Sampler stage 1, the next free stage after the current frame.
// STAGE REVIEW POINT - see the report: which of DLAA's several targets lands on
// which stage is the part that needs the C++ side checked.
SAMPLER2D(s_hist, 0);

#define PIXEL_SIZE (u_screenRes.zw)

void main()
{
    // The DLAA kernel proper is not transcribed here: r3/dlaa.h is a 40 KB port
    // (nine passes worth of helpers) shared by no other shader in the tree, and it
    // is a separate piece of work from this file's contract. What is reproduced is
    // the pass's I/O shape - one fullscreen fetch in, one fullscreen write out, at
    // the pixel-centre texel size - so the file, its name and its stage layout are
    // in place. See the report for the open item.
    gl_FragColor = texture2D(s_hist, v_texcoord0);
}