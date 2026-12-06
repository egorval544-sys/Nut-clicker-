// GLSL-шейдеры «жидкого стекла» и мопсо-обоев.
#pragma once

namespace gfx::shaders {

// Полноэкранный треугольник без вершинных буферов.
static const char* kFullscreenVS = R"(#version 330 core
out vec2 vUV;
void main() {
    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    vUV = p;
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)";

// Обои: живой градиент + лапки и косточки.
static const char* kWallpaperFS = R"(#version 330 core
in vec2 vUV;
out vec4 fragColor;
uniform vec2  uRes;
uniform float uTime;
uniform float uScale;
uniform vec3  uBase;
uniform vec3  uBlob[4];
uniform vec4  uMotif;
uniform float uDark;

float hash12(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}
vec2 hash22(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * vec3(0.1031, 0.1030, 0.0973));
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.xx + p3.yz) * p3.zy);
}
mat2 rot(float a) { float c = cos(a), s = sin(a); return mat2(c, -s, s, c); }
float sdEllipse(vec2 p, vec2 r) {
    float k0 = length(p / r);
    float k1 = length(p / (r * r));
    return k0 * (k0 - 1.0) / max(k1, 1e-5);
}
float sdCapsule(vec2 p, vec2 a, vec2 b, float r) {
    vec2 pa = p - a, ba = b - a;
    float h = clamp(dot(pa, ba) / dot(ba, ba), 0.0, 1.0);
    return length(pa - ba * h) - r;
}
float sdPaw(vec2 p) {
    float d = sdEllipse(p - vec2(0.0, -0.20), vec2(0.34, 0.27));
    d = min(d, sdEllipse(p - vec2(-0.40, 0.14), vec2(0.12, 0.155)));
    d = min(d, sdEllipse(p - vec2(-0.14, 0.37), vec2(0.12, 0.16)));
    d = min(d, sdEllipse(p - vec2( 0.14, 0.37), vec2(0.12, 0.16)));
    d = min(d, sdEllipse(p - vec2( 0.40, 0.14), vec2(0.12, 0.155)));
    return d;
}
float sdBone(vec2 p) {
    float d = sdCapsule(p, vec2(-0.30, 0.0), vec2(0.30, 0.0), 0.085);
    d = min(d, length(p - vec2(-0.34,  0.085)) - 0.105);
    d = min(d, length(p - vec2(-0.34, -0.085)) - 0.105);
    d = min(d, length(p - vec2( 0.34,  0.085)) - 0.105);
    d = min(d, length(p - vec2( 0.34, -0.085)) - 0.105);
    return d;
}

void main() {
    vec2 frag = vUV * uRes;
    vec2 uv = frag / uRes.y;
    float aspect = uRes.x / uRes.y;
    float t = uTime;

    vec3 col = uBase;
    vec2 c0 = vec2(aspect * (0.16 + 0.10 * sin(t * 0.11)), 0.84 + 0.08 * cos(t * 0.13));
    vec2 c1 = vec2(aspect * (0.84 + 0.07 * cos(t * 0.09)), 0.80 + 0.10 * sin(t * 0.12));
    vec2 c2 = vec2(aspect * (0.68 + 0.12 * sin(t * 0.07 + 1.0)), 0.16 + 0.10 * cos(t * 0.10));
    vec2 c3 = vec2(aspect * (0.26 + 0.12 * cos(t * 0.08 + 2.0)), 0.20 + 0.08 * sin(t * 0.09));
    col = mix(col, uBlob[0], exp(-dot(uv - c0, uv - c0) * 2.4));
    col = mix(col, uBlob[1], exp(-dot(uv - c1, uv - c1) * 2.0));
    col = mix(col, uBlob[2], exp(-dot(uv - c2, uv - c2) * 2.3));
    col = mix(col, uBlob[3], exp(-dot(uv - c3, uv - c3) * 2.8));

    float cellPx = 128.0 * uScale;
    vec2 drift = vec2(t * 7.0, -t * 4.0) * uScale;
    vec2 gp = rot(0.35) * (frag + drift) / cellPx;
    vec2 id = floor(gp);
    vec2 f = fract(gp) - 0.5;
    float r = hash12(id);
    if (r < 0.64) {
        vec2 j = (hash22(id) - 0.5) * 0.26;
        float size = 0.30 + 0.12 * hash12(id + 7.0);
        float ang = (hash12(id + 3.0) - 0.5) * 1.6;
        vec2 q = rot(ang) * (f - j) / size;
        float d = (r < 0.50 ? sdPaw(q) : sdBone(q)) * size;
        float px = 1.0 / cellPx;
        float a = 1.0 - smoothstep(-px, px, d);
        float fade = 0.55 + 0.45 * hash12(id + 11.0);
        col = mix(col, uMotif.rgb, a * uMotif.a * fade);
    }

    vec2 v = vUV - 0.5;
    col *= 1.0 - (0.08 + 0.30 * uDark) * dot(v, v) * 2.0;
    col += (hash12(frag + fract(t) * 37.0) - 0.5) / 255.0;
    fragColor = vec4(col, 1.0);
}
)";

