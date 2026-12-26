#include <android_native_app_glue.h>
#include <android/log.h>
#include <android/input.h>
#include <aaudio/AAudio.h>
#include <EGL/egl.h>
#include <GLES3/gl3.h>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <vector>
#include <algorithm>

#define LOG_TAG "VirNyalip3D"
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)

#ifndef GL_TEXTURE_MAX_ANISOTROPY_EXT
#define GL_TEXTURE_MAX_ANISOTROPY_EXT 0x84FE
#endif
#ifndef GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT
#define GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT 0x84FF
#endif

static constexpr float PI = 3.14159265359f;
static constexpr float TWO_PI = 6.28318530718f;

// ===================== MATH UTILITIES =====================
struct Vec3 {
    float x, y, z;
    Vec3(float x_ = 0, float y_ = 0, float z_ = 0) : x(x_), y(y_), z(z_) {}
    Vec3 operator+(const Vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec3 operator-(const Vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    Vec3 operator*(float s) const { return {x * s, y * s, z * s}; }
};

static inline Vec3 lerpVec3(const Vec3& a, const Vec3& b, float t) {
    return a * (1.0f - t) + b * t;
}
static inline float dot(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
static inline Vec3 cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
static inline Vec3 normalize(const Vec3& v) {
    float len = std::sqrt(dot(v, v));
    return (len > 1e-6f) ? v * (1.0f / len) : Vec3(0, 1, 0);
}

struct Mat4 {
    float m[16];

    static Mat4 identity() {
        Mat4 r{};
        r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1.0f;
        return r;
    }
    static Mat4 translate(float x, float y, float z) {
        Mat4 r = identity();
        r.m[12] = x; r.m[13] = y; r.m[14] = z;
        return r;
    }
    static Mat4 scale(float x, float y, float z) {
        Mat4 r{};
        r.m[0] = x; r.m[5] = y; r.m[10] = z; r.m[15] = 1.0f;
        return r;
    }
    static Mat4 rotateX(float rad) {
        Mat4 r = identity();
        float c = std::cos(rad), s = std::sin(rad);
        r.m[5] = c;  r.m[6] = s;
        r.m[9] = -s; r.m[10] = c;
        return r;
    }
    static Mat4 rotateY(float rad) {
        Mat4 r = identity();
        float c = std::cos(rad), s = std::sin(rad);
        r.m[0] = c;  r.m[2] = -s;
        r.m[8] = s;  r.m[10] = c;
        return r;
    }
    static Mat4 rotateZ(float rad) {
        Mat4 r = identity();
        float c = std::cos(rad), s = std::sin(rad);
        r.m[0] = c;  r.m[1] = s;
        r.m[4] = -s; r.m[5] = c;
        return r;
    }
    static Mat4 perspective(float fovRad, float aspect, float nearZ, float farZ) {
        Mat4 r{};
        float f = 1.0f / std::tan(fovRad * 0.5f);
        r.m[0] = f / aspect;
        r.m[5] = f;
        r.m[10] = (farZ + nearZ) / (nearZ - farZ);
        r.m[11] = -1.0f;
        r.m[14] = (2.0f * farZ * nearZ) / (nearZ - farZ);
        return r;
    }
    static Mat4 lookAt(const Vec3& eye, const Vec3& center, const Vec3& up) {
        Vec3 f = normalize(center - eye);
        Vec3 s = normalize(cross(f, up));
        Vec3 u = cross(s, f);
        Mat4 r = identity();
        r.m[0] = s.x;  r.m[1] = u.x;  r.m[2] = -f.x;
        r.m[4] = s.y;  r.m[5] = u.y;  r.m[6] = -f.y;
        r.m[8] = s.z;  r.m[9] = u.z;  r.m[10] = -f.z;
        r.m[12] = -dot(s, eye);
        r.m[13] = -dot(u, eye);
        r.m[14] = dot(f, eye);
        return r;
    }
    Mat4 operator*(const Mat4& b) const {
        Mat4 r{};
        for (int col = 0; col < 4; ++col) {
            for (int row = 0; row < 4; ++row) {
                float sum = 0.0f;
                for (int k = 0; k < 4; ++k) {
                    sum += m[k * 4 + row] * b.m[col * 4 + k];
                }
                r.m[col * 4 + row] = sum;
            }
        }
        return r;
    }
};

static inline uint32_t hash32(uint32_t x) {
    x = ((x >> 16) ^ x) * 0x45d9f3bu;
    x = ((x >> 16) ^ x) * 0x45d9f3bu;
    x = (x >> 16) ^ x;
    return x;
}
static inline float hashFloat(uint32_t x) {
    return (hash32(x) & 0xFFFFu) / 65535.0f;
}

// ===================== ULTRA-HD PROCEDURAL 2D VECTOR CANVAS =====================
// Draws razor-sharp anti-aliased graphics & vector typography into RGBA textures.
// Coordinates: (0,0) is TOP-LEFT of artwork; stored flipped vertically for GL UV(0,1)=Top.
struct Canvas2D {
    int w, h;
    std::vector<uint8_t> data;

    Canvas2D(int width, int height) : w(width), h(height), data((size_t)width * height * 4, 255) {}

    inline void blendPixel(int x, int y, float r, float g, float b, float a, int glowAlpha = -1) {
        if (x < 0 || x >= w || y < 0 || y >= h || a <= 0.001f) return;
        int glY = h - 1 - y;
        size_t idx = ((size_t)glY * w + x) * 4;
        float ca = std::clamp(a, 0.0f, 1.0f);
        float inv = 1.0f - ca;
        data[idx + 0] = (uint8_t)std::clamp(data[idx + 0] * inv + r * ca, 0.0f, 255.0f);
        data[idx + 1] = (uint8_t)std::clamp(data[idx + 1] * inv + g * ca, 0.0f, 255.0f);
        data[idx + 2] = (uint8_t)std::clamp(data[idx + 2] * inv + b * ca, 0.0f, 255.0f);
        if (glowAlpha >= 0) {
            data[idx + 3] = (uint8_t)std::clamp(data[idx + 3] * inv + glowAlpha * ca, 0.0f, 255.0f);
        }
    }

    void fillGradient(float r0, float g0, float b0, float r1, float g1, float b1,
                      bool diagonal = false, uint8_t alphaVal = 255) {
        for (int y = 0; y < h; ++y) {
            float ty = y / (float)(h - 1);
            int glY = h - 1 - y;
            for (int x = 0; x < w; ++x) {
                float tx = x / (float)(w - 1);
                float t = diagonal ? (tx * 0.55f + ty * 0.45f) : ty;
                size_t idx = ((size_t)glY * w + x) * 4;
                data[idx + 0] = (uint8_t)std::clamp(r0 + (r1 - r0) * t, 0.0f, 255.0f);
                data[idx + 1] = (uint8_t)std::clamp(g0 + (g1 - g0) * t, 0.0f, 255.0f);
                data[idx + 2] = (uint8_t)std::clamp(b0 + (b1 - b0) * t, 0.0f, 255.0f);
                data[idx + 3] = alphaVal;
            }
        }
    }

    void fillRect(float x0, float y0, float rw, float rh, float r, float g, float b, float a = 1.0f, int glow = -1) {
        int ix0 = std::max(0, (int)std::floor(x0));
        int iy0 = std::max(0, (int)std::floor(y0));
        int ix1 = std::min(w - 1, (int)std::ceil(x0 + rw));
        int iy1 = std::min(h - 1, (int)std::ceil(y0 + rh));
        for (int y = iy0; y <= iy1; ++y) {
            for (int x = ix0; x <= ix1; ++x) {
                blendPixel(x, y, r, g, b, a, glow);
            }
        }
    }

    void fillRoundedRect(float x0, float y0, float rw, float rh, float radius,
                         float r, float g, float b, float a = 1.0f, int glow = -1) {
        float cx = x0 + rw * 0.5f;
        float cy = y0 + rh * 0.5f;
        float hx = rw * 0.5f - radius;
        float hy = rh * 0.5f - radius;
        int ix0 = std::max(0, (int)std::floor(x0 - 2.0f));
        int iy0 = std::max(0, (int)std::floor(y0 - 2.0f));
        int ix1 = std::min(w - 1, (int)std::ceil(x0 + rw + 2.0f));
        int iy1 = std::min(h - 1, (int)std::ceil(y0 + rh + 2.0f));
        for (int y = iy0; y <= iy1; ++y) {
            for (int x = ix0; x <= ix1; ++x) {
                float dx = std::max(0.0f, std::fabs(x - cx) - hx);
                float dy = std::max(0.0f, std::fabs(y - cy) - hy);
                float d = std::sqrt(dx * dx + dy * dy) - radius;
                float cov = std::clamp(0.5f - d, 0.0f, 1.0f);
                if (cov > 0.001f) blendPixel(x, y, r, g, b, a * cov, glow);
            }
        }
    }

    void fillCircle(float cx, float cy, float rad, float r, float g, float b, float a = 1.0f, bool softGlow = false) {
        float reach = softGlow ? rad * 1.05f : (rad + 2.0f);
        int ix0 = std::max(0, (int)std::floor(cx - reach));
        int iy0 = std::max(0, (int)std::floor(cy - reach));
        int ix1 = std::min(w - 1, (int)std::ceil(cx + reach));
        int iy1 = std::min(h - 1, (int)std::ceil(cy + reach));
        for (int y = iy0; y <= iy1; ++y) {
            for (int x = ix0; x <= ix1; ++x) {
                float dx = x - cx, dy = y - cy;
                float d = std::sqrt(dx * dx + dy * dy);
                float cov = softGlow
                    ? std::pow(std::clamp(1.0f - d / rad, 0.0f, 1.0f), 2.0f)
                    : std::clamp(rad - d + 0.5f, 0.0f, 1.0f);
                if (cov > 0.001f) blendPixel(x, y, r, g, b, a * cov);
            }
        }
    }

    void strokeRing(float cx, float cy, float rad, float thickness, float r, float g, float b, float a = 1.0f) {
        float halfT = thickness * 0.5f;
        float reach = rad + halfT + 2.0f;
        int ix0 = std::max(0, (int)std::floor(cx - reach));
        int iy0 = std::max(0, (int)std::floor(cy - reach));
        int ix1 = std::min(w - 1, (int)std::ceil(cx + reach));
        int iy1 = std::min(h - 1, (int)std::ceil(cy + reach));
        for (int y = iy0; y <= iy1; ++y) {
            for (int x = ix0; x <= ix1; ++x) {
                float d = std::fabs(std::sqrt((x - cx) * (x - cx) + (y - cy) * (y - cy)) - rad);
                float cov = std::clamp(halfT - d + 0.5f, 0.0f, 1.0f);
                if (cov > 0.001f) blendPixel(x, y, r, g, b, a * cov);
            }
        }
    }

    void drawCapsule(float x0, float y0, float x1, float y1, float rad,
                     float r, float g, float b, float a = 1.0f) {
        float minX = std::min(x0, x1) - rad - 2.0f;
        float maxX = std::max(x0, x1) + rad + 2.0f;
        float minY = std::min(y0, y1) - rad - 2.0f;
        float maxY = std::max(y0, y1) + rad + 2.0f;
        int ix0 = std::max(0, (int)std::floor(minX));
        int iy0 = std::max(0, (int)std::floor(minY));
        int ix1 = std::min(w - 1, (int)std::ceil(maxX));
        int iy1 = std::min(h - 1, (int)std::ceil(maxY));
        float vx = x1 - x0, vy = y1 - y0;
        float len2 = vx * vx + vy * vy;
        for (int y = iy0; y <= iy1; ++y) {
            for (int x = ix0; x <= ix1; ++x) {
                float wx = x - x0, wy = y - y0;
                float t = (len2 > 1e-5f) ? std::clamp((wx * vx + wy * vy) / len2, 0.0f, 1.0f) : 0.0f;
                float px = x0 + vx * t, py = y0 + vy * t;
                float d = std::sqrt((x - px) * (x - px) + (y - py) * (y - py));
                float cov = std::clamp(rad - d + 0.6f, 0.0f, 1.0f);
                if (cov > 0.001f) blendPixel(x, y, r, g, b, a * cov);
            }
        }
    }

    // Crisp anti-aliased vector stroke font (A-Z, 0-9, %, -, +)
    void drawChar(char ch, float x, float y, float cw, float chH, float strokeRad,
                  float r, float g, float b, float a = 1.0f) {
        auto seg = [&](float ax, float ay, float bx, float by) {
            drawCapsule(x + ax * cw, y + ay * chH, x + bx * cw, y + by * chH, strokeRad, r, g, b, a);
        };
        switch (ch) {
            case 'A': seg(0,1, 0.5f,0); seg(0.5f,0, 1,1); seg(0.18f,0.66f, 0.82f,0.66f); break;
            case 'B': seg(0,0, 0,1); seg(0,0, 0.72f,0); seg(0.72f,0, 0.95f,0.22f); seg(0.95f,0.22f, 0.72f,0.48f);
                      seg(0,0.48f, 0.78f,0.48f); seg(0.78f,0.48f, 1,0.74f); seg(1,0.74f, 0.75f,1); seg(0,1, 0.75f,1); break;
            case 'C': seg(1,0.16f, 0.72f,0); seg(0.72f,0, 0.25f,0); seg(0.25f,0, 0,0.22f); seg(0,0.22f, 0,0.78f);
                      seg(0,0.78f, 0.25f,1); seg(0.25f,1, 0.72f,1); seg(0.72f,1, 1,0.84f); break;
            case 'D': seg(0,0, 0,1); seg(0,0, 0.65f,0); seg(0.65f,0, 1,0.28f); seg(1,0.28f, 1,0.72f);
                      seg(1,0.72f, 0.65f,1); seg(0,1, 0.65f,1); break;
            case 'E': seg(0,0, 0,1); seg(0,0, 1,0); seg(0,0.48f, 0.80f,0.48f); seg(0,1, 1,1); break;
            case 'F': seg(0,0, 0,1); seg(0,0, 1,0); seg(0,0.48f, 0.80f,0.48f); break;
            case 'G': seg(1,0.16f, 0.72f,0); seg(0.72f,0, 0.25f,0); seg(0.25f,0, 0,0.22f); seg(0,0.22f, 0,0.78f);
                      seg(0,0.78f, 0.25f,1); seg(0.25f,1, 0.85f,1); seg(0.85f,1, 1,0.78f); seg(1,0.78f, 1,0.52f); seg(0.55f,0.52f, 1,0.52f); break;
            case 'H': seg(0,0, 0,1); seg(1,0, 1,1); seg(0,0.5f, 1,0.5f); break;
            case 'I': seg(0.5f,0, 0.5f,1); seg(0.18f,0, 0.82f,0); seg(0.18f,1, 0.82f,1); break;
            case 'J': seg(0.85f,0, 0.85f,0.78f); seg(0.85f,0.78f, 0.60f,1); seg(0.60f,1, 0.22f,1); seg(0.22f,1, 0,0.78f); break;
            case 'K': seg(0,0, 0,1); seg(1,0, 0,0.54f); seg(0.32f,0.42f, 1,1); break;
            case 'L': seg(0,0, 0,1); seg(0,1, 1,1); break;
            case 'M': seg(0,1, 0,0); seg(0,0, 0.5f,0.62f); seg(0.5f,0.62f, 1,0); seg(1,0, 1,1); break;
            case 'N': seg(0,1, 0,0); seg(0,0, 1,1); seg(1,1, 1,0); break;
            case 'O': seg(0.24f,0, 0.76f,0); seg(0.76f,0, 1,0.22f); seg(1,0.22f, 1,0.78f); seg(1,0.78f, 0.76f,1);
                      seg(0.76f,1, 0.24f,1); seg(0.24f,1, 0,0.78f); seg(0,0.78f, 0,0.22f); seg(0,0.22f, 0.24f,0); break;
            case 'P': seg(0,0, 0,1); seg(0,0, 0.75f,0); seg(0.75f,0, 1,0.22f); seg(1,0.22f, 1,0.34f); seg(1,0.34f, 0.75f,0.54f); seg(0,0.54f, 0.75f,0.54f); break;
            case 'R': seg(0,0, 0,1); seg(0,0, 0.75f,0); seg(0.75f,0, 1,0.22f); seg(1,0.22f, 0.75f,0.52f);
                      seg(0,0.52f, 0.75f,0.52f); seg(0.55f,0.52f, 1,1); break;
            case 'S': seg(0.95f,0.14f, 0.75f,0); seg(0.75f,0, 0.22f,0); seg(0.22f,0, 0,0.20f); seg(0,0.20f, 0.20f,0.46f);
                      seg(0.20f,0.46f, 0.80f,0.54f); seg(0.80f,0.54f, 1,0.78f); seg(1,0.78f, 0.78f,1); seg(0.78f,1, 0.22f,1); seg(0.22f,1, 0,0.86f); break;
            case 'T': seg(0,0, 1,0); seg(0.5f,0, 0.5f,1); break;
            case 'U': seg(0,0, 0,0.78f); seg(0,0.78f, 0.25f,1); seg(0.25f,1, 0.75f,1); seg(0.75f,1, 1,0.78f); seg(1,0.78f, 1,0); break;
            case 'V': seg(0,0, 0.5f,1); seg(0.5f,1, 1,0); break;
            case 'W': seg(0,0, 0.22f,1); seg(0.22f,1, 0.5f,0.42f); seg(0.5f,0.42f, 0.78f,1); seg(0.78f,1, 1,0); break;
            case 'X': seg(0,0, 1,1); seg(1,0, 0,1); break;
            case 'Y': seg(0,0, 0.5f,0.5f); seg(1,0, 0.5f,0.5f); seg(0.5f,0.5f, 0.5f,1); break;
            case 'Z': seg(0,0, 1,0); seg(1,0, 0,1); seg(0,1, 1,1); break;
            case '0': seg(0.24f,0, 0.76f,0); seg(0.76f,0, 1,0.22f); seg(1,0.22f, 1,0.78f); seg(1,0.78f, 0.76f,1);
                      seg(0.76f,1, 0.24f,1); seg(0.24f,1, 0,0.78f); seg(0,0.78f, 0,0.22f); seg(0,0.22f, 0.24f,0); seg(0.2f,0.8f, 0.8f,0.2f); break;
            case '1': seg(0.55f,0, 0.55f,1); seg(0.25f,0.22f, 0.55f,0); seg(0.22f,1, 0.88f,1); break;
            case '2': seg(0.05f,0.20f, 0.28f,0); seg(0.28f,0, 0.78f,0); seg(0.78f,0, 1,0.22f); seg(1,0.22f, 0,1); seg(0,1, 1,1); break;
            case '3': seg(0.05f,0, 0.82f,0); seg(0.82f,0, 1,0.22f); seg(1,0.22f, 0.72f,0.48f); seg(0.32f,0.48f, 0.78f,0.48f);
                      seg(0.78f,0.48f, 1,0.76f); seg(1,0.76f, 0.78f,1); seg(0.05f,1, 0.78f,1); break;
            case '5': seg(1,0, 0,0); seg(0,0, 0,0.45f); seg(0,0.45f, 0.78f,0.45f); seg(0.78f,0.45f, 1,0.70f);
                      seg(1,0.70f, 0.78f,1); seg(0.78f,1, 0.15f,1); seg(0.15f,1, 0,0.85f); break;
            case '6': seg(0.82f,0, 0.24f,0); seg(0.24f,0, 0,0.25f); seg(0,0.25f, 0,0.78f); seg(0,0.78f, 0.24f,1);
                      seg(0.24f,1, 0.78f,1); seg(0.78f,1, 1,0.76f); seg(1,0.76f, 0.78f,0.50f); seg(0,0.50f, 0.78f,0.50f); break;
            case '%': seg(0.10f,0.95f, 0.90f,0.05f); strokeRing(x + cw * 0.22f, y + chH * 0.22f, cw * 0.16f, strokeRad * 1.4f, r, g, b, a);
                      strokeRing(x + cw * 0.78f, y + chH * 0.78f, cw * 0.16f, strokeRad * 1.4f, r, g, b, a); break;
            case '-': seg(0.15f,0.5f, 0.85f,0.5f); break;
            case '+': seg(0.15f,0.5f, 0.85f,0.5f); seg(0.5f,0.18f, 0.5f,0.82f); break;
            default: break;
        }
    }

    void drawText(const char* text, float x, float y, float charW, float charH, float strokeRad,
                  float r, float g, float b, bool dropShadow = true) {
        float cx = x;
        float step = charW * 1.28f;
        for (const char* p = text; *p; ++p) {
            if (*p != ' ') {
                if (dropShadow) {
                    drawChar(*p, cx + strokeRad * 0.9f, y + strokeRad * 1.1f, charW, charH, strokeRad * 1.18f, 8, 10, 16, 0.65f);
                }
                drawChar(*p, cx, y, charW, charH, strokeRad, r, g, b, 1.0f);
            }
            cx += (*p == ' ') ? (charW * 0.75f) : step;
        }
    }
};

// ===================== SHADERS (OpenGL ES 3.0 ULTRA HD) =====================
static const char* kSceneVS = R"(#version 300 es
precision highp float;
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec2 aUV;

uniform mat4 uViewProj;
uniform mat4 uModel;
uniform vec2 uUVScale;
uniform vec2 uUVOffset;

out vec3 vWorldPos;
out vec3 vNormal;
out vec2 vUV;

void main() {
    vec4 wp = uModel * vec4(aPos, 1.0);
    vWorldPos = wp.xyz;
    vNormal = normalize(mat3(uModel) * aNormal);
    vUV = aUV * uUVScale + uUVOffset;
    gl_Position = uViewProj * wp;
}
)";

static const char* kSceneFS = R"(#version 300 es
precision highp float;
in vec3 vWorldPos;
in vec3 vNormal;
in vec2 vUV;

uniform sampler2D uTex;
uniform vec3 uColor;
uniform vec3 uEmissive;
uniform vec3 uCamPos;
uniform vec3 uSunDir;
uniform vec3 uSunColor;
uniform vec3 uAmbSky;
uniform vec3 uAmbGround;
uniform vec3 uFogColor;
uniform float uFogDensity;
uniform vec4 uMatProps; // x = shininess, y = fresnelReflectivity, z = microDetail, w = unlitBillboardBoost
uniform vec3 uHeadlightPos;
uniform float uHeadlightStrength;
uniform float uWetness;

out vec4 FragColor;

// Fast procedural micro-grain for crisp up-close surface sharpness
float microHash(vec2 p) {
    return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453);
}

// ACES Filmic Tone Mapping for rich, punchy cinema-grade contrast
vec3 acesToneMap(vec3 x) {
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}

void main() {
    vec4 texCol = texture(uTex, vUV);
    vec3 baseColor = texCol.rgb * uColor;

    vec3 N = normalize(vNormal);
    vec3 L = normalize(uSunDir);
    vec3 V = normalize(uCamPos - vWorldPos);

    // Subtle crisp micro-detail normal & albedo grain for asphalt/concrete (no blurry plastic look)
    if (uMatProps.z > 0.01) {
        vec2 dp = floor(vUV * 260.0);
        float g1 = microHash(dp) - 0.5;
        float g2 = microHash(dp + vec2(19.3, 47.1)) - 0.5;
        baseColor *= (1.0 + g1 * 0.09 * uMatProps.z);
        N = normalize(N + vec3(g1, 0.0, g2) * 0.08 * uMatProps.z);
    }

    vec3 H = normalize(L + V);

    // Hemisphere ambient lighting
    float hemi = N.y * 0.5 + 0.5;
    vec3 ambient = mix(uAmbGround, uAmbSky, hemi);

    // Direct sun/moon key light + subtle back-fill rim light for 3D crispness
    float diff = max(dot(N, L), 0.0);
    float rimFill = max(dot(N, normalize(vec3(-L.x, 0.35, -L.z))), 0.0) * 0.18;
    vec3 keyLight = uSunColor * diff + uAmbSky * rimFill;

    // Sharp GGX-inspired specular highlight + Schlick Fresnel environment reflection
    float specPow = max(uMatProps.x, 6.0);
    float normEnergy = (specPow + 8.0) / 36.0;
    float spec = pow(max(dot(N, H), 0.0), specPow) * uMatProps.y * normEnergy * 0.52;
    float fresnel = pow(1.0 - max(dot(N, V), 0.0), 4.0) * uMatProps.y * 0.68;

    vec3 R = reflect(-V, N);
    float skyGrad = clamp(R.y * 0.5 + 0.5, 0.0, 1.0);
    vec3 envReflect = mix(uFogColor * 0.85, uAmbSky * 1.75, skyGrad);

    // Wet road colored neon reflection streaks from city & LED billboards during rain
    if (uWetness > 0.05 && N.y > 0.75) {
        float streak = sin(vWorldPos.x * 1.4) * cos(vWorldPos.z * 0.12) * 0.5 + 0.5;
        vec3 cityBounce = mix(vec3(0.95, 0.65, 0.30), vec3(0.20, 0.72, 1.0), streak);
        envReflect += cityBounce * uWetness * 0.30 * fresnel;
    }

    vec3 lit = baseColor * (ambient + keyLight) + uSunColor * spec + envReflect * fresnel;

    // Dynamic Dual Player Headlight Beams
    if (uHeadlightStrength > 0.01) {
        vec3 toFrag = vWorldPos - uHeadlightPos;
        float fwd = -toFrag.z;
        if (fwd > 0.4 && fwd < 88.0) {
            float spread = max(1.45, fwd * 0.24);
            float latL = abs(toFrag.x + 0.66) / spread;
            float latR = abs(toFrag.x - 0.66) / spread;
            float beam = max(exp(-latL * latL * 2.4), exp(-latR * latR * 2.4));
            float vert = exp(-pow((vWorldPos.y - 0.65) / max(1.25, fwd * 0.13), 2.0));
            float atten = 1.0 / (1.0 + 0.0018 * fwd * fwd);
            float facing = max(dot(N, normalize(vec3(0.0, 0.35, 1.0))), 0.28);
            lit += baseColor * vec3(1.0, 0.97, 0.86) * beam * vert * atten * facing * uHeadlightStrength * 3.0;
        }
    }

    // Crisp self-lit LED Billboard / Skyscraper Windows / Streetlights emissive contribution
    lit += uEmissive * texCol.rgb * texCol.a;
    if (uMatProps.w > 0.01) {
        // Ensures HD billboards stay vivid, ultra-sharp, and readable day & night
        lit = mix(lit, baseColor * (1.12 + uMatProps.w * 0.35), clamp(uMatProps.w, 0.0, 0.88));
    }

    // Smooth atmospheric depth fog
    float dist = length(uCamPos - vWorldPos);
    float fogFactor = 1.0 - exp(-pow(dist * uFogDensity, 1.60));
    fogFactor = clamp(fogFactor, 0.0, 1.0);
    vec3 finalColor = mix(lit, uFogColor, fogFactor);

    // ACES Filmic Tone Mapping + slight crisp saturation boost
    finalColor = acesToneMap(finalColor * 1.06);
    float luma = dot(finalColor, vec3(0.299, 0.587, 0.114));
    finalColor = mix(vec3(luma), finalColor, 1.08);
    finalColor = pow(clamp(finalColor, 0.0, 1.0), vec3(1.0 / 1.04));

    FragColor = vec4(finalColor, 1.0);
}
)";

