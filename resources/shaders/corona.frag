#version 100
precision mediump float;
uniform vec4 u_palette[4];
varying vec2 v_position;
uniform sampler2D u_spectrum;
uniform sampler2D u_noise;
uniform vec2 u_flow;
uniform float u_bass;
uniform vec2 u_weather;
uniform vec4 u_hotspots[4];
const float TAU = 6.2831853;

// Three filtered, seamless noise octaves. Coordinates stay below 32.
vec2 turbulence(vec2 p) {
  return texture2D(u_noise, p).rg * 0.57
       + texture2D(u_noise, p * 2.0 + vec2(0.23, 0.47)).rg * 0.29
       + texture2D(u_noise, p * 4.0 + vec2(0.61, 0.13)).rg * 0.14;
}
// STARLIGHT_HEAT_RAMP
void main() {
  vec2 p = v_position;
  float radius = length(p) * 360.0;
  float d = radius - 180.0;
  // Keep the skin cover and ring clear. No framebuffer clear in Kodi.
  if (d < 0.0 || radius > 326.0) {
    gl_FragColor = vec4(0.0);
    return;
  }
  float angle = atan(p.y, p.x);
  float band = fract((1.5707963 - angle) / TAU);
  float energy = texture2D(u_spectrum, vec2(band, 0.5)).r;
  // Integer angular periods keep the seam closed. Radial advection moves outward.
  vec2 flow = vec2(band * 6.0, d * 0.004) + u_flow;
  flow.y = d * 0.004 * u_weather.x + u_flow.y;
  flow.x += sin(d * 0.012 + u_flow.y * TAU) * 0.035;
  vec2 field = turbulence(flow);
  float n = field.r;
  float filaments = field.g;
  float reach = 16.0 + 91.0 * energy * (0.94 + 0.06 * u_weather.y);

  float flame = reach * (0.37 + n * 0.87);
  float edge = 1.0 - smoothstep(flame * 0.66, flame + 4.0, d);
  float body = pow(max(0.0, 1.0 - d / (flame + 8.0)), 0.62);
  float texture = 0.48 + 0.52 * smoothstep(0.16, 0.86, filaments);
  float shell = exp2(-d * 0.30);
  float bloom = 0.20 * exp2(-d / (16.0 + 27.0 * energy));
  float alpha = (0.80 * edge * body * texture + shell * 0.65 + bloom);
  alpha *= smoothstep(0.0, 1.5, d) * (1.0 - smoothstep(120.0, 145.0, d));
  float temperature = clamp(1.0 - d / max(flame, 1.0), 0.0, 1.0);
  vec3 color = heat(temperature);
  // Sparse frost-white glints on the hottest flame crests.
  float glint = smoothstep(0.78, 0.91, filaments) * smoothstep(0.48, 0.79, n)
              * smoothstep(0.35, 0.66, d / max(flame, 1.0)) * edge;
  color = mix(color, vec3(0.957, 0.969, 0.984), glint * 0.65);

  // Uniform activity skips dormant flare math. Radial support bounds the local glow.
  if (d < 72.0) {
    for (int j = 0; j < 4; ++j) {
      vec4 spot = u_hotspots[j];
      if (spot.y > 0.005) {
        float delta = mod(angle - spot.x + 3.1415927, TAU) - 3.1415927;
        float local = exp2(-delta * delta * 190.0) * exp2(-d * 0.055) * spot.y;
        local *= 1.0 - smoothstep(48.0, 69.0, d);
        alpha += local * 0.80;
        color = mix(color, max(color, u_palette[0].rgb), min(local, 0.7));
      }
    }
  }
  alpha *= 1.0 - smoothstep(121.0, 137.0, d);
  alpha = min(alpha, 0.96);
  gl_FragColor = vec4(color * alpha, alpha);
}
