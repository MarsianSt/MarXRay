$input v_texcoord0

#include <bgfx_shader.sh>
#include <gbuf_pack.h>

// AXR r3/ssao_hbao.ps, 1:1 - Horizon-Based AO (the HBAO of Bunnell, Guerrero and
// Dutter: a horizon-angle search over a jittered, tangent-plane-aligned disc).
//
// It is the second of the three alternative occlusion kernels R4 can be built
// with; the mutually exclusive selection is r4.cpp:295-297,
//
//   o.ssao_hdao = R2FLAGEXT_SSAO_HDAO && ps_r_ssao != 0
//   o.ssao_hbao = !o.ssao_hdao && R2FLAGEXT_SSAO_HBAO && ps_r_ssao != 0
//   o.ssao_ssdo = !o.ssao_hdao && !o.ssao_hbao && R2FLAGEXT_SSAO_SSDO && ps_r_ssao != 0
//
// and it reaches the pixel stage through combine_1.ps:46-53,
//
//   #else // USE_HDAO
//   #ifdef USE_HBAO
//   #include "ssao_hbao.ps"
//   #endif
//
// with the call at combine_1.ps:146 - `occ = calc_hbao( P.z, N, I.tc0, I.pos2d )` -
// and the VS is therefore combine_1_vs.sc. This port runs none of the three
// kernels and draws ssfx_ao instead (ssfx_ao_ps.sc), so this file is a faithful
// transcription kept for parity and is deliberately not wired to anything.
//
// The live configuration the transcription below is written for:
//
//   USE_HBAO         set   (r4.cpp:1204-1206 defines it whenever o.ssao_hbao)
//   SSAO_OPT_DATA    1     (r4.cpp:1186-1195 defines it whenever o.ssao_hbao, as
//                              "1", or "2" when o.ssao_half_data - which is why
//                              fetch_eye_pos below takes the s_half_depth /
//                              uv_to_eye arm and NOT the gbuffer arm, and why the
//                              gbuffer arm of the reference, ssao_hbao.ps:78-93,
//                              is not transcribed: it is the arm HBAO never takes)
//   SSAO_QUALITY     3      (ps_r_ssao, r4.cpp:1364-1369; 3 by default. Note
//                              r4_rendertarget.cpp:297-298 caps it to 3 only when
//                              the mode is not hdao, but ssao_hbao.ps:18-27
//                              defines g_NumDir / g_NumSteps for 1, 2 and 3 only,
//                              so a value above 3 leaves them uninitialised in
//                              the reference too. 3 is the shipped value and the
//                              only one that is well defined; the == 2 and == 1
//                              arms are kept below because the reference has
//                              them, and the whole chain is transcribed as the
//                              reference spells it.)
//   VECTORIZED_CODE  off   (r4.cpp:300-306 sets o.hbao_vectorized only for
//                              vendor 0x1002, so the reference builds the scalar
//                              loop; horizon_occlusion2_4way is not transcribed)
//   HBAO_WORLD_JITTER off  (defined nowhere in r4.cpp, so jitter4 is read by
//                              texel at the pixel, not sampled through m_v2w)
//   USE_MSAA         off   (the port draws single-sampled - see copy_ps.sc)
//
// The reference declares the kernel as a function (calc_hbao, ssao_hbao.ps:327)
// because it is an #include of combine_1.ps. The port has one entry point per
// shader, so calc_hbao is spelled as a function that takes what combine_1.ps
// hands it - P.z, N, tc0, pos2d - and main() supplies those from the same
// attachments its siblings ssao_hdao_ps.sc / ssao_ssdo_ps.sc read. This is the
// same split ssao_ssdo_ps.c uses for calc_ssdo.

// The view-space position gbuffer_load_data() rebuilds as gbd.P
// (gbuffer_stage.h:120, :128); only .z of it is consumed here, as calc_hbao's
// first argument. Attachment 1 of the scene FB already holds that vector
// verbatim, so the reference's `P.z` is a plain fetch.
SAMPLER2D(s_viewpos, 0);
// Attachment 2: Anomaly f_deffer::position (gbuffer_stage.h:7). gbd.N is
// gbuf_unpack_normal(P.xy) (gbuffer_stage.h:131), the first two channels.
SAMPLER2D(s_gbuf, 1);
// s_half_depth: r2_RT_half_depth (blender_ssao.cpp:24), the half-resolution
// depth downsample. This is the SSAO_OPT_DATA arm's only input (ssao_hbao.ps:95),
// and the .SampleLevel(.., 0) level is a formality - the reference uses
// smp_nofilter, a point sampler.
SAMPLER2D(s_half_depth, 2);
// jitter4: JITTER(4), TEX_jitter = 64 (r2_types.h:118, stdafx.h:58). The last
// element of the sheet generate_jitter (r4_rendertarget.cpp:270-291) fills with
// TEX_jitter_count - 1 = 4 accepted points per texel, packed as
// color_rgba(s[2i].x, s[2i].y, s[2i+1].y, s[2i+1].x). The reference reads it with
// an integer texel fetch masked to the 64x64 sheet (ssao_hbao.ps:340), not with
// a sample - ssfx_ao_ps.c's jitter0 is sampled because THAT shader samples it,
// this one does not. Read point-wrapped, the sheet is created with
// D3DTEXF_POINT (stdafx.h:47) and bgfxHDR.cpp creates it the same way.
SAMPLER2D(jitter4, 3);