static const char* kShadowVS = R"(#version 300 es
precision highp float;
layout(location = 0) in vec2 aPos;
uniform mat4 uViewProj;
uniform mat4 uModel;
out vec2 vUV;
void main() {
    vUV = aPos;
    vec4 wp = uModel * vec4(aPos.x - 0.5, 0.0, aPos.y - 0.5, 1.0);
    gl_Position = uViewProj * wp;
}
)";

static const char* kShadowFS = R"(#version 300 es
precision highp float;
in vec2 vUV;
uniform float uAlpha;
out vec4 FragColor;
void main() {
    vec2 d = (vUV - vec2(0.5)) * 2.0;
    float r = length(d * vec2(1.05, 0.96));
    float a = smoothstep(1.0, 0.25, r) * uAlpha;
    FragColor = vec4(0.02, 0.02, 0.04, a);
}
)";

static const char* kSkyVS = R"(#version 300 es
precision highp float;
layout(location = 0) in vec2 aPos;
out vec2 vNDC;
void main() {
    vNDC = aPos;
    gl_Position = vec4(aPos, 0.9999, 1.0);
}
)";

static const char* kSkyFS = R"(#version 300 es
precision highp float;
in vec2 vNDC;
uniform float uAspect;
uniform float uNightFactor;
uniform float uSunsetFactor;
uniform float uCloudFactor;
uniform float uLightning;
uniform float uTime;
out vec4 FragColor;

float hash21(vec2 p) {
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}

void main() {
    float t = clamp(vNDC.y * 0.5 + 0.5, 0.0, 1.0);

    vec3 dayHor = vec3(0.84, 0.87, 0.92);
    vec3 dayMid = vec3(0.32, 0.60, 0.90);
    vec3 dayZen = vec3(0.08, 0.24, 0.56);
    vec3 daySky = mix(mix(dayHor, dayMid, smoothstep(0.38, 0.68, t)), dayZen, smoothstep(0.62, 1.0, t));

    vec3 sunHor = vec3(0.98, 0.45, 0.20);
    vec3 sunMid = vec3(0.58, 0.28, 0.48);
    vec3 sunZen = vec3(0.12, 0.13, 0.34);
    vec3 sunsetSky = mix(mix(sunHor, sunMid, smoothstep(0.38, 0.68, t)), sunZen, smoothstep(0.62, 1.0, t));

    vec3 ngtHor = vec3(0.07, 0.10, 0.19);
    vec3 ngtMid = vec3(0.02, 0.04, 0.11);
    vec3 ngtZen = vec3(0.01, 0.015, 0.05);
    vec3 nightSky = mix(mix(ngtHor, ngtMid, smoothstep(0.38, 0.68, t)), ngtZen, smoothstep(0.62, 1.0, t));

    vec3 sky = mix(daySky, sunsetSky, uSunsetFactor);
    sky = mix(sky, nightSky, uNightFactor);

    vec2 p = vec2(vNDC.x * uAspect, vNDC.y);
    float skyClear = 1.0 - uCloudFactor * 0.90;

    float sunVisibility = (1.0 - uNightFactor) * skyClear;
    if (sunVisibility > 0.01) {
        vec2 sunPos = vec2(0.42, mix(0.44, 0.08, uSunsetFactor));
        float d = length(p - vec2(sunPos.x * uAspect, sunPos.y));
        vec3 sunCol = mix(vec3(1.0, 0.86, 0.58), vec3(1.0, 0.48, 0.22), uSunsetFactor);
        sky += sunCol * exp(-d * 3.8) * 0.58 * sunVisibility;
        sky += vec3(1.0, 0.97, 0.90) * smoothstep(0.080, 0.042, d) * sunVisibility;
    }

    float moonVisibility = uNightFactor * skyClear;
    if (moonVisibility > 0.01) {
        vec2 moonPos = vec2(-0.36 * uAspect, 0.50);
        float dm = length(p - moonPos);
        sky += vec3(0.45, 0.60, 0.88) * exp(-dm * 5.2) * 0.35 * moonVisibility;
        sky += vec3(0.94, 0.96, 1.0) * smoothstep(0.055, 0.036, dm) * moonVisibility;

        if (vNDC.y > 0.05) {
            vec2 grid = floor(vec2(vNDC.x * 85.0 * uAspect, vNDC.y * 85.0));
            float r = hash21(grid);
            if (r > 0.986) {
                float twinkle = 0.65 + 0.35 * sin(uTime * 3.5 + r * 90.0);
                sky += vec3(0.86, 0.92, 1.0) * twinkle * smoothstep(0.05, 0.35, vNDC.y) * moonVisibility;
            }
        }
    }

    float cloudA = sin(vNDC.x * 5.2 + uTime * 0.09) * cos(vNDC.y * 9.5 - uTime * 0.04) * 0.5 + 0.5;
    float cloudB = sin(vNDC.x * 11.0 - uTime * 0.14 + 2.1) * cos(vNDC.y * 16.0) * 0.5 + 0.5;
    float cloudPattern = cloudA * 0.65 + cloudB * 0.35;

    vec3 fairCloudCol = mix(vec3(0.96, 0.97, 0.99), vec3(0.98, 0.65, 0.45), uSunsetFactor);
    sky = mix(sky, fairCloudCol, cloudPattern * 0.18 * (1.0 - uNightFactor) * (1.0 - uCloudFactor));

    vec3 overcastCol = mix(vec3(0.35, 0.39, 0.46), vec3(0.04, 0.06, 0.10), uNightFactor);
    overcastCol = mix(overcastCol, vec3(0.42, 0.28, 0.28), uSunsetFactor * 0.55);
    sky = mix(sky, overcastCol * (0.78 + 0.34 * cloudPattern), uCloudFactor * 0.86);

    sky += vec3(0.75, 0.84, 1.0) * uLightning * (0.55 + 0.45 * cloudPattern);

    FragColor = vec4(sky, 1.0);
}
)";

static const char* kRainVS = R"(#version 300 es
precision highp float;
layout(location = 0) in vec3 aPos;
layout(location = 1) in float aAlpha;
uniform mat4 uViewProj;
out float vAlpha;
void main() {
    vAlpha = aAlpha;
    gl_Position = uViewProj * vec4(aPos, 1.0);
}
)";

static const char* kRainFS = R"(#version 300 es
precision highp float;
in float vAlpha;
uniform vec4 uRainColor;
out vec4 FragColor;
void main() {
    FragColor = vec4(uRainColor.rgb, uRainColor.a * vAlpha);
}
)";

static const char* kHudVS = R"(#version 300 es
precision highp float;
layout(location = 0) in vec2 aPos;
uniform vec4 uRect;
void main() {
    vec2 pos = uRect.xy + aPos * uRect.zw;
    vec2 ndc = pos * 2.0 - 1.0;
    gl_Position = vec4(ndc, 0.0, 1.0);
}
)";

static const char* kHudFS = R"(#version 300 es
precision highp float;
uniform vec4 uColor;
out vec4 FragColor;
void main() {
    FragColor = uColor;
}
)";

// ===================== GAME STRUCTURES =====================
enum WeatherPhase {
    WEATHER_CLEAR = 0,
    WEATHER_CLOUDY = 1,
    WEATHER_DRIZZLE = 2,
    WEATHER_HEAVY_RAIN = 3,
    WEATHER_SUBSIDING = 4
};

struct TrafficCar {
    float x;
    float z;
    float speed;
    int lane;
    int type; // 0=sedan, 1=SUV, 2=truck
    Vec3 color;
    bool passed;
    float honkReact;
};

struct FlyoverCar {
    float z;
    float laneOffset;
    float speed;
    Vec3 color;
};

struct RainDrop {
    float x, y, z;
    float fallSpeed;
};

struct TouchPoint {
    int32_t id;
    float nx;
    float ny;
};

struct AudioState {
    std::atomic<bool> active{false};
    std::atomic<float> speed{26.0f};
    std::atomic<bool> boosting{false};
    std::atomic<bool> braking{false};
    std::atomic<bool> horn{false};
    std::atomic<bool> gameOver{false};
    std::atomic<float> rainLevel{0.0f};
    std::atomic<float> sfxWhoosh{0.0f};
    std::atomic<float> sfxCrash{0.0f};
    std::atomic<float> sfxThunder{0.0f};

    float sampleRate = 48000.0f;
    float engPhase1 = 0.0f;
    float engPhase2 = 0.0f;
    float turboPhase = 0.0f;
    float hornPhase1 = 0.0f;
    float hornPhase2 = 0.0f;
    float lpNoise = 0.0f;
    float thunderLP = 0.0f;
    uint32_t noiseRng = 987654321u;
};

struct Engine {
    android_app* app = nullptr;
    EGLDisplay display = EGL_NO_DISPLAY;
    EGLSurface surface = EGL_NO_SURFACE;
    EGLContext context = EGL_NO_CONTEXT;
    AAudioStream* audioStream = nullptr;
    AudioState audio;

    int width = 1280;
    int height = 720;
    bool animating = false;
    bool glReady = false;
    float maxAnisotropy = 1.0f;

    // Programs
    GLuint progScene = 0;
    GLuint progShadow = 0;
    GLuint progSky = 0;
    GLuint progRain = 0;
    GLuint progHud = 0;

    // Scene Uniforms
    GLint uViewProj = -1, uModel = -1, uUVScale = -1, uUVOffset = -1;
    GLint uTex = -1, uColor = -1, uEmissive = -1, uCamPos = -1;
    GLint uSunDir = -1, uSunColor = -1, uAmbSky = -1, uAmbGround = -1;
    GLint uFogColor = -1, uFogDensity = -1, uMatProps = -1;
    GLint uHeadlightPos = -1, uHeadlightStrength = -1, uWetness = -1;

    // Shadow Uniforms
    GLint uShadViewProj = -1, uShadModel = -1, uShadAlpha = -1;

    // Sky Uniforms
    GLint uSkyAspect = -1, uSkyNight = -1, uSkySunset = -1;
    GLint uSkyCloud = -1, uSkyLightning = -1, uSkyTime = -1;

    // Rain Uniforms
    GLint uRainViewProj = -1, uRainColor = -1;

    // HUD Uniforms
    GLint uHudRect = -1, uHudColor = -1;

    // Geometry VAOs
    GLuint vaoBox = 0, vboBox = 0;
    GLuint vaoWheel = 0, vboWheel = 0;
    int wheelVertCount = 0;
    GLuint vaoQuad = 0, vboQuad = 0;
    GLuint vaoSky = 0, vboSky = 0;
    GLuint vaoRain = 0, vboRain = 0;

    // Ultra-HD Procedural Textures
    GLuint texWhite = 0;
    GLuint texAsphalt = 0;
    GLuint texConcrete = 0;
    GLuint texBuilding[3] = {0, 0, 0};
    GLuint texBillboard[4] = {0, 0, 0, 0};
    GLuint texRoadSign = 0;

    // Input state
    std::vector<TouchPoint> touches;
    bool btnLeft = false;
    bool btnRight = false;
    bool btnGas = false;
    bool btnBrake = false;
    bool btnHorn = false;
    bool tapRestart = false;

