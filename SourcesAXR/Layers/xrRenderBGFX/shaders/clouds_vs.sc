$input a_position, a_color0, a_color1, a_texcoord0, a_texcoord1
$output v_color1, v_texcoord0, v_texcoord1
#include <bgfx_shader.sh>

uniform vec4 u_cloudsTime;

// game_unpacked/shaders/r3/clouds.vs:39-41
//   float scale = s_tonemap.Load( int3(0,0,0) ).x;
//   o.color.rgb *= scale;   // high precision
// The scale was missing from this stage entirely, so the whole tonemap scale was
// dead weight here and on the pixel side. It belongs in the vertex stage (the
// reference's "high precision" note is about where the prescale happens), and the
// texture is bound for the program at stage 2 - bgfxEnvironmentRender.cpp:581
// bgfx_set_texture(2, s_cloudsTonemap, tonemapTex, 0) - hence the stage number.
// r2_RT_luminance_cur is 1x1 (port/bgfxHDR.cpp GetTonemapTexture), so the
// vec2(.5,.5) fetch below is the same texel as the reference's Load(0,0,0) and the
// same fetch the combine path uses (combine_1_ps.sc:129, combine_volumetric_ps.sc:57).
// texture2DLod rather than texture2D: a vertex stage has no derivatives.
SAMPLER2D(s_tonemap, 2);

void main()
{
    gl_Position = mul(u_modelViewProj, vec4(a_position, 1.0));
    v_texcoord0 = a_texcoord0;
    v_texcoord1 = a_texcoord1;
    // clouds.vs:36 o.color.w *= pow(v.p.y,25) is already baked CPU-side into the
    // vertex alpha (bgfxEnvironmentRender.cpp:564-566), so only rgb is prescaled.
    v_color1 = vec4(a_color1.rgb * texture2DLod(s_tonemap, vec2(0.5, 0.5), 0.0).x, a_color1.w);
}
