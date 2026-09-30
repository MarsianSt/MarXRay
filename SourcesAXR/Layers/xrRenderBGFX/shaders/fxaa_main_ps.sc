$input v_texcoord0

#include <bgfx_shader.sh>

// 1:1 with the AXR R4 FXAA phase: blender_fxaa.cpp:16 ("fxaa_main"), the shaders
// game_unpacked/shaders/r3/fxaa_main.ps (entry) + r3/fxaa.ps (the body), and the
// call r4_rendertarget_phase_FXAA.cpp:4-29 reached from
// r4_rendertarget_phase_combine.cpp:455-460 under `r2_aa_mode == 2`.
//
// r3/fxaa.ps:3-10 pins the configuration: FXAA_PC 1, FXAA_GREEN_AS_LUMA 1
// (luma = .y, FxaaLuma at :465), FXAA_DISCARD 0 (so the early exit returns the
// untouched centre colour, :695) and FXAA_QUALITY__PRESET 39 (:348-362), i.e.
// FXAA_QUALITY__PS 12 with P0..P4 1.0, P5 1.5, P6..P9 2.0, P10 4.0, P11 8.0.
// r3/fxaa_main.ps:17-33 fills the rest: fxaaQualityRcpFrame from screen_res
// (:14), fxaaQualitySubpix 0.35 (:26), fxaaQualityEdgeThreshold 0.166 (:27),
// fxaaQualityEdgeThresholdMin 0.0 (:28), and every FXAA Console input zero
// (:18, :23-25, :29-32) - the console algorithm is not part of FXAA_PC.
//
// Sampling: r4.cpp:1454 defines SM_5, so the reference build takes
// FXAA_HLSL_5 (r3/fxaa.ps:5-8) and its FXAA_GATHER4_ALPHA == 1 branch
// (:650-654), the eight luma values arriving from two GatherGreen/GatherAlpha
// quads. Gather is only a fetch shortcut - it returns the same four texels the
// 2x2 block around the sample point holds - and the branch the header pairs it
// with, FXAA_GATHER4_ALPHA == 0 (:672-675 for the first four, :699-702 for the
// diagonals), reads those identical eight values with explicit taps. Those are
// what is transcribed here, with FxaaTexOff keeping the reference's texel-offset
// sampling (SampleLevel with an int2 offset, r3/fxaa.ps:444/451) instead of
// scaling the offset by rcpFrame. Every arithmetic statement below is a line of
// r3/fxaa.ps:666-993, in order.
//
// Uniform contract:
//   s_fxaaImage   s_base0, the combine LDR output rt_Generic, smp_rtlinear
//                 (blender_fxaa.cpp:17-18)
//   u_fxaaMetrics .xy = fxaaQualityRcpFrame = 1/screen_res.xy (:14),
//                 .zw = the framebuffer size in pixels, i.e. ps_r1_pps - the
//                 same layout s_smaaMetrics already uses.
//
// VS is smaa_vs.sc like every other fullscreen pass: r3/fxaa_main.vs:17-24 only
// turns the quad corner into a clip position and forwards Tex0, which is exactly
// what bgfxHDR::SetupSmaaDraw's fullscreen triangle feeds through a_texcoord0.

uniform vec4 u_fxaaMetrics;

SAMPLER2D(s_fxaaImage, 0);

float FxaaLuma(vec4 rgba) { return rgba.y; }

vec4 FxaaTexTop(vec2 p) { return bgfxTexture2DLod(s_fxaaImage, p, 0.0); }
vec4 FxaaTexOff(vec2 p, ivec2 o) { return bgfxTexture2DLodOffset(s_fxaaImage, p, 0.0, o); }

