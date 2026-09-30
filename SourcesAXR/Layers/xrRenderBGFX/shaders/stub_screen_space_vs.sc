$input a_position, a_texcoord0
$output v_texcoord0

#include <bgfx_shader.sh>

// AXR r3\stub_screen_space.vs — the shared screen space VS. It is byte identical in
// every pass that references it, so the port folds its three users (bloom build /
// bloom filter, rain drops, SMAA edge / neighbour blend / bweight calc) into this one
// file. All of them rasterize a screen space triangle the caller already placed in
// a_position and need only the interpolated uv; the passes that need more (SMAA's
// pixcoord / offsets, the R4 bloom blenders' precomputed uv pairs) compute those in
// their own PS, so one plain uv varying is enough here.
void main()
{
    gl_Position = vec4(a_position, 1.0);
    v_texcoord0 = a_texcoord0;
}
