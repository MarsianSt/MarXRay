// AXR r3/dlaa.h - GLSL transcription for the port's dlaa_main_ps.sc.
//
// The reference is HLSL: s_image.Sample(smp_rtlinear, ...) becomes texture2D(s_image,
// ...), float3x3 indexing becomes explicit dot products, `if (x == 0) x = 1;` becomes
// branchless selection (the same values, no control flow), and TFU2_HIGH_PASS /
// VECTORIZED_SEARCH are resolved the way the reference build resolves them - neither
// is defined for r3/dlaa_main.ps, so the #else and #else arms are the ones taken.
// `final` is a reserved word in GLSL, so the reference's `float4 final` is named
// `final4` here (see dlaa_main_ps.sc).
//
// The macro the reference predefines, dlaa.h:1
//   #define LD(o, dx, dy) o = s_image.Sample(smp_rtlinear, tc + float2(dx,dy)*PIXEL_SIZE.xy);
// becomes a function taking the tap offset, because the port's PIXEL_SIZE is a uniform
// expression rather than the reference's compile-time `screen_res.zw` macro; every
// offset in DLAAPixelShader is a literal half-texel step, so nothing is lost.

#ifndef AXR_DLAA_H
#define AXR_DLAA_H

// dlaa.h:2 - static const bool bPreserveHf = 0;
#define bPreserveHf false

// dlaa.h:4-6 - YUVs_RGB[0] is the only row the reference ever indexes
// (GetIntensity, :10), and it is exactly luma.
#define DLAA_LUMA float3(0.29900, 0.58700, 0.11400)

// dlaa.h:1 - LD(o, dx, dy)
vec4 dlaaLD(sampler2D s_image, vec2 tc, vec2 pixelSize, vec2 dxdy)
{
    return texture2D(s_image, tc + dxdy * pixelSize);
}

// dlaa.h:8-11
float DLAAGetIntensity(vec3 rgb)
{
    return dot(DLAA_LUMA, rgb);
}

// dlaa.h:13-27 - not called by DLAAPixelShader; kept so the header stays 1:1.
vec4 DLAAPreProcessPS(sampler2D s_image, vec2 tc, vec2 pixelSize)
{
    vec4 center, left, right, top, bottom;

    center = dlaaLD(s_image, tc, pixelSize, vec2( 0.0,  0.0));
    left   = dlaaLD(s_image, tc, pixelSize, vec2(-1.0,  0.0));
    right  = dlaaLD(s_image, tc, pixelSize, vec2( 1.0,  0.0));
    top    = dlaaLD(s_image, tc, pixelSize, vec2( 0.0, -1.0));
    bottom = dlaaLD(s_image, tc, pixelSize, vec2( 0.0,  1.0));

    vec4 edges = 4.0 * abs((left + right + top + bottom) - 4.0 * center);
    float edges_lum = DLAAGetIntensity(edges.xyz);

    return vec4(center.xyz, edges_lum);
}