void main()
{
    vec2 posM = v_texcoord0;
    vec2 fxaaQualityRcpFrame = u_fxaaMetrics.xy;

    vec4 rgbyM = FxaaTexTop(posM);
    float lumaM = FxaaLuma(rgbyM);
    float lumaS = FxaaLuma(FxaaTexOff(posM, ivec2( 0, 1)));
    float lumaE = FxaaLuma(FxaaTexOff(posM, ivec2( 1, 0)));
    float lumaN = FxaaLuma(FxaaTexOff(posM, ivec2( 0,-1)));
    float lumaW = FxaaLuma(FxaaTexOff(posM, ivec2(-1, 0)));

    float maxSM = max(lumaS, lumaM);
    float minSM = min(lumaS, lumaM);
    float maxESM = max(lumaE, maxSM);
    float minESM = min(lumaE, minSM);
    float maxWN = max(lumaN, lumaW);
    float minWN = min(lumaN, lumaW);
    float rangeMax = max(maxWN, maxESM);
    float rangeMin = min(minWN, minESM);
    float rangeMaxScaled = rangeMax * 0.166;
    float range = rangeMax - rangeMin;
    float rangeMaxClamped = max(0.0, rangeMaxScaled);
    bool earlyExit = range < rangeMaxClamped;
    if (earlyExit)
    {
        gl_FragColor = rgbyM;
        return;
    }

    float lumaNW = FxaaLuma(FxaaTexOff(posM, ivec2(-1,-1)));
    float lumaSE = FxaaLuma(FxaaTexOff(posM, ivec2( 1, 1)));
    float lumaNE = FxaaLuma(FxaaTexOff(posM, ivec2( 1,-1)));
    float lumaSW = FxaaLuma(FxaaTexOff(posM, ivec2(-1, 1)));

    float lumaNS = lumaN + lumaS;
    float lumaWE = lumaW + lumaE;
    float subpixRcpRange = 1.0 / range;
    float subpixNSWE = lumaNS + lumaWE;
    float edgeHorz1 = (-2.0 * lumaM) + lumaNS;
    float edgeVert1 = (-2.0 * lumaM) + lumaWE;

    float lumaNESE = lumaNE + lumaSE;
    float lumaNWNE = lumaNW + lumaNE;
    float edgeHorz2 = (-2.0 * lumaE) + lumaNESE;
    float edgeVert2 = (-2.0 * lumaN) + lumaNWNE;

    float lumaNWSW = lumaNW + lumaSW;
    float lumaSWSE = lumaSW + lumaSE;
    float edgeHorz4 = (abs(edgeHorz1) * 2.0) + abs(edgeHorz2);
    float edgeVert4 = (abs(edgeVert1) * 2.0) + abs(edgeVert2);
    float edgeHorz3 = (-2.0 * lumaW) + lumaNWSW;
    float edgeVert3 = (-2.0 * lumaS) + lumaSWSE;
    float edgeHorz = abs(edgeHorz3) + edgeHorz4;
    float edgeVert = abs(edgeVert3) + edgeVert4;

    float subpixNWSWNESE = lumaNWSW + lumaNESE;
    float lengthSign = fxaaQualityRcpFrame.x;
    bool horzSpan = edgeHorz >= edgeVert;
    float subpixA = subpixNSWE * 2.0 + subpixNWSWNESE;

    if (!horzSpan) lumaN = lumaW;
    if (!horzSpan) lumaS = lumaE;
    if ( horzSpan) lengthSign = fxaaQualityRcpFrame.y;
    float subpixB = (subpixA * (1.0 / 12.0)) - lumaM;

    float gradientN = lumaN - lumaM;
    float gradientS = lumaS - lumaM;
    float lumaNN = lumaN + lumaM;
    float lumaSS = lumaS + lumaM;
    bool pairN = abs(gradientN) >= abs(gradientS);
    float gradient = max(abs(gradientN), abs(gradientS));
    if (pairN) lengthSign = -lengthSign;
    float subpixC = clamp(abs(subpixB) * subpixRcpRange, 0.0, 1.0);

    vec2 posB = posM;
    vec2 offNP;
    offNP.x = (!horzSpan) ? 0.0 : fxaaQualityRcpFrame.x;
    offNP.y = ( horzSpan) ? 0.0 : fxaaQualityRcpFrame.y;
    if (!horzSpan) posB.x += lengthSign * 0.5;
    if ( horzSpan) posB.y += lengthSign * 0.5;

    vec2 posN = posB - offNP * 1.0;
    vec2 posP = posB + offNP * 1.0;
    float subpixD = ((-2.0) * subpixC) + 3.0;
    float lumaEndN = FxaaLuma(FxaaTexTop(posN));
    float subpixE = subpixC * subpixC;
    float lumaEndP = FxaaLuma(FxaaTexTop(posP));

    if (!pairN) lumaNN = lumaSS;
    float gradientScaled = gradient * 1.0 / 4.0;
    float lumaMM = lumaM - lumaNN * 0.5;
    float subpixF = subpixD * subpixE;
    bool lumaMLTZero = lumaMM < 0.0;

    lumaEndN -= lumaNN * 0.5;
    lumaEndP -= lumaNN * 0.5;
    bool doneN = abs(lumaEndN) >= gradientScaled;
    bool doneP = abs(lumaEndP) >= gradientScaled;
    if (!doneN) posN -= offNP * 1.0;
    if (!doneP) posP += offNP * 1.0;
    bool doneNP = (!doneN) || (!doneP);

    if (doneNP)
    {
        if (!doneN) lumaEndN = FxaaLuma(FxaaTexTop(posN));
        if (!doneP) lumaEndP = FxaaLuma(FxaaTexTop(posP));
        if (!doneN) lumaEndN = lumaEndN - lumaNN * 0.5;
        if (!doneP) lumaEndP = lumaEndP - lumaNN * 0.5;
        doneN = abs(lumaEndN) >= gradientScaled;
        doneP = abs(lumaEndP) >= gradientScaled;
        if (!doneN) posN -= offNP * 1.0;
        if (!doneP) posP += offNP * 1.0;
        doneNP = (!doneN) || (!doneP);

        if (doneNP)
        {
            if (!doneN) lumaEndN = FxaaLuma(FxaaTexTop(posN));
            if (!doneP) lumaEndP = FxaaLuma(FxaaTexTop(posP));
            if (!doneN) lumaEndN = lumaEndN - lumaNN * 0.5;
            if (!doneP) lumaEndP = lumaEndP - lumaNN * 0.5;
            doneN = abs(lumaEndN) >= gradientScaled;
            doneP = abs(lumaEndP) >= gradientScaled;
            if (!doneN) posN -= offNP * 1.0;
            if (!doneP) posP += offNP * 1.0;
            doneNP = (!doneN) || (!doneP);

            if (doneNP)
            {
                if (!doneN) lumaEndN = FxaaLuma(FxaaTexTop(posN));
                if (!doneP) lumaEndP = FxaaLuma(FxaaTexTop(posP));
                if (!doneN) lumaEndN = lumaEndN - lumaNN * 0.5;
                if (!doneP) lumaEndP = lumaEndP - lumaNN * 0.5;
                doneN = abs(lumaEndN) >= gradientScaled;
                doneP = abs(lumaEndP) >= gradientScaled;
                if (!doneN) posN -= offNP * 1.0;
                if (!doneP) posP += offNP * 1.0;
                doneNP = (!doneN) || (!doneP);

                if (doneNP)
                {
                    if (!doneN) lumaEndN = FxaaLuma(FxaaTexTop(posN));
                    if (!doneP) lumaEndP = FxaaLuma(FxaaTexTop(posP));
                    if (!doneN) lumaEndN = lumaEndN - lumaNN * 0.5;
                    if (!doneP) lumaEndP = lumaEndP - lumaNN * 0.5;
                    doneN = abs(lumaEndN) >= gradientScaled;
                    doneP = abs(lumaEndP) >= gradientScaled;
                    if (!doneN) posN -= offNP * 1.5;
                    if (!doneP) posP += offNP * 1.5;
                    doneNP = (!doneN) || (!doneP);

                    if (doneNP)
                    {
                        if (!doneN) lumaEndN = FxaaLuma(FxaaTexTop(posN));
                        if (!doneP) lumaEndP = FxaaLuma(FxaaTexTop(posP));
                        if (!doneN) lumaEndN = lumaEndN - lumaNN * 0.5;
                        if (!doneP) lumaEndP = lumaEndP - lumaNN * 0.5;
                        doneN = abs(lumaEndN) >= gradientScaled;
                        doneP = abs(lumaEndP) >= gradientScaled;
                        if (!doneN) posN -= offNP * 2.0;
                        if (!doneP) posP += offNP * 2.0;
                        doneNP = (!doneN) || (!doneP);

                        if (doneNP)
                        {
                            if (!doneN) lumaEndN = FxaaLuma(FxaaTexTop(posN));
                            if (!doneP) lumaEndP = FxaaLuma(FxaaTexTop(posP));
                            if (!doneN) lumaEndN = lumaEndN - lumaNN * 0.5;
                            if (!doneP) lumaEndP = lumaEndP - lumaNN * 0.5;
                            doneN = abs(lumaEndN) >= gradientScaled;
                            doneP = abs(lumaEndP) >= gradientScaled;
                            if (!doneN) posN -= offNP * 2.0;
                            if (!doneP) posP += offNP * 2.0;
                            doneNP = (!doneN) || (!doneP);

                            if (doneNP)
                            {
                                if (!doneN) lumaEndN = FxaaLuma(FxaaTexTop(posN));
                                if (!doneP) lumaEndP = FxaaLuma(FxaaTexTop(posP));
                                if (!doneN) lumaEndN = lumaEndN - lumaNN * 0.5;
                                if (!doneP) lumaEndP = lumaEndP - lumaNN * 0.5;
                                doneN = abs(lumaEndN) >= gradientScaled;
                                doneP = abs(lumaEndP) >= gradientScaled;
                                if (!doneN) posN -= offNP * 2.0;
                                if (!doneP) posP += offNP * 2.0;
                                doneNP = (!doneN) || (!doneP);

                                if (doneNP)
                                {
                                    if (!doneN) lumaEndN = FxaaLuma(FxaaTexTop(posN));
                                    if (!doneP) lumaEndP = FxaaLuma(FxaaTexTop(posP));
                                    if (!doneN) lumaEndN = lumaEndN - lumaNN * 0.5;
                                    if (!doneP) lumaEndP = lumaEndP - lumaNN * 0.5;
                                    doneN = abs(lumaEndN) >= gradientScaled;
                                    doneP = abs(lumaEndP) >= gradientScaled;
                                    if (!doneN) posN -= offNP * 2.0;
                                    if (!doneP) posP += offNP * 2.0;
                                    doneNP = (!doneN) || (!doneP);

                                    if (doneNP)
                                    {
                                        if (!doneN) lumaEndN = FxaaLuma(FxaaTexTop(posN));
                                        if (!doneP) lumaEndP = FxaaLuma(FxaaTexTop(posP));
                                        if (!doneN) lumaEndN = lumaEndN - lumaNN * 0.5;
                                        if (!doneP) lumaEndP = lumaEndP - lumaNN * 0.5;
                                        doneN = abs(lumaEndN) >= gradientScaled;
                                        doneP = abs(lumaEndP) >= gradientScaled;
                                        if (!doneN) posN -= offNP * 4.0;
                                        if (!doneP) posP += offNP * 4.0;
                                        doneNP = (!doneN) || (!doneP);

                                        if (doneNP)
                                        {
                                            if (!doneN) lumaEndN = FxaaLuma(FxaaTexTop(posN));
                                            if (!doneP) lumaEndP = FxaaLuma(FxaaTexTop(posP));
                                            if (!doneN) lumaEndN = lumaEndN - lumaNN * 0.5;
                                            if (!doneP) lumaEndP = lumaEndP - lumaNN * 0.5;
                                            doneN = abs(lumaEndN) >= gradientScaled;
                                            doneP = abs(lumaEndP) >= gradientScaled;
                                            if (!doneN) posN -= offNP * 8.0;
                                            if (!doneP) posP += offNP * 8.0;
                                            doneNP = (!doneN) || (!doneP);
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    float dstN = posM.x - posN.x;
    float dstP = posP.x - posM.x;
    if (!horzSpan) dstN = posM.y - posN.y;
    if (!horzSpan) dstP = posP.y - posM.y;

    bool goodSpanN = (lumaEndN < 0.0) != lumaMLTZero;
    float spanLength = (dstP + dstN);
    bool goodSpanP = (lumaEndP < 0.0) != lumaMLTZero;
    float spanLengthRcp = 1.0 / spanLength;

    bool directionN = dstN < dstP;
    float dst = min(dstN, dstP);
    bool goodSpan = directionN ? goodSpanN : goodSpanP;
    float subpixG = subpixF * subpixF;
    float pixelOffset = (dst * (-spanLengthRcp)) + 0.5;
    float subpixH = subpixG * 0.35;

    float pixelOffsetGood = goodSpan ? pixelOffset : 0.0;
    float pixelOffsetSubpix = max(pixelOffsetGood, subpixH);
    if (!horzSpan) posM.x += pixelOffsetSubpix * lengthSign;
    if ( horzSpan) posM.y += pixelOffsetSubpix * lengthSign;

    gl_FragColor = vec4(FxaaTexTop(posM).xyz, lumaM);
}