    // 100% Automatic Time-of-Day & Natural Weather Cycle
    float timeOfDay = 0.12f;
    float nightFactor = 0.0f;
    float sunsetFactor = 0.0f;

    WeatherPhase weatherPhase = WEATHER_CLEAR;
    float weatherElapsed = 0.0f;
    float weatherDuration = 18.0f;
    float cloudFactor = 0.0f;
    float rainFactor = 0.0f;
    float wetness = 0.0f;
    float lightningFlash = 0.0f;
    float nextLightningIn = 6.0f;

    // Gameplay State
    float elapsed = 0.0f;
    float worldDist = 0.0f;
    float playerX = 1.9f;
    float playerVX = 0.0f;
    float playerRoll = 0.0f;
    float speed = 28.0f;
    float nitro = 1.0f;
    float wheelSpin = 0.0f;
    float score = 0.0f;
    float nearMissFlash = 0.0f;
    int combo = 0;
    float shakeTime = 0.0f;
    bool gameOver = false;
    uint32_t rngState = 133791u;

    std::vector<TrafficCar> traffic;
    std::vector<FlyoverCar> flyoverTraffic;
    std::vector<RainDrop> rainDrops;
    std::vector<float> rainVertBuf;

    double lastTime = 0.0;
};

static constexpr float LANE_X[4] = {-5.7f, -1.9f, 1.9f, 5.7f};
static constexpr float ROAD_HALF_W = 8.0f;
static constexpr int NUM_RAINDROPS = 280;

static double nowSeconds() {
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}

static float nextRand(Engine& e) {
    e.rngState = e.rngState * 1664525u + 1013904223u;
    return (e.rngState >> 8) * (1.0f / 16777216.0f);
}

// ===================== PURE C++ AAUDIO SYNTHESIZER =====================
static aaudio_data_callback_result_t audioCallback(
        AAudioStream* /*stream*/, void* userData, void* audioData, int32_t numFrames) {
    auto* a = static_cast<AudioState*>(userData);
    auto* out = static_cast<float*>(audioData);

    if (!a->active.load(std::memory_order_relaxed)) {
        std::memset(out, 0, sizeof(float) * (size_t)numFrames);
        return AAUDIO_CALLBACK_RESULT_CONTINUE;
    }

    float spd = a->speed.load(std::memory_order_relaxed);
    bool boost = a->boosting.load(std::memory_order_relaxed);
    bool hornOn = a->horn.load(std::memory_order_relaxed);
    bool dead = a->gameOver.load(std::memory_order_relaxed);
    float rain = a->rainLevel.load(std::memory_order_relaxed);

    float whoosh = a->sfxWhoosh.load(std::memory_order_relaxed);
    float crash  = a->sfxCrash.load(std::memory_order_relaxed);
    float thunder = a->sfxThunder.load(std::memory_order_relaxed);

    float sr = a->sampleRate;
    float invSr = 1.0f / sr;

    float kmh = spd * 3.6f;
    float gearSpan = 42.0f;
    float gearFrac = std::fmod(std::max(0.0f, kmh), gearSpan) / gearSpan;
    float rpmNorm = dead ? 0.08f : std::clamp(0.24f + gearFrac * 0.58f + (kmh / 260.0f) * 0.25f, 0.1f, 1.15f);
    float engFreq = 46.0f + rpmNorm * 145.0f;
    float turboFreq = 720.0f + rpmNorm * 950.0f;

    for (int32_t i = 0; i < numFrames; ++i) {
        float sample = 0.0f;

        a->noiseRng = a->noiseRng * 1664525u + 1013904223u;
        float white = ((int32_t)(a->noiseRng >> 9) * (1.0f / 4194304.0f)) - 1.0f;

        if (!dead || spd > 1.0f) {
            a->engPhase1 += engFreq * invSr;
            if (a->engPhase1 >= 1.0f) a->engPhase1 -= 1.0f;
            a->engPhase2 += (engFreq * 2.01f) * invSr;
            if (a->engPhase2 >= 1.0f) a->engPhase2 -= 1.0f;

            float sub = std::sin(a->engPhase1 * TWO_PI);
            float saw = (2.0f * a->engPhase1 - 1.0f);
            float harm = std::sin(a->engPhase2 * TWO_PI);
            float engVol = dead ? (spd * 0.005f) : (0.14f + (boost ? 0.06f : 0.0f));
            sample += (sub * 0.55f + saw * 0.28f + harm * 0.22f) * engVol;

            if (boost && !dead) {
                a->turboPhase += turboFreq * invSr;
                if (a->turboPhase >= 1.0f) a->turboPhase -= 1.0f;
                sample += std::sin(a->turboPhase * TWO_PI) * 0.055f + white * 0.045f;
            }
        }

        if (hornOn) {
            a->hornPhase1 += 415.0f * invSr;
            if (a->hornPhase1 >= 1.0f) a->hornPhase1 -= 1.0f;
            a->hornPhase2 += 523.0f * invSr;
            if (a->hornPhase2 >= 1.0f) a->hornPhase2 -= 1.0f;

            float h1 = std::sin(a->hornPhase1 * TWO_PI) + 0.45f * std::sin(a->hornPhase1 * 2.0f * TWO_PI)
                     + 0.20f * std::sin(a->hornPhase1 * 3.0f * TWO_PI);
            float h2 = std::sin(a->hornPhase2 * TWO_PI) + 0.45f * std::sin(a->hornPhase2 * 2.0f * TWO_PI);
            sample += (h1 * 0.55f + h2 * 0.45f) * 0.24f;
        }

        if (rain > 0.005f) {
            a->lpNoise += (white - a->lpNoise) * (0.12f + rain * 0.08f);
            float rainSig = (white * 0.32f + a->lpNoise * 0.68f);
            sample += rainSig * rain * 0.16f;
        }

        if (thunder > 0.002f) {
            a->thunderLP += (white - a->thunderLP) * 0.018f;
            sample += a->thunderLP * thunder * 1.15f;
            thunder *= 0.99993f;
        }

        if (whoosh > 0.002f) {
            float chime = std::sin((740.0f + whoosh * 420.0f) * a->engPhase2 * TWO_PI);
            sample += (white * 0.22f + chime * 0.14f) * whoosh;
            whoosh *= 0.99975f;
        }

        if (crash > 0.002f) {
            float thud = std::sin(crash * 240.0f) * crash;
            sample += (white * 0.55f + thud * 0.65f) * crash * 0.75f;
            crash *= 0.99988f;
        }

        out[i] = std::tanh(sample * 1.15f) * 0.85f;
    }

    a->sfxWhoosh.store(whoosh < 0.002f ? 0.0f : whoosh, std::memory_order_relaxed);
    a->sfxCrash.store(crash < 0.002f ? 0.0f : crash, std::memory_order_relaxed);
    a->sfxThunder.store(thunder < 0.002f ? 0.0f : thunder, std::memory_order_relaxed);
    return AAUDIO_CALLBACK_RESULT_CONTINUE;
}

static void startAudio(Engine& e) {
    if (e.audioStream != nullptr) {
        e.audio.active.store(true);
        AAudioStream_requestStart(e.audioStream);
        return;
    }
    AAudioStreamBuilder* builder = nullptr;
    if (AAudio_createStreamBuilder(&builder) != AAUDIO_OK || !builder) return;
    AAudioStreamBuilder_setDirection(builder, AAUDIO_DIRECTION_OUTPUT);
    AAudioStreamBuilder_setFormat(builder, AAUDIO_FORMAT_PCM_FLOAT);
    AAudioStreamBuilder_setChannelCount(builder, 1);
    AAudioStreamBuilder_setPerformanceMode(builder, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
    AAudioStreamBuilder_setDataCallback(builder, audioCallback, &e.audio);

    aaudio_result_t res = AAudioStreamBuilder_openStream(builder, &e.audioStream);
    AAudioStreamBuilder_delete(builder);

    if (res == AAUDIO_OK && e.audioStream) {
        int32_t sr = AAudioStream_getSampleRate(e.audioStream);
        e.audio.sampleRate = (sr > 8000) ? (float)sr : 48000.0f;
        e.audio.active.store(true);
        AAudioStream_requestStart(e.audioStream);
    } else {
        e.audioStream = nullptr;
    }
}

static void stopAudio(Engine& e) {
    e.audio.active.store(false);
    if (e.audioStream != nullptr) {
        AAudioStream_requestStop(e.audioStream);
        AAudioStream_close(e.audioStream);
        e.audioStream = nullptr;
    }
}

// ===================== GL HELPERS =====================
static GLuint compileShader(GLenum type, const char* src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char buf[1024];
        glGetShaderInfoLog(s, sizeof(buf), nullptr, buf);
        LOGE("Shader compile error: %s", buf);
    }
    return s;
}

static GLuint linkProgram(const char* vs, const char* fs) {
    GLuint v = compileShader(GL_VERTEX_SHADER, vs);
    GLuint f = compileShader(GL_FRAGMENT_SHADER, fs);
    GLuint p = glCreateProgram();
    glAttachShader(p, v);
    glAttachShader(p, f);
    glLinkProgram(p);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char buf[1024];
        glGetProgramInfoLog(p, sizeof(buf), nullptr, buf);
        LOGE("Program link error: %s", buf);
    }
    glDeleteShader(v);
    glDeleteShader(f);
    return p;
}

static GLuint uploadTextureRGBA(const Engine& e, int w, int h, const std::vector<uint8_t>& data, bool clampEdge = false) {
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, data.data());
    glGenerateMipmap(GL_TEXTURE_2D);
    GLint wrap = clampEdge ? GL_CLAMP_TO_EDGE : GL_REPEAT;
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrap);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrap);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    // Anisotropic filtering prevents blurry textures on angled roads, skyscrapers & billboards!
    if (e.maxAnisotropy > 1.0f) {
        glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, std::min(e.maxAnisotropy, 16.0f));
    }
    return tex;
}

// ===================== ULTRA-HD 1024x1024 & 1024x512 TEXTURE GENERATION =====================
static void createBillboardTextures(Engine& e) {
    // 1. BILLBOARD 0: "VIR TURBO" — Sleek Racing & Automotive HD Banner (1024x512)
    {
        Canvas2D c(1024, 512);
        c.fillGradient(10, 16, 38, 128, 12, 28, true, 235);
        // Dynamic diagonal neon racing stripes & light beams
        c.drawCapsule(-40, 440, 560, 40, 32, 230, 30, 55, 0.30f);
        c.drawCapsule(80, 490, 760, 20, 14, 0, 220, 255, 0.45f);
        c.drawCapsule(160, 510, 860, 30, 6, 255, 255, 255, 0.55f);
        c.fillCircle(760, 255, 220, 0, 195, 255, 0.22f, true);
        c.fillCircle(280, 250, 200, 255, 40, 70, 0.18f, true);

        // Sleek vector sports car graphic on right side
        c.fillRoundedRect(540, 280, 400, 72, 26, 225, 28, 42, 1.0f);
        c.fillRoundedRect(620, 225, 220, 64, 24, 18, 26, 44, 1.0f);
        c.drawCapsule(645, 238, 825, 238, 5, 110, 210, 255, 0.85f);
        // Glowing headlights & tail light bar
        c.fillCircle(560, 308, 24, 160, 240, 255, 0.75f, true);
        c.fillCircle(560, 308, 9, 255, 255, 255, 1.0f);
        c.drawCapsule(900, 305, 938, 305, 7, 255, 35, 35, 1.0f);
        // Alloy wheels
        c.fillCircle(635, 352, 42, 18, 20, 24, 1.0f);
        c.strokeRing(635, 352, 26, 9, 220, 228, 240, 1.0f);
        c.fillCircle(855, 352, 42, 18, 20, 24, 1.0f);
        c.strokeRing(855, 352, 26, 9, 220, 228, 240, 1.0f);

        // Top badge & razor-sharp HD headline
        c.fillRoundedRect(58, 52, 195, 58, 12, 0, 205, 255, 0.95f);
        c.drawText("GT 2026", 82, 68, 18, 28, 3.2f, 8, 14, 28, false);
        c.drawText("VIR TURBO", 58, 152, 42, 92, 8.5f, 255, 255, 255, true);
        c.drawText("ULTRA SPEED", 62, 290, 26, 52, 5.2f, 255, 215, 75, true);
        c.fillRect(58, 372, 430, 7, 0, 225, 255, 0.95f);
        c.drawText("POWER MAX", 62, 402, 20, 38, 3.8f, 215, 232, 255, false);

        // Crisp white inner LED border
        c.fillRect(0, 0, 1024, 10, 0, 215, 255, 0.95f);
        c.fillRect(0, 502, 1024, 10, 255, 55, 75, 0.95f);
        e.texBillboard[0] = uploadTextureRGBA(e, 1024, 512, c.data, true);
    }

    // 2. BILLBOARD 1: "KOPI KOTA" — Luxury Urban Espresso HD Banner (1024x512)
    {
        Canvas2D c(1024, 512);
        c.fillGradient(42, 22, 12, 118, 66, 26, true, 235);
        // Warm golden studio bokeh circles
        c.fillCircle(780, 256, 240, 245, 175, 70, 0.22f, true);
        c.fillCircle(200, 120, 120, 255, 195, 95, 0.14f, true);
        c.fillCircle(910, 110, 68, 255, 210, 120, 0.18f, true);
        c.fillCircle(620, 410, 54, 255, 185, 85, 0.16f, true);

        // Luxury Coffee Cup & Saucer Illustration on right
        c.fillRoundedRect(640, 388, 290, 22, 10, 238, 224, 202, 1.0f);
        c.fillRoundedRect(692, 222, 186, 168, 34, 246, 238, 226, 1.0f);
        c.fillRoundedRect(706, 232, 158, 24, 10, 74, 38, 16, 1.0f); // Espresso crema
        c.strokeRing(885, 298, 42, 16, 242, 232, 218, 1.0f);        // Cup handle
        c.fillRoundedRect(710, 274, 150, 74, 12, 212, 154, 58, 0.92f); // Gold label band
        c.drawText("HD", 748, 292, 28, 38, 4.8f, 42, 20, 10, false);
        // Smooth aromatic steam curls
        c.drawCapsule(742, 195, 760, 145, 7, 255, 240, 210, 0.65f);
        c.drawCapsule(760, 145, 740, 100, 6, 255, 240, 210, 0.45f);
        c.drawCapsule(792, 192, 814, 136, 8, 255, 240, 210, 0.72f);
        c.drawCapsule(814, 136, 794, 88,  6, 255, 240, 210, 0.45f);
        c.drawCapsule(838, 198, 852, 152, 6, 255, 240, 210, 0.55f);

        // Crisp Gold Frame & Headline
        c.fillRect(28, 28, 968, 6, 235, 182, 78, 0.85f);
        c.fillRect(28, 478, 968, 6, 235, 182, 78, 0.85f);
        c.drawText("KOPI KOTA", 66, 98, 44, 96, 8.8f, 255, 238, 198, true);
        c.fillRoundedRect(66, 232, 468, 72, 16, 224, 162, 54, 0.96f);
        c.drawText("AROMA ASLI", 92, 250, 30, 38, 4.6f, 36, 18, 8, false);
        c.drawText("100% ARABIKA", 68, 344, 28, 56, 5.2f, 255, 212, 128, true);
        e.texBillboard[1] = uploadTextureRGBA(e, 1024, 512, c.data, true);
    }

    // 3. BILLBOARD 2: "NEXUS 5G" — Flagship Smartphone / Tech HD Banner (1024x512)
    {
        Canvas2D c(1024, 512);
        c.fillGradient(18, 12, 58, 10, 122, 182, true, 240);
        // Futuristic concentric 5G wave rings
        c.strokeRing(790, 256, 175, 6, 85, 240, 255, 0.45f);
        c.strokeRing(790, 256, 225, 4, 180, 110, 255, 0.35f);
        c.fillCircle(790, 256, 200, 40, 220, 255, 0.20f, true);

        // Sleek Flagship Smartphone Graphic on right
        c.fillRoundedRect(690, 56, 200, 400, 28, 205, 218, 235, 1.0f);   // Titanium frame
        c.fillRoundedRect(700, 66, 180, 380, 22, 12, 18, 34, 1.0f);      // OLED bezel
        c.fillRoundedRect(708, 76, 164, 360, 16, 24, 96, 210, 1.0f);     // Vibrant screen
        c.fillCircle(790, 215, 78, 255, 65, 195, 0.72f, true);           // Wallpaper aurora 1
        c.fillCircle(760, 315, 72, 0, 240, 255, 0.72f, true);            // Wallpaper aurora 2
        c.fillRoundedRect(756, 84, 68, 14, 7, 10, 14, 22, 1.0f);         // Dynamic island
        c.drawText("5G", 748, 220, 34, 66, 6.2f, 255, 255, 255, true);

        // Bold Tech Typography
        c.fillRoundedRect(60, 54, 240, 56, 28, 165, 65, 255, 0.95f);
        c.drawText("PRO MAX", 92, 68, 20, 28, 3.4f, 255, 255, 255, false);
        c.drawText("NEXUS 5G", 60, 148, 46, 98, 9.0f, 255, 255, 255, true);
        c.drawText("SUPER CEPAT", 62, 286, 30, 58, 5.6f, 95, 245, 255, true);
        c.drawCapsule(64, 382, 580, 382, 5, 195, 105, 255, 0.95f);
        c.drawText("ULTRA HD CAMERA", 64, 412, 21, 38, 3.6f, 230, 242, 255, false);
        e.texBillboard[2] = uploadTextureRGBA(e, 1024, 512, c.data, true);
    }

    // 4. BILLBOARD 3: "VIR AUTO EV" — Modern Clean Electric Mobility Banner (1024x512)
    {
        Canvas2D c(1024, 512);
        c.fillGradient(8, 56, 76, 18, 152, 138, true, 235);
        c.fillCircle(790, 256, 220, 120, 255, 220, 0.22f, true);
        // Clean geometric skyline accent at bottom
        c.fillRect(0, 415, 1024, 97, 8, 32, 46, 0.82f);
        c.fillRect(620, 355, 42, 65, 12, 48, 66, 0.9f);
        c.fillRect(674, 315, 52, 105, 14, 56, 76, 0.9f);
        c.fillRect(740, 340, 46, 80, 12, 48, 66, 0.9f);
        c.fillRect(890, 320, 58, 100, 14, 56, 76, 0.9f);

        // Glowing Electric Emblem on right
        c.strokeRing(795, 235, 124, 16, 255, 255, 255, 0.96f);
        c.strokeRing(795, 235, 102, 6, 105, 255, 215, 0.92f);
        // Lightning bolt icon
        c.drawCapsule(815, 148, 760, 236, 12, 255, 235, 85, 1.0f);
        c.drawCapsule(760, 236, 822, 236, 12, 255, 235, 85, 1.0f);
        c.drawCapsule(822, 236, 772, 324, 12, 255, 235, 85, 1.0f);

        // Crisp Clean Typography
        c.drawText("VIR AUTO", 62, 86, 48, 100, 9.2f, 255, 255, 255, true);
        c.drawText("MASA DEPAN", 64, 224, 34, 62, 6.0f, 150, 255, 218, true);
        c.fillRoundedRect(64, 318, 420, 62, 14, 255, 255, 255, 0.95f);
        c.drawText("ELECTRIC EV", 90, 332, 24, 36, 4.2f, 10, 66, 82, false);
        c.drawText("JAKARTA HIGHWAY 3D", 64, 444, 22, 36, 3.6f, 200, 248, 238, false);
        e.texBillboard[3] = uploadTextureRGBA(e, 1024, 512, c.data, true);
    }

    // 5. OVERHEAD HIGHWAY GANTRY SIGN (1024x256) — Crisp Indonesian Toll Road Sign
    {
        Canvas2D c(1024, 256);
        c.fillGradient(10, 106, 56, 8, 86, 46, false, 180);
        // Crisp white double highway border
        c.fillRect(10, 10, 1004, 10, 245, 248, 246, 1.0f);
        c.fillRect(10, 236, 1004, 10, 245, 248, 246, 1.0f);
        c.fillRect(10, 10, 10, 236, 245, 248, 246, 1.0f);
        c.fillRect(1004, 10, 10, 236, 245, 248, 246, 1.0f);
        // Center vertical divider
        c.fillRect(508, 28, 8, 200, 245, 248, 246, 0.95f);

        // Left destination: PUSAT KOTA
        c.drawText("PUSAT KOTA", 46, 46, 32, 64, 6.2f, 255, 255, 255, true);
        // Downward lane arrows
        for (int a = 0; a < 2; ++a) {
            float ax = 155.0f + a * 185.0f;
            c.drawCapsule(ax, 138, ax, 206, 7.5f, 255, 255, 255, 1.0f);
            c.drawCapsule(ax - 24, 180, ax, 208, 7.5f, 255, 255, 255, 1.0f);
            c.drawCapsule(ax + 24, 180, ax, 208, 7.5f, 255, 255, 255, 1.0f);
        }

        // Right destination: TOL LAYANG / BANDARA
        c.drawText("TOL BANDARA", 548, 46, 30, 64, 6.0f, 255, 235, 95, true);
        for (int a = 0; a < 2; ++a) {
            float ax = 665.0f + a * 185.0f;
            c.drawCapsule(ax, 138, ax, 206, 7.5f, 255, 235, 95, 1.0f);
            c.drawCapsule(ax - 24, 180, ax, 208, 7.5f, 255, 235, 95, 1.0f);
            c.drawCapsule(ax + 24, 180, ax, 208, 7.5f, 255, 235, 95, 1.0f);
        }

        e.texRoadSign = uploadTextureRGBA(e, 1024, 256, c.data, true);
    }
}

