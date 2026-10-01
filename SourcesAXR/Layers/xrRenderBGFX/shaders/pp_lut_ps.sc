$input v_texcoord0

#include <bgfx_shader.sh>

// 1:1 with game_unpacked/shaders/r3/pp_lut.ps - the Anomaly LUT, run by
// CRenderTarget::phase_lut (rendertarget_phase_lut.cpp:44, s_lut->E[0]) under
// R4FLAG_SS_LUT (r4_rendertarget_phase_combine.cpp:505-506), itself nested in the
// R4FLAG_SSS_ADDON block (blender_lut.cpp:15 binds s_image = r2_RT_generic0), so
// it scales the same combine low channel vignette_ps.sc / film_grain_ps.sc work
// in, and runs AFTER them - that ordering is the whole point of the block.

// game_unpacked/shaders/r3/common.h - s_image = r2_RT_generic0.
SAMPLER2D(s_image, 0);
// The 1024x128 four-group atlas, gamedata/textures/shaders/lut_atlas.dds
// (blender_lut.cpp:18 "shaders\lut_atlas"). smp_nofilter is not expressible in
// bgfx: sampling state is a property of the set_texture call, not the shader,
// so the bind site selects it - the reference's smp_linear is the same one.
SAMPLER2D(s_lut_atlas, 1);

// pp_lut.ps:31 x = table 0 amount, y = table group index.
uniform vec4 ssfx_lut;
// img_corrections.h:3 exposure (x) / gamma (y) / saturation (z).
uniform vec4 pp_img_corrections;
// img_corrections.h:8 the color-grade CDL rgb.
uniform vec4 pp_img_cg;
// tonemapping.h:16 - Uncharted2ToneMapping's on/off. It is tested at pp_lut.ps:38,
// but the body is commented out upstream and `return 0` is its only statement
// (tonemapping.h:12-13), so the branch is a no-op either way.
uniform vec4 tnmp_onoff;

// LUMINANCE_VECTOR (anomaly_shaders.h:9) - the 0.2125/0.7154/0.0721 weights
// img_corrections.h uses in both dp3 calls (:12, :22).
const vec3 kLuminanceVector = vec3(0.2125, 0.7154, 0.0721);

// img_corrections.h:5-24, verbatim.
vec3 img_corrections(vec3 img)
{
    //exposure
    img.xyz *= pp_img_corrections.x;

    //color grading (thanks KD and Crytek and Cjayho)
    float fLum = dot(img.xyz, kLuminanceVector);
    vec3 cColor = lerp(vec3(0.0), pp_img_cg.xyz, saturate(fLum * 2.0));
    cColor = lerp(cColor, vec3(1.0), saturate(fLum - 0.5) * 2.0);

    if (pp_img_cg.x > 0.0 || pp_img_cg.y > 0.0 || pp_img_cg.z > 0.0)
    {
        img.xyz = saturate(lerp(img.xyz, cColor.xyz, saturate(fLum * 0.15)));
    }

    //saturation
    img.xyz = saturate(lerp(img.xyz, dot(img.xyz, kLuminanceVector), (1.0 - pp_img_corrections.z)));

    //gamma correction
    img.xyz = pow(img.xyz, vec3(1.0 / pp_img_corrections.y));

    //that's all :)
    return img.xyz;
}

void main()
{
    // pp_lut.ps:36
    vec3 base_col = texture2D(s_image, v_texcoord0).rgb;

    // pp_lut.ps:38-43, Uncharted2ToneMapping - the reference body is commented
    // out and the live body is `return 0` (tonemapping.h:12-13), so with the
    // ENCHANTED_SHADERS_ENABLED guard off and tnmp_onoff the value this test is
    // dead in R4 too. Kept as a spelled-out no-op rather than silently dropped
    // so the flag contract stays visible.
    if (tnmp_onoff.x == 1.0)
    {
        base_col = base_col;
    }

    // pp_lut.ps:44 - Anomaly color grading (exposure, saturation, gamma).
    base_col = img_corrections(base_col);

    // pp_lut.ps:46 - Prepare LUT UVs. LUT_SIZE_W 1024, CELLS_SIZE 32,
    // CELLS_GROUPS 4 (pp_lut.ps:19-21).
    const float LUT_SIZE_W = 1024.0;
    const float CELLS_SIZE = 32.0;
    const float CELLS_GROUPS = 4.0;
    vec2 TEXEL_SIZE = vec2(1.0 / LUT_SIZE_W, 1.0 / (CELLS_SIZE * CELLS_GROUPS));
    vec2 TEXEL_HALF = TEXEL_SIZE * 0.5;
    float TEXEL_FIX = TEXEL_SIZE.y * CELLS_GROUPS;

    // pp_lut.ps:50-52. `base_col * CELLS_SIZE - base_col` is mul by
    // (CELLS_SIZE - 1) / sub, spelled the same way.
    vec3 cells = base_col * CELLS_SIZE - base_col;
    float lut_frac = fract(cells.b);
    cells.rg = TEXEL_HALF + cells.rg * TEXEL_SIZE;
    cells.r += (cells.b - lut_frac) * TEXEL_FIX;

    // pp_lut.ps:55 - Final LUT UVs.
    vec4 uvs = vec4(cells.rg, cells.r + TEXEL_FIX, cells.g);

    // pp_lut.ps:58 - Group offset.
    vec2 grp_offset = vec2(0.0, ssfx_lut.y / CELLS_GROUPS);

    // pp_lut.ps:61-62 - the two atlas taps lerped by the blue-row fraction.
    vec3 lut_col = lerp(texture2D(s_lut_atlas, uvs.xy + grp_offset).rgb,
                        texture2D(s_lut_atlas, uvs.zw + grp_offset).rgb,
                        lut_frac);

    // pp_lut.ps:76 - ADVANCE_TRANSITION is #defined out at pp_lut.ps:34, so the
    // second table and the ssfx_lut.z/.w transition blend do not exist in this build.

    // pp_lut.ps:75
    gl_FragColor = vec4(lerp(base_col, lut_col, ssfx_lut.x), 1.0);
}