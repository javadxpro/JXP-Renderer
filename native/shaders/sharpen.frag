#version 300 es
// JXP-Renderer — experimental unsharp-mask sharpen pass.
//
// Applied at present time when postfx is enabled for a target app.
// u_sharp: 0.0 = passthrough, 1.0 = maximum.
precision highp float;

uniform sampler2D u_tex;
uniform float u_sharp;
out vec4 o;

void main() {
    vec2 sz = vec2(textureSize(u_tex, 0));
    vec2 uv = gl_FragCoord.xy / sz;
    vec2 t  = 1.0 / sz;

    vec3 c = texture(u_tex, uv).rgb;

    // 3x3 cross + diagonal tent blur (cheap, no extra passes)
    vec3 b =
        texture(u_tex, uv + vec2(-t.x, -t.y)).rgb +
        texture(u_tex, uv + vec2( 0.0, -t.y)).rgb +
        texture(u_tex, uv + vec2( t.x, -t.y)).rgb +
        texture(u_tex, uv + vec2(-t.x,  0.0)).rgb +
        texture(u_tex, uv + vec2( t.x,  0.0)).rgb +
        texture(u_tex, uv + vec2(-t.x,  t.y)).rgb +
        texture(u_tex, uv + vec2( 0.0,  t.y)).rgb +
        texture(u_tex, uv + vec2( t.x,  t.y)).rgb;
    b = (b + c) / 9.0;

    vec3 s = c + u_sharp * (c - b);
    o = vec4(clamp(s, 0.0, 1.0), 1.0);
}
