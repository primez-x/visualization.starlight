vec3 heat(float t) {
  vec3 c = mix(u_palette[3].rgb, u_palette[1].rgb, smoothstep(0.0, 0.25, t));
  c = mix(c, u_palette[0].rgb, smoothstep(0.25, 0.72, t));
  return mix(c, u_palette[2].rgb, smoothstep(0.73, 1.0, t));
}
