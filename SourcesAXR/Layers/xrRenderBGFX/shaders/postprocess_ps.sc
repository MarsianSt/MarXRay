$input v_texcoord0, v_texcoord1, v_texcoord2, v_color0, v_color1

#include <bgfx_shader.sh>

// 1:1 with game_unpacked/shaders/r3/postprocess.ps (s_postprocess E[0],
// r4_rendertarget_phase_PP.cpp:106-160). s_base0/s_base1 are both rt_Color
// ($user$albedo, postprocess.s:14-15); s_noise is fx\fx_noise2. I.Tex0/1/2,
// I.Color and I.Gray arrive interpolated from the TL_2c3uv vertices (see
// postprocess_vs.sc, the port of the r3 stub_notransform_postpr pass).
SAMPLER2D(s_base0, 0);
SAMPLER2D(s_base1, 1);
SAMPLER2D(s_noise, 2);
uniform vec4 c_brightness;

void main()
{
    vec3 t_0 = texture2D(s_base0, v_texcoord0).rgb;
    vec3 t_1 = texture2D(s_base1, v_texcoord1).rgb;
    vec3 image = (t_0 + t_1) * 0.5; // add_d2
    float gray = dot(image, v_color1.rgb); // dp3
    image = lerp(vec3(gray, gray, gray), image, v_color1.w); // mul/mad
    vec4 t_noise = texture2D(s_noise, v_texcoord2);
    vec3 noised = image * t_noise.rgb * 2.0; // mul_2x
    image = lerp(noised, image, v_color0.w); // lrp ?
    image = (image * v_color0.rgb + c_brightness.rgb) * 2.0; // mad
    gl_FragColor = vec4(image, 1.0); // +mov
}
