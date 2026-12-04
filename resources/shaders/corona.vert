#version 100
attribute vec2 a_position;
attribute float a_band;
uniform vec2 u_scale;
// xy: position in units of 360 px. z / w is the spectrum band: weighting the band by the
// vertex radius makes linear interpolation follow the angle across each annulus triangle.
varying vec4 v_corona;
void main() {
  float radius = length(a_position);
  v_corona = vec4(a_position, a_band * radius, radius);
  gl_Position = vec4(a_position * u_scale, 0.0, 1.0);
}
