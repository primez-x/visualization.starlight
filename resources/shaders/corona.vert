#version 100
attribute vec2 a_position;
uniform vec2 u_scale;
varying vec2 v_position;
void main() {
  v_position = a_position;
  gl_Position = vec4(a_position * u_scale, 0.0, 1.0);
}
