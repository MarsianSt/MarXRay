$input a_position, a_texcoord0, a_texcoord1
$output v_texcoord0, v_viewPos, v_viewNormal, v_hemi
#include <bgfx_shader.sh>
#include <gbuf_pack.h>

// deffer_grass.vs:8   float4 exdata[61];  // Terrain Normal [xyz] & Grass alpha [w]
// deffer_grass.vs:14  float4 array[61*4];
// Both are vertex-constant stores of the reference detail manager, filled per
// batch by DetailManager_VS.cpp:278-294 (the 3x4 scaled matrix rows and the
// colour row) and dx10DetailManager_VS.cpp:263-264 (terrain normal + alpha).
// hw_BatchSize is 61 there (DetailManager_VS.cpp:52-53), which is why the
// arrays are that size and why a submit holds at most that many blades.
uniform vec4 c_exdata[61];
uniform vec4 c_array[61*4];
// deffer_grass.vs:10-12 - the per-frame wind stores,
// DetailManager_VS.cpp:205-220 hw_Render (wave0 arm).
uniform vec4 consts; // {1/quant,1/quant,diffusescale,ambient}
uniform vec4 wave; // cx,cy,cz,tm
uniform vec4 dir2D;
uniform vec4 u_grassParams;
uniform vec4 u_grassInt;
uniform vec4 u_grassAlign;
uniform vec4 benders_setup;
uniform vec4 benders_pos[32];

// shared/common.h:34-46, ported 1:1.
float calc_cyclic(float x)
{
    float phase = 1.0 / (2.0 * 3.141592653589);
    float sqrt2 = 1.4142136;
    float sqrt2m2 = 2.8284271;
    float f = sqrt2m2 * fract(x) - sqrt2; // [-sqrt2 .. +sqrt2]
    return f * f - 1.0; // [-1 .. +1]
}
float2 calc_xz_wave(float2 dir2D_, float frac_)
{
    // Beizer
    float2 ctrl_A = vec2(0.0, 0.0);
    float2 ctrl_B = dir2D_;
    return mix(ctrl_A, ctrl_B, frac_);
}

