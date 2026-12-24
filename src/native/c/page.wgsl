struct Command {
  op: u32, mix: u32, compose: u32, opacity: f32,
  rect: vec4f, m0: vec4f, m1: vec4f, color: vec4f, inner: vec4f, unused: vec4u, target_size: vec4f,
}
@group(0) @binding(0) var<uniform> c: Command;
@group(0) @binding(1) var smooth_sampler: sampler;
@group(0) @binding(2) var source: texture_2d<f32>;
@group(0) @binding(3) var under: texture_2d<f32>;

@vertex fn vertex(@builtin(vertex_index) i: u32) -> @builtin(position) vec4f {
  let p = mix(c.rect.xy, c.rect.zw, vec2f(f32(i & 1u), f32(i >> 1u)));
  return vec4f(p / c.target_size.xy * vec2f(2.0, -2.0) + vec2f(-1.0, 1.0), 0.0, 1.0);
}

fn luminosity(c: vec3f) -> f32 { return dot(c, vec3f(0.3, 0.59, 0.11)); }
fn clipped(c: vec3f) -> vec3f {
  let l = luminosity(c);
  let n = min(c.r, min(c.g, c.b));
  let x = max(c.r, max(c.g, c.b));
  var out = c;
  if (n < 0.0) { out = l + (out - l) * l / (l - n); }
  if (x > 1.0) { out = l + (out - l) * (1.0 - l) / (x - l); }
  return out;
}
fn with_luminosity(c: vec3f, l: f32) -> vec3f { return clipped(c + (l - luminosity(c))); }
fn saturation(c: vec3f) -> f32 { return max(c.r, max(c.g, c.b)) - min(c.r, min(c.g, c.b)); }
fn with_saturation(c: vec3f, s: f32) -> vec3f {
  let n = min(c.r, min(c.g, c.b));
  let x = max(c.r, max(c.g, c.b));
  if (x <= n) { return vec3f(0.0); }
  return (c - n) * s / (x - n);
}
fn hard_light(b: vec3f, s: vec3f) -> vec3f { return select(b + 2.0 * s - 1.0 - b * (2.0 * s - 1.0), b * 2.0 * s, s <= vec3f(0.5)); }
fn dodge(b: f32, s: f32) -> f32 { if (b == 0.0) { return 0.0; } if (s >= 1.0) { return 1.0; } return min(1.0, b / (1.0 - s)); }
fn burn(b: f32, s: f32) -> f32 { if (b >= 1.0) { return 1.0; } if (s <= 0.0) { return 0.0; } return 1.0 - min(1.0, (1.0 - b) / s); }
fn soft(b: f32, s: f32) -> f32 {
  if (s <= 0.5) { return b - (1.0 - 2.0 * s) * b * (1.0 - b); }
  let d = select(sqrt(b), ((16.0 * b - 12.0) * b + 4.0) * b, b <= 0.25);
  return b + (2.0 * s - 1.0) * (d - b);
}
/* The W3C's Compositing and Blending formulas, in the order of `page`'s blends. */
fn mixed(mode: u32, b: vec3f, s: vec3f) -> vec3f {
  switch mode {
    case 1u: { return b * s; }
    case 2u: { return b + s - b * s; }
    case 3u: { return hard_light(s, b); }
    case 4u: { return min(b, s); }
    case 5u: { return max(b, s); }
    case 6u: { return vec3f(dodge(b.r, s.r), dodge(b.g, s.g), dodge(b.b, s.b)); }
    case 7u: { return vec3f(burn(b.r, s.r), burn(b.g, s.g), burn(b.b, s.b)); }
    case 8u: { return hard_light(b, s); }
    case 9u: { return vec3f(soft(b.r, s.r), soft(b.g, s.g), soft(b.b, s.b)); }
    case 10u: { return abs(b - s); }
    case 11u: { return b + s - 2.0 * b * s; }
    case 12u: { return with_luminosity(with_saturation(s, saturation(b)), luminosity(b)); }
    case 13u: { return with_luminosity(with_saturation(b, saturation(s)), luminosity(b)); }
    case 14u: { return with_luminosity(s, luminosity(b)); }
    case 15u: { return with_luminosity(b, luminosity(s)); }
    default: { return s; }
  }
}
fn plain(c: vec4f) -> vec3f { if (c.a <= 0.0) { return vec3f(0.0); } return c.rgb / c.a; }

/* How much of the pixel at `at` `inner` covers, through the command's map. */
fn covered(at: vec2f) -> f32 {
  let p = vec2f(dot(c.m0.xy, at) + c.m1.x, dot(c.m0.zw, at) + c.m1.y);
  let step = vec2f(length(c.m0.xy), length(c.m0.zw));
  let part = clamp((min(p + step * 0.5, c.inner.zw) - max(p - step * 0.5, c.inner.xy)) / step, vec2f(0.0), vec2f(1.0));
  return part.x * part.y;
}

@fragment fn fragment(@builtin(position) at: vec4f) -> @location(0) vec4f {
  switch c.op {
    case 0u: {
      let p = vec2f(dot(c.m0.xy, at.xy) + c.m1.x, dot(c.m0.zw, at.xy) + c.m1.y);
      return textureSampleLevel(source, smooth_sampler, p / vec2f(textureDimensions(source)), 0.0) * covered(at.xy) * c.opacity;
    }
    case 1u: { return c.color * textureLoad(source, vec2i(at.xy - c.rect.xy) + vec2i(c.inner.xy), 0).r; }
    case 2u: { return c.color; }
    case 5u: { return c.color * covered(at.xy); }
    default: {
      let top = textureLoad(source, vec2i(at.xy), 0) * c.opacity;
      if (c.mix == 0u) { return top; }
      let back = textureLoad(under, vec2i(at.xy), 0);
      let blended = (1.0 - back.a) * plain(top) + back.a * mixed(c.mix, plain(back), plain(top));
      return vec4f(blended * top.a + back.rgb * (1.0 - top.a), top.a + back.a * (1.0 - top.a));
    }
  }
}
