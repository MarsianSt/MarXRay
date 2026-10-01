$input v_color0, v_dir, v_worldPos

#include <bgfx_shader.sh>

SAMPLERCUBE(s_sky0, 0);
SAMPLERCUBE(s_sky1, 1);
SAMPLER2D(s_tonemap, 2);

// ---------------------------------------------------------------------------
// Rainbow - r3/sky2.ps:71-78 + r3/rainbow_draw.h. Behind the reference's own
// `#ifdef WINTER_MODE`, so it contributes nothing until the define is
// registered for this program. Bound counterparts, all already created by the
// port: L_sun_color -> u_sunColor (port/bgfxHDR.cpp:2353),
// rain_params -> u_rainParams (port/bgfxHDR.cpp:4878, .x = rain_drops_factor,
// which the rain pass leaves 0 while it is dry, bgfxHDR.cpp:4969-4998),
// timers -> u_time (port/bgfxHDR.cpp:900/4879, .x = Device.fTimeGlobal,
// bgfxHDR.cpp:4999). Caveat for whoever turns the define on: u_rainParams is
// currently only set in the rain-drops view, so it has to be bound before the
// sky view or the `u_rainParams.x > 0` gate reads a stale zero.
// ---------------------------------------------------------------------------
#ifdef WINTER_MODE
uniform vec4 u_sunColor;
uniform vec4 u_rainParams;
uniform vec4 u_time;

#define RB_INTENSITY 0.375
#define RB_SECONDARY 0.13
#define RB_SATURATION 0.85
#define RB_DECAY 4.0
#define RB_COLRATIO 0.65
#define RB_COLSHIFT 0.05
#define RB_COLPOWER 0.6
#define RB_ENDXMIN -4.0
#define RB_ENDXMAX 3.0
#define RB_COFX 1.8
#define RB_ENDY 1.8
#define RB_COFY 1.2
#define RB_VIEWANGLE vec4(0.5, 1.0, -1.0, 0.999)
#define RB_GREENREDDIFF -0.05
#define RB_GREENBLUEDIFF 0.05
#define RB_POSITION vec2(0.9, -0.6)
#define RB_ORIGIN vec2(-2.0, -0.6)
#define RB_COF 8.0
#define RB_SUNFACTOR 2.5
#define RB_ARCSIZE 1.0
// rainbow_draw.h:103-105 - RB_WIDESCREEN is a plain #define in the reference,
// i.e. the 10/16 y correction is unconditionally on.

vec4 generate_rainbow_color(float position, bool is_white)
{
    if (is_white)
        return vec4(1.0, 1.0, 1.0, 1.0);

    vec3 color;

    if (position < 0.1667)
    {
        float t = position / 0.1667;
        color = mix(vec3(1.0, 0.1, 0.1), vec3(1.0, 0.5, 0.0), smoothstep(0.0, 1.0, t));
    }
    else if (position < 0.3333)
    {
        float t = (position - 0.1667) / 0.1667;
        color = mix(vec3(1.0, 0.5, 0.0), vec3(1.0, 0.9, 0.1), smoothstep(0.0, 1.0, t));
    }
    else if (position < 0.5)
    {
        float t = (position - 0.3333) / 0.1667;
        color = mix(vec3(1.0, 0.9, 0.1), vec3(0.3, 0.8, 0.1), smoothstep(0.0, 1.0, t));
    }
    else if (position < 0.6667)
    {
        float t = (position - 0.5) / 0.1667;
        color = mix(vec3(0.3, 0.8, 0.1), vec3(0.1, 0.8, 0.9), smoothstep(0.0, 1.0, t));
    }
    else if (position < 0.8333)
    {
        float t = (position - 0.6667) / 0.1667;
        color = mix(vec3(0.1, 0.8, 0.9), vec3(0.1, 0.3, 1.0), smoothstep(0.0, 1.0, t));
    }
    else
    {
        float t = (position - 0.8333) / 0.1667;
        color = mix(vec3(0.1, 0.3, 1.0), vec3(0.6, 0.2, 0.8), smoothstep(0.0, 1.0, t));
    }

    return vec4(color, 1.0);
}