// Dual Kawase blur: даунсэмпл.
static const char* kBlurDownFS = R"(#version 330 core
in vec2 vUV;
out vec4 fragColor;
uniform sampler2D uTex;
uniform vec2 uHalfPixel;
uniform float uOffset;
void main() {
    vec2 o = uHalfPixel * uOffset;
    vec4 sum = texture(uTex, vUV) * 4.0;
    sum += texture(uTex, vUV - o);
    sum += texture(uTex, vUV + o);
    sum += texture(uTex, vUV + vec2(o.x, -o.y));
    sum += texture(uTex, vUV - vec2(o.x, -o.y));
    fragColor = sum / 8.0;
}
)";

// Dual Kawase blur: апсэмпл.
static const char* kBlurUpFS = R"(#version 330 core
in vec2 vUV;
out vec4 fragColor;
uniform sampler2D uTex;
uniform vec2 uHalfPixel;
uniform float uOffset;
void main() {
    vec2 o = uHalfPixel * uOffset;
    vec4 sum = texture(uTex, vUV + vec2(-o.x * 2.0, 0.0));
    sum += texture(uTex, vUV + vec2(-o.x, o.y)) * 2.0;
    sum += texture(uTex, vUV + vec2(0.0, o.y * 2.0));
    sum += texture(uTex, vUV + vec2(o.x, o.y)) * 2.0;
    sum += texture(uTex, vUV + vec2(o.x * 2.0, 0.0));
    sum += texture(uTex, vUV + vec2(o.x, -o.y)) * 2.0;
    sum += texture(uTex, vUV + vec2(0.0, -o.y * 2.0));
    sum += texture(uTex, vUV + vec2(-o.x, -o.y)) * 2.0;
    fragColor = sum / 12.0;
}
)";

// Квад под стеклянную фигуру (координаты в пикселях кадра, ось Y вверх).
static const char* kGlassVS = R"(#version 330 core
uniform vec4 uQuad;
uniform vec2 uRes;
void main() {
    vec2 c = vec2(float(gl_VertexID & 1), float((gl_VertexID >> 1) & 1));
    vec2 p = mix(uQuad.xy, uQuad.zw, c);
    gl_Position = vec4(p / uRes * 2.0 - 1.0, 0.0, 1.0);
}
)";

// Жидкое стекло: SDF скруглённого прямоугольника (или слияние двух),
// преломление у кромки, хроматическая аберрация, размытие, блики и тень.
static const char* kGlassFS = R"(#version 330 core
out vec4 fragColor;
uniform sampler2D uSharp;
uniform sampler2D uBlur;
uniform vec2  uRes;
uniform vec4  uRect;      // center.xy, half.xy
uniform float uRadius;
uniform vec4  uRect2;
uniform float uRadius2;
uniform float uMerge;     // <0: нет второй фигуры
uniform float uBevel;
uniform float uRefract;
uniform float uZoom;
uniform float uFrost;
uniform vec4  uTint;
uniform float uSat;
uniform float uSpec;
uniform float uChroma;
uniform vec4  uShadow;    // strength, radius, offset, -
uniform float uAlpha;
uniform float uBright;
uniform float uDark;