// screen_res, r3/common.h:53 - "Screen resolution (x-Width, y-Height,
// zw - 1/resolution)", which is exactly the shape ssao_hbao.ps:13-14 wants when
// it spells g_Resolution = screen_res.xy and g_InvResolution = screen_res.zw.
// The binder is r4.cpp:87-91 (cl_pos_decompress_params2), which feeds it the
// same (dwWidth, dwHeight, 1/dwWidth, 1/dwHeight) the port's u_screenRes
// uniform already carries.
uniform vec4 u_screenRes;
// pos_decompression_params, r3/common.h:49, .xy only - the horizontal and
// vertical tangent of half the FOV (r4.cpp:78-85 cl_pos_decompress_params).
// uv_to_eye() multiplies the NDC xy by it to rebuild the view-space position.
uniform vec4 u_pos_decompression_params;
// ssao_kernel_size, r3/ssao.ps:95, fed from
// 150.0f * tan(deg2rad(67.5f)) / tan(deg2rad(Device.fFOV))
// (r4_rendertarget_phase_ssao.cpp:44-46, the same value bgfxHDR.cpp feeds
// s_ssaoKernelSize for ssao_calc_ps.sc). It is a float in the reference and
// arrives as the .x of a vec4, the only scalar shape a bgfx uniform can carry.
uniform vec4 u_ssao_kernel_size;

// ssao_hbao.ps:16, the UV footprint the direction loop is allowed to span.
#define g_MaxFootprintUV 0.01

// ssao_hbao.ps:18-27. SSAO_QUALITY is ps_r_ssao verbatim (r4.cpp:1364-1369); the
// reference declares g_NumDir / g_NumSteps per quality and the port keeps the
// same chain. `static const` is spelled `const`: the reference's `static` is a
// translation-unit storage qualifier HLSL allows on a global, GLSL does not need.
#define SSAO_QUALITY 3
#if SSAO_QUALITY == 3
const float g_NumDir = 6.0;
const float g_NumSteps = 3.0;
#elif SSAO_QUALITY == 2
const float g_NumDir = 5.0;
const float g_NumSteps = 3.0;
#elif SSAO_QUALITY == 1
const float g_NumDir = 4.0;
const float g_NumSteps = 3.0;
#endif

// ssao_hbao.ps:30-31. The commented-out 1.5 above them is the reference's own
// dead value; 0.8 is what ships.
const float g_Contrast = 0.8;
const float g_AngleBias = 0.0;

// ssao_hbao.ps:34-36, the search radius and its two derived forms. They are
// independent literals in the reference (g_sqr_R is not g_R * g_R and
// g_inv_R is not 1.0 / g_R), so they are kept independent here too.
const float g_R = 0.400009334;
const float g_sqr_R = 0.160007462;
const float g_inv_R = 2.49994159;

// ssao_hbao.ps:40.
#define M_PI 3.1415926

// ssao_hbao.ps:13-14 - the two screen-space quantities the whole kernel
// normalises by: g_Resolution counts pixels, g_InvResolution is its reciprocal.
#define g_Resolution (u_screenRes.xy)
#define g_InvResolution (u_screenRes.zw)

// ---------------------------------------------------------------------------
// ssao_hbao.ps:50-128, the helpers, in the reference's own order.
// ---------------------------------------------------------------------------

// ssao_hbao.ps:50-53 - the slope of the ray P->S in the view plane, measured
// against S. The one-argument form at :56-59 is the same quantity for a tangent
// vector T, i.e. the horizon slope at the centre pixel; the two overloads are
// kept as two functions rather than one because the reference spells them as two.
float tangent_ps(vec3 P, vec3 S)
{
    return (P.z - S.z) / length(S.xy - P.xy);
}

float tangent_t(vec3 T)
{
    return -T.z / length(T.xy);
}

