#ifndef HUD_MASK_COMMON_H_INCLUDED
#define HUD_MASK_COMMON_H_INCLUDED

// AXR r3/hud_mask_common.h, 1:1. Included by exactly two pixel stages,
// hud_mask.ps and hud_frost.ps (both `#include "hud_mask_common.h"` right after
// common.h), so it is the only R4 header of this pass that is genuinely shared
// rather than file-local. Kept as a header here for the same reason gbuf_pack.h
// and smaa_axr.h are: two .sc files read the same declarations from it and a
// duplicated copy in each would be a second place for them to drift apart.
//
// The AntiAliasingStruct below is DEAD on this pass and is kept verbatim because
// it is in the reference file: it is an SMAA vertex-output struct
// (texCoord0..texCoord6, matching smaa_bweight_calc.vs / smaa_edge_detect.vs's
// v2p_smaa) and neither hud_mask.ps nor hud_frost.ps declares a main() that takes
// it. Nothing in the R4 tree outside smaa_* instantiates it either. It is carried
// as a comment rather than as a struct because a struct nobody instantiates costs
// a varying-slot declaration that bgfx would then have to see on the VS side too,
// and the SMAA stages in this port already carry their own taps directly
// (smaa_bweight_calc_ps.sc, smaa_edge_detect_ps.sc, smaa_neighbour_blend_ps.sc).
//
//   struct AntiAliasingStruct
//   {
//       float2 texCoord0 : TEXCOORD0;
//       float2 texCoord1 : TEXCOORD1;
//       float2 texCoord2 : TEXCOORD2;
//       float2 texCoord3 : TEXCOORD3;
//       float2 texCoord4 : TEXCOORD4;
//       float4 texCoord5 : TEXCOORD5;
//       float4 texCoord6 : TEXCOORD6;
//   };

// s_hud_mask - the gasmask overlay texture. Declared in this header in the
// reference (r3/hud_mask_common.h:26) and used only by hud_mask.ps:74
//     float4 gasmask_tex = s_hud_mask.Sample( smp_nofilter, I.tc0 );
// Sampler stage 1 in this port; see hud_mask_ps.sc for the full stage argument
// (the reference binds by name, this port by stage number).
SAMPLER2D(s_hud_mask, 1);

// hud_mask_params - declared in the reference at hud_mask_common.h:28 as
// `uniform float2 hud_mask_params;` and read by NOTHING in either pixel stage:
// hud_mask.ps never mentions it, hud_frost.ps has its own hud_frost_params. It is
// carried here as the port's own uniform declaration rather than dropped, so the
// file set matches; it is bound to a vec4 in this port because bgfx uniforms are
// vec4, and .xy holds the reference's float2.
uniform vec4 u_hudMaskParams;

// Gasmask settings (r3/hud_mask_common.h:30-33).
#define GM_DIST_INT 0.1        // Refraction intensity  - hud_mask.ps:78, refr_tc.xy
#define GM_DIFF_INT 0.15       // Diffuse cracks intensity - hud_mask.ps:87
#define GM_VIG_INT 0.5         // Vignette intensity   - DEAD in hud_mask.ps: the
                               // vignette was replaced by the aspect-corrected
                               // refl_att at hud_mask.ps:94-99, GM_VIG_INT has no
                               // reader in the file.

// Glass reflection settings (r3/hud_mask_common.h:35-37).
#define GM_VIS_NUM 16          // Reflection quality   - hud_mask.ps:57 (loop bound)
#define GM_VIS_RADIUS 0.45     // Reflection radius   - hud_mask.ps:52/:56/:57
#define GM_VIS_INTENSITY 1.0   // Reflection intensity - hud_mask.ps:65

#endif // HUD_MASK_COMMON_H_INCLUDED