#version 100
precision mediump float;
uniform vec4 u_palette[4];
uniform sampler2D u_noise;
varying vec2 v_local;
varying vec2 v_position;
varying vec2 v_life;
// STARLIGHT_HEAT_RAMP
void main() {
  float radius = length(v_position / 360.0) * 360.0;
  float r2 = dot(v_local, v_local);
  float support = 1.0 - smoothstep(0.43, 0.83, sqrt(r2));
  float core = exp2(-r2 * 22.0);
  float glow = exp2(-r2 * 7.0) * 0.23;
  // Clouds use a cooler, textured translucent envelope; knots keep bright cores.
  float cloud = step(v_life.y, -0.01);
  vec2 field = texture2D(u_noise, v_local * 0.30 + v_position / 690.0).rg;
  float texture = mix(1.0, 0.35 + field.r * field.g * 1.6, cloud);
  float alpha = (core + glow) * v_life.x * support * texture;
  alpha *= smoothstep(180.0, 183.0, radius) * (1.0 - smoothstep(309.0, 340.0, radius));
  vec3 color = heat(clamp(0.20 + core * max(v_life.y, 0.0) * 0.8, 0.0, 1.0));
  color = mix(color, u_palette[1].rgb * 0.45, cloud);
  alpha = min(alpha, 0.92);
  gl_FragColor = vec4(color * alpha, alpha);
}
