#version 300 es
// JXP-Renderer — experimental upscale pass (used when the app renders into a
// downscaled buffer and JXP restores it to panel resolution with a light
// edge-adaptive filter instead of a plain bilinear compositor stretch).
//
// u_tex  : downscaled scene
// u_scale: render scale factor (0.25..1.0), used to size the tap offsets
precision highp float;

uniform sampler2D u_tex;
uniform float u_scale;
out vec4 o;

float luma(vec3 c) { return dot(c, vec3(0.2126, 0.7152, 0.0722)); }

void main() {
    vec2 sz = vec2(textureSize(u_tex, 0));
    vec2 uv = gl_FragCoord.xy / sz;
    vec2 t  = (1.0 / sz) * max(u_scale, 0.25);

    vec3 c  = texture(u_tex, uv).rgb;
    vec3 n  = texture(u_tex, uv + vec2(0.0, -t.y)).rgb;
    vec3 s  = texture(u_tex, uv + vec2(0.0,  t.y)).rgb;
    vec3 e  = texture(u_tex, uv + vec2( t.x, 0.0)).rgb;
    vec3 w  = texture(u_tex, uv + vec2(-t.x, 0.0)).rgb;

    float lc = luma(c);
    float ln = abs(luma(n) - lc);
    float ls = abs(luma(s) - lc);
    float le = abs(luma(e) - lc);
    float lw = abs(luma(w) - lc);

    // weight neighbours: closer luma -> more influence (edge preserving)
    float wn = 1.0 - clamp(ln * 3.0, 0.0, 1.0);
    float ws = 1.0 - clamp(ls * 3.0, 0.0, 1.0);
    float we = 1.0 - clamp(le * 3.0, 0.0, 1.0);
    float ww = 1.0 - clamp(lw * 3.0, 0.0, 1.0);
    float sum = wn + ws + we + ww + 1.0;

    vec3 acc = c + n * wn + s * ws + e * we + w * ww;
    o = vec4(clamp(acc / sum, 0.0, 1.0), 1.0);
}