// dlaa.h:29-157
vec4 DLAAPixelShader(sampler2D s_image, vec2 tc, vec2 pixelSize)
{
    const float lambda = 3.0;
    const float epsilon = 0.1;

    vec4 center, left01, right01, top01, bottom01;

    center    = dlaaLD(s_image, tc, pixelSize, vec2( 0.0,  0.0));  // :36
    left01    = dlaaLD(s_image, tc, pixelSize, vec2(-1.5,  0.0));  // :37
    right01   = dlaaLD(s_image, tc, pixelSize, vec2( 1.5,  0.0));  // :38
    top01     = dlaaLD(s_image, tc, pixelSize, vec2( 0.0, -1.5));  // :39
    bottom01  = dlaaLD(s_image, tc, pixelSize, vec2( 0.0,  1.5));  // :40

    vec4 w_h = 2.0 * (left01 + right01);  // :42
    vec4 w_v = 2.0 * (top01 + bottom01);  // :43

    // dlaa.h:48-57 - the #else arm, TFU2_HIGH_PASS is not defined for r3/dlaa_main.ps
    vec4 left, right, top, bottom;

    left   = dlaaLD(s_image, tc, pixelSize, vec2(-1.0,  0.0)); // :51
    right  = dlaaLD(s_image, tc, pixelSize, vec2( 1.0,  0.0)); // :52
    top    = dlaaLD(s_image, tc, pixelSize, vec2( 0.0, -1.0)); // :53
    bottom = dlaaLD(s_image, tc, pixelSize, vec2( 0.0,  1.0)); // :54

    vec4 edge_h = abs(left + right - 2.0 * center) / 2.0;        // :56
    vec4 edge_v = abs(top + bottom - 2.0 * center) / 2.0;        // :57

    vec4 blurred_h = (w_h + 2.0 * center) / 6.0;  // :60
    vec4 blurred_v = (w_v + 2.0 * center) / 6.0;  // :61

    float edge_h_lum = DLAAGetIntensity(edge_h.xyz);    // :63
    float edge_v_lum = DLAAGetIntensity(edge_v.xyz);    // :64
    float blurred_h_lum = DLAAGetIntensity(blurred_h.xyz); // :65
    float blurred_v_lum = DLAAGetIntensity(blurred_v.xyz); // :66

    float edge_mask_h = saturate((lambda * edge_h_lum - epsilon) / blurred_v_lum); // :68
    float edge_mask_v = saturate((lambda * edge_v_lum - epsilon) / blurred_h_lum); // :69

    vec4 clr = center;                                 // :71
    clr = mix(clr, blurred_h, edge_mask_v);            // :72
    clr = mix(clr, blurred_v, edge_mask_h * 0.5);      // :73 - TFU2 uses 1.0 here

    vec4 h0, h1, h2, h3, h4, h5, h6, h7;  // :75
    vec4 v0, v1, v2, v3, v4, v5, v6, v7;  // :76

    // :78
    h0 = dlaaLD(s_image, tc, pixelSize, vec2( 1.5,  0.0));
    h1 = dlaaLD(s_image, tc, pixelSize, vec2( 3.5,  0.0));
    h2 = dlaaLD(s_image, tc, pixelSize, vec2( 5.5,  0.0));
    h3 = dlaaLD(s_image, tc, pixelSize, vec2( 7.5,  0.0));
    h4 = dlaaLD(s_image, tc, pixelSize, vec2(-1.5,  0.0));
    h5 = dlaaLD(s_image, tc, pixelSize, vec2(-3.5,  0.0));
    h6 = dlaaLD(s_image, tc, pixelSize, vec2(-5.5,  0.0));
    h7 = dlaaLD(s_image, tc, pixelSize, vec2(-7.5,  0.0));
    // :79
    v0 = dlaaLD(s_image, tc, pixelSize, vec2(0.0,  1.5));
    v1 = dlaaLD(s_image, tc, pixelSize, vec2(0.0,  3.5));
    v2 = dlaaLD(s_image, tc, pixelSize, vec2(0.0,  5.5));
    v3 = dlaaLD(s_image, tc, pixelSize, vec2(0.0,  7.5));
    v4 = dlaaLD(s_image, tc, pixelSize, vec2(0.0, -1.5));
    v5 = dlaaLD(s_image, tc, pixelSize, vec2(0.0, -3.5));
    v6 = dlaaLD(s_image, tc, pixelSize, vec2(0.0, -5.5));
    v7 = dlaaLD(s_image, tc, pixelSize, vec2(0.0, -7.5));

    float long_edge_mask_h = (h0.a + h1.a + h2.a + h3.a + h4.a + h5.a + h6.a + h7.a) / 8.0; // :81
    float long_edge_mask_v = (v0.a + v1.a + v2.a + v3.a + v4.a + v5.a + v6.a + v7.a) / 8.0; // :82

    long_edge_mask_h = saturate(long_edge_mask_h * 2.0 - 1.0); // :84
    long_edge_mask_v = saturate(long_edge_mask_v * 2.0 - 1.0); // :85

    // dlaa.h:87 - uniform control flow in the reference; the body only reads taps
    // already fetched above, so making it unconditional costs four redundant fetches
    // and changes no output.
    {
        vec4 long_blurred_h = (h0 + h1 + h2 + h3 + h4 + h5 + h6 + h7) / 8.0; // :96
        vec4 long_blurred_v = (v0 + v1 + v2 + v3 + v4 + v5 + v6 + v7) / 8.0; // :97

        float lb_h_lum = DLAAGetIntensity(long_blurred_h.xyz); // :99
        float lb_v_lum = DLAAGetIntensity(long_blurred_v.xyz); // :100

        float center_lum = DLAAGetIntensity(center.xyz);      // :102
        float left_lum   = DLAAGetIntensity(left.xyz);        // :103
        float right_lum  = DLAAGetIntensity(right.xyz);       // :104
        float top_lum    = DLAAGetIntensity(top.xyz);         // :105
        float bottom_lum = DLAAGetIntensity(bottom.xyz);      // :106

        vec4 clr_v = center;  // :108
        vec4 clr_h = center;  // :109

        // dlaa.h:124-137 - the #else arm, VECTORIZED_SEARCH is not defined either
        float hx = saturate((lb_h_lum - top_lum) / (center_lum - top_lum));   // :125
        float hy = saturate((lb_h_lum - center_lum) / (bottom_lum - center_lum)); // :126
        float vx = saturate((lb_v_lum - left_lum) / (center_lum - left_lum)); // :127
        float vy = saturate((lb_v_lum - center_lum) / (right_lum - center_lum)); // :128

        // dlaa.h:130-131 - `if (hx == 0) hx = 1; if (vx == 0) vx = 1;`
        hx = (hx == 0.0) ? 1.0 : hx;
        vx = (vx == 0.0) ? 1.0 : vx;

        clr_v = mix(left, clr_v, vx);                 // :133
        if (vy < 1.0) clr_v = mix(clr_v, right, vy); // :134

        clr_h = mix(top, clr_h, hx);                 // :136
        if (hy < 1.0) clr_h = mix(clr_h, bottom, hy);// :137

        // :139-140, gated by the :87 test in the reference
        float gate = step(0.2, abs(long_edge_mask_h - long_edge_mask_v));

        clr = mix(clr, clr_v, long_edge_mask_v * gate);
        clr = mix(clr, clr_h, long_edge_mask_h * gate);
    }

    if (bPreserveHf)  // dlaa.h:143 - false by construction (:2), kept for 1:1
    {
        vec4 r0, r1, r2, r3;

        r0 = dlaaLD(s_image, tc, pixelSize, vec2(-1.5, -1.5));  // :148
        r1 = dlaaLD(s_image, tc, pixelSize, vec2( 1.5, -1.5));  // :149
        r2 = dlaaLD(s_image, tc, pixelSize, vec2(-1.5,  1.5));  // :150
        r3 = dlaaLD(s_image, tc, pixelSize, vec2( 1.5,  1.5));  // :151

        vec4 r = (4.0 * (r0 + r1 + r2 + r3) + center + top01 + bottom01 + left01 + right01) / 25.0; // :153
        clr = mix(clr, center, saturate(r.a * 3.0 - 1.5));  // :154
    }
    return clr;  // :156
}

#endif // AXR_DLAA_H