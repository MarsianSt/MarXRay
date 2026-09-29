$input v_color0, v_texcoord0

// AXR r3/particle_distort.ps - the pixel stage of the distortion mask, verbatim.
// r3/particle_distort.ps:23-24,44:
//   distort = s_distort.Sample(smp_linear, I.tc0)
//   factor  = distort.a * dot(I.c.rgb, 0.33)
//   return float4(distort.rgb, factor)
// The USE_SOFT_PARTICLES block (r3/particle_distort.ps:26-42) is commented out in
// the reference itself, so there is nothing behind it to port.
//
// The body is character-identical to particle_distort_ps.sc; only the declared
// input set differs, and it differs for a structural reason rather than a
// behavioural one. R4 pairs this single PS with two vertex stages that declare
// different varyings: r3/particle.vs emits tc0, c, fog and hpos, while
// r3/model_distort.vs emits tc0, c0 and hpos and has no fog at all - the
// distortion materials are ": fog (false)" (particles_xadd.s:24,
// particles_xdistort.s:6, models_xdistort.s l_special), so the reference PS has
// no fog term to read. The reference compiler links a vertex stage that
// publishes more varyings than the pixel stage consumes without complaint. The
// port's backend does not: bgfx_create_program fails outright when the two sets
// differ, which is what a stage mismatch looks like at runtime - both stages
// compile, then "Particle program build failed: particle_fwd_vs.sc +
// particle_distort_ps.sc" is reported from the link.
//
// So the mask pixel stage exists once per varying set it is paired with, with no
// change to the arithmetic. particle_distort_ps.sc keeps v_fog for
// particle_fwd_vs.sc; this file drops it for model_distort_vs.sc. Neither file
// reads a fog value, so no fog is applied on either path - the same as R4.
//
// s_distort is t_base for a model (r3/models_xdistort.s l_special binds both
// s_base and s_distort to t_base); the caller binds it and the shader only
// samples slot 0.
#include <bgfx_shader.sh>

SAMPLER2D(s_distort, 0);

void main()
{
    vec4 distort = texture2D(s_distort, v_texcoord0);
    float factor = distort.a * dot(v_color0.rgb, vec3(0.33, 0.33, 0.33));
    gl_FragColor = vec4(distort.rgb, factor);
}
