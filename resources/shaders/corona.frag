#version 100
precision mediump float;
uniform vec4 u_palette[4];
varying vec4 v_corona;
uniform sampler2D u_spectrum;
// Three seamless noise octaves, pre-summed: luminance holds the flame octaves, alpha the filament octaves.
uniform sampler2D u_turbulence;
uniform vec2 u_flow;
uniform vec2 u_weather;
// Active flare hotspots first: (cos, sin) of the angle and the intensity.
uniform vec4 u_hotspots[4];
const float TAU = 6.2831853;
// STARLIGHT_HEAT_RAMP
void main() {
  vec2 p = v_corona.xy;
  float radius = length(p) * 360.0;
  float d = radius - 180.0;
  // Keep the skin cover and ring clear. No framebuffer clear in Kodi. Alpha is zero from d = 137.
  if (d < 0.0 || d >= 137.0) discard;
  float band = v_corona.z / v_corona.w;
  float energy = texture2D(u_spectrum, vec2(band, 0.5)).r;
  // Integer angular periods keep the seam closed. Radial advection moves outward.
  vec2 flow = vec2(band * 6.0 + u_flow.x, d * 0.004 * u_weather.x + u_flow.y);
  flow.x += sin(d * 0.012 + u_flow.y * TAU) * 0.035;
  vec2 field = texture2D(u_turbulence, flow).ra;
  float n = field.x;
  float filaments = field.y;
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

  // Radial support bounds the local flare glow; the glow is zero from d = 69.
  if (d < 69.0) {
    vec2 direction = p * (360.0 / radius);
    float radial = exp2(-d * 0.055) * (1.0 - smoothstep(48.0, 69.0, d));
    for (int j = 0; j < 4; ++j) {
      vec4 spot = u_hotspots[j];
      if (spot.z > 0.005) {
        // Squared angle from the squared chord: delta^2 = c^2 + c^4 / 12 + O(c^6).
        vec2 chord = direction - spot.xy;
        float c2 = dot(chord, chord);
        float local = exp2(-c2 * (1.0 + c2 * 0.083333) * 190.0) * radial * spot.z;
        alpha += local * 0.80;
        color = mix(color, max(color, u_palette[0].rgb), min(local, 0.7));
      }
    }
  }
  alpha *= 1.0 - smoothstep(121.0, 137.0, d);
  alpha = min(alpha, 0.96);
  gl_FragColor = vec4(color * alpha, alpha);
}
