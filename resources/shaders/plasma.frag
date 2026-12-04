#version 100
precision mediump float;
uniform vec4 u_palette[4];
uniform sampler2D u_noise;
varying vec2 v_local;
varying vec2 v_pos;
varying vec2 v_life;
// STARLIGHT_HEAT_RAMP
void main() {
  float r2 = dot(v_local, v_local);
  float radius = length(v_pos) * 360.0;
  // Support reaches zero at local radius 0.83; the radius mask is zero inside the cover and from 340.
  if (r2 >= 0.6889 || radius < 180.0 || radius >= 340.0) discard;
  float support = 1.0 - smoothstep(0.43, 0.83, sqrt(r2));
  float core = exp2(-r2 * 22.0);
  float glow = exp2(-r2 * 7.0) * 0.23;
  float alpha = (core + glow) * v_life.x * support;
  vec3 color;
  // Clouds use a cooler, textured translucent envelope; knots keep bright cores.
  if (v_life.y < -0.01) {
    vec2 field = texture2D(u_noise, v_local * 0.30 + v_pos * (360.0 / 690.0)).rg;
    alpha *= 0.35 + field.r * field.g * 1.6;
    color = u_palette[1].rgb * 0.45;
  } else {
    color = heat(clamp(0.20 + core * max(v_life.y, 0.0) * 0.8, 0.0, 1.0));
  }
  alpha *= smoothstep(180.0, 183.0, radius) * (1.0 - smoothstep(309.0, 340.0, radius));
  alpha = min(alpha, 0.92);
  gl_FragColor = vec4(color * alpha, alpha);
}
