// AXR r2/water_puddles.vs - the rain-puddle surface, 1:1.
//
// The reference wrapper is two lines (archive_sourse/shaders/r2/water_puddles.vs):
//
//     #define NEED_PUDDLES
//     #include "water.vs"
//
// so this file is r2/water.vs with NEED_PUDDLES defined. That single define
// flips TWO blocks inside water.vs (game_unpacked/shaders/r2/water.vs), both
// guarded by `#if defined(USE_PUDDLES) && defined(NEED_PUDDLES)`:
//
//   :42-47  the vertex is transformed by m_W here (the puddle mesh arrives in
//           OBJECT space, phase_puddles sets xform_world per puddle), and the
//           surface RISES with the rain:
//               P.xyz  = mul(m_W, P);
//               P.y   += saturate(ogse_c_rain.x*ogse_c_rain.w*PUDDLES_GROW_SPEED) * c_depth.x;
//               P.w    = 1.f;
//           c_depth.x is the per-puddle max_depth bound by
//           r2_rendertarget_phase_puddles.cpp:31
//           (RCache.set_c("c_depth", point->max_depth, 0, 0, 0)), so a puddle
//           only grows as deep as the level author allowed and only while it is
//           raining.
//
//   :54-64  the tc and the tangent frame are taken RAW:
//               o.tbase = v.uv;          // copy tc
//               N = v.N.xyz;  T = v.T.xyz;  B = v.B.xyz;
//           instead of the non-puddle unpack_tc_base / unpack_bx2 scaling. The
//           puddle mesh (ogse_puddles.ogf) is authored with the projection already
//           baked into the uv, so the -0.5..0.5 rescale would be wrong here. This
//           is the same D3DCOLOR byte layout the non-puddle path decodes, so
//           the raw read is still (Nz,Ny,Nx) in memory order - see below.
//
// Everything else is r2/water.vs verbatim.
//
// ---------------------------------------------------------------------------
// WHAT IS DELIBERATELY NOT EMITTED
//
// r2/water.vs also computes four more members of its v2p output:
//   o.v2point = P - eye_position;                       (:52)
//   o.M1/M2/M3 = xform[0]/[1]/[2];                        (:87-89)
//   o.c0      = float4(L_final, o.fog);                  (:99)
//   o.fog     = saturate(calc_fogging(v.P));            (:97)
// None of them reaches THIS pair's pixel stage. The puddle phase binds the
// water_puddles pass, whose pixel stage is r2/waterd.ps
// (archive_sourse/shaders/r2/water_puddles.ps is `#define NEED_PUDDLES` +
// `#include "waterd.ps"`), and waterd.ps reads exactly three members:
//   I.tbase (:18), I.tdist0 (:20), I.tdist1 (:21) and, under
//   USE_SOFT_WATER/NEED_SOFT_WATER, I.tctexgen (:30). Neither macro is defined
//   for the puddle variant, so tctexgen is dead here too.
//
// The four members above belong to the OTHER water program - r2/water.ps, the
// reflective foreground water - which is a different s_special and is not the
// pass phase_puddles sets. They are not "dropped for being unused by this
// program": the port has no reflective water program at all, and inventing one
// is out of scope here.
//
// bgfx_create_program refuses a pair whose varying sets differ
// (bgfx_p.h:6218 "Vertex shader output doesn't match fragment shader input"), so
// a vertex stage that emits members the pixel stage does not declare cannot be
// paired. Emitting the three the pixel stage reads is therefore the only
// spelling that produces a program, and it is the reference's own interface.
$input a_position, a_normal, a_tangent, a_bitangent, a_color0, a_texcoord0
$output v_waterTBase, v_waterTDist0, v_waterTDist1
#include <bgfx_shader.sh>

// ---------------------------------------------------------------------------
// Engine uniforms, all with their R4 names.
//
// timers - r2/water.vs:50 watermove() reads timers.x (the vertical wave phase)
// and :66-67 watermove_tc() reads timers.z (the UV scroll phase). The port
// binds the R4 game-time vector under this name (u_timers,
// Blender_Recorder_StandartBinding r_Constant("timers")).
uniform vec4 u_timers;

// ogse_c_rain - r2/water.vs:33 / :45. The comment there spells the packing out:
// "x - rmap dist, y - flood level, z - wet level, w - rain intensity". Only .x
// (distance) and .w (intensity) take part in the puddle growth, multiplied
// together. The port binds the rain vector under u_rainParams
// (bgfxHDR.cpp r_Constant).
uniform vec4 u_rainParams;

// c_depth - r2/water.vs:34 / :45, the per-puddle max_depth of
// r2_rendertarget_phase_puddles.cpp:31. Only .x is read.
uniform vec4 u_depth;

// The remaining three are the engine globals the DROPPED c0 computation used
// (L_hemi_color / L_sun_color / L_sun_dir_w / L_ambient, r2/common.h:56 / :85-87
// / :292-295). They are declared and unused only so the reference line is
// spelled out where it lived; a bgfx stage that never reads a uniform is legal
// and the reflection is then optimized away.
uniform vec4 u_hemiColor;
uniform vec4 u_sunColor;
uniform vec4 u_sunDirW;
uniform vec4 u_ambient;

