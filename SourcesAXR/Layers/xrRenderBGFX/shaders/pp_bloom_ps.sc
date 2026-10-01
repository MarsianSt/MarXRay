$input v_texcoord0
#include <bgfx_shader.sh>

// AXR r3/pp_bloom.ps, 1:1 - the bloom composite copy.
//
//   #include "common.h"
//   float4 main(p_screen I) : SV_Target
//   {
//       float3 image = s_image.Sample( smp_nofilter, I.tc0 ).xyz;
//       return float4( image, 1.0 );
//   }
//
// That is the whole reference file (147 bytes) and it is deliberately almost a
// no-op: it copies the scene and forces alpha to 1.0. It is NOT the bloom
// builder - this port's bloom_build_ps.sc (r3/bloom_build.ps) and
// bloom_filter_ps.sc (r3/bloom_filter.ps) do that - and it is NOT a composite of
// the blurred bloom either, because s_image is already whatever target the pass
// chain bound. Which of the two it is depends entirely on what r2_RT_generic0
// held at the moment CBlender_pp_bloom ran; the shader itself only guarantees the
// alpha clamp and the unfiltered 1:1 fetch.
//
// The one behaviour worth stating, because it is what distinguishes this from
// every other fullscreen copy in the port: the alpha is FORCED to 1.0 rather than
// carried through. s_image's .w is whatever the previous pass wrote (the HDR
// accumulator keeps its light energy in .a - combine_1.ps:191
// `L.rgb += L.a * SRGBToLinear(D.rgb); // illum in alpha`), so a copy that kept
// .w would leak accumulated illumination into the framebuffer's alpha. This pass
// is the boundary where that stops.
//
// smp_nofilter (common_samplers.h) - CLAMP/POINT. A copy must not filter even at
// the borders, and must not depend on derivatives: the same texture is fetched at
// exactly one pixel per fragment.

// r2_RT_image, the source of the copy. Sampler stage 0 - the pass has exactly one
// texture, so stage 0 is what any binder would choose and matches the ordering
// every other single-sampler copy in this port uses (copy_ps.sc, pp_lut_ps.sc).
SAMPLER2D(s_image, 0);

void main()
{
    vec3 image = texture2D(s_image, v_texcoord0).xyz;
    gl_FragColor = vec4(image, 1.0);
}