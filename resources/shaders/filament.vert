#version 100
attribute vec2 a_position;
// Normalised: s along the strip, side (0 or 1), alpha, heat.
attribute vec4 a_local;
// Normalised: two wrapped noise flows, the wrapped seed, the flicker phase in turns.
attribute vec4 a_flow;
uniform vec2 u_scale;
varying vec2 v_pos;
varying vec4 v_local;
varying vec4 v_flow;
void main() {
  v_pos = a_position * (1.0 / 360.0);
  // The quad edge sits at cross = 0.90, where the strip alpha reaches zero.
  v_local = vec4(a_local.x, a_local.y * 1.8 - 0.9, a_local.zw);
  v_flow = vec4(a_flow.xyz, a_flow.w * 6.2831853);
  gl_Position = vec4(v_pos * u_scale, 0.0, 1.0);
}
