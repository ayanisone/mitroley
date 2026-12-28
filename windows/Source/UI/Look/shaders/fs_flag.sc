$input v_texture_uv, v_shader_values

// The backdrop: the theme's picture hung behind the window like a flag in a slow wind. One edge is pinned and the
// far edge flutters more; folds are shaded light and dark; the edges fall away so the panels stay readable; a little
// grain. The maths is Flag.swift's Metal shader (itself the QC Reel's WebGL one) line for line. Here it runs as a
// post effect over a frame holding the part of the picture the window can show, plus room for the cloth to move.

#include <shader_include.sh>

SAMPLER2D(s_texture, 0);
uniform vec4 u_atlas_scale;
uniform vec4 u_center_position;
uniform vec4 u_dimensions;
uniform vec4 u_flag_cover;    // xy: how much of the picture the window shows (a), cover-fitted
uniform vec4 u_flag_crop;     // the part of the picture drawn into the frame: xy top left, zw bottom right, fractions, y down
uniform vec4 u_flag_res;      // xy: window size in pixels, z: time in seconds, w: wind (1 blowing, 0 still)
uniform vec4 u_flag_pointer;  // xy: the pointer, zw: the point trailing behind it (0 to 1, y up)
uniform vec4 u_flag_look;     // x: push (how hard the pointer moves), y: pinned at the top, z: dim, w: opacity
uniform vec4 u_flag_extra;    // x: phase, y: 1 for the soft copy behind the panels
uniform vec4 u_flag_pane;     // where the panels are, window pixels: x left edge of the picture side, y its right edge, z top of the panels under it

float hash(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }

float noise(vec2 p) {
  vec2 i = floor(p);
  vec2 f = fract(p);
  f = f * f * (3.0 - 2.0 * f);
  return mix(mix(hash(i), hash(i + vec2(1.0, 0.0)), f.x), mix(hash(i + vec2(0.0, 1.0)), hash(i + vec2(1.0, 1.0)), f.x), f.y);
}

float fbm(vec2 p) {
  float s = 0.0;
  float a = 0.5;
  for (int i = 0; i < 3; i++) {
    s += a * noise(p);
    p = p * 2.03 + 7.3;
    a *= 0.5;
  }
  return s;
}

// Cloth: travelling waves that grow away from the pinned edge, plus a slow gust field. xy = how far to bend, z = fold shading.
vec3 cloth(vec2 uv, float pin, float phase, float t, float wind) {
  vec2 res = u_flag_res.xy;
  float push = u_flag_look.x;
  float away = mix(uv.x, 1.0 - uv.y, pin);
  float amp = wind * (0.015 + 0.07 * away * away);
  float gust = fbm(uv * 1.6 + vec2(t * 0.09, -t * 0.05) + phase);
  float g = 0.6 + 0.8 * gust;
  float w1 = sin(uv.x * 7.0 - t * 1.9 * g + uv.y * 2.4 + phase);
  float w2 = sin(uv.y * 9.0 + t * 1.3 * g - uv.x * 3.1 + phase * 1.7);
  float w3 = sin((uv.x + uv.y) * 4.0 - t * 0.8 + gust * 3.0);
  vec2 d = vec2(w2 * 0.55 + w3 * 0.45, w1 * 0.75 + w3 * 0.25) * amp;
  d += (vec2(gust, fbm(uv * 1.2 - t * 0.06 + 11.0)) - 0.5) * amp * 1.4;
  float slope = cos(uv.x * 7.0 - t * 1.9 * g + uv.y * 2.4 + phase) * 0.5 + cos(uv.y * 9.0 + t * 1.3 * g - uv.x * 3.1 + phase * 1.7) * 0.3;
  float shade = 1.0 + slope * (0.10 + 0.22 * away) * wind;
  // The pointer: the cloth bellies away from it, a ring runs outward, and a fainter one follows where it has been.
  if (push > 0.002) {
    vec2 asp = vec2(res.x / res.y, 1.0);
    vec2 dv = (uv - u_flag_pointer.xy) * asp;
    float r = length(dv);
    vec2 dir = dv / max(r, 0.0001);
    float belly = exp(-r * r / 0.018);
    float ring = sin(r * 34.0 - t * 7.0) * exp(-r * 5.5);
    d += dir / asp * (belly * 0.034 + ring * 0.007) * push;
    vec2 dw = (uv - u_flag_pointer.zw) * asp;
    float rw = length(dw);
    d += dw / max(rw, 0.0001) / asp * exp(-rw * rw / 0.03) * 0.016 * push;
    shade += (belly * 0.22 + ring * 0.08) * push;
  }
  return vec3(d, shade);
}

void main() {
  vec2 texel = v_texture_uv / u_atlas_scale.xy;
  vec2 dims = u_dimensions.xy;
  vec2 origin = u_center_position.xy - dims * 0.5;
  vec2 crop0 = u_flag_crop.xy;
  vec2 crop1 = u_flag_crop.zw;

  // Where this pixel sits in the window (0 to 1, y up, as the Metal shader's v), worked back from the picture.
  vec2 here = mix(crop0, crop1, (texel - origin) / dims);
  vec2 a = u_flag_cover.xy;
  vec2 v = vec2((here.x - 0.5) / a.x + 0.5, (0.5 - here.y) / a.y + 0.5);

  vec2 res = u_flag_res.xy;
  float t = u_flag_res.z;
  // Behind a panel the flag reads its picture out of focus; the soft copy draws only there, the sharp one elsewhere.
  vec2 pos = floor(vec2(v.x, 1.0 - v.y) * res) + 0.5;
  float pane = (pos.x < u_flag_pane.x || pos.x > u_flag_pane.y || pos.y > u_flag_pane.z) ? 1.0 : 0.0;
  if (pane != u_flag_extra.y)
    discard;
  vec3 c = cloth(v, u_flag_look.y, u_flag_extra.x, t, u_flag_res.w);
  vec2 uv = (v - 0.5) * a + 0.5 + c.xy;
  uv = clamp(uv, vec2(0.001, 0.001), vec2(0.999, 0.999));

  vec2 at = origin + (vec2(uv.x, 1.0 - uv.y) - crop0) / (crop1 - crop0) * dims;
  at = clamp(at, origin + 0.5, origin + dims - 0.5);
  vec3 col = texture2D(s_texture, at * u_atlas_scale.xy).rgb * mix(c.z, 1.0 + (c.z - 1.0) * 0.5, pane) * (1.0 - 0.22 * pane);
  float r = length((v - 0.5) * vec2(res.x / res.y, 1.0) * 1.1);
  col *= u_flag_look.z * (1.05 - 0.45 * smoothstep(0.35, 1.15, r));

  col += (hash(pos + fract(t)) - 0.5) * 0.028 * (1.0 - pane);
  col = max(col, vec3(0.0, 0.0, 0.0));

  float alpha = u_flag_look.w * v_shader_values.x;
  gl_FragColor = vec4(col * alpha, alpha);
}