// ssao_hbao.ps:61
float length2(vec3 v) { return dot(v, v); }

// ssao_hbao.ps:64-69 - of the two half-texel neighbours, the one whose tangent
// vector is shorter wins; that is how the kernel finds the surface's own slope
// without a normal.
vec3 min_diff(vec3 P, vec3 Pr, vec3 Pl)
{
    vec3 V1 = Pr - P;
    vec3 V2 = P - Pl;
    return (length2(V1) < length2(V2)) ? V1 : V2;
}

// ssao.ps:102-106, uv_to_eye - the reference's own inverse of
// gbuffer_stage.h:128's reconstruction, and the one fetch_eye_pos calls.
vec3 uv_to_eye(vec2 uv, float eye_z)
{
    uv = (uv * vec2(2.0, 2.0) - vec2(1.0, 1.0));
    return vec3(uv * u_pos_decompression_params.xy * eye_z, eye_z);
}

// ssao_hbao.ps:74-98, fetch_eye_pos - the SSAO_OPT_DATA arm, the only one HBAO
// compiles (r4.cpp:1186-1195 defines SSAO_OPT_DATA whenever o.ssao_hbao, and
// ssao_hbao.ps:77 tests #ifndef). The other arm, :78-93, reads a gbuffer_data
// through an undefined `tap` / `tc` / `iSample` - it does not even compile, and
// the comment at :72-73 above it says why it is there. What survives of the
// idea is the shape below: a half-resolution depth fetch plus uv_to_eye, i.e.
// no G-buffer read at all, which is the entire point of SSAO_OPT_DATA.
vec3 fetch_eye_pos(vec2 uv)
{
    float z = texture2DLod(s_half_depth, uv, 0.0);
    return uv_to_eye(uv, z);
}

// ssao_hbao.ps:101-103
float falloff(float r)
{
    return 1.0 - r * r;
}

// ssao_hbao.ps:112-115 - quantise a UV delta to whole pixels, so the xy and the
// z samples of one step stay collinear. GLSL round() breaks a tie towards even
// where HLSL round() breaks it away from zero; the difference needs uv*res to
// land exactly on .5 and is noted rather than emulated.
vec2 snap_uv_offset(vec2 uv)
{
    return round(uv * g_Resolution) * g_InvResolution;
}

// ssao_hbao.ps:124-127
float tan_to_sin(float x)
{
    return x / sqrt(1.0 + x * x);
}

// ssao_hbao.ps:135-143 - the view vector through uv, intersected with the
// tangent plane of the centre pixel. At a silhouette edge the plane test comes
// out negative and the reference divides by it, which is the "except for
// silhouette edges" of its own comment.
vec3 tangent_eye_pos(vec2 uv, vec4 tangentPlane)
{
    vec3 V = fetch_eye_pos(uv);
    float NdotV = dot(tangentPlane.xyz, V);
    if (NdotV < 0.0)
        V *= (tangentPlane.w / NdotV);
    return V;
}

// ssao_hbao.ps:153-178, integrate_direction - march numSteps along one
// direction, keeping the highest horizon angle seen and accumulating the sine
// gap between it and each new sample that rises above it. tanH and sinH are
// `inout` in spirit but plain `in` in the reference, so the horizon updates
// inside the loop are visible only within this one call; that is transcribed
// as written, not repaired.
void integrate_direction(inout float ao, vec3 P, vec2 uv, vec2 deltaUV,
    float numSteps, float tanH, float sinH)
{
    for (float j = 1.0; j <= numSteps; ++j) {
        uv += deltaUV;
        vec3 S = fetch_eye_pos(uv);

        float d2 = length2(S - P);
        if (d2 < g_sqr_R) {
            float tanS = tangent_ps(P, S);

            if (tanS > tanH) {
                float sinS = tanS / sqrt(1.0 + tanS * tanS);
                float r = sqrt(d2) * g_inv_R;
                ao += falloff(r) * (sinS - sinH);

                tanH = tanS;
                sinH = sinS;
            }
        }
    }
}

// ssao_hbao.ps:181-209, horizon_occlusion_integrateDirection - both halves of
// one direction, integrated together. The reference keeps this function and
// only ever calls it from the commented-out line at :385, so it is transcribed
// because it is compiled, not because it runs.
float horizon_occlusion_integrateDirection(vec2 deltaUV, vec2 uv0, vec3 P,
    float numSteps, float randstep)
{
    vec2 uv = uv0 + snap_uv_offset(randstep * deltaUV);
    deltaUV = snap_uv_offset(deltaUV);

    float tanT = tan(-M_PI * 0.5 + g_AngleBias + 1.e-5);
    float sinT = tan_to_sin(tanT);

    float ao = 0.0;
    integrate_direction(ao, P, uv, deltaUV, numSteps, tanT, sinT);

    deltaUV = -deltaUV;
    uv = uv0 + snap_uv_offset(randstep * deltaUV);
    integrate_direction(ao, P, uv, deltaUV, numSteps, tanT, sinT);

    return max(ao * 0.5 - 1.0, 0.0);
}

