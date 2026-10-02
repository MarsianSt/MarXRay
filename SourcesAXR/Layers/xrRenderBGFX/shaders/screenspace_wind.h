/**
 * @ Version: SCREEN SPACE SHADERS - UPDATE 19
 * @ Description: Wind Main File
 * @ Modified time: 2023-12-23 16:05
 * @ Author: https://www.moddb.com/members/ascii1457
 * @ Mod: https://www.moddb.com/mods/stalker-anomaly/addons/screen-space-shaders
 */

// AXR r3/screenspace_wind.h, 1:1. This is the Anomaly wind header: the flow-map
// texture, the per-frame wind animation vector, the two per-subsystem setup quads
// and the three functions every animated r3 writer calls -
// ssfx_wind_setup(), ssfx_wind_grass(), ssfx_wind_tree_trunk(),
// ssfx_wind_tree_branches().
//
// It was not part of this port until now; the four tree casters spelled their wind
// calls out with stub bodies returning vec3(0), which is why the tree shadows did
// not move. r3 includes it from ten writers: the four shadow_direct_tree* casters,
// deffer_tree_flat.vs / deffer_tree_bump.vs and their _s twins, and deffer_grass.vs.
// Only the four tree casters are wired up here (the grass writer is a separate,
// still-open task); the grass arm below is kept so this header stays drop-in for
// the others.
//
// THREE substitutions, all forced by HLSL->GLSL/bgfx, all local to this header:
//
//  1. `float4` uniforms are `vec4`, and `Texture2D s_waves; sampler smp_linear2;`
//     is one `SAMPLER2D(s_waves, SLOT)`. bgfx has no separate sampler object:
//     the sampling state is a property of the bgfx_set_texture call, so smp_linear2
//     becomes the bind site's state and disappears here. SLOT is 0 because none of
//     the four tree vertex stages has another sampler. C++ has to bind s_waves
//     (the Anomaly flow/wave map) at slot 0 on these four programs - reported, not
//     done here.
//
//  2. `s_waves.SampleLevel(smp_linear2, uv, 0)` is `texture2DLod(s_waves, uv, 0.0)`.
//     The mip level is explicit in the reference; it stays explicit here.
//
//  3. `m_xform._24` (r3/screenspace_wind.h:81, inside ssfx_wind_tree_trunk) is the
//     tree xform's fourth row, i.e. the tree's base Y. GLSL has no `.4` swizzle and
//     bgfx does not expose the instance transform as a float3x4, so it arrives as
//     u_treeBase - the same quantity the four casters already used for
//     H = pos.y - u_treeBase.x. This uniform is declared HERE rather than in each
//     caster, because the reference declares m_xform in the including .vs and this
//     header is included once per caster.

// wind_params.x = wind direction in radians, .y = wind strength scalar.
uniform vec4 wind_params;
// Anim Speed - Turbulence - Push - Wave
uniform vec4 ssfx_wsetup_grass;
// Branches Speed - Trunk Speed - Bending - Min Wind Speed
uniform vec4 ssfx_wsetup_trees;
// The per-frame wind animation vector the r3 wind binder feeds once a frame.
uniform vec4 ssfx_wind_anim;
// m_xform._24, the tree xform's fourth row - the tree's base Y. See note 3 above.
uniform vec4 u_treeBase;
// The Anomaly wind flow/wave map. See note 1 above - C++ must bind it at slot 0.
SAMPLER2D(s_waves, 0);

struct wind_setup
{
    vec2 direction;
    float speed;
    float sqrt_speed;

    float trees_animspeed;
    float trees_trunk_animspeed;
    float trees_bend;

    float grass_animspeed;
    float grass_turbulence;
    float grass_push;
    float grass_wave;
};

