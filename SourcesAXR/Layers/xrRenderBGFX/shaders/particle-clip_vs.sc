$input a_position, a_color0, a_texcoord0
$output v_color0, v_texcoord0
#include <bgfx_shader.sh>

// NAME WARNING: despite the file name, this is NOT a port of the reference
// r3/particle-clip.vs. That reference stage is an unrelated depth-clip VS - it
// only does mul(m_WVP, v.P) followed by abs() on o.hpos.z and o.hpos.w, it
// unpacks no color and publishes no fog - and no r3 .s script references it at
// all, so nothing in R4 ever builds it.
//
// What is actually here is AXR r3/particle.vs (see below) with the fog
// interpolant dropped, which is what the distortion particle materials need:
// the vertex stage the distortion particle materials bind
// (particles_xadd.s:20, particles_xdistort.s:2) - the same reference stage as
// particle_fwd_vs.sc, with one output left out.
//
// What survives is exactly what the mask pixel stage consumes, and the reference
// pixel stage consumes exactly two values: r3/particle_distort.ps:23-24,44 reads
// I.tc0 and I.c and nothing else. r3/particle.vs:26-43 would also publish
// o.fog = saturate(calc_fogging(v.P)) (:41), but this material has
// ": fog (false)" (particles_xadd.s:24, particles_xdistort.s:6), so the mask
// never applied fog in the reference either and the interpolant was dead there
// as well.
//
// Dropping it is forced by the port's shader linker rather than chosen: the
// distortion pixel stage declares no fog input, so a vertex stage publishing one
// leaves the pair with 3 vertex outputs against 2 fragment inputs and
// bgfx_create_program rejects the program outright - both stages compile, then
// "Particle program build failed: particle_fwd_vs.sc + particle_distort_ps.sc".
// The reference compiler accepts a vertex stage that publishes more than its
// pixel stage reads, so the two ports need different vertex files. particle_fwd_ps.sc
// does read the fog term (r3/particle.ps:50 result.w *= I.fog), which is why
// particle_fwd_vs.sc keeps it and this file does not. No other line differs from
// particle_fwd_vs.sc, and u_fogPlane is dropped with it because nothing in this
// shader reads it.
void main()
{
    vec4 wpos = vec4(a_position, 1.0);
    gl_Position = mul(u_modelViewProj, wpos);
    v_color0    = a_color0;
    v_texcoord0 = a_texcoord0;
}
