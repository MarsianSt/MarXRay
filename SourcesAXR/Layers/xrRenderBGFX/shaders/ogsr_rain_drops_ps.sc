$input v_texcoord0

#include <bgfx_shader.sh>

SAMPLER2D(s_image, 0);
// x - rain_drops_factor from the engine (0..1, eased over ~20 s in
// PhaseRainDrops), y - r2_rain_drops_intensity, z - r2_rain_drops_speed
// (rendertarget_raindrops.cpp:134). timers.x rides in u_time.
uniform vec4 u_rainParams;
uniform vec4 u_time;

// 1:1 with game_unpacked/shaders/r3/ogsr_rain_drops.ps (KRodin 2019 port of the
// Unity-Raindrops shader, cleaned up by LVutner). HLSL floatN -> vecN, .Sample
// -> texture2D; every executed line below matches, including the uv.y flip in
// DropLayer2 (ogsr_rain_drops.ps:96) and the turbulence defines (:19-22).
vec2 mod289v2(vec2 x) { return x - floor(x * (1.0 / 289.0)) * 289.0; }
vec3 mod289v3(vec3 x) { return x - floor(x * (1.0 / 289.0)) * 289.0; }
vec3 permutev3(vec3 x) { return mod289v3(((x * 34.0) + 1.0) * x); }

float snoise_2D(vec2 v)
{
    vec4 C = vec4(0.211324865405187,
                  0.366025403784439,
                  -0.577350269189626,
                  0.024390243902439);
    vec2 i = floor(v + dot(v, C.yy));
    vec2 x0 = v - i + dot(i, C.xx);
    vec2 i1;
    i1 = (x0.x > x0.y) ? vec2(1.0, 0.0) : vec2(0.0, 1.0);
    vec4 x12 = x0.xyxy + C.xxzz;
    x12.xy -= i1;
    i = mod289v2(i);
    vec3 p = permutev3(permutev3(i.y + vec3(0.0, i1.y, 1.0)) + i.x + vec3(0.0, i1.x, 1.0));
    vec3 m = max(0.5 - vec3(dot(x0, x0), dot(x12.xy, x12.xy), dot(x12.zw, x12.zw)), vec3(0.0, 0.0, 0.0));
    m = m * m;
    m = m * m;
    vec3 x = 2.0 * fract(p * C.www) - 1.0;
    vec3 h = abs(x) - 0.5;
    vec3 ox = floor(x + 0.5);
    vec3 a0 = x - ox;
    m *= 1.79284291400159 - 0.85373472095314 * (a0 * a0 + h * h);
    vec3 g;
    g.x = a0.x * x0.x + h.x * x0.y;
    g.yz = a0.yz * x12.xz + h.yz * x12.yw;
    return 130.0 * dot(m, g);
}

vec2 l_jh2(vec2 f, vec4 s, float l)
{
    vec2 x = s.xy;
    vec2 V = s.zw;
    float y = snoise_2D(f * vec2(15.0, 15.0)) * 0.5; // GM_DROPS_TURBSIZE
    vec4 r = vec4(y, y, y, 1.0);
    r.xy = vec2(r.x + r.z / 4.0, r.y + r.x / 2.0);
    r -= 1.5;
    r *= l;
    return saturate(f + (x + V) * r.xy);
}

vec3 N13(float p)
{
    vec3 p3 = fract(vec3(p, p, p) * vec3(0.1031, 0.11369, 0.13787));
    p3 += dot(p3, p3.yzx + 19.19);
    return fract(vec3((p3.x + p3.y) * p3.z, (p3.x + p3.z) * p3.y, (p3.y + p3.z) * p3.x));
}

float Nf(float t) { return fract(sin(t * 12345.564) * 7658.76); }
float Saw(float b, float t) { return smoothstep(0.0, b, t) * smoothstep(1.0, b, t); }