static void createProceduralTextures(Engine& e) {
    // 1. Pure White 1x1 (alpha=255 for emissive lights)
    std::vector<uint8_t> white = {255, 255, 255, 255};
    e.texWhite = uploadTextureRGBA(e, 1, 1, white);

    // 2. ULTRA-HD 1024x1024 4-Lane Asphalt Road (razor-sharp aggregate + crisp road markings)
    {
        const int W = 1024, H = 1024;
        std::vector<uint8_t> img((size_t)W * H * 4);
        for (int y = 0; y < H; ++y) {
            float v = y / (float)H;
            int y4 = y >> 2;
            int y16 = y >> 4;
            for (int x = 0; x < W; ++x) {
                float u = x / (float)W;
                int x4 = x >> 2;
                int x16 = x >> 4;

                // Multi-scale crisp asphalt mineral grain (no muddy blur)
                uint32_t hFine = hash32((uint32_t)(x * 733 + y * 1997));
                uint32_t hMed  = hash32((uint32_t)(x4 * 313 + y4 * 617));
                uint32_t hCoar = hash32((uint32_t)(x16 * 151 + y16 * 409));

                float fine  = ((hFine & 255) / 255.0f - 0.5f) * 32.0f;
                float med   = ((hMed  & 255) / 255.0f - 0.5f) * 14.0f;
                float coar  = ((hCoar & 255) / 255.0f - 0.5f) * 10.0f;
                float speck = ((hFine & 0x3FFu) > 995u) ? 26.0f : 0.0f; // Crisp tiny quartz glint

                float base = 42.0f + fine + med + coar + speck;

                // Subtle darker polished rubber tire tracks per lane
                float lanePos = std::fmod(u * 4.0f, 1.0f);
                float d1 = (lanePos - 0.29f) * 9.5f;
                float d2 = (lanePos - 0.71f) * 9.5f;
                float track = std::exp(-d1 * d1) + std::exp(-d2 * d2);
                base -= track * 9.5f;

                float r = base, g = base + 0.5f, b = base + 3.0f;
                uint8_t glintAlpha = 0;

                // Crisp solid outer yellow shoulder markings with soft anti-aliased edge
                float edgeL = std::clamp((0.030f - u) * 340.0f, 0.0f, 1.0f);
                float edgeR = std::clamp((u - 0.970f) * 340.0f, 0.0f, 1.0f);
                float yellowLine = std::max(edgeL, edgeR);
                if (yellowLine > 0.01f) {
                    float paintGrain = fine * 0.35f;
                    r = r * (1.0f - yellowLine) + (236.0f + paintGrain) * yellowLine;
                    g = g * (1.0f - yellowLine) + (186.0f + paintGrain) * yellowLine;
                    b = b * (1.0f - yellowLine) + (32.0f) * yellowLine;
                }

                // Crisp center double-dashed line at u = 0.50
                float centerDist = std::fabs(u - 0.50f);
                if (centerDist < 0.013f && v < 0.62f) {
                    float aa = std::clamp((0.0115f - centerDist) * 450.0f, 0.0f, 1.0f);
                    float gap = (std::fabs(centerDist) < 0.0028f) ? 0.0f : 1.0f;
                    float wMask = aa * gap;
                    r = r * (1.0f - wMask) + 242.0f * wMask;
                    g = g * (1.0f - wMask) + 242.0f * wMask;
                    b = b * (1.0f - wMask) + 236.0f * wMask;
                }

                // Crisp lane dividers at u = 0.25 and u = 0.75
                float dLane = std::min(std::fabs(u - 0.25f), std::fabs(u - 0.75f));
                if (dLane < 0.0095f && v < 0.40f) {
                    float wMask = std::clamp((0.0082f - dLane) * 520.0f, 0.0f, 1.0f);
                    r = r * (1.0f - wMask) + 238.0f * wMask;
                    g = g * (1.0f - wMask) + 240.0f * wMask;
                    b = b * (1.0f - wMask) + 245.0f * wMask;
                }

                // Highway glowing reflector studs ("Mata Kucing") between dashes
                if (dLane < 0.0055f && v > 0.68f && v < 0.71f) {
                    r = 255.0f; g = 248.0f; b = 215.0f;
                    glintAlpha = 220;
                }

                size_t idx = ((size_t)y * W + x) * 4;
                img[idx + 0] = (uint8_t)std::clamp(r, 0.0f, 255.0f);
                img[idx + 1] = (uint8_t)std::clamp(g, 0.0f, 255.0f);
                img[idx + 2] = (uint8_t)std::clamp(b, 0.0f, 255.0f);
                img[idx + 3] = glintAlpha;
            }
        }
        e.texAsphalt = uploadTextureRGBA(e, W, H, img);
    }

    // 3. ULTRA-HD 1024x1024 Precast Architectural Concrete (Flyover girders, pillars, sidewalks)
    {
        const int W = 1024, H = 1024;
        std::vector<uint8_t> img((size_t)W * H * 4);
        for (int y = 0; y < H; ++y) {
            int panelY = y % 256;
            bool hSeam = (panelY < 4 || panelY > 253);
            bool hBevel = (panelY >= 4 && panelY < 8);
            for (int x = 0; x < W; ++x) {
                int panelX = x % 256;
                bool vSeam = (panelX < 3 || panelX > 253);
                float fine = ((hash32((uint32_t)(x * 419 + y * 911)) & 255) / 255.0f - 0.5f) * 20.0f;
                float blot = ((hash32((uint32_t)((x >> 4) * 193 + (y >> 4) * 353)) & 255) / 255.0f - 0.5f) * 18.0f;
                float streak = ((hash32((uint32_t)(x >> 2)) & 255) / 255.0f - 0.5f) * 8.0f;

                float c = 162.0f + fine + blot + streak;
                if (hSeam || vSeam) c -= 34.0f;
                else if (hBevel) c += 14.0f;

                // Formwork tie-rod holes in corners of precast concrete slabs
                int bx = std::min(std::abs(panelX - 36), std::abs(panelX - 220));
                int by = std::min(std::abs(panelY - 40), std::abs(panelY - 216));
                if (bx * bx + by * by < 22) c -= 42.0f;

                size_t idx = ((size_t)y * W + x) * 4;
                img[idx + 0] = (uint8_t)std::clamp(c, 0.0f, 255.0f);
                img[idx + 1] = (uint8_t)std::clamp(c - 1.5f, 0.0f, 255.0f);
                img[idx + 2] = (uint8_t)std::clamp(c - 5.0f, 0.0f, 255.0f);
                img[idx + 3] = 0;
            }
        }
        e.texConcrete = uploadTextureRGBA(e, W, H, img);
    }

    // 4. THREE DISTINCT ULTRA-HD 1024x1024 SKYSCRAPER FACADE TEXTURES
    // Style 0: Crisp Modern Glass Curtain-Wall Office Tower
    {
        const int W = 1024, H = 1024;
        std::vector<uint8_t> img((size_t)W * H * 4);
        const int cols = 8, rows = 16;
        const int cw = W / cols, ch = H / rows;
        for (int y = 0; y < H; ++y) {
            int cy = y / ch, ly = y % ch;
            for (int x = 0; x < W; ++x) {
                int cx = x / cw, lx = x % cw;
                bool outerMullion = (lx < 6 || lx >= cw - 6);
                bool spandrel = (ly < 12 || ly >= ch - 6);
                bool innerCross = (std::abs(lx - cw / 2) < 2);
                float r, g, b;
                uint8_t glow = 0;

                if (outerMullion || spandrel) {
                    float brushed = ((hash32((uint32_t)(x * 17 + y * 5)) & 31) - 15) * 0.45f;
                    float bevel = (ly == 12 || lx == 6) ? 24.0f : ((ly == ch - 7) ? -18.0f : 0.0f);
                    r = 152.0f + brushed + bevel;
                    g = 160.0f + brushed + bevel;
                    b = 172.0f + brushed + bevel;
                } else {
                    float rnd = hashFloat((uint32_t)(cx * 79 + cy * 211 + 31));
                    float gradY = (float)(ly - 12) / (float)(ch - 18);
                    float diagReflect = std::sin((x * 0.012f + y * 0.008f)) * 12.0f;

                    if (rnd > 0.60f) {
                        // Crisp lit office interior with ceiling lamp strip & Venetian blinds
                        float ceilingLight = (ly > ch - 18) ? 28.0f : 0.0f;
                        float warm = (rnd > 0.80f) ? 1.0f : 0.0f;
                        r = (warm > 0.5f ? 245.0f : 210.0f) - gradY * 36.0f + ceilingLight;
                        g = (warm > 0.5f ? 215.0f : 228.0f) - gradY * 32.0f + ceilingLight;
                        b = (warm > 0.5f ? 158.0f : 244.0f) - gradY * 22.0f + ceilingLight;
                        glow = (rnd > 0.78f) ? 255 : 195;
                        // Subtle desk/silhouette in lower quarter
                        if (gradY < 0.25f && ((lx + cx * 19) % 34) < 12) {
                            r *= 0.62f; g *= 0.62f; b *= 0.65f;
                            glow = (uint8_t)(glow * 0.45f);
                        }
                    } else if (rnd > 0.30f) {
                        // Sharp sky-reflecting sapphire glass
                        r = 76.0f + gradY * 58.0f + diagReflect;
                        g = 122.0f + gradY * 68.0f + diagReflect;
                        b = 168.0f + gradY * 64.0f + diagReflect;
                        glow = 16;
                    } else {
                        // Deep dark architectural mirror glass
                        r = 34.0f + gradY * 34.0f + diagReflect * 0.6f;
                        g = 52.0f + gradY * 44.0f + diagReflect * 0.6f;
                        b = 78.0f + gradY * 50.0f + diagReflect * 0.6f;
                        glow = 0;
                    }
                    // Crisp horizontal Venetian blind lines & slim center mullion
                    if ((ly % 6) == 0) { r *= 0.91f; g *= 0.91f; b *= 0.93f; }
                    if (innerCross) { r *= 0.55f; g *= 0.58f; b *= 0.62f; glow = 0; }
                }

                size_t idx = ((size_t)y * W + x) * 4;
                img[idx + 0] = (uint8_t)std::clamp(r, 0.0f, 255.0f);
                img[idx + 1] = (uint8_t)std::clamp(g, 0.0f, 255.0f);
                img[idx + 2] = (uint8_t)std::clamp(b, 0.0f, 255.0f);
                img[idx + 3] = glow;
            }
        }
        e.texBuilding[0] = uploadTextureRGBA(e, W, H, img);
    }

    // Style 1: Luxury Concrete & Balcony High-Rise Residential Tower
    {
        const int W = 1024, H = 1024;
        std::vector<uint8_t> img((size_t)W * H * 4);
        const int cols = 6, rows = 14;
        const int cw = W / cols, ch = H / rows;
        for (int y = 0; y < H; ++y) {
            int cy = y / ch, ly = y % ch;
            for (int x = 0; x < W; ++x) {
                int cx = x / cw, lx = x % cw;
                bool pillar = (lx < 16 || lx >= cw - 16);
                bool slab = (ly < 16 || ly >= ch - 8);
                bool rail = (ly >= 16 && ly < 28 && ((lx % 10) < 3 || ly > 24));
                float r, g, b;
                uint8_t glow = 0;

                if (pillar || slab) {
                    float n = ((hash32((uint32_t)(x * 97 + y * 241)) & 63) - 31) * 0.35f;
                    float ao = (ly == 16 || ly == ch - 9) ? -24.0f : 0.0f;
                    r = 196.0f + n + ao;
                    g = 192.0f + n + ao;
                    b = 184.0f + n + ao;
                } else {
                    float rnd = hashFloat((uint32_t)(cx * 113 + cy * 307 + 71));
                    float gradY = (float)(ly - 16) / (float)(ch - 24);
                    if (rnd > 0.56f) {
                        // Warm cozy apartment glow
                        r = 248.0f - gradY * 26.0f;
                        g = 198.0f - gradY * 32.0f;
                        b = 132.0f - gradY * 28.0f;
                        glow = (rnd > 0.74f) ? 255 : 185;
                    } else {
                        // Deep recessed tinted glass balcony doors
                        r = 38.0f + gradY * 32.0f;
                        g = 52.0f + gradY * 38.0f;
                        b = 68.0f + gradY * 42.0f;
                        glow = 0;
                    }
                    if (rail) {
                        r = 72.0f; g = 76.0f; b = 82.0f; glow = 0;
                    }
                }
                size_t idx = ((size_t)y * W + x) * 4;
                img[idx + 0] = (uint8_t)std::clamp(r, 0.0f, 255.0f);
                img[idx + 1] = (uint8_t)std::clamp(g, 0.0f, 255.0f);
                img[idx + 2] = (uint8_t)std::clamp(b, 0.0f, 255.0f);
                img[idx + 3] = glow;
            }
        }
        e.texBuilding[1] = uploadTextureRGBA(e, W, H, img);
    }

    // Style 2: Sleek Emerald/Sapphire Corporate Skyscraper with Vertical LED Accent Fins
    {
        const int W = 1024, H = 1024;
        std::vector<uint8_t> img((size_t)W * H * 4);
        const int cols = 10, rows = 18;
        const int cw = W / cols, ch = H / rows;
        for (int y = 0; y < H; ++y) {
            int cy = y / ch, ly = y % ch;
            for (int x = 0; x < W; ++x) {
                int cx = x / cw, lx = x % cw;
                bool ledFin = (cx == 0 && lx < 5) || (cx == cols - 1 && lx >= cw - 5);
                bool mullion = (lx < 4 || lx >= cw - 4 || ly < 7 || ly >= ch - 4);
                float r, g, b;
                uint8_t glow = 0;

                if (ledFin) {
                    r = 120.0f; g = 232.0f; b = 255.0f;
                    glow = 255;
                } else if (mullion) {
                    r = 88.0f; g = 98.0f; b = 112.0f;
                } else {
                    float rnd = hashFloat((uint32_t)(cx * 157 + cy * 389 + 11));
                    float grad = (float)ly / (float)ch;
                    if (rnd > 0.64f) {
                        r = 215.0f - grad * 25.0f;
                        g = 232.0f - grad * 22.0f;
                        b = 248.0f - grad * 15.0f;
                        glow = 230;
                    } else {
                        r = 32.0f + grad * 48.0f;
                        g = 78.0f + grad * 66.0f;
                        b = 98.0f + grad * 74.0f;
                        glow = 12;
                    }
                }
                size_t idx = ((size_t)y * W + x) * 4;
                img[idx + 0] = (uint8_t)std::clamp(r, 0.0f, 255.0f);
                img[idx + 1] = (uint8_t)std::clamp(g, 0.0f, 255.0f);
                img[idx + 2] = (uint8_t)std::clamp(b, 0.0f, 255.0f);
                img[idx + 3] = glow;
            }
        }
        e.texBuilding[2] = uploadTextureRGBA(e, W, H, img);
    }

    // 5. Generate all 4 Ultra-HD Billboards + Overhead Toll Gantry Sign
    createBillboardTextures(e);
}

