$input a_position, a_normal, a_texcoord0
$output v_texcoord0, v_color0
#include <bgfx_shader.sh>
#include <gbuf_pack.h>

// AXR r3/model_distort.vs - _main (the only body; the SKIN_NONE/0..4 variants
// are all the same function over the corresponding skinning_0..4 input).
// Paired with particle_distort.ps by the material script r3/models_xdistort.s
// l_special: shader:begin ("model_distort","particle_distort").
//
// The vertex stage carries two things and nothing else:
//   o.tc0 = v.tc.xy                     the distortion mask lookup coordinate
//   o.c0  = 1 - abs(dot(dir_v,norm_v))  the silhouette fade
// The fade is what makes a space-warp read as a volume: 0 while the surface
// faces the eye, 1 at grazing angles, so the mask offset fades out across the
// front face and strengthens along the silhouette.
//
// m_WV is the world*view product and the model's P and N are already in world
// space here, so both go through the same view transform; the port's
// u_modelView is that product for the draw in flight (world_decal_vs.sc:10-11
// uses it the same way). The normal arrives in the shared world vertex layout
// as a D3DCOLOR, unpacked with unpack_bx2 exactly as on the static path
// (world_decal_vs.sc:25, deffer_base_flat.vs:13).
//
// No fog varying: models_xdistort.s l_special declares : fog (false), and the
// reference particle_distort.ps has no fog input either.
void main()
{
    vec4 viewPos = mul(u_modelView, vec4(a_position, 1.0));
    gl_Position = mul(u_modelViewProj, vec4(a_position, 1.0));
    v_texcoord0 = a_texcoord0;
    vec3 dir_v = normalize(viewPos.xyz);
    vec3 norm_v = normalize(mul((mat3)u_modelView, unpack_bx2(a_normal.zyx))); // BGRA, see gbuf_pack.h
    float fade = 1.0 - abs(dot(dir_v, norm_v));
    // r3/model_distort.vs:22  o.c0 = fade;  - a scalar assigned to a float4,
    // so every component carries the fade. particle_distort.ps:24 then reads
    // dot(I.c.rgb, 0.33), i.e. fade * 0.99; mirroring all four components keeps
    // that factor instead of silently dividing it by three.
    v_color0 = vec4(fade);
}