vec2 DropLayer2(vec2 uv, float t)
{
    uv.y = 1.0 - uv.y;
    vec2 UV = uv;
    uv.y += t * 0.75;
    vec2 a = vec2(9.0, 2.0);
    vec2 grid = a * 2.0;
    vec2 id = floor(uv * grid);
    float colShift = Nf(id.x);
    uv.y += colShift;
    id = floor(uv * grid);
    vec3 n = N13(id.x * 35.2 + id.y * 2376.1);
    vec2 st = fract(uv * grid) - vec2(0.5, 0.0);
    float x = n.x - 0.5;
    float y = UV.y;
    float wiggle = sin(y + sin(y));
    x += wiggle * (0.5 - abs(x)) * (n.z - 0.5);
    x *= 0.7;
    float ti = fract(t + n.z);
    y = (Saw(0.85, ti) - 0.5) * 0.9 + 0.5;
    vec2 p = vec2(x, y);
    float d = length((st - p) * a.yx);
    float mainDrop = smoothstep(0.5, 0.0, d);
    float r = sqrt(smoothstep(1.0, y, st.y));
    float cd = abs(st.x - x);
    float trail = smoothstep(0.23 * r, 0.15 * r * r, cd);
    float trailFront = smoothstep(-0.02, 0.02, st.y - y);
    trail *= trailFront * r * r;
    y = UV.y;
    float trail2 = smoothstep(0.2 * r, 0.0, cd);
    float droplets = max(0.0, (sin(y * (1.0 - y) * 120.0) - st.y)) * trail2 * trailFront * n.z;
    y = fract(y * 1.0) + (st.y - 0.5);
    float dd = length(st - vec2(x, y));
    droplets = smoothstep(0.3, 0.0, dd);
    float m = mainDrop + droplets * r * trailFront;
    return vec2(m, trail);
}

float StaticDrops(vec2 uv, float t)
{
    uv *= 40.0;
    vec2 id = floor(uv);
    uv = fract(uv) - 0.5;
    vec3 n = N13(id.x * 107.45 + id.y * 3543.654);
    vec2 p = (n.xy - 0.5) * 0.7;
    float d = length(uv - p);
    float fade = Saw(0.025, fract(t + n.z));
    float c = smoothstep(0.5, 0.0, d) * fract(n.z * 10.0) * fade;
    return c;
}

vec2 Drops(vec2 uv, float t, float l0, float l1, float l2)
{
    // GM_DROPS_TURBSHIFT = (0.35, 1, 0, 1), TURBTIME = sin(0.1/3), TURBCOF = 0.33.
    vec4 shift = vec4(0.35, 1.0, 0.0, 1.0);
    float c = StaticDrops(lerp(uv, l_jh2(uv, shift, sin(0.1 / 3.0)), 0.33), t) * l0;
    vec2 m1 = DropLayer2(lerp(uv, l_jh2(uv, shift, sin(0.1 / 3.0)), 0.33), t) * l1;
    vec2 m2 = DropLayer2(lerp(uv, l_jh2(uv, shift, sin(0.1 / 3.0)), 0.33) * 1.75, t) * l2;
    c = c + m1.x + m2.x;
    c = smoothstep(0.3, 1.0, c);
    return vec2(c, max(m1.y * l0, m2.y * l1));
}

void main()
{
    float rainAmount = u_rainParams.x;
    vec2 uv = v_texcoord0;
    float T = u_rainParams.z * (u_time.x + rainAmount * 2.0);
    float t = T * 0.2;
    float staticDrops = smoothstep(-0.5, 4.0, rainAmount) * 8.0;
    float layer1 = smoothstep(0.25, 0.75, rainAmount);
    float layer2 = smoothstep(0.0, 0.5, rainAmount);
    vec2 c = Drops(uv, t, staticDrops, layer1, layer2);
    vec2 e = vec2(u_rainParams.y, 0.0);
    float cx = Drops(uv + e, t, staticDrops, layer1, layer2).x;
    float cy = Drops(uv + e.yx, t, staticDrops, layer1, layer2).x;
    vec2 n = vec2(cx - c.x, cy - c.x);
    // s_image@smp_nofilter in the reference: the caller binds the point sampler.
    vec3 col = texture2D(s_image, uv + n).rgb;
    gl_FragColor = vec4(col, 1.0);
}