// ===================== 3D MESH CREATION =====================
static void createMeshes(Engine& e) {
    static const float boxVerts[] = {
        // Front (+Z) -> facing camera: u=0..1 left-to-right, v=0..1 bottom-to-top
        -0.5f,-0.5f, 0.5f,  0,0,1,  0,0,   0.5f,-0.5f, 0.5f,  0,0,1,  1,0,   0.5f, 0.5f, 0.5f,  0,0,1,  1,1,
        -0.5f,-0.5f, 0.5f,  0,0,1,  0,0,   0.5f, 0.5f, 0.5f,  0,0,1,  1,1,  -0.5f, 0.5f, 0.5f,  0,0,1,  0,1,
        // Back (-Z)
         0.5f,-0.5f,-0.5f,  0,0,-1, 0,0,  -0.5f,-0.5f,-0.5f,  0,0,-1, 1,0,  -0.5f, 0.5f,-0.5f,  0,0,-1, 1,1,
         0.5f,-0.5f,-0.5f,  0,0,-1, 0,0,  -0.5f, 0.5f,-0.5f,  0,0,-1, 1,1,   0.5f, 0.5f,-0.5f,  0,0,-1, 0,1,
        // Right (+X)
         0.5f,-0.5f, 0.5f,  1,0,0,  0,0,   0.5f,-0.5f,-0.5f,  1,0,0,  1,0,   0.5f, 0.5f,-0.5f,  1,0,0,  1,1,
         0.5f,-0.5f, 0.5f,  1,0,0,  0,0,   0.5f, 0.5f,-0.5f,  1,0,0,  1,1,   0.5f, 0.5f, 0.5f,  1,0,0,  0,1,
        // Left (-X)
        -0.5f,-0.5f,-0.5f, -1,0,0,  0,0,  -0.5f,-0.5f, 0.5f, -1,0,0,  1,0,  -0.5f, 0.5f, 0.5f, -1,0,0,  1,1,
        -0.5f,-0.5f,-0.5f, -1,0,0,  0,0,  -0.5f, 0.5f, 0.5f, -1,0,0,  1,1,  -0.5f, 0.5f,-0.5f, -1,0,0,  0,1,
        // Top (+Y)
        -0.5f, 0.5f, 0.5f,  0,1,0,  0,0,   0.5f, 0.5f, 0.5f,  0,1,0,  1,0,   0.5f, 0.5f,-0.5f,  0,1,0,  1,1,
        -0.5f, 0.5f, 0.5f,  0,1,0,  0,0,   0.5f, 0.5f,-0.5f,  0,1,0,  1,1,  -0.5f, 0.5f,-0.5f,  0,1,0,  0,1,
        // Bottom (-Y)
        -0.5f,-0.5f,-0.5f,  0,-1,0, 0,0,   0.5f,-0.5f,-0.5f,  0,-1,0, 1,0,   0.5f,-0.5f, 0.5f,  0,-1,0, 1,1,
        -0.5f,-0.5f,-0.5f,  0,-1,0, 0,0,   0.5f,-0.5f, 0.5f,  0,-1,0, 1,1,  -0.5f,-0.5f, 0.5f,  0,-1,0, 0,1,
    };

    glGenVertexArrays(1, &e.vaoBox);
    glGenBuffers(1, &e.vboBox);
    glBindVertexArray(e.vaoBox);
    glBindBuffer(GL_ARRAY_BUFFER, e.vboBox);
    glBufferData(GL_ARRAY_BUFFER, sizeof(boxVerts), boxVerts, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 8 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 8 * sizeof(float), (void*)(3 * sizeof(float)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, 8 * sizeof(float), (void*)(6 * sizeof(float)));

    // High-segment smooth 3D Wheels (24 segments)
    std::vector<float> wv;
    const int segs = 24;
    auto pushV = [&](float px, float py, float pz, float nx, float ny, float nz) {
        wv.insert(wv.end(), {px, py, pz, nx, ny, nz, 0.5f, 0.5f});
    };
    for (int i = 0; i < segs; ++i) {
        float a0 = (i / (float)segs) * TWO_PI;
        float a1 = ((i + 1) / (float)segs) * TWO_PI;
        float c0 = std::cos(a0), s0 = std::sin(a0);
        float c1 = std::cos(a1), s1 = std::sin(a1);
        float r = 0.5f;
        pushV(-0.5f, c0 * r, s0 * r, 0, c0, s0);
        pushV( 0.5f, c0 * r, s0 * r, 0, c0, s0);
        pushV( 0.5f, c1 * r, s1 * r, 0, c1, s1);
        pushV(-0.5f, c0 * r, s0 * r, 0, c0, s0);
        pushV( 0.5f, c1 * r, s1 * r, 0, c1, s1);
        pushV(-0.5f, c1 * r, s1 * r, 0, c1, s1);
        pushV(0.5f, 0, 0, 1, 0, 0);
        pushV(0.5f, c1 * r, s1 * r, 1, 0, 0);
        pushV(0.5f, c0 * r, s0 * r, 1, 0, 0);
        pushV(-0.5f, 0, 0, -1, 0, 0);
        pushV(-0.5f, c0 * r, s0 * r, -1, 0, 0);
        pushV(-0.5f, c1 * r, s1 * r, -1, 0, 0);
    }
    e.wheelVertCount = (int)(wv.size() / 8);
    glGenVertexArrays(1, &e.vaoWheel);
    glGenBuffers(1, &e.vboWheel);
    glBindVertexArray(e.vaoWheel);
    glBindBuffer(GL_ARRAY_BUFFER, e.vboWheel);
    glBufferData(GL_ARRAY_BUFFER, wv.size() * sizeof(float), wv.data(), GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 8 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 8 * sizeof(float), (void*)(3 * sizeof(float)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, 8 * sizeof(float), (void*)(6 * sizeof(float)));

    static const float quadVerts[] = {0,0, 1,0, 1,1, 0,0, 1,1, 0,1};
    glGenVertexArrays(1, &e.vaoQuad);
    glGenBuffers(1, &e.vboQuad);
    glBindVertexArray(e.vaoQuad);
    glBindBuffer(GL_ARRAY_BUFFER, e.vboQuad);
    glBufferData(GL_ARRAY_BUFFER, sizeof(quadVerts), quadVerts, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), (void*)0);

    static const float skyVerts[] = {-1,-1, 1,-1, 1,1, -1,-1, 1,1, -1,1};
    glGenVertexArrays(1, &e.vaoSky);
    glGenBuffers(1, &e.vboSky);
    glBindVertexArray(e.vaoSky);
    glBindBuffer(GL_ARRAY_BUFFER, e.vboSky);
    glBufferData(GL_ARRAY_BUFFER, sizeof(skyVerts), skyVerts, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), (void*)0);

    e.rainVertBuf.resize((size_t)NUM_RAINDROPS * 6 * 4, 0.0f);
    glGenVertexArrays(1, &e.vaoRain);
    glGenBuffers(1, &e.vboRain);
    glBindVertexArray(e.vaoRain);
    glBindBuffer(GL_ARRAY_BUFFER, e.vboRain);
    glBufferData(GL_ARRAY_BUFFER, e.rainVertBuf.size() * sizeof(float), nullptr, GL_DYNAMIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 1, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)(3 * sizeof(float)));

    glBindVertexArray(0);
}

// ===================== GAME LOGIC =====================
static void resetGame(Engine& e) {
    e.worldDist = 0.0f;
    e.playerX = LANE_X[2];
    e.playerVX = 0.0f;
    e.playerRoll = 0.0f;
    e.speed = 26.0f;
    e.nitro = 1.0f;
    e.score = 0.0f;
    e.combo = 0;
    e.nearMissFlash = 0.0f;
    e.shakeTime = 0.0f;
    e.gameOver = false;
    e.tapRestart = false;

    static const Vec3 palette[] = {
        {0.88f, 0.90f, 0.92f}, {0.13f, 0.15f, 0.19f}, {0.76f, 0.12f, 0.14f},
        {0.12f, 0.34f, 0.72f}, {0.56f, 0.60f, 0.65f}, {0.88f, 0.64f, 0.10f},
        {0.10f, 0.50f, 0.38f}
    };

    e.traffic.clear();
    for (int i = 0; i < 14; ++i) {
        TrafficCar c{};
        c.lane = (int)(nextRand(e) * 4.0f) % 4;
        c.x = LANE_X[c.lane];
        c.z = -45.0f - i * 24.0f - nextRand(e) * 10.0f;
        float r = nextRand(e);
        c.type = (r < 0.55f) ? 0 : (r < 0.82f ? 1 : 2);
        c.speed = (c.type == 2) ? (14.0f + nextRand(e) * 4.0f) : (18.0f + nextRand(e) * 11.0f);
        c.color = palette[(int)(nextRand(e) * 7.0f) % 7];
        c.passed = false;
        c.honkReact = 0.0f;
        e.traffic.push_back(c);
    }

    e.flyoverTraffic.clear();
    for (int i = 0; i < 10; ++i) {
        FlyoverCar fc{};
        fc.z = -30.0f - i * 32.0f;
        fc.laneOffset = (i % 2 == 0) ? -2.2f : 2.2f;
        fc.speed = (i % 2 == 0) ? 22.0f : -20.0f;
        fc.color = palette[i % 7];
        e.flyoverTraffic.push_back(fc);
    }

    if (e.rainDrops.empty()) {
        e.rainDrops.resize(NUM_RAINDROPS);
        for (auto& d : e.rainDrops) {
            d.x = (nextRand(e) - 0.5f) * 34.0f;
            d.y = nextRand(e) * 16.0f;
            d.z = 5.0f - nextRand(e) * 58.0f;
            d.fallSpeed = 24.0f + nextRand(e) * 12.0f;
        }
    }
}

static void updateButtonsFromTouches(Engine& e) {
    e.btnLeft = e.btnRight = e.btnGas = e.btnBrake = e.btnHorn = false;
    for (const auto& t : e.touches) {
        if (t.ny < 0.34f) {
            if (t.nx < 0.165f) e.btnLeft = true;
            else if (t.nx < 0.33f) e.btnRight = true;
            else if (t.nx > 0.82f) e.btnGas = true;
            else if (t.nx > 0.66f) e.btnBrake = true;
        } else if (t.ny >= 0.34f && t.ny < 0.52f && t.nx > 0.66f && t.nx <= 0.81f) {
            e.btnHorn = true;
        }
    }
}

// ===================== 100% AUTOMATIC WEATHER & DAY-NIGHT CYCLE =====================
static void advanceWeatherPhase(Engine& e) {
    e.weatherElapsed = 0.0f;
    switch (e.weatherPhase) {
        case WEATHER_CLEAR:
            e.weatherPhase = WEATHER_CLOUDY;
            e.weatherDuration = 7.0f + nextRand(e) * 4.5f;
            break;
        case WEATHER_CLOUDY:
            e.weatherPhase = WEATHER_DRIZZLE;
            e.weatherDuration = 8.0f + nextRand(e) * 4.5f;
            break;
        case WEATHER_DRIZZLE:
            e.weatherPhase = WEATHER_HEAVY_RAIN;
            e.weatherDuration = 16.0f + nextRand(e) * 9.0f;
            e.nextLightningIn = 3.0f + nextRand(e) * 4.0f;
            break;
        case WEATHER_HEAVY_RAIN:
            e.weatherPhase = WEATHER_SUBSIDING;
            e.weatherDuration = 9.0f + nextRand(e) * 4.5f;
            break;
        case WEATHER_SUBSIDING:
        default:
            e.weatherPhase = WEATHER_CLEAR;
            e.weatherDuration = 16.0f + nextRand(e) * 10.0f;
            break;
    }
}

static void updateEnvironment(Engine& e, float dt) {
    e.elapsed += dt;

    e.timeOfDay = std::fmod(e.timeOfDay + dt / 80.0f, 1.0f);
    float targetNight = 0.0f;
    float targetSunset = 0.0f;
    if (e.timeOfDay < 0.36f) {
        targetNight = 0.0f; targetSunset = 0.0f;
    } else if (e.timeOfDay < 0.50f) {
        float p = (e.timeOfDay - 0.36f) / 0.14f;
        targetSunset = std::sin(p * PI);
        targetNight = std::clamp((p - 0.35f) / 0.65f, 0.0f, 1.0f);
    } else if (e.timeOfDay < 0.86f) {
        targetNight = 1.0f; targetSunset = 0.0f;
    } else {
        float p = (e.timeOfDay - 0.86f) / 0.14f;
        targetSunset = std::sin(p * PI) * 0.75f;
        targetNight = 1.0f - p;
    }
    e.nightFactor  += (targetNight  - e.nightFactor)  * std::min(1.0f, dt * 1.6f);
    e.sunsetFactor += (targetSunset - e.sunsetFactor) * std::min(1.0f, dt * 1.6f);

    e.weatherElapsed += dt;
    if (e.weatherElapsed >= e.weatherDuration) {
        advanceWeatherPhase(e);
    }

    float targetCloud = 0.0f;
    float targetRain  = 0.0f;
    switch (e.weatherPhase) {
        case WEATHER_CLEAR:      targetCloud = 0.0f;  targetRain = 0.0f;  break;
        case WEATHER_CLOUDY:     targetCloud = 0.72f; targetRain = 0.0f;  break;
        case WEATHER_DRIZZLE:    targetCloud = 0.90f; targetRain = 0.36f; break;
        case WEATHER_HEAVY_RAIN: targetCloud = 1.0f;  targetRain = 1.0f;  break;
        case WEATHER_SUBSIDING: {
            float prog = std::clamp(e.weatherElapsed / std::max(1.0f, e.weatherDuration), 0.0f, 1.0f);
            targetCloud = 0.78f * (1.0f - prog * 0.75f);
            targetRain  = 0.42f * (1.0f - prog);
            break;
        }
    }

    e.cloudFactor += (targetCloud - e.cloudFactor) * std::min(1.0f, dt * 0.45f);
    e.rainFactor  += (targetRain  - e.rainFactor)  * std::min(1.0f, dt * 0.55f);
    if (e.rainFactor < 0.004f && targetRain <= 0.0f) e.rainFactor = 0.0f;

    if (e.rainFactor > 0.08f) {
        float wetTarget = std::clamp(e.rainFactor * 1.25f, 0.0f, 1.0f);
        e.wetness += (wetTarget - e.wetness) * std::min(1.0f, dt * 0.50f);
    } else {
        e.wetness = std::max(0.0f, e.wetness - dt * 0.055f);
    }

    e.lightningFlash = std::max(0.0f, e.lightningFlash - dt * 3.8f);
    if (e.rainFactor > 0.72f) {
        e.nextLightningIn -= dt;
        if (e.nextLightningIn <= 0.0f) {
            e.lightningFlash = 1.0f;
            e.audio.sfxThunder.store(0.88f, std::memory_order_relaxed);
            e.nextLightningIn = 6.5f + nextRand(e) * 9.5f;
        }
    }

    if (e.rainFactor > 0.015f) {
        float fallBoost = 0.75f + e.rainFactor * 0.45f;
        for (auto& d : e.rainDrops) {
            d.y -= d.fallSpeed * fallBoost * dt;
            d.z += e.speed * dt * 0.92f;
            if (d.y < 0.0f || d.z > 8.0f) {
                d.x = e.playerX + (nextRand(e) - 0.5f) * 30.0f;
                d.y = 11.0f + nextRand(e) * 8.0f;
                d.z = 4.0f - nextRand(e) * 52.0f;
            }
        }
    }
}

static void updateGame(Engine& e, float dt) {
    updateEnvironment(e, dt);

    if (e.gameOver) {
        e.speed = std::max(0.0f, e.speed - 35.0f * dt);
        e.shakeTime = std::max(0.0f, e.shakeTime - dt);
        e.audio.speed.store(e.speed, std::memory_order_relaxed);
        e.audio.boosting.store(false, std::memory_order_relaxed);
        e.audio.horn.store(false, std::memory_order_relaxed);
        e.audio.gameOver.store(true, std::memory_order_relaxed);
        e.audio.rainLevel.store(e.rainFactor, std::memory_order_relaxed);
        if (e.tapRestart) resetGame(e);
        return;
    }

    float targetMaxSpeed = 52.0f;
    bool usingNitro = false;
    if (e.btnGas && e.nitro > 0.05f) {
        targetMaxSpeed = 74.0f;
        e.nitro = std::max(0.0f, e.nitro - 0.28f * dt);
        usingNitro = true;
    } else {
        e.nitro = std::min(1.0f, e.nitro + 0.08f * dt);
    }

    float brakePower = 38.0f - e.wetness * 6.0f;
    if (e.btnBrake) {
        e.speed = std::max(14.0f, e.speed - brakePower * dt);
    } else if (usingNitro) {
        e.speed += (targetMaxSpeed - e.speed) * std::min(1.0f, 3.2f * dt);
    } else {
        float cruise = e.btnGas ? 56.0f : 42.0f;
        e.speed += (cruise - e.speed) * std::min(1.0f, 1.4f * dt);
    }

    float steerInput = 0.0f;
    if (e.btnLeft) steerInput -= 1.0f;
    if (e.btnRight) steerInput += 1.0f;

    float steerSpeed = 11.5f;
    float grip = 12.0f - e.wetness * 2.8f;
    float targetVX = steerInput * steerSpeed;
    e.playerVX += (targetVX - e.playerVX) * std::min(1.0f, grip * dt);
    e.playerX += e.playerVX * dt;
    e.playerX = std::clamp(e.playerX, -ROAD_HALF_W + 1.25f, ROAD_HALF_W - 1.25f);

    float targetRoll = -e.playerVX * 0.011f;
    e.playerRoll += (targetRoll - e.playerRoll) * std::min(1.0f, 10.0f * dt);

    e.worldDist += e.speed * dt;
    e.wheelSpin += (e.speed / 0.36f) * dt;
    e.score += e.speed * dt * (usingNitro ? 2.2f : 1.0f);
    e.nearMissFlash = std::max(0.0f, e.nearMissFlash - dt * 1.8f);
    e.shakeTime = std::max(0.0f, e.shakeTime - dt);

    for (auto& c : e.traffic) {
        c.z += (e.speed - c.speed) * dt;
        c.honkReact = std::max(0.0f, c.honkReact - dt * 2.0f);

        if (e.btnHorn && c.z < -4.0f && c.z > -38.0f && std::fabs(c.x - e.playerX) < 1.8f) {
            c.honkReact = 1.0f;
        }

        float halfW = (c.type == 2) ? 1.18f : 0.95f;
        float halfL = (c.type == 2) ? 3.50f : 2.15f;
        float dx = std::fabs(e.playerX - c.x);
        float dz = std::fabs(c.z);

        if (dx < (0.88f + halfW) && dz < (2.05f + halfL)) {
            e.gameOver = true;
            e.shakeTime = 0.45f;
            e.tapRestart = false;
            e.audio.sfxCrash.store(1.0f, std::memory_order_relaxed);
            return;
        }

        if (!c.passed && c.z > 2.2f) {
            c.passed = true;
            if (dx < (halfW + 2.35f) && e.speed > 32.0f) {
                e.combo++;
                e.score += 150.0f + e.combo * 45.0f;
                e.nitro = std::min(1.0f, e.nitro + 0.22f);
                e.nearMissFlash = 1.0f;
                e.audio.sfxWhoosh.store(0.95f, std::memory_order_relaxed);
            } else {
                e.combo = 0;
            }
        }

        if (c.z > 28.0f) {
            c.passed = false;
            c.honkReact = 0.0f;
            float furthestZ = -260.0f;
            for (const auto& other : e.traffic) {
                if (other.z < furthestZ) furthestZ = other.z;
            }
            c.lane = (int)(nextRand(e) * 4.0f) % 4;
            c.x = LANE_X[c.lane];
            c.z = std::min(-250.0f, furthestZ - 18.0f - nextRand(e) * 20.0f);
            float r = nextRand(e);
            c.type = (r < 0.55f) ? 0 : (r < 0.82f ? 1 : 2);
            c.speed = (c.type == 2) ? (14.0f + nextRand(e) * 4.0f) : (18.0f + nextRand(e) * 12.0f);
        }
    }

    for (auto& fc : e.flyoverTraffic) {
        fc.z += (e.speed - fc.speed) * dt;
        if (fc.z > 40.0f) fc.z -= 340.0f;
        if (fc.z < -310.0f) fc.z += 340.0f;
    }

    e.audio.speed.store(e.speed, std::memory_order_relaxed);
    e.audio.boosting.store(usingNitro, std::memory_order_relaxed);
    e.audio.braking.store(e.btnBrake, std::memory_order_relaxed);
    e.audio.horn.store(e.btnHorn, std::memory_order_relaxed);
    e.audio.gameOver.store(false, std::memory_order_relaxed);
    e.audio.rainLevel.store(e.rainFactor, std::memory_order_relaxed);
}

