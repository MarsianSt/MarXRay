$input a_position
$output v_texcoord0
#include <bgfx_shader.sh>

/**
 * @ Version: SCREEN SPACE SHADERS - UPDATE 20
 * @ Description: Terrain Shader ( Shadows )
 * @ Modified time: 2024-01-13 22:30
 * @ Author: https://www.moddb.com/members/ascii1457
 * @ Mod: https://www.moddb.com/mods/stalker-anomaly/addons/screen-space-shaders
 */

// AXR r3/shadow_direct_terrain.vs - the terrain shadow caster.
//
// Reference body, r3/shadow_direct_terrain.vs:13-28:
//
//   struct a2v { float4 P : POSITION; };
//   v2p_shadow_direct main ( a2v I )
//   {
//       v2p_shadow_direct O;
//       // Apply a small offset to avoid the Parallax depth offset.
//       float4 pos = I.P;
//       pos.y -= 0.1f;
//       O.hpos = mul( m_WVP, pos );
//   #ifndef USE_HWSMAP
//       O.depth = O.hpos.z;
//   #endif
//       return O;
//   }
//
// Its whole content is the half-line `pos.y -= 0.1f;` at :22 and the reason given
// in the comment right above it: "Apply a small offset to avoid the Parallax depth
// offset." Terrain is the one caster whose pixel stage can do PARALLAX OCCLUSION
// MAPPING - the offset in deffer_terrain_* / sload.h's UpdateTC reads the depth
// buffer and steps the base-map lookup along the view ray, which means a texel
// contributes to a DIFFERENT pixel than the one whose depth it stores. Without
// this bias the terrain's own shadow lookup lands one texel off and every
// slope facing the sun grows a shadow acne band; dropping the caster 0.1 world
// units along -Y (the terrain's own up is +Y in the heightfield frame, so this
// pushes the caster under the surface) moves the stored depth away from the
// parallax-displaced position. Nothing else in the reference file does this, which
// is why the terrain caster has its own VS rather than reusing the static one.
//
// The offset is applied to the OBJECT-SPACE position before m_WVP, exactly as the
// reference does - not to the world or clip position - so it lands along the
// instance-transformed -Y of the terrain patch, which is the direction the
// parallax term displaces along.
//
// u_modelViewProj substitutes for m_WVP; see shadow_direct_base_vs.sc.
// O.depth is not written (no HW depth comparison on this backend);
// v_texcoord0 is the unused carrier bgfx requires (varying.def.sc:18-20).
void main()
{
    // Apply a small offset to avoid the Parallax depth offset.
    vec4 pos = vec4(a_position, 1.0);
    pos.y -= 0.1;
    gl_Position = mul(u_modelViewProj, pos);
    v_texcoord0 = vec2(0.0, 0.0);
}