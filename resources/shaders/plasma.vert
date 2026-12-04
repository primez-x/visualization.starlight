#version 100
attribute vec2 a_position;
attribute vec2 a_local;
attribute vec2 a_life;
uniform vec2 u_scale;
varying vec2 v_local;
varying vec2 v_pos;
varying vec2 v_life;
void main() {
  v_pos = a_position * (1.0 / 360.0);
  v_local = a_local;
  v_life = a_life;
  gl_Position = vec4(v_pos * u_scale, 0.0, 1.0);
}