// ===================== 3D RENDERING HELPERS =====================
static void drawBox(Engine& e, const Mat4& model, GLuint tex,
                    const Vec3& color, const Vec3& emissive,
                    float uvX, float uvY, float offX, float offY,
                    float shininess, float fresnel,
                    float microDetail = 0.0f, float billboardBoost = 0.0f) {
    glBindTexture(GL_TEXTURE_2D, tex);
    glUniformMatrix4fv(e.uModel, 1, GL_FALSE, model.m);
    glUniform3f(e.uColor, color.x, color.y, color.z);
    glUniform3f(e.uEmissive, emissive.x, emissive.y, emissive.z);
    glUniform2f(e.uUVScale, uvX, uvY);
    glUniform2f(e.uUVOffset, offX, offY);
    glUniform4f(e.uMatProps, shininess, fresnel, microDetail, billboardBoost);
    glBindVertexArray(e.vaoBox);
    glDrawArrays(GL_TRIANGLES, 0, 36);
}

static void drawWheel(Engine& e, const Mat4& model, const Vec3& color) {
    glBindTexture(GL_TEXTURE_2D, e.texWhite);
    glUniformMatrix4fv(e.uModel, 1, GL_FALSE, model.m);
    glUniform3f(e.uColor, color.x, color.y, color.z);
    glUniform3f(e.uEmissive, 0, 0, 0);
    glUniform2f(e.uUVScale, 1, 1);
    glUniform2f(e.uUVOffset, 0, 0);
    glUniform4f(e.uMatProps, 32.0f, 0.30f, 0.0f, 0.0f);
    glBindVertexArray(e.vaoWheel);
    glDrawArrays(GL_TRIANGLES, 0, e.wheelVertCount);
}

// Crisp HD Steel-Truss LED Billboard structure along the highway
static void drawHighwayBillboard(Engine& e, const Mat4& root, float bw, float bh,
                                 GLuint adTex, float poleHeight) {
    // Support steel monopole column (if roadside)
    if (poleHeight > 0.1f) {
        drawBox(e, root * Mat4::translate(0.0f, -bh * 0.5f - poleHeight * 0.5f, -0.35f)
                        * Mat4::scale(0.62f, poleHeight, 0.62f),
                e.texConcrete, Vec3(0.28f, 0.31f, 0.36f), {0,0,0}, 1, 2, 0, 0, 48.0f, 0.45f, 0.3f);
        // Concrete pedestal base
        drawBox(e, root * Mat4::translate(0.0f, -bh * 0.5f - poleHeight + 0.45f, -0.35f)
                        * Mat4::scale(1.45f, 0.90f, 1.45f),
                e.texConcrete, Vec3(0.65f, 0.67f, 0.69f), {0,0,0}, 1, 1, 0, 0, 14.0f, 0.12f, 0.4f);
    }

    // Metallic dark outer casing / structural frame bezel
    drawBox(e, root * Mat4::translate(0.0f, 0.0f, -0.18f) * Mat4::scale(bw + 0.38f, bh + 0.38f, 0.34f),
            e.texWhite, Vec3(0.14f, 0.16f, 0.20f), {0,0,0}, 1, 1, 0, 0, 64.0f, 0.55f);

    // Top spotlight arms + glowing LED floodlights at night/dusk
    float spotPower = 0.20f + e.nightFactor * 2.4f + e.sunsetFactor * 1.0f + e.cloudFactor * 0.6f;
    Vec3 spotGlow = Vec3(1.0f, 0.95f, 0.85f) * spotPower;
    for (int s = -1; s <= 1; s += 2) {
        float sx = s * (bw * 0.30f);
        drawBox(e, root * Mat4::translate(sx, bh * 0.5f + 0.22f, 0.28f) * Mat4::scale(0.12f, 0.10f, 0.72f),
                e.texWhite, Vec3(0.22f, 0.24f, 0.28f), {0,0,0}, 1, 1, 0, 0, 48.0f, 0.4f);
        drawBox(e, root * Mat4::translate(sx, bh * 0.5f + 0.18f, 0.62f) * Mat4::scale(0.46f, 0.12f, 0.18f),
                e.texWhite, Vec3(1.0f, 0.98f, 0.92f), spotGlow, 1, 1, 0, 0, 24.0f, 0.2f);
    }

    // Razor-sharp HD LED Artwork Screen (front +Z face carries exact 1024x512 HD art)
    float ledEmissive = 0.28f + e.nightFactor * 0.92f + e.sunsetFactor * 0.45f + e.cloudFactor * 0.30f;
    float unlitBoost  = 0.52f + e.nightFactor * 0.32f;
    drawBox(e, root * Mat4::translate(0.0f, 0.0f, 0.02f) * Mat4::scale(bw, bh, 0.08f),
            adTex, Vec3(1.0f, 1.0f, 1.0f), Vec3(ledEmissive, ledEmissive, ledEmissive),
            1.0f, 1.0f, 0.0f, 0.0f, 96.0f, 0.32f, 0.0f, unlitBoost);
}

static void drawDetailedVehicle(Engine& e, const Mat4& root, const Vec3& bodyColor,
                                int type, bool isPlayer, bool braking) {
    float headMult = 1.0f + e.nightFactor * 2.6f + e.cloudFactor * 0.55f + e.rainFactor * 0.45f;
    float tailMult = (braking ? 3.2f : 1.05f) + e.nightFactor * 1.5f + e.rainFactor * 0.4f;
    float wetShine = 96.0f + e.wetness * 64.0f;
    float wetFresnel = 0.80f + e.wetness * 0.18f;

    if (type == 2) {
        // Detailed Cargo Truck / Box Van
        drawBox(e, root * Mat4::translate(0, 1.62f, 0.40f) * Mat4::scale(2.38f, 2.38f, 5.25f),
                e.texWhite, Vec3(0.92f, 0.93f, 0.95f), {0,0,0}, 1,1,0,0, 42.0f + e.wetness * 48.0f, 0.42f + e.wetness * 0.25f);
        // Side cargo stripe
        drawBox(e, root * Mat4::translate(0, 1.65f, 0.40f) * Mat4::scale(2.41f, 0.34f, 5.10f),
                e.texWhite, bodyColor, {0,0,0}, 1,1,0,0, 56.0f, 0.45f);
        drawBox(e, root * Mat4::translate(0, 1.25f, -2.85f) * Mat4::scale(2.26f, 1.88f, 1.65f),
                e.texWhite, bodyColor, {0,0,0}, 1,1,0,0, wetShine, wetFresnel);
        drawBox(e, root * Mat4::translate(0, 1.58f, -3.68f) * Mat4::scale(2.04f, 0.88f, 0.08f),
                e.texWhite, Vec3(0.06f, 0.10f, 0.16f), {0,0,0}, 1,1,0,0, 140.0f, 0.96f);
        // Rear bumper + taillights + license plate
        drawBox(e, root * Mat4::translate(0, 0.44f, 3.04f) * Mat4::scale(2.30f, 0.24f, 0.16f),
                e.texWhite, Vec3(0.18f, 0.19f, 0.22f), {0,0,0}, 1,1,0,0, 48.0f, 0.4f);
        drawBox(e, root * Mat4::translate(-0.88f, 0.72f, 3.04f) * Mat4::scale(0.48f, 0.22f, 0.08f),
                e.texWhite, Vec3(0.98f, 0.10f, 0.10f), Vec3(1.2f, 0.05f, 0.05f) * tailMult, 1,1,0,0, 16.0f, 0.2f);
        drawBox(e, root * Mat4::translate( 0.88f, 0.72f, 3.04f) * Mat4::scale(0.48f, 0.22f, 0.08f),
                e.texWhite, Vec3(0.98f, 0.10f, 0.10f), Vec3(1.2f, 0.05f, 0.05f) * tailMult, 1,1,0,0, 16.0f, 0.2f);
        float wz[2] = {-2.2f, 1.75f};
        for (int i = 0; i < 2; ++i) {
            for (int side = -1; side <= 1; side += 2) {
                Mat4 wm = root * Mat4::translate(side * 1.15f, 0.46f, wz[i])
                               * Mat4::rotateX(-e.wheelSpin) * Mat4::scale(0.34f, 0.92f, 0.92f);
                drawWheel(e, wm, Vec3(0.08f, 0.08f, 0.09f));
            }
        }
        return;
    }

    // High-Detail Sports Car / Sedan / SUV
    float hBody = (type == 1) ? 0.78f : 0.60f;
    float hCabin = (type == 1) ? 0.72f : 0.54f;
    float lCabin = (type == 1) ? 2.65f : 2.08f;

    // Lower chassis & sculpted metallic body
    drawBox(e, root * Mat4::translate(0, 0.54f, 0) * Mat4::scale(1.94f, hBody, 4.42f),
            e.texWhite, bodyColor, {0,0,0}, 1,1,0,0, wetShine, wetFresnel);
    // Carbon lower side-skirts & rear diffuser
    drawBox(e, root * Mat4::translate(0, 0.24f, 0.02f) * Mat4::scale(1.98f, 0.16f, 4.46f),
            e.texWhite, Vec3(0.09f, 0.10f, 0.12f), {0,0,0}, 1,1,0,0, 48.0f, 0.45f);
    // Upper cabin roof
    drawBox(e, root * Mat4::translate(0, 0.54f + hBody * 0.5f + hCabin * 0.48f, 0.16f)
                    * Mat4::scale(1.56f, hCabin, lCabin),
            e.texWhite, bodyColor * 0.94f, {0,0,0}, 1,1,0,0, wetShine, wetFresnel);
    // Glossy panoramic tinted windows
    drawBox(e, root * Mat4::translate(0, 0.54f + hBody * 0.5f + hCabin * 0.45f, 0.16f)
                    * Mat4::scale(1.61f, hCabin * 0.74f, lCabin * 0.96f),
            e.texWhite, Vec3(0.05f, 0.08f, 0.14f), {0,0,0}, 1,1,0,0, 160.0f, 0.98f);

    // Side mirrors
    for (int side = -1; side <= 1; side += 2) {
        drawBox(e, root * Mat4::translate(side * 1.04f, 0.90f, -0.58f) * Mat4::scale(0.22f, 0.12f, 0.18f),
                e.texWhite, bodyColor, {0,0,0}, 1,1,0,0, wetShine, wetFresnel);
    }

    // Player sports GT wing + racing center stripe + dual chrome exhaust tips
    if (isPlayer) {
        drawBox(e, root * Mat4::translate(0, 1.06f, 2.02f) * Mat4::scale(1.86f, 0.07f, 0.34f),
                e.texWhite, Vec3(0.08f, 0.09f, 0.11f), {0,0,0}, 1,1,0,0, 88.0f, 0.72f);
        drawBox(e, root * Mat4::translate(-0.52f, 0.90f, 2.00f) * Mat4::scale(0.08f, 0.30f, 0.20f),
                e.texWhite, Vec3(0.08f, 0.09f, 0.11f), {0,0,0}, 1,1,0,0, 64.0f, 0.5f);
        drawBox(e, root * Mat4::translate( 0.52f, 0.90f, 2.00f) * Mat4::scale(0.08f, 0.30f, 0.20f),
                e.texWhite, Vec3(0.08f, 0.09f, 0.11f), {0,0,0}, 1,1,0,0, 64.0f, 0.5f);
        // Subtle twin white GT hood/roof stripe
        drawBox(e, root * Mat4::translate(-0.14f, 0.855f, -1.30f) * Mat4::scale(0.14f, 0.02f, 1.60f),
                e.texWhite, Vec3(0.96f, 0.97f, 1.0f), {0,0,0}, 1,1,0,0, 96.0f, 0.7f);
        drawBox(e, root * Mat4::translate( 0.14f, 0.855f, -1.30f) * Mat4::scale(0.14f, 0.02f, 1.60f),
                e.texWhite, Vec3(0.96f, 0.97f, 1.0f), {0,0,0}, 1,1,0,0, 96.0f, 0.7f);
    }

    // Crisp Headlights (LED projector style)
    Vec3 headGlow = Vec3(1.3f, 1.25f, 1.0f) * headMult;
    drawBox(e, root * Mat4::translate(-0.68f, 0.58f, -2.22f) * Mat4::scale(0.46f, 0.16f, 0.06f),
            e.texWhite, Vec3(1.0f, 0.98f, 0.90f), headGlow, 1,1,0,0, 32.0f, 0.4f);
    drawBox(e, root * Mat4::translate( 0.68f, 0.58f, -2.22f) * Mat4::scale(0.46f, 0.16f, 0.06f),
            e.texWhite, Vec3(1.0f, 0.98f, 0.90f), headGlow, 1,1,0,0, 32.0f, 0.4f);

    // Modern full-width LED tail light bar + white license plate
    Vec3 tailGlow = Vec3(1.25f, 0.06f, 0.05f) * tailMult;
    drawBox(e, root * Mat4::translate(-0.66f, 0.63f, 2.22f) * Mat4::scale(0.54f, 0.14f, 0.06f),
            e.texWhite, Vec3(0.98f, 0.08f, 0.08f), tailGlow, 1,1,0,0, 32.0f, 0.3f);
    drawBox(e, root * Mat4::translate( 0.66f, 0.63f, 2.22f) * Mat4::scale(0.54f, 0.14f, 0.06f),
            e.texWhite, Vec3(0.98f, 0.08f, 0.08f), tailGlow, 1,1,0,0, 32.0f, 0.3f);
    if (isPlayer) {
        drawBox(e, root * Mat4::translate(0.0f, 0.63f, 2.22f) * Mat4::scale(0.84f, 0.05f, 0.05f),
                e.texWhite, Vec3(0.98f, 0.08f, 0.08f), tailGlow * 0.85f, 1,1,0,0, 32.0f, 0.3f);
    }
    drawBox(e, root * Mat4::translate(0.0f, 0.42f, 2.22f) * Mat4::scale(0.52f, 0.16f, 0.05f),
            e.texWhite, Vec3(0.94f, 0.95f, 0.96f), Vec3(0.22f, 0.24f, 0.26f) * (0.2f + e.nightFactor), 1,1,0,0, 24.0f, 0.2f);

    // 4 Smooth Rotating Wheels + Metallic Silver Alloy Rims
    float wz[2] = {-1.40f, 1.40f};
    for (int i = 0; i < 2; ++i) {
        for (int side = -1; side <= 1; side += 2) {
            Mat4 wm = root * Mat4::translate(side * 0.95f, 0.36f, wz[i])
                           * Mat4::rotateX(-e.wheelSpin) * Mat4::scale(0.28f, 0.72f, 0.72f);
            drawWheel(e, wm, Vec3(0.07f, 0.07f, 0.08f));
            Mat4 rim = root * Mat4::translate(side * 0.99f, 0.36f, wz[i])
                            * Mat4::rotateX(-e.wheelSpin) * Mat4::scale(0.24f, 0.46f, 0.46f);
            drawWheel(e, rim, Vec3(0.82f, 0.85f, 0.90f));
        }
    }
}

static void renderVehicleShadows(Engine& e, const Mat4& vp) {
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);

    glUseProgram(e.progShadow);
    glUniformMatrix4fv(e.uShadViewProj, 1, GL_FALSE, vp.m);
    float shadowOpacity = 0.62f * (1.0f - e.nightFactor * 0.38f);
    glUniform1f(e.uShadAlpha, shadowOpacity);
    glBindVertexArray(e.vaoQuad);

    // Player contact shadow
    {
        Mat4 sm = Mat4::translate(e.playerX, 0.025f, 0.0f) * Mat4::scale(2.45f, 1.0f, 5.10f);
        glUniformMatrix4fv(e.uShadModel, 1, GL_FALSE, sm.m);
        glDrawArrays(GL_TRIANGLES, 0, 6);
    }
    // Traffic contact shadows
    for (const auto& c : e.traffic) {
        if (c.z < -220.0f || c.z > 20.0f) continue;
        float sw = (c.type == 2) ? 2.95f : 2.40f;
        float sl = (c.type == 2) ? 7.60f : 5.00f;
        Mat4 sm = Mat4::translate(c.x, 0.025f, c.z) * Mat4::scale(sw, 1.0f, sl);
        glUniformMatrix4fv(e.uShadModel, 1, GL_FALSE, sm.m);
        glDrawArrays(GL_TRIANGLES, 0, 6);
    }

    glEnable(GL_CULL_FACE);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
}

static void renderRain(Engine& e, const Mat4& vp) {
    if (e.rainFactor <= 0.015f) return;

    int activeDrops = std::clamp((int)(NUM_RAINDROPS * e.rainFactor), 4, NUM_RAINDROPS);
    float* dst = e.rainVertBuf.data();
    float streakLen = 0.85f + e.rainFactor * 0.45f + e.speed * 0.018f;
    float slantZ = e.speed * 0.025f;
    float halfW = 0.020f + e.rainFactor * 0.008f;

    for (int i = 0; i < activeDrops; ++i) {
        const auto& d = e.rainDrops[i];
        float x0 = d.x - halfW, x1 = d.x + halfW;
        float yTop = d.y + streakLen, yBot = d.y;
        float zTop = d.z - slantZ, zBot = d.z;

        *dst++ = x0; *dst++ = yBot; *dst++ = zBot; *dst++ = 0.85f;
        *dst++ = x1; *dst++ = yBot; *dst++ = zBot; *dst++ = 0.85f;
        *dst++ = x1; *dst++ = yTop; *dst++ = zTop; *dst++ = 0.10f;

        *dst++ = x0; *dst++ = yBot; *dst++ = zBot; *dst++ = 0.85f;
        *dst++ = x1; *dst++ = yTop; *dst++ = zTop; *dst++ = 0.10f;
        *dst++ = x0; *dst++ = yTop; *dst++ = zTop; *dst++ = 0.10f;
    }

    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);

    glUseProgram(e.progRain);
    glUniformMatrix4fv(e.uRainViewProj, 1, GL_FALSE, vp.m);
    float rc = 0.78f - e.nightFactor * 0.25f + e.lightningFlash * 0.35f;
    glUniform4f(e.uRainColor, rc, rc + 0.06f, 0.96f, 0.44f * e.rainFactor);

    glBindVertexArray(e.vaoRain);
    glBindBuffer(GL_ARRAY_BUFFER, e.vboRain);
    glBufferSubData(GL_ARRAY_BUFFER, 0, (GLsizeiptr)(activeDrops * 6 * 4 * sizeof(float)), e.rainVertBuf.data());
    glDrawArrays(GL_TRIANGLES, 0, activeDrops * 6);

    glEnable(GL_CULL_FACE);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
}

// ===================== 2D HUD & 7-SEGMENT DIGITS =====================
static void drawHudRect(Engine& e, float x, float y, float w, float h,
                        float r, float g, float b, float a) {
    glUniform4f(e.uHudRect, x, y, w, h);
    glUniform4f(e.uHudColor, r, g, b, a);
    glDrawArrays(GL_TRIANGLES, 0, 6);
}

