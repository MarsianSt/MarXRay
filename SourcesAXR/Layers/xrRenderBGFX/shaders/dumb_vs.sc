$input a_position

#include <bgfx_shader.sh>

// AXR r3/dumb.vs, 1:1 - the whole file:
//
//   #include "common.h"
//   v2p_dumb main ( v_dumb I )
//   {
//       v2p_dumb O;
//       O.HPos = mul( m_WVP, I.P );
//       return O;
//   }
//   FXVS;
//
// v_dumb / v2p_dumb (common_iostructs.h) carry nothing but the clip position - the
// comment on v_dumb reads "Clip-space position (for rasterization)" - so this is the
// plain world*view*project transform with no varyings at all, the same shape as
// r3/accum_mask.vs. u_modelViewProj is bgfx's m_WVP; it already carries the light's own
// transform, which is why the accumulated mask runs over the light volume rather than
// over the world (accum_mask_vs.sc header).
//
// WIRING NOTE: bgfx pairs a vertex stage that declares no $output with a fragment stage
// that declares no $input, which is what dumb_ps.sc does, so the two form a valid program
// as they stand.
void main()
{
    gl_Position = mul(u_modelViewProj, float4(a_position, 1.0));
}