#include <bgfx_shader.sh>

// AXR r3/dumb.ps, 1:1 - the whole file, three lines:
//
//   #include "common.h"
//   float4 main() : SV_Target
//   { return 0; }
//
// It is the occlusion stub of the light phase and it is LIVE in R4, not dead as
// the shader inventory suggested. It is bound four ways, all of them as the
// pixel stage that consumes a light's stencil-masked volume:
//
//   blender_light_mask.cpp:17   r_Pass("accum_mask", "dumb", ...)   SE_MASK_SPOT  / :25 SE_MASK_POINT
//   blender_light_mask.cpp:91   r_Pass("accum_mask", "dumb", ...)   the two direct-mask lights
//   blender_light_occq.cpp:16   r_Pass("dumb", "dumb", ...)         the occlusion-query fill
//   blender_deffer_model.cpp:151 r_Pass("shadow_direct_model", "dumb", ...)  the model shadow fill
//
// The two reference vertices are split the way R4 splits them: blender_light_mask.cpp pairs
// it with accum_mask (accum_mask_vs.sc) and blender_deffer_model.cpp / blender_light_occq.cpp
// pair it with plain screen-space and with stub_notransform_t, both of which the port already
// has. So this is the pixel stage on its own; dumb_vs.sc is the separate vertex stage of
// r3/dumb.vs, which is its own program (see there).
//
// The vertex stage that reaches this shader writes nothing back - that is the whole point of
// it: the volume is rasterized only to hold the stencil the light's own geometry leaves
// (r4_rendertarget.cpp:242 "dumb test"), so the color write is a constant zero and is
// discarded by the stencil test that guards it (blender_light_mask.cpp:18-22 /
// :91-96, blender_deffer_model.cpp:151-155).
void main()
{
    gl_FragColor = vec4(0.0, 0.0, 0.0, 0.0);
}