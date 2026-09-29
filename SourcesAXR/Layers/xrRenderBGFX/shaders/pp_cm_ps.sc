$input v_texcoord0, v_texcoord1, v_texcoord2, v_color0, v_color1

#include <bgfx_shader.sh>

// 1:1 with game_unpacked/shaders/r3/postprocess_cm.ps (s_postprocess E[4],
// the l_special color-map path of postprocess.s, picked when u_need_CM()).
// s_grad0/1 are $user$cmap0/1 (postprocess.s:38-39), c_colormap is
// (influence, interpolate) (phase_PP.cpp:157).
SAMPLER2D(s_base0, 0);
SAMPLER2D(s_base1, 1);
SAMPLER2D(s_noise, 2);
uniform vec4 c_brightness;
SAMPLER2D(s_grad0, 3);
SAMPLER2D(s_grad1, 4);
uniform vec4 c_colormap;

void main()
{
    vec3 t_0 = texture2D(s_base0, v_texcoord0).rgb;
    vec3 t_1 = texture2D(s_base1, v_texcoord1).rgb;
    vec3 image_o = (t_0 + t_1) * 0.5; // add_d2
    float grad_i = dot(image_o, vec3(0.3333, 0.3333, 0.3333));
    vec3 image0 = texture2D(s_grad0, vec2(grad_i, 0.5)).rgb;
    vec3 image1 = texture2D(s_grad1, vec2(grad_i, 0.5)).rgb;
    vec3 image = lerp(image0, image1, c_colormap.y);
    image = lerp(image_o, image, c_colormap.x);
    float gray = dot(image, v_color1.rgb); // dp3
    image = lerp(vec3(gray, gray, gray), image, v_color1.w); // mul/mad
    vec4 t_noise = texture2D(s_noise, v_texcoord2);
    vec3 noised = image * t_noise.rgb * 2.0; // mul_2x
    image = lerp(noised, image, v_color0.w); // lrp ?
    image = (image * v_color0.rgb + c_brightness.rgb) * 2.0; // mad
    gl_FragColor = vec4(image, 1.0); // +mov
}