void main()
{
    // deffer_grass.vs:27-34
    //   int  i = v.misc.w;              // the per-vertex matrix id
    //   float4 m0 = array[i+0];  m1 = array[i+1];  m2 = array[i+2];  c0 = array[i+3];
    //   float4 data = exdata[i / 4];
    int i = int(a_texcoord1.y + 0.5);
    float4 m0 = c_array[i + 0];
    float4 m1 = c_array[i + 1];
    float4 m2 = c_array[i + 2];
    float4 c0 = c_array[i + 3];
    float4 data = c_exdata[i / 4];

    // deffer_grass.vs:36-46 - the world position out of the constant matrix, the
    // vertex height above the instance origin, and the "force grass to up" shift
    // along the terrain normal (grass_align = ps_ssfx_terrain_grass_align,
    // dx10DetailManager_VS.cpp:178).
    vec4 vp = vec4(a_position, 1.0);
    vec3 P = vec3(dot(m0, vp), dot(m1, vp), dot(m2, vp));
    float H = P.y - m1.w;
    P.xz -= 0.5 * data.xz * H * u_grassAlign.x;

    // a_texcoord1.x is v_detail.misc.z, the fraction of the model bounding box
    // height (DetailManager_VS.cpp:105). deffer_grass.vs:51-58 (non-SSFX_WIND):
    // the cyclic wind out of the per-frame consts/wave/dir2D stores
    // (DetailManager_VS.cpp:205-220); calc_cyclic/calc_xz_wave are
    // shared/common.h:34-46, ported 1:1 (fract() is HLSL frac()).
    float dp = calc_cyclic(dot(vec4(P, 1.0), wave));
    float frac = a_texcoord1.x * consts.x;
    float inten = H * dp;
    float2 result = calc_xz_wave(dir2D.xz * inten, frac);
    P.x = P.x + result.x;
    P.z = P.z + result.y;

    // deffer_grass.vs:62-91, the interactive-grass bender loop, whole block guarded
    // exactly as the reference guards it. SSFX_INTER_GRASS is emitted by R4 only
    // when ps_r4_shaders_flags.test(R4FLAG_SSS_ADDON) && ps_r4_ss_grass_collision
    // (r4.cpp:1543-1546), and SSFX_INT_GRASS only when the addon is on and
    // ps_ssfx_grass_interactive.y > 0 (r4.cpp:1571-1574). In this configuration
    // the addon IS on and ps_r4_ss_grass_collision is 1
    // (rspec_default.ltx:38 `r4_screen_space_shaders on`, :42
    // `r4_ss_grass_collision 1`), so the block compiles - but it was compiled
    // unconditionally here, which silently added grass bending to the two rspec
    // profiles that ship the addon OFF (rspec_low.ltx, rspec_minimum.ltx) and
    // therefore disagree with R4 there. The define below reproduces the gate the
    // shader itself cannot see; setting it to 0 restores the rspec_low behaviour.
#define SSFX_INTER_GRASS 1
#if SSFX_INTER_GRASS
    // SSFX_INT_GRASS, r4.cpp:1571, is ps_ssfx_grass_interactive.y, whose shipped
    // value is 8 (xr_ioc_cmd.cpp:528); the loop runs SSFX_INT_GRASS + 1 times,
    // i.e. one camera bender plus every registered one. The port reads the same
    // count from the CPU side - bgfxDetails.cpp:724-748 fills u_grassInt.x with
    // min(kMaxBenders, ps_ssfx_grass_interactive.y + 1) - so the bound is the
    // uniform rather than a literal, which keeps the two in step without C++.
    int nb = int(u_grassInt.x);
    for (int b = 0; b < nb; ++b)
    {
        // Direction, Radius & Bending Strength, Distance and Height Limit
        // deffer_grass.vs:67-72
        vec3 bpos = benders_pos[b].xyz;
        float radius = benders_pos[b].w;
        vec3 dir = benders_pos[b + 16].xyz;
        // deffer_grass.vs:68, `benders_pos[b + 16].ww` - a .ww swizzle of a
        // float4 broadcasts that one component, so rstr.y and rstr.z start out
        // equal to the same strength and only diverge after :76.
        float str = benders_pos[b + 16].w;
        bool non_dynamic = radius <= 0.0;

        // deffer_grass.vs:71, the height window. It reads rstr.x BEFORE :75
        // replaces it with benders_setup.x, i.e. the raw radius, which is what
        // the port does by computing hl from `radius` and not from the adjusted
        // value below.
        float dist = distance(P.xz, bpos.xz);
        float hl = 1.0 - clamp(abs(P.y - bpos.y) / (non_dynamic ? 2.0 : radius), 0.0, 1.0);
        hl *= H;

        // deffer_grass.vs:75-76, the non-dynamic adjustment. :75 substitutes the
        // fixed radius from benders_setup.x; :76 scales the STRENGTH vector's
        // .yz by benders_setup.yz. The port applied only :75 and used the raw
        // strength for both the horizontal and the vertical displacement, so the
        // two benders_setup strengths never reached the shader.
        float str_h = non_dynamic ? str * benders_setup.y : str;
        float str_v = non_dynamic ? str * benders_setup.z : str;

        // deffer_grass.vs:79-81
        float bend = 1.0 - clamp(dist / ((non_dynamic ? benders_setup.x : radius) + 0.001), 0.0, 1.0);
        vec3 bend_dir = normalize(P - bpos) * bend;
        float dir_limit = dir.y >= -1.0 ? clamp(dot(bend_dir, dir) * 5.0, 0.0, 1.0) : 1.0;

        // deffer_grass.vs:84, the direction limit applies to the horizontal
        // component only; .y of the scalar is the same value, which is what the
        // vertical line below reads.
        bend_dir.xz *= dir_limit;

        // deffer_grass.vs:87-88, the displacement. rstr.y drives the horizontal
        // push and rstr.z the vertical sink, so the two benders_setup strengths
        // separate here.
        P.xz += bend_dir.xz * 2.0 * str_h * hl;
        P.y -= bend * 0.6 * str_v * hl * dir_limit;
    }
#endif

    // deffer_grass.vs:116-119
    //   float3 Pe = mul(m_V, pos);
    //   O.position = float4(Pe, hemi);
    vec4 viewPos = mul(u_modelView, vec4(P, 1.0));
    gl_Position = mul(u_modelViewProj, vec4(P, 1.0));
    v_texcoord0 = a_texcoord0;
    // Position G-buffer: view-space position, consumed by combine_ps (AXR gbuf P.xyz).
    v_viewPos = viewPos.xyz;
    // deffer_grass.vs:96-97
    //   // Use terrain normal [ data.xyz ]
    //   float3 N = mul((float3x3)m_WV, data.xyz);
    v_viewNormal = mul((mat3)u_modelView, data.xyz);
    // deffer_grass.vs:115
    //   float hemi = clamp(c0.w, 0.05f, 1.0f);
    // c0.w is Instance.c_hemi, the quantized per-slot hemisphere value
    // (DetailManager_Decompress.cpp:307  Item.c_hemi = DS.r_qclr(DS.c_hemi, 15),
    // stored by DetailManager_VS.cpp:294 / dx10DetailManager_VS.cpp:274).
    v_hemi = clamp(c0.w, 0.05, 1.0);
}
