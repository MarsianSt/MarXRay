$input a_position, a_texcoord0, a_color0
$output v_texcoord0, v_texcoord1, v_texcoord2, v_color0, v_fog

#include <bgfx_shader.sh>

// 1:1 with game_unpacked/shaders/r3/effects_lensflare.vs:23-41 (main), the vertex
// stage of CRenderTarget::render_flare (r4_rendertarget_phase_lens_flares.cpp:
// RCache.set_Geometry(g_flare), FVF::LIT, world-space positions with the identity
// world xform - RCache.set_xform_world(Fidentity) at :138). Paired with
// effects_lensflare_ps.sc, which is the other half of the same r3 file pair
// (r4_rendertarget.cpp:625 s_flare.create("effects\lensflare", "shaders\lensflare")).
//
// The five outputs are the five varyings of the reference `struct _out`
// (effects_lensflare.vs:11-19) in declaration order: tc0 -> v_texcoord0,
// tc1 -> v_texcoord1, tc2 -> v_texcoord2, c0 -> v_color0, FOG -> v_fog. All five
// already exist in varying.def.sc (TEXCOORD0, TEXCOORD1, TEXCOORD8, COLOR0,
// TEXCOORD7), so nothing had to be added there.
//
// m_WVP is the bgfx predefined u_modelViewProj, the same product the other world
// passes use (world_solid_vs.sc, particle_fwd_vs.sc:32).
uniform vec4 u_fogPlane;
uniform vec4 u_fogColor;

// settings_screenspace_FOG.h:4-6 - the SSFX ground-fog constants SSFX_FOGGING
// uses. The file defines them unconditionally; G_USE_PARAMS_FROM_WEATHER (:3) is
// commented out there, so the #else branch of SSFX_FOGGING is the live one.
#define G_FOG_HEIGHT 8.0
#define G_FOG_HEIGHT_INTENSITY 1.0
#define G_FOG_HEIGHT_DENSITY 1.3

// r3/common_functions.h:184-191 proj_to_screen, ported 1:1.
vec4 proj_to_screen(vec4 proj)
{
    vec4 screen = proj;
    screen.x = (proj.x + proj.w);
    screen.y = (proj.w - proj.y);
    screen.xy *= 0.5;
    return screen;
}

// r3/common_functions.h:84-87 calc_fogging - dot(w_pos, fog_plane), the
// world-space linear fog_near/fog_far ramp bound by cl_fog_plane
// (Blender_Recorder_StandartBinding.cpp:138-162). The same u_fogPlane uniform
// particle_fwd_vs.sc:27 evaluates per vertex for r3/particle.vs:41.
float calc_fogging(vec4 w_pos)
{
    return dot(w_pos, u_fogPlane);
}

// r3/screenspace_fog.h:45-58 SSFX_FOGGING, ported 1:1 (the G_USE_PARAMS_FROM_WEATHER
// branch is off, see the #define note above).
float SSFX_FOGGING(float Fog, float World_Py)
{
    float fog_height = smoothstep(G_FOG_HEIGHT, -G_FOG_HEIGHT, World_Py) * G_FOG_HEIGHT_INTENSITY;
    float fog_extra = saturate(Fog + fog_height * (Fog * G_FOG_HEIGHT_DENSITY));
    return 1.0 - fog_extra;
}

void main()
{
    vec4 wpos = vec4(a_position, 1.0);

    // effects_lensflare.vs:27  o.hpos = mul(m_WVP, v.P);
    vec4 hpos = mul(u_modelViewProj, wpos);
    gl_Position = hpos;

    // effects_lensflare.vs:28  o.tc0.xy = v.tc;
    v_texcoord0 = a_texcoord0;

    // effects_lensflare.vs:29-30  o.tc1 = proj_to_screen(o.hpos); o.tc1.xy /= o.tc1.w;
    vec4 screen = proj_to_screen(hpos);
    v_texcoord1 = screen.xy / screen.w;

    // effects_lensflare.vs:36-39
    //   o.tc2 = mul(mVPTexgen, v.P);
    //   o.tc2.z = o.hpos.z;
    // mVPTexgen is the inverse texgen product that maps a world position into the
    // homogeneous screen coordinate the G-buffer is addressed with, so
    // tc2.xy / tc2.w IS the screen-space UV - which is the coordinate the pixel
    // stage consumes (effects_lensflare.ps:36-38 feeds it to gbuffer_load_data).
    // That is the same value proj_to_screen already produced into v_texcoord1
    // above, so it is carried over instead of a second matrix multiply; tc2.z,
    // which the reference overwrites with hpos.z, is read by nothing.
    v_texcoord2 = v_texcoord1;

    // effects_lensflare.vs:32-33
    //   float fog = saturate(calc_fogging(v.P));
    //   o.fog = SSFX_FOGGING(1.0 - fog, v.P.y);
    float fog = saturate(calc_fogging(wpos));
    v_fog = SSFX_FOGGING(1.0 - fog, wpos.y);

    // effects_lensflare.vs:34-35
    //   o.c0.rgb = lerp(fog_color, v.c, o.fog * o.fog);   // fog blending
    //   o.c0.a = o.fog;
    // HLSL truncates the float4 v.c to the three components lerp writes into
    // o.c0.rgb, so the .rgb is spelled out here.
    v_color0 = vec4(lerp(u_fogColor.rgb, a_color0.rgb, v_fog * v_fog), v_fog);
}