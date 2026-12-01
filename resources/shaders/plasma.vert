#version 100
attribute vec2 a_position;
uniform vec2 u_scale;
attribute vec2 a_local;
attribute vec2 a_life;
varying vec2 v_local;
varying vec2 v_position;
varying vec2 v_life;
void main() {
  v_position = a_position;
  v_local = a_local;
  v_life = a_life;
  gl_Position = vec4(a_position / 360.0 * u_scale, 0.0, 1.0);
}
