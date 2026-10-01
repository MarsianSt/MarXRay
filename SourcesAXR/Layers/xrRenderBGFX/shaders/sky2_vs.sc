$input a_position, a_color0, a_texcoord2
$output v_color0, v_dir, v_worldPos
#include <bgfx_shader.sh>

// game_unpacked/shaders/r3/sky2.vs:51-52 (non-ENCHANTED arm)
//   float scale = s_tonemap.Load( int3(0,0,0) ).x;
//   o.c = float4( v.c.rgb*(scale*2.0), v.c.a );
// The prescale was missing from this stage - v_color0 went out untouched and the
// pixel stage compensated with a bare `sky *= 2.0` (sky2_ps.sc), so the scale
// term of the pair was dead and the bound s_tonemap texture was never read. It
// belongs in the vertex stage, exactly as the sibling cloud pair does it
// (clouds_vs.sc:19,28 for clouds.vs:39-41), and the texture is bound for this
// program at slot 2 - bgfxEnvironmentRender.cpp:506
// bgfx_set_texture(2, s_skyTonemap, tonemapTex, 0) - hence the stage number.
// r2_RT_luminance_cur is 1x1 (port/bgfxHDR.cpp GetTonemapTexture), so the
// vec2(.5,.5) fetch below is the reference's Load(0,0,0) texel.
// texture2DLod rather than texture2D: a vertex stage has no derivatives.
SAMPLER2D(s_tonemap, 2);

void main()
{
    // sky2.vs:46-47 - dome scale 1000, clip z forced to w (z = w -> depth 1).
    vec4 tpos = vec4(a_position * 1000.0, 1.0);
    gl_Position = mul(u_modelViewProj, tpos);
    gl_Position.z = gl_Position.w;
    // sky2.vs:52 - copy colour, pre-scale by tonemap.
    v_color0 = vec4(a_color0.rgb * (texture2DLod(s_tonemap, vec2(0.5, 0.5), 0.0).x * 2.0), a_color0.a);
    // sky2.vs:49-50 copies BOTH tc0 and tc1, and sky2.ps:30-31 takes s_sky0 from
    // tc0 and s_sky1 from tc1. The reference's own vertex fills make the two
    // identical - dxEnvironmentRender.cpp:73-79, v_skybox::set() writes the same
    // `_tc` into uv[0] and uv[1] - and the C++ vertex layout here has a single
    // BGFX_ATTRIB_TEXCOORD2 direction (bgfxEnvironmentRender.cpp:143), so both
    // varyings carry that one vector. v_dir is the tc0 slot (TEXCOORD3) and
    // v_worldPos the tc1 slot (TEXCOORD2), borrowed because varying.def.sc has no
    // free vec3 semantic and this shader declares no other use for either.
    v_dir = a_texcoord2.xyz;
    v_worldPos = a_texcoord2.xyz;
}