// ---------------------------------------------------------------------------
// r2/configurator_defines.h:19
//     #define PUDDLES_GROW_SPEED float(0.500)
// The rain -> puddle growth rate r2/water.vs:44 scales ogse_c_rain by.
#define PUDDLES_GROW_SPEED 0.500

// ---------------------------------------------------------------------------
// r2/shared/waterconfig.h:8-14, the ACTIVE set (the file keeps several
// commented-out tuning variants below the #endif; the live block is this one).
#define W_POSITION_SHIFT_HEIGHT (1.0 / 60.0)
#define W_POSITION_SHIFT_SPEED  (25.0)
#define W_DISTORT_BASE_TILE_0  (1.0)
#define W_DISTORT_BASE_TILE_1  (1.1)
#define W_DISTORT_AMP_0         (+0.15)
#define W_DISTORT_AMP_1         (+0.55)

// ---------------------------------------------------------------------------
// r2/shared/watermove.h:4-16 - watermove() and watermove_tc(), verbatim.
//
// watermove() is the vertical swell of the surface (used on every water
// program). watermove_tc() is the scrolling distortion coordinate, called from
// water.vs with the two W_DISTORT_* tilings, so each distortion tap gets its
// own amplitude and its own tiling of the same base tc. Both take the WORLD
// P.xz as their phase input, which is why the puddle block must run the m_W
// transform BEFORE them.
vec4 watermove(vec4 P)
{
    vec3 wave1 = vec3(0.11, 0.13, 0.07) * W_POSITION_SHIFT_SPEED;
    float dh = sin(u_timers.x + dot(P.xyz, wave1));
    P.y += dh * W_POSITION_SHIFT_HEIGHT;
    return P;
}

vec2 watermove_tc(vec2 base, vec2 P, float amp)
{
    vec2 wave1 = vec2(0.2111, 0.2333) * amp;
    float angle = u_timers.z + dot(P, wave1);
    float du = sin(angle);
    float dv = cos(angle);
    return base + amp * vec2(du, dv);
}

void main()
{
    // r2/water.vs:7 - the vertex struct declares `float4 P : POSITION;
    // // (float,float,float,1)`, i.e. the .w is the constant 1. The port's
    // a_position is POSITION only (varying.def.sc:1), so the .w is spelled here.
    // r2/water.vs:40 - float4 P = v.P; the reference's comment says "// world",
    // but on the puddle path it is not: the mesh arrives in object space and the
    // m_W multiply below is what makes it world. The comment describes the
    // non-puddle contract.
    //
    // r2/water.vs:43 - P.xyz = mul(m_W, P); a 4x4 by float4 product, so it is the
    // whole vector (u_model is the port's m_W) and the .w the reference
    // overwrites on the next line is already the product's own .w.
    vec4 P = u_model[0] * vec4(a_position, 1.0);

    // r2/water.vs:44-46 (NEED_PUDDLES block).
    float speed = PUDDLES_GROW_SPEED;
    P.y += saturate(u_rainParams.x * u_rainParams.w * speed) * u_depth.x;

    // r2/water.vs:49 - float3 NN = unpack_normal(v.N); the result is never
    // referenced again in the reference (the puddle block re-reads v.N raw at
    // :56), so it is a dead store on both paths and is not reproduced here.
    P = watermove(P);

    // r2/water.vs:55 (NEED_PUDDLES) - o.tbase = v.uv; copy tc.
    v_waterTBase = a_texcoord0;

    // r2/water.vs:56-58 (NEED_PUDDLES) - the raw tangent frame. All three
    // members are read back only through the xform below, which no pixel stage
    // of this pair consumes; the reads are kept because they are what fixes the
    // semantics of the (Nz,Ny,Nx) D3DCOLOR order documented on the attributes.
    vec3 N = a_normal.xyz;
    vec3 T = a_tangent.xyz;
    vec3 B = a_bitangent.xyz;

    // r2/water.vs:66-67 - the two distortion taps.
    v_waterTDist0 = watermove_tc(v_waterTBase * W_DISTORT_BASE_TILE_0, P.xz, W_DISTORT_AMP_0);
    v_waterTDist1 = watermove_tc(v_waterTBase * W_DISTORT_BASE_TILE_1, P.xz, W_DISTORT_AMP_1);

    // r2/water.vs:72-89 - the tangent-to-eye matrix and its three rows.
    //     float3x3 xform = mul((float3x3)m_W, float3x3(
    //                         T.x,B.x,N.x,
    //                         T.y,B.y,N.y,
    //                         T.z,B.z,N.z));
    //     o.M1 = xform[0]; o.M2 = xform[1]; o.M3 = xform[2];
    // Written here as the expression itself rather than as three varying
    // assignments: the rows are dead for this pair (see the header), and keeping
    // the product means the reference's operand order - which is the transpose
    // of the tangent frame, deliberately, per the comment at :70-71 - stays
    // visible and auditable in one place.
    mat3 xform = mul((mat3)u_model[0], mat3(
        T.x, B.x, N.x,
        T.y, B.y, N.y,
        T.z, B.z, N.z));

    // r2/water.vs:96 - o.hpos = mul(m_VP, P); input in world coords.
    gl_Position = mul(u_modelViewProj, P);
}