// ssao_hbao.ps:212-256, horizon_occlusion2 - the integrator the live (scalar)
// arm actually calls. Unlike integrate_direction it takes the tangent vectors
// dPdu / dPdv and builds its own horizon from the snapped direction, which is
// why it is the one that survives: it needs no per-direction random restart.
float horizon_occlusion2(vec2 deltaUV, vec2 uv0, vec3 P, float numSteps,
    float randstep, vec3 dPdu, vec3 dPdv)
{
    vec2 uv = uv0 + snap_uv_offset(randstep * deltaUV);
    deltaUV = snap_uv_offset(deltaUV);

    vec3 T = deltaUV.x * dPdu + deltaUV.y * dPdv;

    float tanH = tangent_t(T);
    float sinH = tanH / sqrt(1.0 + tanH * tanH);

    float ao = 0.0;
    for (float j = 1.0; j <= numSteps; ++j) {
        uv += deltaUV;
        vec3 S = fetch_eye_pos(uv);

        float d2 = length2(S - P);
        float tanS = tangent_ps(P, S);
        if ((d2 < g_sqr_R) && (tanS > tanH)) {
            float sinS = tanS / sqrt(1.0 + tanS * tanS);
            float r = sqrt(d2) * g_inv_R;
            ao += falloff(r) * (sinS - sinH);

            tanH = tanS;
            sinH = sinS;
        }
    }

    return ao;
}

// ssao_hbao.ps:259-325, horizon_occlusion2_4way, is the VECTORIZED_CODE
// integrator and is NOT transcribed: r4.cpp:300-306 sets o.hbao_vectorized only
// when HW.Caps.id_vendor == 0x1002, so the reference build of this port takes
// the scalar arm above.

