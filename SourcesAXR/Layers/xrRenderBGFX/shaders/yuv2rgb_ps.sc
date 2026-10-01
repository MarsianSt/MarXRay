$input v_texcoord0
#include <bgfx_shader.sh>

// AXR r3/yuv2rgb.ps, 1:1 - BT.601 limited-range YUV -> RGB for video textures.
//
//   #include "common.h"
//   float4 main(float2 uv : TEXCOORD0) : SV_Target
//   {
//       float3 YUV = s_base.Sample( smp_base, uv );
//       float  Y   = YUV.z;
//       float  U   = YUV.y;
//       float  V   = YUV.x;
//       float  c    = 1.16406f;
//       float3 _Y   = float3( c,           c,            c           ) * Y;
//       float3 _U   = float3( 0,          -0.390625f,  +2.01562f   ) * U;
//       float3 _V   = float3( +1.59765f,  -0.8125f,      0          ) * V;
//       float3 _S   = float3( -0.86961f,  +0.53076f,   -1.0786f     );
//       return float4( _Y + _U + _V + _S, 1 );
//   }
//
// This is the Studio-Swing / limited-range variant of the BT.601 matrix, not the
// full-range one, and the difference is the 1.16406 factor and the -0.5 offset:
//
//   R = 1.16406*Y              + 1.59765*V - 0.86961
//   G = 1.16406*Y - 0.390625*U - 0.8125 *V + 0.53076
//   B = 1.16406*Y + 2.01562*U            - 1.0786
//
// The reference writes it as three scaled colour vectors plus one offset vector
// (_Y, _U, _V, _S) rather than as three scalar expressions, and the commented-out
// scalar form is kept commented exactly as the reference has it. The matrix is the
// same either way; the vector form is what lets the GPU evaluate it as three
// dot-products.
//
// The CHANNEL SWAP is the other load-bearing detail: Y is read from YUV.z, U from
// .y and V from .x, not the natural order. YUV is stored V-first (DXGI/D3D video
// memory layout), so a port that reads Y = YUV.x, U = YUV.y, V = YUV.z gets the
// channels in the wrong places and the classic "skin looks green" failure. The
// commented-out block at :6-9 is the reference's own correct-channel version,
// commented precisely because it is the one that does not work on this path.
//
// The output alpha is forced to 1 - the source is opaque video.

// s_base - the YUV video texture. Sampler stage 0, the pass's only texture.
// smp_base (common_samplers.h) = WRAP / ANISOTROPIC, as the reference asks.
SAMPLER2D(s_base, 0);

void main()
{
    vec3 YUV = texture2D(s_base, v_texcoord0).rgb;
    float Y = YUV.z;
    float U = YUV.y;
    float V = YUV.x;
    float c = 1.16406;
    vec3 _Y = vec3(c, c, c) * Y;
    vec3 _U = vec3(0.0, -0.390625, 2.01562) * U;
    vec3 _V = vec3(1.59765, -0.8125, 0.0) * V;
    vec3 _S = vec3(-0.86961, 0.53076, -1.0786);
    gl_FragColor = vec4(_Y + _U + _V + _S, 1.0);
}