float sdRR(vec2 p, vec2 b, float r) {
    r = min(r, min(b.x, b.y));
    vec2 q = abs(p) - b + r;
    return min(max(q.x, q.y), 0.0) + length(max(q, 0.0)) - r;
}
float smin(float a, float b, float k) {
    float h = clamp(0.5 + 0.5 * (b - a) / k, 0.0, 1.0);
    return mix(b, a, h) - k * h * (1.0 - h);
}
float sdShape(vec2 p) {
    float d = sdRR(p - uRect.xy, uRect.zw, uRadius);
    if (uMerge >= 0.0) {
        float d2 = sdRR(p - uRect2.xy, uRect2.zw, uRadius2);
        d = uMerge > 0.0 ? smin(d, d2, uMerge) : min(d, d2);
    }
    return d;
}
float hash12(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}
vec3 saturateColor(vec3 c, float s) {
    float l = dot(c, vec3(0.2126, 0.7152, 0.0722));
    return mix(vec3(l), c, s);
}
vec3 sampleRGB(sampler2D tex, vec2 p, vec2 ca) {
    return vec3(texture(tex, (p + ca) / uRes).r,
                texture(tex, p / uRes).g,
                texture(tex, (p - ca) / uRes).b);
}

void main() {
    vec2 p = gl_FragCoord.xy;
    float d = sdShape(p);

    float shadowA = 0.0;
    if (uShadow.x > 0.0) {
        float ds = sdShape(p + vec2(0.0, uShadow.z));
        float s = 1.0 - smoothstep(-uShadow.y * 0.35, uShadow.y, ds);
        shadowA = uShadow.x * s * s;
    }
    float mask = clamp(0.5 - d, 0.0, 1.0);
    if (mask <= 0.0 && shadowA < 0.002) discard;

    vec3 glass = vec3(0.0);
    if (mask > 0.0) {
        vec2 n = vec2(sdShape(p + vec2(1.0, 0.0)) - sdShape(p - vec2(1.0, 0.0)),
                      sdShape(p + vec2(0.0, 1.0)) - sdShape(p - vec2(0.0, 1.0)));
        float nl = length(n);
        n = nl > 1e-4 ? n / nl : vec2(0.0);

        float inside = max(-d, 0.0);
        float depth = clamp(inside / max(uBevel, 1.0), 0.0, 1.0);
        float x = 1.0 - depth;
        float bend = x * x * (1.5 - 0.5 * x);      // мягкий профиль линзы

        vec2 center = uRect.xy;
        vec2 sp = center + (p - center) / uZoom + n * bend * uRefract;
        vec2 ca = n * bend * uRefract * uChroma * 0.35;

        vec3 sharpC = sampleRGB(uSharp, sp, ca);
        vec3 blurC  = sampleRGB(uBlur, sp, ca * 1.5);
        // У кромки стекло тоньше: там видно чёткое преломление, а в центре — матовость.
        vec3 c = mix(sharpC, blurC, uFrost * (1.0 - 0.55 * bend));
        c = saturateColor(c, uSat);
        c = mix(c, uTint.rgb, uTint.a);
        c += uBright;

        // Блики по кромке: свет сверху-слева, отражение снизу-справа.
        vec2 L = normalize(vec2(-0.55, 0.83));
        float rimBand = clamp(1.0 - inside / max(uBevel * 0.38, 1.0), 0.0, 1.0);
        float rim = rimBand * rimBand * rimBand;
        float front = max(dot(n, L), 0.0);
        float back  = max(-dot(n, L), 0.0);
        c += uSpec * rim * (0.34 * pow(front, 2.0) + 0.16 * pow(back, 2.5));
        // Тонкая светлая линия по самому краю — ярче там, куда падает свет.
        float edge = 1.0 - smoothstep(0.0, 1.25, inside);
        c += uSpec * edge * (0.07 + 0.30 * pow(front, 1.5) + 0.14 * pow(back, 2.0)) * (1.0 - 0.35 * uDark);
        // Еле заметное затемнение у кромки даёт стеклу объём.
        c *= 1.0 - 0.05 * bend * (1.0 - front);
        c += uSpec * 0.025 * (1.0 - depth) * (1.0 - uDark);

        c += (hash12(p) - 0.5) / 255.0;
        glass = c;
    }

    float a = mix(shadowA, 1.0, mask) * uAlpha;
    fragColor = vec4(mask > 0.0 ? glass : vec3(0.0), a);
}
)";

// Матовая подложка под модальные окна (по снимку уже нарисованного интерфейса).
static const char* kDimFS = R"(#version 330 core
out vec4 fragColor;
uniform sampler2D uBlur;
uniform vec2  uRes;
uniform vec4  uTint;
uniform float uAmount;
void main() {
    vec3 c = texture(uBlur, gl_FragCoord.xy / uRes).rgb;
    c = mix(c, uTint.rgb, uTint.a);
    fragColor = vec4(c, uAmount);
}
)";

} // namespace gfx::shaders
