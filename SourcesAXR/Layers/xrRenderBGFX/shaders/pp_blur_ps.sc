$input v_texcoord0
#include <bgfx_shader.sh>

// AXR r3/pp_blur.ps, 1:1 - the Anomaly screen-space "SSFX_Blur" radial blur.
//
//   #include "screenspace_common.h"
//   #include "check_screenspace.h"
//   float4 blur_params;
//   float4 main(p_screen I) : SV_Target
//   {
//       return SSFX_Blur( I.tc0, 0.25f );
//   }
//
// The reference passes the radius as the literal 0.25f and ignores the
// `blur_params` global it declares - the uniform is dead in this file. It is
// declared here too so the file set matches, and is not read.
//
// SSFX_Blur itself (r3/screenspace_common.h:294-311), transcribed inline below
// because screenspace_common.h is a 300-line grab-bag the port has no header for:
//
//   float4 SSFX_Blur(float2 uv, float radius)
//   {
//       float3 blur = 0;
//       radius *= SSFX_gradient_noise_IGN( uv / 2.0 * screen_res.xy ) * 6.28f;
//       float2 offset = float2( radius, radius );
//       float r = 0.9f;
//       for (int i = 0; i < 16; i++)
//       {
//           r += 1.0f / r;
//           offset = mul( offset, pp_rotation_matrix );
//           blur += s_image.SampleLevel( smp_rtlinear,
//                       uv + (offset * (r - 1.0f) * ssfx_pixel_size), 0 ).rgb;
//       }
//       float3 image = blur / 16;
//       return float4( image, 1.0f );
//   }
//
// Three things in it are load-bearing and none of them is the blur itself:
//
// 1. pp_rotation_matrix (screenspace_common.h:292) is the matrix
//        { -0.666276, 0.745705, -0.745705, -0.666276 }
//    i.e. a rotation by roughly 131.8 degrees, applied to the offset vector ONCE
//    PER TAP. Sixteen applications walk the tap circle all the way round, so the
//    taps are distributed uniformly in angle; with the identity matrix every tap
//    would land on the same two points and the "blur" would be a copy.
//
// 2. r += 1.0f / r makes the tap RADIUS grow super-linearly with the index
//    (0.9 -> 2.01 -> 2.51 -> ... -> ~4.4), and the radius enters the offset as
//    (r - 1.0f), so the taps are packed towards the centre. That is what makes it
//    a soft focus falloff rather than a uniform disc.
//
// 3. SSFX_gradient_noise_IGN (screenspace_common.h:41-47 via
//    screenspace_common_noise.h) scales the WHOLE radius per pixel by an
//    interleaved-gradient-noise value in [0,1) times 6.28f. That is the dither:
//    it is what lets a 16-tap blur look smooth enough to hide banding on a
//    gradient, by varying which pixels reach how far. Without it the pass is a
//    visible 16-tap star. It is transcribed verbatim below.
//
// ssfx_pixel_size is `static const float2 ssfx_pixel_size = 1.0f / screen_res.xy`
// (screenspace_common.h:44), i.e. the offset unit is one texel of the screen, not
// one unit of uv - which is what makes the same 0.25f radius give the same
// apparent blur at every resolution.

// r2_RT_image, the scene being blurred. Sampler stage 0 - the pass has exactly one
// texture, matching every other single-sampler post stage in this port.
SAMPLER2D(s_image, 0);

// screen_res - the R4 viewport size uniform (r_Constant("screen_res")). xy is the
// resolution in pixels; .zw is its reciprocal and is what I.hpos.xy is scaled by in
// the night-vision stages, not here. screenspace_common.h:44 consumes .xy here.
uniform vec4 u_screenRes;

// blur_params - r3/pp_blur.ps:6. DEAD in the reference: the call site passes the
// literal 0.25f instead (r3/pp_blur.ps:11), and nothing else in the tree reads it.
uniform vec4 u_blurParams;

// r3/screenspace_common.h:292
//   static const float2x2 pp_rotation_matrix = { -0.666276f, 0.745705f,
//                                                 -0.745705f, -0.666276f };
// Written out as the two mul() terms the reference's mat2x2 multiply would do,
// because a float2x2 constructor literal is not in the GLSL subset the .sc files
// are written in (see gbuf_pack.h's note on the HLSL-vs-GLSL subset). Row 0 of the
// matrix is (-0.666276, 0.745705) and row 1 is (-0.745705, -0.666276), so
//   offset * M = (offset.x * M[0][0] + offset.y * M[1][0],
//                 offset.x * M[0][1] + offset.y * M[1][1])
//              = (offset.x * -0.666276 + offset.y * -0.745705,
//                 offset.x *  0.745705 + offset.y * -0.666276).
#define PP_ROTATION_MATRIX_MUL(v) \
    float2((v).x * -0.666276 + (v).y * -0.745705, (v).x * 0.745705 + (v).y * -0.666276)

// r3/screenspace_common_noise.h:41-47 SSFX_gradient_noise_IGN, verbatim.
//   float SSFX_gradient_noise_IGN(float2 uv)
//   {
//       uv = frac(uv);
//       float f = 0.06711056 * uv.x + 0.00583715 * uv.y;
//       return frac( 52.9829189 * frac(f) );
//   }
// Interleaved gradient noise - the classic cheap blue-noise-ish hash, and the
// reason this 16-tap blur does not band.
float SSFX_gradient_noise_IGN(vec2 uv)
{
    uv = frac(uv);
    float f = 0.06711056 * uv.x + 0.00583715 * uv.y;
    return frac(52.9829189 * frac(f));
}

// ssfx_pixel_size, screenspace_common.h:44. Recomputed per fragment rather than
// being a static const, because it depends on the u_screenRes uniform the port has
// to bind - in the reference screen_res is a global the compiler folds it against.
#define SSFX_PIXEL_SIZE (1.0 / u_screenRes.xy)

// screenspace_common.h:294-311
float4 SSFX_Blur(vec2 uv, float radius)
{
    vec3 blur = vec3(0.0);
    // Per-pixel dither of the whole radius - see note 3 above.
    radius *= SSFX_gradient_noise_IGN(uv / 2.0 * u_screenRes.xy) * 6.28;
    vec2 offset = vec2(radius, radius);
    float r = 0.9;
    for (int i = 0; i < 16; i++)
    {
        // Supergrow the radius - see note 2 above.
        r += 1.0 / r;
        // Rotate the tap direction by ~131.8 degrees - see note 1 above.
        offset = PP_ROTATION_MATRIX_MUL(offset);
        blur += texture2D(s_image, uv + (offset * (r - 1.0) * SSFX_PIXEL_SIZE)).rgb;
    }
    vec3 image = blur / 16;
    return vec4(image, 1.0);
}

void main()
{
    gl_FragColor = SSFX_Blur(v_texcoord0, 0.25);
}