static void drawDigit(Engine& e, int d, float x, float y, float w, float h,
                      float r, float g, float b, float a) {
    static const uint8_t segs[10] = {
        0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F
    };
    uint8_t m = segs[std::clamp(d, 0, 9)];
    float t = h * 0.13f;
    float hw = w * 0.22f;
    if (m & 0x01) drawHudRect(e, x, y + h - t, w, t, r, g, b, a);
    if (m & 0x02) drawHudRect(e, x + w - hw, y + h * 0.5f, hw, h * 0.5f, r, g, b, a);
    if (m & 0x04) drawHudRect(e, x + w - hw, y, hw, h * 0.5f, r, g, b, a);
    if (m & 0x08) drawHudRect(e, x, y, w, t, r, g, b, a);
    if (m & 0x10) drawHudRect(e, x, y, hw, h * 0.5f, r, g, b, a);
    if (m & 0x20) drawHudRect(e, x, y + h * 0.5f, hw, h * 0.5f, r, g, b, a);
    if (m & 0x40) drawHudRect(e, x, y + h * 0.5f - t * 0.5f, w, t, r, g, b, a);
}

static void drawNumber(Engine& e, int val, float x, float y, float digitW, float digitH,
                       float r, float g, float b, float a) {
    if (val < 0) val = 0;
    int digits[8];
    int count = 0;
    do {
        digits[count++] = val % 10;
        val /= 10;
    } while (val > 0 && count < 8);

    float cx = x;
    for (int i = count - 1; i >= 0; --i) {
        drawDigit(e, digits[i], cx, y, digitW, digitH, r, g, b, a);
        cx += digitW * 1.32f;
    }
}

static void renderHud(Engine& e) {
    glDisable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glUseProgram(e.progHud);
    glBindVertexArray(e.vaoQuad);

    drawHudRect(e, 0.025f, 0.82f, 0.20f, 0.14f, 0.05f, 0.08f, 0.12f, 0.68f);
    int kmh = (int)(e.speed * 3.6f);
    drawNumber(e, kmh, 0.042f, 0.855f, 0.028f, 0.075f, 0.18f, 0.92f, 1.0f, 0.98f);

    drawHudRect(e, 0.025f, 0.775f, 0.20f, 0.032f, 0.08f, 0.10f, 0.14f, 0.72f);
    drawHudRect(e, 0.028f, 0.780f, 0.194f * e.nitro, 0.022f, 1.0f, 0.55f, 0.10f, 0.95f);

    drawHudRect(e, 0.74f, 0.82f, 0.235f, 0.14f, 0.05f, 0.08f, 0.12f, 0.68f);
    drawNumber(e, (int)e.score, 0.758f, 0.855f, 0.024f, 0.070f, 1.0f, 0.90f, 0.28f, 0.98f);

    if (e.nearMissFlash > 0.02f) {
        drawHudRect(e, 0.39f, 0.85f, 0.22f, 0.095f, 0.10f, 0.95f, 0.45f, 0.82f * e.nearMissFlash);
        drawNumber(e, e.combo, 0.485f, 0.870f, 0.026f, 0.055f, 1.0f, 1.0f, 1.0f, e.nearMissFlash);
    }

    // Steering Buttons (Bottom-Left)
    drawHudRect(e, 0.025f, 0.05f, 0.135f, 0.24f, 1.0f, 1.0f, 1.0f, e.btnLeft ? 0.45f : 0.18f);
    drawHudRect(e, 0.180f, 0.05f, 0.135f, 0.24f, 1.0f, 1.0f, 1.0f, e.btnRight ? 0.45f : 0.18f);
    drawHudRect(e, 0.065f, 0.155f, 0.055f, 0.030f, 1, 1, 1, 0.85f);
    drawHudRect(e, 0.220f, 0.155f, 0.055f, 0.030f, 1, 1, 1, 0.85f);

    // Horn Button (Amber)
    drawHudRect(e, 0.68f, 0.35f, 0.125f, 0.135f, 1.0f, 0.76f, 0.10f, e.btnHorn ? 0.82f : 0.36f);
    drawHudRect(e, 0.715f, 0.402f, 0.022f, 0.032f, 1, 1, 1, 0.92f);
    drawHudRect(e, 0.745f, 0.388f, 0.012f, 0.060f, 1, 1, 1, 0.92f);
    drawHudRect(e, 0.764f, 0.376f, 0.012f, 0.084f, 1, 1, 1, 0.78f);

    // Brake (Red) & Gas/Nitro (Green) Pedals
    drawHudRect(e, 0.68f, 0.05f, 0.125f, 0.25f, 0.95f, 0.20f, 0.18f, e.btnBrake ? 0.68f : 0.32f);
    drawHudRect(e, 0.83f, 0.05f, 0.145f, 0.32f, 0.12f, 0.85f, 0.38f, e.btnGas ? 0.72f : 0.34f);

    if (e.gameOver) {
        drawHudRect(e, 0.0f, 0.0f, 1.0f, 1.0f, 0.55f, 0.05f, 0.05f, 0.42f);
        drawHudRect(e, 0.28f, 0.34f, 0.44f, 0.32f, 0.06f, 0.07f, 0.10f, 0.88f);
        drawNumber(e, (int)e.score, 0.36f, 0.46f, 0.038f, 0.11f, 1.0f, 0.88f, 0.22f, 1.0f);
        drawHudRect(e, 0.36f, 0.375f, 0.28f, 0.048f, 0.14f, 0.88f, 0.42f, 0.95f);
    }

    glDisable(GL_BLEND);
    glEnable(GL_DEPTH_TEST);
}

// ===================== MAIN 3D FRAME RENDER =====================
static void renderFrame(Engine& e) {
    if (!e.glReady || e.display == EGL_NO_DISPLAY) return;

    glViewport(0, 0, e.width, e.height);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    float aspect = (e.height > 0) ? (float)e.width / (float)e.height : 1.777f;

    // 1. Sky Backdrop
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glUseProgram(e.progSky);
    glUniform1f(e.uSkyAspect, aspect);
    glUniform1f(e.uSkyNight, e.nightFactor);
    glUniform1f(e.uSkySunset, e.sunsetFactor);
    glUniform1f(e.uSkyCloud, e.cloudFactor);
    glUniform1f(e.uSkyLightning, e.lightningFlash);
    glUniform1f(e.uSkyTime, e.elapsed);
    glBindVertexArray(e.vaoSky);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glDepthMask(GL_TRUE);
    glEnable(GL_DEPTH_TEST);

    // 2. Dynamic Atmosphere & Lighting
    Vec3 sunCol = lerpVec3(Vec3(1.12f, 1.00f, 0.86f), Vec3(1.18f, 0.58f, 0.30f), e.sunsetFactor);
    sunCol = lerpVec3(sunCol, Vec3(0.24f, 0.34f, 0.56f), e.nightFactor);
    sunCol = sunCol * (1.0f - e.cloudFactor * 0.50f) + Vec3(0.75f, 0.84f, 0.98f) * e.lightningFlash;

    Vec3 ambSky = lerpVec3(Vec3(0.38f, 0.48f, 0.62f), Vec3(0.44f, 0.30f, 0.36f), e.sunsetFactor);
    ambSky = lerpVec3(ambSky, Vec3(0.08f, 0.12f, 0.24f), e.nightFactor);
    ambSky = ambSky * (1.0f - e.cloudFactor * 0.30f) + Vec3(0.35f, 0.42f, 0.52f) * e.lightningFlash;

    Vec3 ambGnd = lerpVec3(Vec3(0.16f, 0.16f, 0.18f), Vec3(0.04f, 0.05f, 0.09f), e.nightFactor);

    Vec3 fogCol = lerpVec3(Vec3(0.76f, 0.82f, 0.90f), Vec3(0.80f, 0.46f, 0.34f), e.sunsetFactor);
    fogCol = lerpVec3(fogCol, Vec3(0.05f, 0.07f, 0.14f), e.nightFactor);
    Vec3 overcastFog = lerpVec3(Vec3(0.42f, 0.46f, 0.54f), Vec3(0.04f, 0.05f, 0.09f), e.nightFactor);
    fogCol = lerpVec3(fogCol, overcastFog, e.cloudFactor * 0.76f) + Vec3(0.32f, 0.38f, 0.48f) * e.lightningFlash;

    float fogDensity = 0.0038f + e.cloudFactor * 0.0018f + e.rainFactor * 0.0032f + e.nightFactor * 0.0010f;
    float headlightStrength = std::clamp(e.nightFactor * 1.20f + e.cloudFactor * 0.32f + e.rainFactor * 0.35f + e.sunsetFactor * 0.35f, 0.0f, 1.40f);

    // 3. Dynamic Chase Camera
    float speedRatio = std::clamp((e.speed - 20.0f) / 55.0f, 0.0f, 1.0f);
    float fovRad = (58.0f + speedRatio * 14.0f) * (PI / 180.0f);
    float shakeX = (e.shakeTime > 0.0f) ? std::sin(e.shakeTime * 75.0f) * 0.45f * e.shakeTime : 0.0f;
    float shakeY = (e.shakeTime > 0.0f) ? std::cos(e.shakeTime * 62.0f) * 0.35f * e.shakeTime : 0.0f;

    Vec3 camPos(e.playerX * 0.62f + shakeX, 3.25f + shakeY, 6.85f + speedRatio * 0.65f);
    Vec3 camTarget(e.playerX * 0.82f, 1.40f, -28.0f);
    Mat4 view = Mat4::lookAt(camPos, camTarget, Vec3(0, 1, 0));
    Mat4 proj = Mat4::perspective(fovRad, aspect, 0.35f, 380.0f);
    Mat4 vp = proj * view;

    glUseProgram(e.progScene);
    glUniformMatrix4fv(e.uViewProj, 1, GL_FALSE, vp.m);
    glUniform3f(e.uCamPos, camPos.x, camPos.y, camPos.z);
    glUniform3f(e.uSunDir, 0.48f, 0.58f - e.sunsetFactor * 0.34f, -0.66f);
    glUniform3f(e.uSunColor, sunCol.x, sunCol.y, sunCol.z);
    glUniform3f(e.uAmbSky, ambSky.x, ambSky.y, ambSky.z);
    glUniform3f(e.uAmbGround, ambGnd.x, ambGnd.y, ambGnd.z);
    glUniform3f(e.uFogColor, fogCol.x, fogCol.y, fogCol.z);
    glUniform1f(e.uFogDensity, fogDensity);
    glUniform3f(e.uHeadlightPos, e.playerX, 0.60f, -2.15f);
    glUniform1f(e.uHeadlightStrength, headlightStrength);
    glUniform1f(e.uWetness, e.wetness);
    glActiveTexture(GL_TEXTURE0);
    glUniform1i(e.uTex, 0);

    // 4. Crisp Ground & Main 4-Lane HD Asphalt Highway
    float roadScroll = -e.worldDist * 0.085f;
    drawBox(e, Mat4::translate(0, -0.55f, -155.0f) * Mat4::scale(250.0f, 0.5f, 390.0f),
            e.texConcrete, Vec3(0.32f, 0.34f, 0.35f), {0,0,0}, 28.0f, 40.0f, 0, roadScroll * 0.6f, 10.0f, 0.10f, 0.45f);

    float wetTint = 1.0f - e.wetness * 0.26f;
    float roadShine = 36.0f + e.wetness * 140.0f;
    float roadFresnel = 0.24f + e.wetness * 0.74f;
    float studGlow = 0.15f + e.nightFactor * 1.45f + e.rainFactor * 0.55f;
    drawBox(e, Mat4::translate(0, -0.25f, -155.0f) * Mat4::scale(16.0f, 0.5f, 390.0f),
            e.texAsphalt, Vec3(wetTint, wetTint, wetTint + e.wetness * 0.04f),
            Vec3(studGlow, studGlow * 0.92f, studGlow * 0.72f),
            1.0f, 32.0f, 0.0f, roadScroll, roadShine, roadFresnel, 0.65f);

    // Sidewalks, Jersey Barriers & Metallic Guardrail Strips
    for (int side = -1; side <= 1; side += 2) {
        drawBox(e, Mat4::translate(side * 8.55f, 0.35f, -155.0f) * Mat4::scale(0.8f, 0.85f, 390.0f),
                e.texConcrete, Vec3(0.84f, 0.84f, 0.82f), {0,0,0}, 1.0f, 36.0f, 0, roadScroll, 14.0f, 0.14f, 0.40f);
        drawBox(e, Mat4::translate(side * 8.12f, 0.58f, -155.0f) * Mat4::scale(0.08f, 0.18f, 390.0f),
                e.texWhite, Vec3(0.74f, 0.78f, 0.82f), {0,0,0}, 1.0f, 1.0f, 0, 0, 96.0f, 0.72f);
        drawBox(e, Mat4::translate(side * 11.4f, 0.02f, -155.0f) * Mat4::scale(5.0f, 0.35f, 390.0f),
                e.texConcrete, Vec3(0.64f, 0.66f, 0.68f), {0,0,0}, 2.0f, 44.0f, 0, roadScroll, 12.0f, 0.12f, 0.35f);
    }

    // 5. Continuous Elevated Flyovers + Streetlamps + HD BILLBOARDS Along Every Road Segment
    {
        const float flyX = -12.6f;
        const float flyY = 8.8f;
        drawBox(e, Mat4::translate(flyX, flyY + 0.52f, -155.0f) * Mat4::scale(10.2f, 0.18f, 390.0f),
                e.texAsphalt, Vec3(wetTint, wetTint, wetTint), {0,0,0}, 0.5f, 32.0f, 0.0f, roadScroll, roadShine, roadFresnel, 0.4f);
        drawBox(e, Mat4::translate(flyX, flyY, -155.0f) * Mat4::scale(11.0f, 0.95f, 390.0f),
                e.texConcrete, Vec3(0.86f, 0.86f, 0.85f), {0,0,0}, 2.0f, 38.0f, 0, roadScroll, 16.0f, 0.16f, 0.4f);
        drawBox(e, Mat4::translate(flyX - 5.2f, flyY + 1.05f, -155.0f) * Mat4::scale(0.55f, 1.15f, 390.0f),
                e.texConcrete, Vec3(0.92f, 0.92f, 0.90f), {0,0,0}, 1.0f, 38.0f, 0, roadScroll, 16.0f, 0.14f, 0.35f);
        drawBox(e, Mat4::translate(flyX + 5.2f, flyY + 1.05f, -155.0f) * Mat4::scale(0.55f, 1.15f, 390.0f),
                e.texConcrete, Vec3(0.92f, 0.92f, 0.90f), {0,0,0}, 1.0f, 38.0f, 0, roadScroll, 16.0f, 0.14f, 0.35f);

        const float flyR = 15.2f;
        const float flyRY = 11.6f;
        drawBox(e, Mat4::translate(flyR, flyRY, -155.0f) * Mat4::scale(9.6f, 0.95f, 390.0f),
                e.texConcrete, Vec3(0.84f, 0.85f, 0.87f), {0,0,0}, 2.0f, 38.0f, 0, roadScroll, 16.0f, 0.16f, 0.4f);
        drawBox(e, Mat4::translate(flyR - 4.5f, flyRY + 1.0f, -155.0f) * Mat4::scale(0.5f, 1.1f, 390.0f),
                e.texConcrete, Vec3(0.90f, 0.90f, 0.92f), {0,0,0}, 1.0f, 38.0f, 0, roadScroll, 16.0f, 0.14f, 0.35f);

        float lampPower = 0.25f + e.nightFactor * 3.4f + e.sunsetFactor * 1.4f + e.cloudFactor * 0.85f;
        Vec3 lampGlow = Vec3(1.0f, 0.84f, 0.48f) * lampPower;

        const float pillarSpacing = 26.0f;
        int baseIdx = (int)std::floor(e.worldDist / pillarSpacing);
        float fracOffset = std::fmod(e.worldDist, pillarSpacing);

        for (int i = -1; i < 15; ++i) {
            float z = fracOffset - i * pillarSpacing;
            int segId = baseIdx + i;

            // Left & Right Flyover T-Pillars
            drawBox(e, Mat4::translate(flyX, flyY * 0.5f, z) * Mat4::scale(2.1f, flyY, 2.2f),
                    e.texConcrete, Vec3(0.78f, 0.78f, 0.76f), {0,0,0}, 1.0f, 2.0f, 0, 0, 14.0f, 0.14f, 0.4f);
            drawBox(e, Mat4::translate(flyX, flyY - 0.85f, z) * Mat4::scale(8.8f, 1.15f, 2.4f),
                    e.texConcrete, Vec3(0.84f, 0.84f, 0.82f), {0,0,0}, 2.0f, 1.0f, 0, 0, 14.0f, 0.14f, 0.4f);

            drawBox(e, Mat4::translate(flyR, flyRY * 0.5f, z) * Mat4::scale(2.0f, flyRY, 2.1f),
                    e.texConcrete, Vec3(0.77f, 0.78f, 0.80f), {0,0,0}, 1.0f, 2.5f, 0, 0, 14.0f, 0.14f, 0.4f);
            drawBox(e, Mat4::translate(flyR, flyRY - 0.85f, z) * Mat4::scale(7.8f, 1.1f, 2.2f),
                    e.texConcrete, Vec3(0.82f, 0.83f, 0.85f), {0,0,0}, 2.0f, 1.0f, 0, 0, 14.0f, 0.14f, 0.4f);

            // Right Highway Streetlamp
            drawBox(e, Mat4::translate(8.8f, 3.6f, z) * Mat4::scale(0.18f, 7.2f, 0.18f),
                    e.texWhite, Vec3(0.45f, 0.48f, 0.54f), {0,0,0}, 1,1,0,0, 64.0f, 0.55f);
            drawBox(e, Mat4::translate(7.9f, 7.1f, z) * Mat4::scale(2.0f, 0.14f, 0.16f),
                    e.texWhite, Vec3(0.45f, 0.48f, 0.54f), {0,0,0}, 1,1,0,0, 64.0f, 0.55f);
            drawBox(e, Mat4::translate(7.1f, 6.95f, z) * Mat4::scale(0.78f, 0.14f, 0.28f),
                    e.texWhite, Vec3(1.0f, 0.94f, 0.78f), lampGlow, 1,1,0,0, 16.0f, 0.2f);

            if (lampPower > 0.8f) {
                drawBox(e, Mat4::translate(flyX + 4.8f, flyY - 0.52f, z) * Mat4::scale(0.8f, 0.12f, 0.35f),
                        e.texWhite, Vec3(1.0f, 0.92f, 0.76f), lampGlow * 0.9f, 1,1,0,0, 16.0f, 0.2f);
            }

            // ---- HD BILLBOARDS ("Papan Iklan HD di Setiap Jalanan") ----
            int adIdx = (int)(hash32((uint32_t)(segId * 37 + 19)) % 4u);
            if ((segId % 2) == 0) {
                // Right-side giant monopole LED billboard angled smoothly toward the driver
                Mat4 bbR = Mat4::translate(12.2f, 5.45f, z - 12.0f) * Mat4::rotateY(-0.24f);
                drawHighwayBillboard(e, bbR, 6.6f, 3.3f, e.texBillboard[adIdx], 3.8f);
            } else {
                // Left-side elevated flyover-mounted wide HD LED billboard angled toward driver
                Mat4 bbL = Mat4::translate(-10.8f, 12.0f, z - 12.0f) * Mat4::rotateY(0.22f);
                drawHighwayBillboard(e, bbL, 6.8f, 3.4f, e.texBillboard[adIdx], 0.0f);
                // Plus lower roadside vertical/wide totem LED billboard on right sidewalk
                int adIdx2 = (adIdx + 2) % 4;
                Mat4 bbSmall = Mat4::translate(11.4f, 3.55f, z - 12.0f) * Mat4::rotateY(-0.20f);
                drawHighwayBillboard(e, bbSmall, 4.4f, 2.2f, e.texBillboard[adIdx2], 2.45f);
            }

            // Overhead Cross-Flyover Bridge with Crisp HD Toll Road Sign + Panoramic Billboard
            if ((segId % 5) == 0) {
                drawBox(e, Mat4::translate(0.0f, 10.2f, z) * Mat4::scale(60.0f, 1.45f, 8.2f),
                        e.texConcrete, Vec3(0.86f, 0.86f, 0.88f), {0,0,0}, 8.0f, 1.0f, 0, 0, 16.0f, 0.16f, 0.35f);
                drawBox(e, Mat4::translate(0.0f, 11.4f, z + 3.9f) * Mat4::scale(60.0f, 1.1f, 0.5f),
                        e.texConcrete, Vec3(0.92f, 0.92f, 0.94f), {0,0,0}, 8.0f, 1.0f, 0, 0, 16.0f, 0.16f, 0.35f);

                // Crisp HD Indonesian Toll Highway Gantry Sign ("PUSAT KOTA | TOL BANDARA")
                float signGlow = 0.20f + e.nightFactor * 0.72f + e.cloudFactor * 0.25f;
                drawBox(e, Mat4::translate(0.0f, 9.85f, z + 4.22f) * Mat4::scale(12.2f, 3.05f, 0.14f),
                        e.texRoadSign, Vec3(1.0f, 1.0f, 1.0f), Vec3(signGlow, signGlow, signGlow),
                        1.0f, 1.0f, 0.0f, 0.0f, 64.0f, 0.25f, 0.0f, 0.45f + e.nightFactor * 0.30f);

                // Giant Panoramic HD LED Billboard mounted prominently above the overhead bridge
                int bridgeAd = (int)(hash32((uint32_t)(segId * 91 + 7)) % 4u);
                Mat4 bbTop = Mat4::translate(0.0f, 14.35f, z + 4.10f);
                drawHighwayBillboard(e, bbTop, 11.6f, 5.2f, e.texBillboard[bridgeAd], 0.0f);
            }
        }

        for (const auto& fc : e.flyoverTraffic) {
            Mat4 m = Mat4::translate(flyX + fc.laneOffset, flyY + 0.62f, fc.z);
            if (fc.speed < 0) m = m * Mat4::rotateY(PI);
            drawDetailedVehicle(e, m, fc.color, 0, false, false);
        }
    }

    // 6. ULTRA-HD MULTI-STYLE SKYSCRAPERS
    {
        float winGlowStr = 0.10f + e.nightFactor * 1.45f + e.sunsetFactor * 0.58f + e.cloudFactor * 0.28f;
        Vec3 winEmissive = Vec3(1.0f, 0.90f, 0.68f) * winGlowStr;

        const float bSpacing = 22.0f;
        int baseB = (int)std::floor(e.worldDist / bSpacing);
        float fracB = std::fmod(e.worldDist, bSpacing);

        for (int i = -1; i < 16; ++i) {
            float z = fracB - i * bSpacing;
            int id = baseB + i;

            for (int side = -1; side <= 1; side += 2) {
                uint32_t seed = (uint32_t)(id * 131 + (side > 0 ? 7919 : 3571));
                int style = (int)(hash32(seed + 19) % 3u);
                float bw = 11.5f + hashFloat(seed + 1) * 9.5f;
                float bd = 12.5f + hashFloat(seed + 2) * 8.5f;
                float bh = 24.0f + hashFloat(seed + 3) * 56.0f;

                float bx = (side < 0)
                    ? (-22.0f - bw * 0.5f - hashFloat(seed + 4) * 5.0f)
                    : ( 23.5f + bw * 0.5f + hashFloat(seed + 4) * 5.0f);

                float tintR = 0.78f + hashFloat(seed + 5) * 0.22f;
                float tintG = 0.82f + hashFloat(seed + 6) * 0.18f;
                float tintB = 0.88f + hashFloat(seed + 7) * 0.12f;

                // Main Skyscraper Body (1024x1024 crisp facade + glass Fresnel)
                drawBox(e, Mat4::translate(bx, bh * 0.5f, z) * Mat4::scale(bw, bh, bd),
                        e.texBuilding[style], Vec3(tintR, tintG, tintB), winEmissive,
                        bw / 9.0f, bh / 15.0f, 0, 0, 128.0f, 0.78f);

                // Stepped architectural crown + penthouse + glowing skyline trim
                drawBox(e, Mat4::translate(bx, bh + 1.9f, z) * Mat4::scale(bw * 0.70f, 3.8f, bd * 0.70f),
                        e.texConcrete, Vec3(0.72f, 0.74f, 0.78f), {0,0,0}, 1,1,0,0, 32.0f, 0.30f, 0.3f);
                if (e.nightFactor > 0.25f) {
                    // Architectural LED roof crown strip
                    Vec3 crownCol = (style == 2) ? Vec3(0.25f, 0.85f, 1.0f) : Vec3(1.0f, 0.86f, 0.52f);
                    drawBox(e, Mat4::translate(bx, bh + 0.15f, z) * Mat4::scale(bw + 0.18f, 0.32f, bd + 0.18f),
                            e.texWhite, crownCol, crownCol * (1.8f * e.nightFactor), 1,1,0,0, 32.0f, 0.2f);
                }
                if (e.nightFactor > 0.35f && (id % 2 == 0)) {
                    float blink = (std::sin(e.elapsed * 3.5f + id) > 0.0f) ? 2.8f : 0.35f;
                    drawBox(e, Mat4::translate(bx, bh + 4.3f, z) * Mat4::scale(0.85f, 0.85f, 0.85f),
                            e.texWhite, Vec3(1.0f, 0.1f, 0.1f), Vec3(1.6f, 0.08f, 0.08f) * blink * e.nightFactor,
                            1,1,0,0, 16.0f, 0.1f);
                }

                // Second dense metropolitan skyline row behind
                int style2 = (style + 1) % 3;
                float bh2 = 42.0f + hashFloat(seed + 11) * 72.0f;
                float bx2 = bx + side * (bw + 11.0f);
                drawBox(e, Mat4::translate(bx2, bh2 * 0.5f, z - 8.0f) * Mat4::scale(16.5f, bh2, 16.5f),
                        e.texBuilding[style2], Vec3(tintR * 0.90f, tintG * 0.92f, tintB), winEmissive * 0.88f,
                        2.0f, bh2 / 16.0f, 0, 0, 96.0f, 0.62f);
            }
        }
    }

    // 7. Ground Contact Shadows under All Vehicles
    renderVehicleShadows(e, vp);

    // 8. Traffic Vehicles
    glUseProgram(e.progScene);
    for (const auto& c : e.traffic) {
        if (c.z < -310.0f || c.z > 25.0f) continue;
        Mat4 m = Mat4::translate(c.x, 0.0f, c.z);
        drawDetailedVehicle(e, m, c.color, c.type, false, c.honkReact > 0.2f);
    }

    // 9. Player Sports GT Car
    {
        Mat4 playerM = Mat4::translate(e.playerX, 0.0f, 0.0f)
                     * Mat4::rotateZ(e.playerRoll)
                     * Mat4::rotateY(-e.playerVX * 0.015f);
        drawDetailedVehicle(e, playerM, Vec3(0.90f, 0.10f, 0.13f), 0, true, e.btnBrake);

        if (e.btnGas && e.nitro > 0.05f && !e.gameOver) {
            float flameLen = 0.65f + 0.35f * std::sin(e.worldDist * 4.5f);
            drawBox(e, playerM * Mat4::translate(-0.42f, 0.32f, 2.30f + flameLen * 0.4f)
                               * Mat4::scale(0.18f, 0.16f, flameLen),
                    e.texWhite, Vec3(0.25f, 0.72f, 1.0f), Vec3(0.6f, 2.0f, 3.2f), 1,1,0,0, 16.0f, 0.1f);
            drawBox(e, playerM * Mat4::translate( 0.42f, 0.32f, 2.30f + flameLen * 0.4f)
                               * Mat4::scale(0.18f, 0.16f, flameLen),
                    e.texWhite, Vec3(0.25f, 0.72f, 1.0f), Vec3(0.6f, 2.0f, 3.2f), 1,1,0,0, 16.0f, 0.1f);
        }
    }

    // 10. 3D Rain Streaks
    renderRain(e, vp);

    // 11. Clean HUD & Touch Controls
    renderHud(e);

    eglSwapBuffers(e.display, e.surface);
}