vec4 draw_rainbow(vec2 screen_pos, vec2 rainbow_pos, float intensity, bool enabled, bool is_white)
{
    vec4 final_color = vec4(0.0, 0.0, 0.0, 0.0);

    if (!enabled)
        return final_color;

    float primary_thickness = 0.14;
    float secondary_thickness = 0.08;
    float primary_radius = 1.35;
    float secondary_radius = 1.7;

    if (is_white)
    {
        primary_thickness = 0.16;
        primary_radius = 1.0;
        secondary_thickness = 0.7;
        secondary_radius = 1.4;
        rainbow_pos.y += 0.15;
    }

    float primary_outer = primary_radius + primary_thickness;
    float secondary_outer = secondary_radius + secondary_thickness;

    vec2 normalized_pos = screen_pos;
    normalized_pos.y *= 10.0 / 16.0;

    vec2 to_fragment = normalized_pos - rainbow_pos;
    float distance_to_center = length(to_fragment);

    float angle = atan(to_fragment.y, to_fragment.x);

    float min_angle = (1.0 - RB_ARCSIZE) * 1.57;
    float max_angle = 3.14159 - min_angle;
    bool is_within_arc = angle > min_angle && angle < max_angle;

    bool is_on_correct_side = normalized_pos.x < rainbow_pos.x;

    if (is_on_correct_side && is_within_arc)
    {
        float blend_factor = 0.0;
        vec4 rainbow_color_val = vec4(0.0, 0.0, 0.0, 0.0);

        float fade_range = abs(RB_ENDXMAX - RB_ENDXMIN);
        float fade_exponent = RB_ENDXMIN + intensity * fade_range;

        if (distance_to_center >= primary_radius && distance_to_center <= primary_outer)
        {
            float position = (distance_to_center - primary_radius) / primary_thickness;

            float color_position = pow(position * RB_COLRATIO - RB_COLSHIFT, RB_COLPOWER);
            rainbow_color_val = generate_rainbow_color(color_position, is_white);

            blend_factor = 1.0 * pow(1.0 - abs(position - 0.5), RB_DECAY);

            float primary_x_angle = (normalized_pos.x - rainbow_pos.x) / primary_radius;
            float primary_y_angle = (normalized_pos.y - rainbow_pos.y) / primary_radius;

            float ground_fade = saturate(RB_COFX - pow(abs(primary_x_angle), fade_exponent));
            float sky_fade = saturate(RB_COFY - pow(primary_y_angle, RB_ENDY));

            float vertical_pos = normalized_pos.y - rainbow_pos.y;
            float arc_fade = smoothstep(0.0, 0.4, vertical_pos) * (1.0 - smoothstep(0.6, 1.0, vertical_pos));
            blend_factor *= ground_fade * sky_fade * arc_fade;

            float shimmer = 0.9 + 0.1 * sin(position * 20.0 + u_time.x * 2.0);
            blend_factor *= shimmer;
        }
        else if (distance_to_center >= secondary_radius && distance_to_center <= secondary_outer)
        {
            float position = (distance_to_center - secondary_radius) / secondary_thickness;

            float color_position = 1.0 - pow(position * RB_COLRATIO - RB_COLSHIFT, RB_COLPOWER);
            rainbow_color_val = generate_rainbow_color(color_position, is_white);

            blend_factor = RB_SECONDARY * pow(1.0 - abs(position - 0.3), RB_DECAY + 1.0);

            float secondary_x_angle = (normalized_pos.x - rainbow_pos.x) / secondary_radius;
            float secondary_y_angle = (normalized_pos.y - rainbow_pos.y) / secondary_radius;

            float ground_fade = saturate(RB_COFX - pow(abs(secondary_x_angle), fade_exponent));
            float sky_fade = saturate(RB_COFY - pow(secondary_y_angle, RB_ENDY));

            float vertical_pos = normalized_pos.y - rainbow_pos.y;
            float arc_fade = smoothstep(0.0, 0.4, vertical_pos) * (1.0 - smoothstep(0.6, 1.0, vertical_pos));
            blend_factor *= ground_fade * sky_fade * arc_fade;
        }

        if (blend_factor > 0.0)
        {
            float luminance = dot(rainbow_color_val.xyz, vec3(0.299, 0.587, 0.114));
            rainbow_color_val.xyz = mix(vec3(luminance, luminance, luminance), rainbow_color_val.xyz, RB_SATURATION);

            final_color = RB_INTENSITY * blend_factor * rainbow_color_val;
        }
    }

    return final_color;
}
#endif

