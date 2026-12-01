#version 100
attribute vec2 a_position;
uniform vec2 u_scale;
attribute vec2 a_local;
attribute vec4 a_state;
attribute vec2 a_flow;
varying vec2 v_position;
varying vec2 v_local;
varying vec4 v_state;
varying vec2 v_flow;
void main() {
  v_position = a_position;
  v_local = a_local;
  v_state = a_state;
  v_flow = a_flow;
  gl_Position = vec4(a_position / 360.0 * u_scale, 0.0, 1.0);
}
