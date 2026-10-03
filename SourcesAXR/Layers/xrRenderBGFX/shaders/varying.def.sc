vec3 a_position  : POSITION;
vec4 a_color0    : COLOR0;
vec4 a_color1    : COLOR1;
vec4 a_normal    : NORMAL;
vec4 a_tangent   : TANGENT;
vec4 a_bitangent : BITANGENT;
vec2 a_texcoord0 : TEXCOORD0;
vec2 a_texcoord1 : TEXCOORD1;
vec4 a_texcoord2 : TEXCOORD2;

vec4 v_color0    : COLOR0    = vec4(0.0, 0.0, 0.0, 0.0);
vec4 v_color1    : COLOR1    = vec4(0.0, 0.0, 0.0, 0.0);
vec2 v_texcoord0 : TEXCOORD0 = vec2(0.0, 0.0);
vec2 v_texcoord1 : TEXCOORD1 = vec2(0.0, 0.0);
vec3 v_worldPos  : TEXCOORD2 = vec3(0.0, 0.0, 0.0);
vec3 v_dir       : TEXCOORD3 = vec3(0.0, 0.0, 0.0);
// v_fogDepth is intentionally absent: no fragment shader reads it any more (the fog
// moved into combine_ps), and bgfx refuses to build a program whose vertex outputs and
// fragment inputs differ (bgfx_p.h:6218 "Vertex shader output doesn't match fragment
// shader input"), so an unused output breaks program creation.
// View-space position written into the position G-buffer attachment (SV_TARGET1).
// Anomaly r3 carries the same thing in gbuf position (combine_1.ps:194-201 reads P.xyz
// straight from it); the bgfx port keeps P_view on a dedicated RGBA16F attachment.
vec3  v_viewPos  : TEXCOORD5 = vec3(0.0, 0.0, 0.0);
// View-space normal that feeds the packed-normal half of the AXR G-buffer
// attachment (gbuffer_stage.h:7 XY, packed by gbuf_pack_normal). TEXCOORD6 is
// the next free semantic; TEXCOORD4 was v_fogDepth, removed with the forward fog.
vec3  v_viewNormal : TEXCOORD6 = vec3(0.0, 0.0, 1.0);
// TEXCOORD4 was v_fogDepth, removed with the forward fog, and is free again.
// Per-vertex hemi of the static and terrain classes: the AXR I.Nh.w byte that
// deffer_base_flat.vs:25 writes into O.position.w and deffer_base_flat.ps:41
// reads back as `h`, deffer_terrain_flat_d.vs:19 / deffer_terrain_mid_flat.ps:53
// the same way. Only the classes whose reference hemi is that byte declare it.
float v_hemi       : TEXCOORD4 = 0.0;
// AXR r3/particle.vs:41 - o.fog = saturate(calc_fogging(v.P)), the per-vertex
// linear fog_near/fog_far factor of the forward particle pair (calc_fogging is
// dot(w_pos, fog_plane), r2/common.h:72 with the cl_fog_plane binder,
// Blender_Recorder_StandartBinding.cpp:138-162). The forward particle pixel
// stages spend it on coverage (particle.ps:50) and on colour
// (particle_add.ps:43); nothing else declares it, so it stays free for the
// screen-space fog the world and post passes use instead. TEXCOORD7 is the next
// free semantic after v_viewNormal's TEXCOORD6.
float v_fog        : TEXCOORD7 = 0.0;
// Post-process TC (r4_rendertarget_phase_PP.cpp:91-104 TL_2c3uv): the third UV
// (noise) of the pp quad. Only pp_vs/pp_ps declare it.
vec2 v_texcoord2 : TEXCOORD8 = vec2(0.0, 0.0);
// Projected texture coordinate of r3/copy_p.ps:16,17 - the reference reads
// TEXCOORD0 there as a float4 and divides it by its own w (`tc.xy /= tc.w;`).
// The vertex stage is r3/accum_volume.vs, whose v2p_volume (common_iostructs.h,
// the "Volume" struct) writes the whole float4 with .w = the clip w of the
// projected light volume, so the .w has to survive interpolation and this is
// the only varying in the set that carries one. TEXCOORD9 is the next free
// semantic after v_texcoord2's TEXCOORD8. Only copy_p_ps.sc declares it.
vec4 v_texcoordW : TEXCOORD9 = vec4(0.0, 0.0, 0.0, 1.0);
// AXR r3 v2p_flat::tcdbump (common_iostructs.h:344, the `#ifdef USE_TDETAIL`
// member of the "Defer flat" struct, TEXCOORD3 there). It is the detail-texture
// modulator coordinate every USE_TDETAIL writer emits as
// `O.tcdbump = O.tcdh * dt_params` (deffer_base_flat.vs:33,
// deffer_model_flat.vs:32, deffer_terrain_flat_d.vs:58,
// deffer_tree_flat.vs:77, deffer_particle.vs:29 and sload.h:139/:164), and every
// matching pixel stage reads back at the same coord
// (deffer_base_flat.ps:17 `s_detail.Sample(smp_base, I.tcdbump).rgb`).
// `dt_params` is the R4 global detail_scaler (Blender_Recorder_StandartBinding.cpp:
// 1035 `r_Constant("dt_params", detail_scaler)`), a per-frame xy repeat scale;
// the port binds it as u_dtParams below. TEXCOORD10 is the next free semantic
// after v_texcoordW's TEXCOORD9. Only the USE_TDETAIL writers/readers declare
// it - bgfx refuses a program whose VS outputs and PS inputs differ, so a
// deffer_*_d pair must declare it on both sides.
vec2 v_tcdbump : TEXCOORD10 = vec2(0.0, 0.0);
// AXR r3 v2p_bumped::M1/M2/M3 (common_iostructs.h:302-304, TEXCOORD2/3/4 of
// the "Bumped surface" struct) - the three ROWS of the tangent-to-eye matrix
// every bumped terrain writer emits:
//   O.M1 = xform[0]; O.M2 = xform[1]; O.M3 = xform[2];
// (deffer_terrain_flat_d.vs:53-55, deffer_tree_bump.vs, deffer_base_bump.vs::
// the same block). The pixel stage rebuilds the world normal as
// mul(M1, normal.x) + mul(M2, normal.y) + mul(M3, normal.z), so these carry the
// xform in ROW form, not the column form a mat3 uniform would - the reference
// transposes on purpose (deffer_terrain_flat_d.vs:31 "object2eye *
// transpose(object2tangent)"). TEXCOORD11..13 are the next free semantics after
// v_tcdbump's TEXCOORD10. Only bumped terrain declares them.
vec3 v_M1 : TEXCOORD11 = vec3(1.0, 0.0, 0.0);
vec3 v_M2 : TEXCOORD12 = vec3(0.0, 1.0, 0.0);
vec3 v_M3 : TEXCOORD13 = vec3(0.0, 0.0, 1.0);
// AXR r3 v2p_bumped::RDrops (common_iostructs.h:305, TEXCOORD7) - the HUD
// raindrops coordinate. xyz is the world-space position the droplet ripple is
// centred on and .w the world-space normal-Y mask:
//   O.RDrops.xyz = mul(m_W, I.P);
//   O.RDrops.xyz = psp;                      // camera-relative variant
//   O.RDrops.w   = Nw.y;                     // Normal-Y [ World Space ]
// (deffer_model_hud_bump.vs:65-69, deffer_model_hud_flat.vs:38-42), read back at
// deffer_base_hud_flat.ps:17/:20 as
//   drops.xyz = ssfx_hud_raindrops(s_hud_rain, I.RDrops.xyz, 1.0f);
//   drops.xyz *= saturate(I.RDrops.w);
// TEXCOORD14 is the next free semantic after v_M3's TEXCOORD13. NOTE that
// deffer_terrain_flat_d.vs never assigns O.RDrops - the member exists in
// v2p_bumped but the only terrain writer that would use it does not, so the
// reference leaves the interpolator unwritten; the port writes zeros, which is
// the defined spelling of "not written", and no terrain pixel stage reads it.
vec4 v_RDrops : TEXCOORD14 = vec4(0.0, 0.0, 0.0, 0.0);
// AXR r2 v2p_water::tbase / tdist0 / tdist1 (r2/water.vs:17-19, TEXCOORD0/1/2 of
// the "water" vertex output struct) - the three UV sets of the rain puddle
// surface, written by water.vs:55/:66/:67
//   o.tbase  = v.uv;                                                   (NEED_PUDDLES path)
//   o.tnorm0 = watermove_tc(o.tbase*W_DISTORT_BASE_TILE_0, P.xz, W_DISTORT_AMP_0);
//   o.tnorm1 = watermove_tc(o.tbase*W_DISTORT_BASE_TILE_1, P.xz, W_DISTORT_AMP_1);
// and read back by r2/waterd.ps:18/:20/:21, the pixel stage of the water_puddles
// pair (blender_water.cpp s_special, the puddles variant):
//   half4 t_base = tex2D        (s_base,    I.tbase );
//   half2 t_d0   = tex2D        (s_distort, I.tdist0);
//   half2 t_d1   = tex2D        (s_distort, I.tdist1);
//
// They are NOT v_texcoord0/v_texcoord1: those two are the ordinary base tc of the
// world classes, and the puddle pair also carries the two distortion taps that
// follow the same v2p_water struct. TEXCOORD15..17 are the next free semantics
// after v_RDrops's TEXCOORD14. Only water_puddles_vs.sc / water_puddles_ps.sc
// declare them.
vec2 v_waterTBase : TEXCOORD15 = vec2(0.0, 0.0);
vec2 v_waterTDist0 : TEXCOORD16 = vec2(0.0, 0.0);
vec2 v_waterTDist1 : TEXCOORD17 = vec2(0.0, 0.0);
