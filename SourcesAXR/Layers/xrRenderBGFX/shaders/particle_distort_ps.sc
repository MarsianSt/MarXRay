$input v_color0, v_texcoord0

// AXR r3/particle_distort.ps - the pixel stage of the distortion particle
// materials (particles_xadd.s:20 l_special, particles_xdistort.s:2 l_special,
// models_xdistort*.s l_special). One SV_Target (r3/particle_distort.ps:20),
// drawn into rt_Generic_1 (r4_rendertarget_phase_combine.cpp:422) cleared to
// the neutral 127,127,0,127 (r4_rendertarget_phase_combine.cpp:419-423), i.e.
// the zero-offset mask combine_2 reads as s_distort (blender_combine.cpp:125).
// particle_distort_hard.ps is a bare #include of this file, so there is no
// second variant to port.
//
// r3/particle_distort.ps:23-24,44, ported 1:1:
//   distort = s_distort.Sample(smp_linear, I.tc0)
//   factor  = distort.a * dot(I.c.rgb, 0.33)
//   return float4(distort.rgb, factor)
// The USE_SOFT_PARTICLES block (r3/particle_distort.ps:26-42) is commented out
// in the reference itself, so there is nothing to port behind it. The material
// fog is off (particles_xadd.s:24, particles_xdistort.s:6 `: fog (false)`), so
// v_fog is carried by the shared VS but not read here - exactly as the
// reference PS, which has no fog term at all.
#include <bgfx_shader.sh>

// s_distort is t_second for particles\xadd (particles_xadd.s:31) and t_base
// for particles\xdistort (particles_xdistort.s:13); the caller binds whichever
// one the material names, the shader only samples slot 0.
SAMPLER2D(s_distort, 0);

void main()
{
    vec4 distort = texture2D(s_distort, v_texcoord0);
    float factor = distort.a * dot(v_color0.rgb, vec3(0.33, 0.33, 0.33));
    gl_FragColor = vec4(distort.rgb, factor);
}
