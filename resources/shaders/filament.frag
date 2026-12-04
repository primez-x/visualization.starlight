#version 100
precision mediump float;
uniform vec4 u_palette[4];
uniform sampler2D u_noise;
varying vec2 v_pos;
varying vec4 v_local;
varying vec4 v_flow;
// STARLIGHT_HEAT_RAMP
void main() {
  float radius = length(v_pos) * 360.0;
  // Alpha is zero inside the cover and from radius 340.
  if (radius < 180.0 || radius >= 340.0) discard;
  float s = v_local.x;
  float cross = v_local.y;
  float seed = v_flow.z;
  vec2 field = texture2D(u_noise, vec2(s * 1.6 + v_flow.x, cross * 0.16 + seed)).rg;
  float warp = (field.r - 0.5) * 0.70;
  float width = (cross + warp) / (0.75 + field.g * 0.65);
  float body = exp2(-width * width * 2.7);
  float glow = exp2(-width * width * 0.65) * 0.20;
  vec2 streak = texture2D(u_noise, vec2(s * 0.75 + v_flow.y, cross * 0.46 + field.r * 0.12 + seed)).rg;
  float threads = smoothstep(0.28, 0.73, streak.r);
  float texture = 0.20 + 0.55 * threads + 0.28 * field.g;
  float flicker = 0.90 + 0.10 * sin(v_flow.w + s * 14.0);
  float temperature = v_local.w + 0.11 * threads * body;
  vec3 color = heat(clamp(temperature, 0.0, 1.0));
  float alpha = (body * texture * 0.95 + glow) * v_local.z * flicker;
  // Compact support reaches zero before each strip edge and end cap.
  float gap = (1.0 - smoothstep(0.58, 0.90, abs(cross))) * smoothstep(0.0, 0.04, s) * (1.0 - smoothstep(0.96, 1.0, s));
  alpha *= gap * smoothstep(180.0, 184.0, radius);
  alpha *= 1.0 - smoothstep(309.0, 340.0, radius);
  alpha = min(alpha, 0.90);
  gl_FragColor = vec4(color * alpha, alpha);
}