// ===================== EGL (4x MSAA + GLES 3.0) & ANDROID LIFECYCLE =====================
static int initDisplay(Engine& e) {
    e.display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    eglInitialize(e.display, nullptr, nullptr);

    // Try 4x MSAA -> 2x MSAA -> Standard 24-bit Depth -> 16-bit Depth for crisp edges on all devices
    const EGLint attribsMSAA4[] = {
        EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
        EGL_BLUE_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_RED_SIZE, 8,
        EGL_DEPTH_SIZE, 24,
        EGL_SAMPLE_BUFFERS, 1, EGL_SAMPLES, 4,
        EGL_NONE
    };
    const EGLint attribsMSAA2[] = {
        EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
        EGL_BLUE_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_RED_SIZE, 8,
        EGL_DEPTH_SIZE, 24,
        EGL_SAMPLE_BUFFERS, 1, EGL_SAMPLES, 2,
        EGL_NONE
    };
    const EGLint attribs24[] = {
        EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
        EGL_BLUE_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_RED_SIZE, 8,
        EGL_DEPTH_SIZE, 24, EGL_NONE
    };
    const EGLint attribs16[] = {
        EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
        EGL_BLUE_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_RED_SIZE, 8,
        EGL_DEPTH_SIZE, 16, EGL_NONE
    };

    EGLConfig config = nullptr;
    EGLint numConfigs = 0;
    const EGLint* candidates[] = {attribsMSAA4, attribsMSAA2, attribs24, attribs16};
    for (const EGLint* attr : candidates) {
        eglChooseConfig(e.display, attr, &config, 1, &numConfigs);
        if (numConfigs > 0) break;
    }
    if (numConfigs == 0) {
        LOGE("Failed to choose EGLConfig for GLES3");
        return -1;
    }

    const EGLint ctxAttribs[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    e.surface = eglCreateWindowSurface(e.display, config, e.app->window, nullptr);
    e.context = eglCreateContext(e.display, config, EGL_NO_CONTEXT, ctxAttribs);

    if (eglMakeCurrent(e.display, e.surface, e.surface, e.context) == EGL_FALSE) {
        LOGE("eglMakeCurrent failed");
        return -1;
    }

    eglQuerySurface(e.display, e.surface, EGL_WIDTH, &e.width);
    eglQuerySurface(e.display, e.surface, EGL_HEIGHT, &e.height);

    // Query Anisotropic Filtering support for razor-sharp angled textures
    e.maxAnisotropy = 1.0f;
    const char* exts = reinterpret_cast<const char*>(glGetString(GL_EXTENSIONS));
    if (exts && std::strstr(exts, "GL_EXT_texture_filter_anisotropic") != nullptr) {
        glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, &e.maxAnisotropy);
        LOGI("Anisotropic filtering enabled: %.1fx", e.maxAnisotropy);
    }

    glClearColor(0.05f, 0.07f, 0.12f, 1.0f);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);

    e.progScene  = linkProgram(kSceneVS, kSceneFS);
    e.progShadow = linkProgram(kShadowVS, kShadowFS);
    e.progSky    = linkProgram(kSkyVS, kSkyFS);
    e.progRain   = linkProgram(kRainVS, kRainFS);
    e.progHud    = linkProgram(kHudVS, kHudFS);

    e.uViewProj          = glGetUniformLocation(e.progScene, "uViewProj");
    e.uModel             = glGetUniformLocation(e.progScene, "uModel");
    e.uUVScale           = glGetUniformLocation(e.progScene, "uUVScale");
    e.uUVOffset          = glGetUniformLocation(e.progScene, "uUVOffset");
    e.uTex               = glGetUniformLocation(e.progScene, "uTex");
    e.uColor             = glGetUniformLocation(e.progScene, "uColor");
    e.uEmissive          = glGetUniformLocation(e.progScene, "uEmissive");
    e.uCamPos            = glGetUniformLocation(e.progScene, "uCamPos");
    e.uSunDir            = glGetUniformLocation(e.progScene, "uSunDir");
    e.uSunColor          = glGetUniformLocation(e.progScene, "uSunColor");
    e.uAmbSky            = glGetUniformLocation(e.progScene, "uAmbSky");
    e.uAmbGround         = glGetUniformLocation(e.progScene, "uAmbGround");
    e.uFogColor          = glGetUniformLocation(e.progScene, "uFogColor");
    e.uFogDensity        = glGetUniformLocation(e.progScene, "uFogDensity");
    e.uMatProps          = glGetUniformLocation(e.progScene, "uMatProps");
    e.uHeadlightPos      = glGetUniformLocation(e.progScene, "uHeadlightPos");
    e.uHeadlightStrength = glGetUniformLocation(e.progScene, "uHeadlightStrength");
    e.uWetness           = glGetUniformLocation(e.progScene, "uWetness");

    e.uShadViewProj = glGetUniformLocation(e.progShadow, "uViewProj");
    e.uShadModel    = glGetUniformLocation(e.progShadow, "uModel");
    e.uShadAlpha    = glGetUniformLocation(e.progShadow, "uAlpha");

    e.uSkyAspect    = glGetUniformLocation(e.progSky, "uAspect");
    e.uSkyNight     = glGetUniformLocation(e.progSky, "uNightFactor");
    e.uSkySunset    = glGetUniformLocation(e.progSky, "uSunsetFactor");
    e.uSkyCloud     = glGetUniformLocation(e.progSky, "uCloudFactor");
    e.uSkyLightning = glGetUniformLocation(e.progSky, "uLightning");
    e.uSkyTime      = glGetUniformLocation(e.progSky, "uTime");

    e.uRainViewProj = glGetUniformLocation(e.progRain, "uViewProj");
    e.uRainColor    = glGetUniformLocation(e.progRain, "uRainColor");

    e.uHudRect      = glGetUniformLocation(e.progHud, "uRect");
    e.uHudColor     = glGetUniformLocation(e.progHud, "uColor");

    createMeshes(e);
    createProceduralTextures(e);

    e.glReady = true;
    e.animating = true;
    e.lastTime = nowSeconds();
    startAudio(e);
    return 0;
}

static void termDisplay(Engine& e) {
    stopAudio(e);
    if (e.display != EGL_NO_DISPLAY) {
        eglMakeCurrent(e.display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (e.context != EGL_NO_CONTEXT) eglDestroyContext(e.display, e.context);
        if (e.surface != EGL_NO_SURFACE) eglDestroySurface(e.display, e.surface);
        eglTerminate(e.display);
    }
    e.display = EGL_NO_DISPLAY;
    e.context = EGL_NO_CONTEXT;
    e.surface = EGL_NO_SURFACE;
    e.progScene = e.progShadow = e.progSky = e.progRain = e.progHud = 0;
    e.vaoBox = e.vboBox = e.vaoWheel = e.vboWheel = 0;
    e.vaoQuad = e.vboQuad = e.vaoSky = e.vboSky = e.vaoRain = e.vboRain = 0;
    e.texWhite = e.texAsphalt = e.texConcrete = e.texRoadSign = 0;
    for (int i = 0; i < 3; ++i) e.texBuilding[i] = 0;
    for (int i = 0; i < 4; ++i) e.texBillboard[i] = 0;
    e.glReady = false;
    e.animating = false;
}

static int32_t handleInput(android_app* app, AInputEvent* event) {
    auto* e = static_cast<Engine*>(app->userData);
    if (AInputEvent_getType(event) != AINPUT_EVENT_TYPE_MOTION) return 0;

    int32_t action = AMotionEvent_getAction(event);
    int32_t masked = action & AMOTION_EVENT_ACTION_MASK;
    int32_t ptrIdx = (action & AMOTION_EVENT_ACTION_POINTER_INDEX_MASK)
                   >> AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT;

    if (e->gameOver && masked == AMOTION_EVENT_ACTION_DOWN) {
        e->tapRestart = true;
    }

    e->touches.clear();
    if (masked != AMOTION_EVENT_ACTION_CANCEL) {
        size_t count = AMotionEvent_getPointerCount(event);
        for (size_t i = 0; i < count; ++i) {
            if ((masked == AMOTION_EVENT_ACTION_UP || masked == AMOTION_EVENT_ACTION_POINTER_UP)
                && (int32_t)i == ptrIdx) {
                continue;
            }
            float x = AMotionEvent_getX(event, i);
            float y = AMotionEvent_getY(event, i);
            float nx = (e->width > 0) ? (x / (float)e->width) : 0.0f;
            float ny = (e->height > 0) ? (1.0f - y / (float)e->height) : 0.0f;
            e->touches.push_back({AMotionEvent_getPointerId(event, i), nx, ny});
        }
    }
    updateButtonsFromTouches(*e);
    return 1;
}

static void handleCmd(android_app* app, int32_t cmd) {
    auto* e = static_cast<Engine*>(app->userData);
    switch (cmd) {
        case APP_CMD_INIT_WINDOW:
            if (app->window != nullptr) initDisplay(*e);
            break;
        case APP_CMD_TERM_WINDOW:
            termDisplay(*e);
            break;
        case APP_CMD_GAINED_FOCUS:
            e->animating = true;
            e->lastTime = nowSeconds();
            if (e->glReady) startAudio(*e);
            break;
        case APP_CMD_LOST_FOCUS:
            e->animating = false;
            e->touches.clear();
            updateButtonsFromTouches(*e);
            stopAudio(*e);
            break;
        case APP_CMD_CONFIG_CHANGED:
            if (e->display != EGL_NO_DISPLAY && e->surface != EGL_NO_SURFACE) {
                eglQuerySurface(e->display, e->surface, EGL_WIDTH, &e->width);
                eglQuerySurface(e->display, e->surface, EGL_HEIGHT, &e->height);
            }
            break;
        default:
            break;
    }
}

void android_main(struct android_app* app) {
    Engine engine;
    engine.app = app;
    app->userData = &engine;
    app->onAppCmd = handleCmd;
    app->onInputEvent = handleInput;

    resetGame(engine);

    while (true) {
        int events = 0;
        android_poll_source* source = nullptr;
        while (ALooper_pollOnce(engine.animating ? 0 : -1, nullptr, &events, (void**)&source) >= 0) {
            if (source != nullptr) source->process(app, source);
            if (app->destroyRequested != 0) {
                termDisplay(engine);
                return;
            }
        }

        if (engine.animating && engine.glReady) {
            double t = nowSeconds();
            float dt = std::clamp((float)(t - engine.lastTime), 0.001f, 0.05f);
            engine.lastTime = t;
            updateGame(engine, dt);
            renderFrame(engine);
        }
    }
}