// ssao_hbao.ps:327-432, calc_hbao. The reference's own comment at :71-73 notes
// that r3 forbids SSAO_OPT_DATA while HBAO is on; r4.cpp:301-306 instead forces
// it on for HBAO (and r4.cpp:308-309 back off again for HDAO), so the arm taken
// here is the one this file's fetch_eye_pos implements.
float calc_hbao(float z, vec3 N, vec2 tc0, vec2 pos2d)
{
    // ssao_hbao.ps:329
    vec3 P = uv_to_eye(tc0, z);

    // ssao_hbao.ps:331-335. step_size starts as a view-space-independent pixel
    // step scaled by the kernel size and shrunk by depth, is capped by how many
    // whole pixels that is, and is then divided by the step count so the
    // direction walk spans exactly g_MaxFootprintUV.
    vec2 step_size = vec2(0.5 / 1024.0, 0.5 / 768.0) * u_ssao_kernel_size.x / max(z, 1.3);
    float numSteps = min(g_NumSteps, min(step_size.x * g_Resolution.x, step_size.y * g_Resolution.y));
    float numDirs = min(g_NumDir, min(step_size.x / 4.0 * g_Resolution.x, step_size.y / 4.0 * g_Resolution.y));
    if (numSteps < 1.0)
        return 1.0;
    step_size = step_size / (numSteps + 1.0);

    // ssao_hbao.ps:340, the non-HBAO_WORLD_JITTER arm: the noise texel is
    // addressed by the pixel itself, masked into the 64x64 sheet. (int) truncates
    // and the & binds tighter than the cast would suggest in HLSL only because
    // the cast is explicit; `int(pos2d.x) & 63` is the same expression.
    vec3 rand_Dir = texelFetch(jitter4, ivec2(int(pos2d.x) & 63, int(pos2d.y) & 63), 0).xyz;

    // ssao_hbao.ps:349-356 - the footprint clamp, jittered by the noise's own
    // .z so the surviving step count differs per pixel. The reference declares
    // `float maxNumSteps = g_MaxFootprintUV / step_size`, which is a float2
    // folded into a float: HLSL truncates it to .x, and both the comparison and
    // the floor() below then act on that scalar. GLSL has no such implicit
    // vector-to-scalar truncation, so the division is taken on .x directly -
    // the same value HLSL produces.
    float maxNumSteps = g_MaxFootprintUV / step_size.x;
    if (maxNumSteps < numSteps)
    {
        numSteps = floor(maxNumSteps + rand_Dir.z);
        numSteps = max(numSteps, 1.0);
        step_size = g_MaxFootprintUV / numSteps;
    }

    // ssao_hbao.ps:358-365 - the tangent plane at the centre pixel, then the
    // two tangent vectors from the four half-texel probes, dPdv corrected by the
    // pixel aspect ratio the reference carries in g_Resolution.y *
    // g_InvResolution.x.
    vec4 tangentPlane = vec4(N, dot(P, N));
    vec3 Pr = tangent_eye_pos(tc0 + vec2(g_InvResolution.x, 0.0), tangentPlane);
    vec3 Pl = tangent_eye_pos(tc0 + vec2(-g_InvResolution.x, 0.0), tangentPlane);
    vec3 Pt = tangent_eye_pos(tc0 + vec2(0.0, g_InvResolution.y), tangentPlane);
    vec3 Pb = tangent_eye_pos(tc0 + vec2(0.0, -g_InvResolution.y), tangentPlane);

    vec3 dPdu = min_diff(P, Pr, Pl);
    vec3 dPdv = min_diff(P, Pt, Pb) * (g_Resolution.y * g_InvResolution.x);

    // ssao_hbao.ps:369-373 - g_NumDir directions over 2*PI, delta how many of
    // them the screen-space cap actually left, and iNumDir the count that
    // survives truncation of the division. The reference writes
    // `int iNumDir = ceil( int( g_NumDir / delta ) )`, i.e. it truncates the
    // ratio to an int first and only then ceils the result - and since ceil() of
    // a value that is already an integer is that integer, the two steps cancel
    // and the whole expression is the truncation of the ratio. GLSL does not
    // implicitly convert float to int in a declaration, so the truncation is
    // spelled out here rather than routed through a constructor that would
    // change the value.
    float ao = 0.0;
    float alpha = 2.0 * M_PI / g_NumDir;
    float delta = g_NumDir / numDirs;

    int iNumDir = int(g_NumDir / delta);

    // ssao_hbao.ps:376-387, the non-VECTORIZED_CODE arm. rand_Dir.xy rotates
    // each direction by a per-pixel angle, which is what turns a fixed fan into
    // a stochastic one; the .x/.y mix below is the reference's own 2x2 rotation
    // written out, not a normalise().
    for (int i = 0; i < iNumDir; ++i) {
        float d = float(i) * delta;
        float angle = alpha * d;
        vec2 dir = vec2(cos(angle), sin(angle));
        vec2 deltaUV = vec2(dir.x * rand_Dir.x - dir.y * rand_Dir.y,
            dir.x * rand_Dir.y + dir.y * rand_Dir.x)
            * step_size.xy;

        ao += horizon_occlusion2(deltaUV, tc0, P, numSteps, rand_Dir.z, dPdu, dPdv);
    }

    // ssao_hbao.ps:429-431 - the weapon model sits in the last 0.1 units of
    // view-space length and is faded out of the occlusion, then the accumulated
    // horizon gap is normalised by the direction count and scaled by g_Contrast.
    float WeaponAttenuation = smoothstep(0.8, 0.9, length(P.xyz));

    return 1.0 - ao / g_NumDir * (g_Contrast * WeaponAttenuation);
}

void main()
{
    // combine_1.ps:146, calc_hbao( P.z, N, I.tc0, I.pos2d ). P and N are
    // combine_1's own gbuffer_load_data of the pixel (combine_1.ps:83-87),
    // reduced to the two fields calc_hbao takes: attachment 1 holds the
    // view-space position verbatim, attachment 2 the packed normal.
    vec3 P = texture2D(s_viewpos, v_texcoord0).xyz;
    vec3 N = gbuf_unpack_normal(texture2D(s_gbuf, v_texcoord0).xy);

    // I.pos2d is SV_Position, the pixel centre in framebuffer coordinates; the
    // only thing the kernel takes from it is the noise address (ssao_hbao.ps:340),
    // which masks to the 64x64 sheet - so the .5 of a pixel centre is truncated
    // away by the int() exactly as HLSL's (int) truncates it.
    vec2 pos2d = gl_FragCoord.xy;

    // ssao_hbao.ps:431 returns a float4 from a scalar, i.e. occ.xxxx, which
    // combine_1.ps:146 assigns to its float3 `occ` and combine_1.ps:156 runs
    // through compute_colored_ao.
    float occ = calc_hbao(P.z, N, v_texcoord0, pos2d);

    gl_FragColor = vec4(occ, occ, occ, occ);
}