// ---------------------------------------------------------------------------
// Aurora - r3/sky2.ps:63-66 + r3/advanced_aurora.h. In the reference this is NOT
// behind a preprocessor flag: it runs in both the ENCHANTED and the plain arm
// and is switched at runtime by advanced_aurora.h:70-71
// (`if (auroraIntensity < 0.05) return col;`). This port has no aurora_params
// uniform at all - grep over SourcesAXR/Layers/xrRenderBGFX finds no
// bgfx_create_uniform("aurora_params"), and it cannot be added from a shader -
// so USE_AURORA stands in for that gate: the arm is compiled out until the
// define is registered, and whoever registers it must also create and set
// aurora_params (xyz = rgb, w = intensity) plus bind u_time. Do not enable it
// with a substitute constant: aurora() is 30..55 samples of a 5-step fbm per sky
// pixel.
// ---------------------------------------------------------------------------
#ifdef USE_AURORA
uniform vec4 aurora_params;
uniform vec4 u_time;

float random(vec2 p)
{
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

// advanced_aurora.h:22-26 float2x2(c, s, -s, c), used as mul(v, m) in the
// reference, i.e. the row-vector product - which is `v * m` in GLSL.
mat2 mm2(float a)
{
    float c = cos(a), s = sin(a);
    return mat2(c, s, -s, c);
}

float tri(float x)
{
    return abs(fract(x) - 0.5);
}

vec2 tri2(vec2 p)
{
    return vec2(tri(p.x) + tri(p.y), tri(p.y + tri(p.x)));
}

float fbmAurora(vec2 p, float spd)
{
    float z = 1.8;
    float z2 = 2.5;
    float rz = 0.0;
    p = p * mm2(p.x * 0.06);
    vec2 bp = p;

    // advanced_aurora.h:46 iterates `float i` and never reads it, so only the
    // counter is kept here - GLSL wants an integer loop index anyway.
    for (int k = 0; k < 5; k++)
    {
        vec2 dg = tri2(bp * 1.85) * 0.75;
        dg = dg * mm2(u_time.x * spd);
        p -= dg / z2;

        bp *= 1.3;
        z2 *= 0.45;
        z *= 0.42;
        p *= 1.21 + (rz - 1.0) * 0.02;

        rz += tri(p.x + tri(p.y)) * z;
        p = p * mm2(u_time.x * spd * 0.01);
    }
    return clamp(1.0 / pow(rz * 20.0, 1.3), 0.0, 1.0);
}

vec4 aurora(vec3 rd, vec4 tc)
{
    vec4 col = vec4(0, 0, 0, 0);
    vec4 avgCol = vec4(0, 0, 0, 0);

    float auroraIntensity = aurora_params.w;

    if (auroraIntensity < 0.05)
        return col;

    int sampleCount = int(mix(30.0, 55.0, auroraIntensity));

    float baseSpeed = 0.008;
    float maxBoost = 0.015;

    float speedMultiplier = mix(0.3, 1.0, auroraIntensity);
    float animationSpeed = (baseSpeed + (maxBoost * auroraIntensity * auroraIntensity)) * speedMultiplier;

    for (int idx = 0; idx < sampleCount; idx++)
    {
        float i = float(idx);

        float timeOffset = u_time.x * animationSpeed;
        float of = 0.006 * random(tc.xy + vec2(timeOffset, i * 0.1)) * smoothstep(0.0, 15.0, i);

        float pt = ((0.8 + pow(i, 1.4) * 0.002)) / (rd.y * 2.0 + 0.4);
        pt -= of;
        vec3 bpos = vec3(0, 5.5, 0) + pt * rd;
        vec2 p = bpos.zx;

        float rzt = fbmAurora(p, animationSpeed);

        vec4 col2 = vec4(0, 0, 0, rzt);

        vec3 baseColor = aurora_params.xyz;

        vec3 colorVariant1 = baseColor * vec3(1.0, 1.2, 0.8);
        vec3 colorVariant2 = baseColor * vec3(0.8, 0.9, 1.2);
        vec3 colorVariant3 = baseColor * vec3(1.1, 0.7, 1.0);

        vec3 dynamicColors = colorVariant1 * rzt +
                             colorVariant2 * (rzt * 0.8) +
                             colorVariant3 * ((1.0 - rzt) * 0.3);

        dynamicColors *= (0.9 + 0.1 * sin(timeOffset * 0.3 + i * 0.05));

        col2.rgb = dynamicColors * rzt;

        avgCol = mix(avgCol, col2, 0.5);
        col += avgCol * exp2(-i * 0.065 - 2.5) * smoothstep(0.0, 5.0, i);
    }

    col *= clamp(rd.y * 15.0 + 0.4, 0.0, 1.0);
    col *= auroraIntensity;

    col.rgb = pow(col.rgb, 1.0 / 1.2);

    return smoothstep(0.0, 1.1, col * 1.5);
}
#endif

void main()
{
    // sky2.ps:30-31 - s_sky0 by tc0, s_sky1 by tc1 (r3/sky2.vs:49-50). The
    // reference samples the raw direction and lets the cube lookup normalise;
    // the explicit normalize() is the same value.
    vec3 s0 = textureCube(s_sky0, normalize(v_dir));
    vec3 s1 = textureCube(s_sky1, normalize(v_worldPos));
    // sky2.ps:52-55 - I.factor * lerp(s0, s1, I.factor.w), then *0.33. The
    // tonemap prescale of sky2.vs:52 now travels in v_color0 (see sky2_vs.sc),
    // so it must not be repeated here - the same split clouds_vs.sc:28 /
    // clouds_ps.sc:13-17 already uses.
    vec3 sky = v_color0.rgb * mix(s0, s1, v_color0.a);
    sky *= 0.33;
    // sky2.ps:33-34: o.low = sky.xyzz; o.high = o.low/def_hdr (def_hdr=9,
    // common_defines.h:11). MRT, no fog: the sky is never fogged in R4.
    gl_FragData[0] = vec4(sky, sky.b);
    gl_FragData[1] = gl_FragData[0] / 9.0;

    // sky2.ps:63-66 - aurora on top of both attachments.
#ifdef USE_AURORA
    // rd_world (r3/sky2.vs:55-56, normalize(sphere - eye_position)) has no
    // counterpart here: the port never computes it and has no varying for it.
    // v_dir is the same direction the cube lookups use, so it stands in.
    vec4 auroraColor = aurora(normalize(v_dir), v_dir);
    gl_FragData[0].rgb += auroraColor.rgb * auroraColor.a;
    gl_FragData[1].rgb += auroraColor.rgb * auroraColor.a / 9.0;
#endif

#ifdef WINTER_MODE
    // sky2.ps:68-78 - rainbow, added to the low attachment exactly as written
    // (a float4 add, alpha included).
    float diff_green_red = u_sunColor.g - u_sunColor.r;
    float diff_green_blue = u_sunColor.g - u_sunColor.b;
    float amount = (diff_green_red - RB_GREENREDDIFF) + (diff_green_blue - RB_GREENBLUEDIFF);
    if (v_dir.z >= RB_VIEWANGLE.x && v_dir.z <= RB_VIEWANGLE.y && v_dir.y >= RB_VIEWANGLE.z && v_dir.y <= RB_VIEWANGLE.w && amount > 0 && u_rainParams.x > 0)
    {
        bool white = false;
        gl_FragData[0] += draw_rainbow(v_dir.xy, RB_POSITION, 1.0, true, white) * amount * RB_COF;
    }
#endif
}