wind_setup ssfx_wind_setup()
{
    wind_setup wsetup;

    // Direction. Radians to Vector
    float r = -wind_params.x + 1.57079;
    wsetup.direction = vec2(cos(r), sin(r));

    // Wind Speed
    wsetup.speed = max(ssfx_wsetup_trees.w, saturate(wind_params.y * 0.045));
    wsetup.sqrt_speed = saturate(sqrt(wsetup.speed * 1.66));

    // Setup
    wsetup.grass_animspeed = ssfx_wsetup_grass.x;
    wsetup.grass_turbulence = ssfx_wsetup_grass.y;
    wsetup.grass_push = ssfx_wsetup_grass.z;
    wsetup.grass_wave = ssfx_wsetup_grass.w;

    wsetup.trees_animspeed = ssfx_wsetup_trees.x;
    wsetup.trees_trunk_animspeed = ssfx_wsetup_trees.y;
    wsetup.trees_bend = ssfx_wsetup_trees.z;

    return wsetup;
}

#ifdef SSFX_WIND_ISGRASS

// Flow Map - X: X-Anim | Y: Z-Anim | Z: Wind Wave | W : Detail

vec3 ssfx_wind_grass(vec3 pos, float H, wind_setup W)
{
    // Height Limit. ( Add stiffness to tall grass )
    float HLimit = saturate(H * H - 0.01) * saturate(1.0 - H * 0.1);

    // Offset animation
    vec2 Offset = -ssfx_wind_anim.xy * W.grass_animspeed;

    // Sample ( The scale defines the detail of the motion )
    vec3 Flow = texture2DLod(s_waves, (pos.xz + Offset) * 0.018, 0.0);

    // Grass Motion ( -1.0 ~ 1.0 ). Turbulence.
    vec2 GrassMotion = (Flow.xy * 2.0 - 1.0) * W.grass_turbulence;

    // Apply wind direction and flow. Wind push.
    vec2 WindDir = Flow.z * W.direction * W.grass_push;

    // Add everything and apply height limit
    vec3 Final = vec3(GrassMotion.x + WindDir.x, Flow.z * W.grass_wave, GrassMotion.y + WindDir.y) * W.speed * HLimit;

    return Final;
}

#else // Non Grass

vec3 ssfx_wind_tree_trunk(vec3 pos, float Tree_H, wind_setup W)
{
    // Phase ( from matrix ) + Offset
    float Phase = u_treeBase.x + ssfx_wind_anim.z * W.trees_trunk_animspeed;

    // Trunk wave
    float TWave = (cos(Phase) * sin(Phase * 5.0) + 0.5) * W.trees_bend;

    // Wind speed
    float WSpeed = saturate(W.sqrt_speed * 1.5);

    // Base wind speed displacement
    float Base_Bend = WSpeed * 0.006 * saturate(1.0 - Tree_H * 0.005);

    // Intensity ( Squared height )
    Base_Bend *= Tree_H * Tree_H * TWave * WSpeed;

    // Apply direction
    vec2 Final = Base_Bend.xx * W.direction;

    return vec3(Final, saturate((TWave + 1.0) * 0.5));
}

vec3 ssfx_wind_tree_branches(vec3 pos, float Tree_H, float tc_y, wind_setup W)
{
    // UV Offset
    vec2 Offset = -ssfx_wind_anim.xy * W.trees_animspeed;

    // Sample flow map
    vec3 Flow = texture2DLod(s_waves, (pos.xz + Offset) * 0.02, 0.0);

    // Sample 2, slower and detailed
    vec3 Flow2 = texture2DLod(s_waves, (pos.xz + Offset * 0.2) * 0.1, 0.0);

    // Branch motion [ -1.0 ~ 1.0 ]
    vec3 branchMotion = vec3(Flow.x, Flow2.y, Flow.y) * 2.0 - 1.0;

    // Trunk position
    vec3 Trunk = ssfx_wind_tree_trunk(pos, Tree_H, W);

    // Gust from trunk data.
    branchMotion.xz *= Trunk.z * clamp(Tree_H * 0.1, 1.0, 2.5);

    // Add wind direction
    branchMotion.xz += Flow2.z * W.direction;

    // Add wind gust
    branchMotion.y *= saturate(Tree_H * 0.1);

    // Everything is limited by the UV and wind speed
    branchMotion *= (1.0 - tc_y) * W.speed;

    // Add trunk animation
    branchMotion.xz += Trunk.xy;

    return branchMotion;
}

#endif
