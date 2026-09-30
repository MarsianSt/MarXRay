$input v_texcoord0

#include <bgfx_shader.sh>

// The per-frame position snapshot the Anomaly screen-space shaders read as
// s_prev_pos (r2_RT_ssfx_prevPos, archive_sourse/Layers/xrRenderPC_R4/
// r4_rendertarget.cpp:548, D3DFMT_A16B16G16R16F), produced 1:1 from the
// reference's raw copy.
//
// The reference does this with a single call at the end of the frame, once per
// frame, outside any draw:
//
//   r4_rendertarget_phase_combine.cpp:368-369
//   if (ssfx_PrevPos_Requiered)
//       HW.pContext->CopyResource(rt_ssfx_prevPos->pTexture->surface_get(),
//                                 rt_Position->pTexture->surface_get());
//
// with ssfx_PrevPos_Requiered set by the phase that needs the history
// (:127 for the AO phase, :133 for the IL phase). The copy is raw - no shader,
// no format conversion, no scaling - and it lands AFTER the phase has already
// read the previous frame's contents, so rt_ssfx_prevPos at the time the AO
// shader samples it is always the frame before.
//
// bgfx has no resource-to-resource copy, so the same content is produced here by
// a pass that reads the position G-buffer and writes it out unchanged: this
// shader is the pixel side of that copy, and the C++ runs it at the full
// resolution into a ping-ponged pair of targets, feeding the pair the way the
// reference's single target is fed (the current frame's position on entry, the
// previous frame's on the frame after). The value a pixel sees is bit-identical
// to the reference's CopyResource.

// s_position: r2_RT_P, the packed G-buffer the reference copies from
// (r4_rendertarget_phase_combine.cpp:369).
SAMPLER2D(s_position, 0);

void main()
{
    // The copy is a copy: the texel goes through untouched, all four channels,
    // which is what makes the snapshot the same buffer the reference reads.
    gl_FragColor = texture2D(s_position, v_texcoord0);
}
