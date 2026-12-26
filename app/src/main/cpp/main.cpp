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

// ===================== SHADERS (OpenGL ES 3.0) =====================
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
uniform vec2 uMatProps; // x = shininess, y = fresnelReflectivity
uniform vec3 uHeadlightPos;
uniform float uHeadlightStrength;

out vec4 FragColor;

void main() {
    vec4 texCol = texture(uTex, vUV);
    vec3 baseColor = texCol.rgb * uColor;

    vec3 N = normalize(vNormal);
    vec3 L = normalize(uSunDir);
    vec3 V = normalize(uCamPos - vWorldPos);
    vec3 H = normalize(L + V);

    // Hemisphere ambient
    float hemi = N.y * 0.5 + 0.5;
    vec3 ambient = mix(uAmbGround, uAmbSky, hemi);

    // Key directional light (sun/moon)
    float diff = max(dot(N, L), 0.0);
    vec3 sunLight = uSunColor * diff;

    // Specular + Fresnel reflection (metallic cars, glass towers, wet asphalt)
    float specPow = max(uMatProps.x, 4.0);
    float spec = pow(max(dot(N, H), 0.0), specPow) * uMatProps.y;
    float fresnel = pow(1.0 - max(dot(N, V), 0.0), 3.0) * uMatProps.y * 0.62;
    vec3 skyReflect = mix(uFogColor, uAmbSky * 1.45, max(N.y, 0.0));

    vec3 lit = baseColor * (ambient + sunLight) + uSunColor * spec + skyReflect * fresnel;

    // Dynamic Dual Player Headlight Beams
    if (uHeadlightStrength > 0.01) {
        vec3 toFrag = vWorldPos - uHeadlightPos;
        float fwd = -toFrag.z;
        if (fwd > 0.4 && fwd < 84.0) {
            float spread = max(1.5, fwd * 0.25);
            float latL = abs(toFrag.x + 0.65) / spread;
            float latR = abs(toFrag.x - 0.65) / spread;
            float beam = max(exp(-latL * latL * 2.2), exp(-latR * latR * 2.2));
            float vert = exp(-pow((vWorldPos.y - 0.65) / max(1.3, fwd * 0.13), 2.0));
            float atten = 1.0 / (1.0 + 0.0020 * fwd * fwd);
            float facing = max(dot(N, normalize(vec3(0.0, 0.35, 1.0))), 0.25);
            lit += baseColor * vec3(1.0, 0.96, 0.84) * beam * vert * atten * facing * uHeadlightStrength * 2.8;
        }
    }

    // Emissive mask (lit windows, lamps, headlights, taillights)
    lit += uEmissive * texCol.rgb * texCol.a;

    // Distance fog
    float dist = length(uCamPos - vWorldPos);
    float fogFactor = 1.0 - exp(-pow(dist * uFogDensity, 1.55));
    fogFactor = clamp(fogFactor, 0.0, 1.0);
    vec3 finalColor = mix(lit, uFogColor, fogFactor);

    // Filmic tone mapping
    finalColor = finalColor / (finalColor + vec3(0.82));
    finalColor = pow(finalColor, vec3(1.0 / 1.08));

    FragColor = vec4(finalColor, 1.0);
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

    // Day sky
    vec3 dayHor = vec3(0.84, 0.84, 0.88);
    vec3 dayMid = vec3(0.38, 0.62, 0.88);
    vec3 dayZen = vec3(0.11, 0.28, 0.58);
    vec3 daySky = mix(mix(dayHor, dayMid, smoothstep(0.38, 0.68, t)), dayZen, smoothstep(0.62, 1.0, t));

    // Sunset sky
    vec3 sunHor = vec3(0.95, 0.44, 0.22);
    vec3 sunMid = vec3(0.58, 0.30, 0.48);
    vec3 sunZen = vec3(0.14, 0.14, 0.34);
    vec3 sunsetSky = mix(mix(sunHor, sunMid, smoothstep(0.38, 0.68, t)), sunZen, smoothstep(0.62, 1.0, t));

    // Night sky
    vec3 ngtHor = vec3(0.08, 0.11, 0.20);
    vec3 ngtMid = vec3(0.03, 0.05, 0.12);
    vec3 ngtZen = vec3(0.01, 0.02, 0.06);
    vec3 nightSky = mix(mix(ngtHor, ngtMid, smoothstep(0.38, 0.68, t)), ngtZen, smoothstep(0.62, 1.0, t));

    vec3 sky = mix(daySky, sunsetSky, uSunsetFactor);
    sky = mix(sky, nightSky, uNightFactor);

    // Sun & Moon fade naturally behind gathering clouds
    vec2 p = vec2(vNDC.x * uAspect, vNDC.y);
    float skyClear = 1.0 - uCloudFactor * 0.90;

    float sunVisibility = (1.0 - uNightFactor) * skyClear;
    if (sunVisibility > 0.01) {
        vec2 sunPos = vec2(0.42, mix(0.42, 0.08, uSunsetFactor));
        float d = length(p - vec2(sunPos.x * uAspect, sunPos.y));
        vec3 sunCol = mix(vec3(1.0, 0.85, 0.58), vec3(1.0, 0.48, 0.22), uSunsetFactor);
        sky += sunCol * exp(-d * 3.6) * 0.58 * sunVisibility;
        sky += vec3(1.0, 0.96, 0.88) * smoothstep(0.085, 0.045, d) * sunVisibility;
    }

    float moonVisibility = uNightFactor * skyClear;
    if (moonVisibility > 0.01) {
        vec2 moonPos = vec2(-0.36 * uAspect, 0.50);
        float dm = length(p - moonPos);
        sky += vec3(0.45, 0.58, 0.85) * exp(-dm * 5.0) * 0.35 * moonVisibility;
        sky += vec3(0.92, 0.95, 1.0) * smoothstep(0.058, 0.038, dm) * moonVisibility;

        if (vNDC.y > 0.05) {
            vec2 grid = floor(vec2(vNDC.x * 75.0 * uAspect, vNDC.y * 75.0));
            float r = hash21(grid);
            if (r > 0.986) {
                float twinkle = 0.65 + 0.35 * sin(uTime * 3.5 + r * 90.0);
                sky += vec3(0.85, 0.90, 1.0) * twinkle * smoothstep(0.05, 0.35, vNDC.y) * moonVisibility;
            }
        }
    }

    // Layered animated clouds: soft fair-weather clouds -> dark overcast storm deck
    float cloudA = sin(vNDC.x * 5.2 + uTime * 0.09) * cos(vNDC.y * 9.5 - uTime * 0.04) * 0.5 + 0.5;
    float cloudB = sin(vNDC.x * 11.0 - uTime * 0.14 + 2.1) * cos(vNDC.y * 16.0) * 0.5 + 0.5;
    float cloudPattern = cloudA * 0.65 + cloudB * 0.35;

    vec3 fairCloudCol = mix(vec3(0.95, 0.95, 0.97), vec3(0.98, 0.65, 0.45), uSunsetFactor);
    sky = mix(sky, fairCloudCol, cloudPattern * 0.16 * (1.0 - uNightFactor) * (1.0 - uCloudFactor));

    vec3 overcastCol = mix(vec3(0.36, 0.39, 0.45), vec3(0.05, 0.06, 0.11), uNightFactor);
    overcastCol = mix(overcastCol, vec3(0.42, 0.28, 0.28), uSunsetFactor * 0.55);
    sky = mix(sky, overcastCol * (0.78 + 0.34 * cloudPattern), uCloudFactor * 0.86);

    // Lightning flash illuminating storm clouds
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
    WEATHER_CLEAR = 0,       // Cerah
    WEATHER_CLOUDY = 1,      // Mendung sebelum hujan
    WEATHER_DRIZZLE = 2,     // Gerimis awal
    WEATHER_HEAVY_RAIN = 3,  // Hujan deras + petir
    WEATHER_SUBSIDING = 4    // Hujan mulai reda -> kembali cerah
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

    // Programs
    GLuint progScene = 0;
    GLuint progSky = 0;
    GLuint progRain = 0;
    GLuint progHud = 0;

    // Scene Uniforms
    GLint uViewProj = -1, uModel = -1, uUVScale = -1, uUVOffset = -1;
    GLint uTex = -1, uColor = -1, uEmissive = -1, uCamPos = -1;
    GLint uSunDir = -1, uSunColor = -1, uAmbSky = -1, uAmbGround = -1;
    GLint uFogColor = -1, uFogDensity = -1, uMatProps = -1;
    GLint uHeadlightPos = -1, uHeadlightStrength = -1;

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

    // Procedural Textures
    GLuint texWhite = 0;
    GLuint texAsphalt = 0;
    GLuint texBuilding = 0;
    GLuint texConcrete = 0;

    // Input state
    std::vector<TouchPoint> touches;
    bool btnLeft = false;
    bool btnRight = false;
    bool btnGas = false;
    bool btnBrake = false;
    bool btnHorn = false;
    bool tapRestart = false;

    // 100% Automatic Time-of-Day & Natural Weather Cycle
    float timeOfDay = 0.12f;       // 0..1 continuous day -> sunset -> night -> dawn
    float nightFactor = 0.0f;      // 0..1
    float sunsetFactor = 0.0f;     // 0..1

    WeatherPhase weatherPhase = WEATHER_CLEAR;
    float weatherElapsed = 0.0f;
    float weatherDuration = 18.0f; // Randomized duration per stage
    float cloudFactor = 0.0f;      // 0..1 overcast sky cover
    float rainFactor = 0.0f;       // 0..1 active rainfall intensity (gerimis -> deras -> reda)
    float wetness = 0.0f;          // 0..1 asphalt & car wetness (dries gradually after rain stops)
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
static constexpr int NUM_RAINDROPS = 260;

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

        // 1. Engine Rumble + Turbo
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

        // 2. Dual-Tone Horn (Klakson)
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

        // 3. Smooth Rain Ambience (scales automatically from gerimis to hujan deras to reda)
        if (rain > 0.005f) {
            a->lpNoise += (white - a->lpNoise) * (0.12f + rain * 0.08f);
            float rainSig = (white * 0.32f + a->lpNoise * 0.68f);
            sample += rainSig * rain * 0.16f;
        }

        // 4. Thunder Rumble
        if (thunder > 0.002f) {
            a->thunderLP += (white - a->thunderLP) * 0.018f;
            sample += a->thunderLP * thunder * 1.15f;
            thunder *= 0.99993f;
        }

        // 5. Near-Miss Whoosh
        if (whoosh > 0.002f) {
            float chime = std::sin((740.0f + whoosh * 420.0f) * a->engPhase2 * TWO_PI);
            sample += (white * 0.22f + chime * 0.14f) * whoosh;
            whoosh *= 0.99975f;
        }

        // 6. Crash SFX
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
        LOGE("AAudio openStream failed: %d", res);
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

static GLuint uploadTextureRGBA(int w, int h, const std::vector<uint8_t>& data) {
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, data.data());
    glGenerateMipmap(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    return tex;
}

// ===================== PROCEDURAL HD TEXTURES =====================
static void createProceduralTextures(Engine& e) {
    std::vector<uint8_t> white = {255, 255, 255, 255};
    e.texWhite = uploadTextureRGBA(1, 1, white);

    // 4-lane Asphalt Road (512x512)
    {
        const int W = 512, H = 512;
        std::vector<uint8_t> img(W * H * 4);
        for (int y = 0; y < H; ++y) {
            for (int x = 0; x < W; ++x) {
                float u = x / (float)W;
                float v = y / (float)H;

                uint32_t h1 = hash32((uint32_t)(x + y * 571));
                uint32_t h2 = hash32((uint32_t)((x / 4) + (y / 4) * 313));
                float grain = ((h1 & 255) / 255.0f - 0.5f) * 26.0f;
                float blotch = ((h2 & 255) / 255.0f - 0.5f) * 14.0f;
                float base = 44.0f + grain + blotch;

                float lanePos = std::fmod(u * 4.0f, 1.0f);
                float track1 = std::exp(-std::pow((lanePos - 0.30f) * 10.0f, 2.0f));
                float track2 = std::exp(-std::pow((lanePos - 0.70f) * 10.0f, 2.0f));
                base -= (track1 + track2) * 8.0f;

                float r = base, g = base, b = base + 3.0f;
                if (u < 0.032f || u > 0.968f) {
                    r = 228.0f + grain * 0.4f; g = 178.0f + grain * 0.4f; b = 34.0f;
                } else if (std::fabs(u - 0.50f) < 0.011f) {
                    if (v < 0.62f) { r = 238.0f; g = 238.0f; b = 232.0f; }
                } else if (std::fabs(u - 0.25f) < 0.0085f || std::fabs(u - 0.75f) < 0.0085f) {
                    if (v < 0.42f) { r = 232.0f; g = 234.0f; b = 238.0f; }
                }

                int idx = (y * W + x) * 4;
                img[idx + 0] = (uint8_t)std::clamp(r, 0.0f, 255.0f);
                img[idx + 1] = (uint8_t)std::clamp(g, 0.0f, 255.0f);
                img[idx + 2] = (uint8_t)std::clamp(b, 0.0f, 255.0f);
                img[idx + 3] = 0;
            }
        }
        e.texAsphalt = uploadTextureRGBA(W, H, img);
    }

    // Modern Glass Skyscraper Facade (512x512, alpha = night window glow mask)
    {
        const int W = 512, H = 512;
        std::vector<uint8_t> img(W * H * 4);
        const int cols = 8, rows = 16;
        const int cw = W / cols, ch = H / rows;

        for (int y = 0; y < H; ++y) {
            for (int x = 0; x < W; ++x) {
                int cx = x / cw, cy = y / ch;
                int lx = x % cw, ly = y % ch;

                bool frame = (lx < 5 || lx >= cw - 5 || ly < 6 || ly >= ch - 4);
                float r, g, b;
                uint8_t glowMask = 0;

                if (frame) {
                    float n = (hash32(x * 13 + y * 97) & 31) * 0.4f;
                    r = 148.0f + n; g = 154.0f + n; b = 164.0f + n;
                } else {
                    float rnd = hashFloat((uint32_t)(cx * 73 + cy * 199 + 17));
                    float grad = (float)ly / (float)ch;
                    if (rnd > 0.62f) {
                        r = 240.0f - grad * 28.0f;
                        g = 216.0f - grad * 32.0f;
                        b = 168.0f - grad * 28.0f;
                        glowMask = (rnd > 0.78f) ? 255 : 190;
                    } else if (rnd > 0.34f) {
                        r = 85.0f + grad * 55.0f;
                        g = 128.0f + grad * 62.0f;
                        b = 168.0f + grad * 58.0f;
                        glowMask = 18;
                    } else {
                        r = 42.0f + grad * 32.0f;
                        g = 62.0f + grad * 42.0f;
                        b = 86.0f + grad * 46.0f;
                        glowMask = 0;
                    }
                    if (ly % 6 == 0) { r *= 0.90f; g *= 0.90f; b *= 0.92f; }
                }

                int idx = (y * W + x) * 4;
                img[idx + 0] = (uint8_t)std::clamp(r, 0.0f, 255.0f);
                img[idx + 1] = (uint8_t)std::clamp(g, 0.0f, 255.0f);
                img[idx + 2] = (uint8_t)std::clamp(b, 0.0f, 255.0f);
                img[idx + 3] = glowMask;
            }
        }
        e.texBuilding = uploadTextureRGBA(W, H, img);
    }

    // Concrete Flyover Texture (256x256)
    {
        const int W = 256, H = 256;
        std::vector<uint8_t> img(W * H * 4);
        for (int y = 0; y < H; ++y) {
            for (int x = 0; x < W; ++x) {
                float n1 = ((hash32(x + y * 317) & 255) / 255.0f - 0.5f) * 20.0f;
                float n2 = ((hash32((x / 8) + (y / 8) * 193) & 255) / 255.0f - 0.5f) * 18.0f;
                float seam = (y % 64 < 3 || x % 128 < 2) ? -22.0f : 0.0f;
                float c = 158.0f + n1 + n2 + seam;
                int idx = (y * W + x) * 4;
                img[idx + 0] = (uint8_t)std::clamp(c, 0.0f, 255.0f);
                img[idx + 1] = (uint8_t)std::clamp(c - 2.0f, 0.0f, 255.0f);
                img[idx + 2] = (uint8_t)std::clamp(c - 6.0f, 0.0f, 255.0f);
                img[idx + 3] = 0;
            }
        }
        e.texConcrete = uploadTextureRGBA(W, H, img);
    }
}

// ===================== 3D MESH CREATION =====================
static void createMeshes(Engine& e) {
    static const float boxVerts[] = {
        -0.5f,-0.5f, 0.5f,  0,0,1,  0,0,   0.5f,-0.5f, 0.5f,  0,0,1,  1,0,   0.5f, 0.5f, 0.5f,  0,0,1,  1,1,
        -0.5f,-0.5f, 0.5f,  0,0,1,  0,0,   0.5f, 0.5f, 0.5f,  0,0,1,  1,1,  -0.5f, 0.5f, 0.5f,  0,0,1,  0,1,
         0.5f,-0.5f,-0.5f,  0,0,-1, 0,0,  -0.5f,-0.5f,-0.5f,  0,0,-1, 1,0,  -0.5f, 0.5f,-0.5f,  0,0,-1, 1,1,
         0.5f,-0.5f,-0.5f,  0,0,-1, 0,0,  -0.5f, 0.5f,-0.5f,  0,0,-1, 1,1,   0.5f, 0.5f,-0.5f,  0,0,-1, 0,1,
         0.5f,-0.5f, 0.5f,  1,0,0,  0,0,   0.5f,-0.5f,-0.5f,  1,0,0,  1,0,   0.5f, 0.5f,-0.5f,  1,0,0,  1,1,
         0.5f,-0.5f, 0.5f,  1,0,0,  0,0,   0.5f, 0.5f,-0.5f,  1,0,0,  1,1,   0.5f, 0.5f, 0.5f,  1,0,0,  0,1,
        -0.5f,-0.5f,-0.5f, -1,0,0,  0,0,  -0.5f,-0.5f, 0.5f, -1,0,0,  1,0,  -0.5f, 0.5f, 0.5f, -1,0,0,  1,1,
        -0.5f,-0.5f,-0.5f, -1,0,0,  0,0,  -0.5f, 0.5f, 0.5f, -1,0,0,  1,1,  -0.5f, 0.5f,-0.5f, -1,0,0,  0,1,
        -0.5f, 0.5f, 0.5f,  0,1,0,  0,0,   0.5f, 0.5f, 0.5f,  0,1,0,  1,0,   0.5f, 0.5f,-0.5f,  0,1,0,  1,1,
        -0.5f, 0.5f, 0.5f,  0,1,0,  0,0,   0.5f, 0.5f,-0.5f,  0,1,0,  1,1,  -0.5f, 0.5f,-0.5f,  0,1,0,  0,1,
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

    std::vector<float> wv;
    const int segs = 16;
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
        {0.85f, 0.86f, 0.88f}, {0.14f, 0.16f, 0.20f}, {0.72f, 0.14f, 0.14f},
        {0.15f, 0.34f, 0.68f}, {0.58f, 0.60f, 0.63f}, {0.82f, 0.62f, 0.12f},
        {0.12f, 0.48f, 0.36f}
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
            e.weatherDuration = 7.0f + nextRand(e) * 4.5f;   // 7-11.5s mendung
            break;
        case WEATHER_CLOUDY:
            e.weatherPhase = WEATHER_DRIZZLE;
            e.weatherDuration = 8.0f + nextRand(e) * 4.5f;   // 8-12.5s gerimis
            break;
        case WEATHER_DRIZZLE:
            e.weatherPhase = WEATHER_HEAVY_RAIN;
            e.weatherDuration = 16.0f + nextRand(e) * 9.0f;  // 16-25s hujan deras
            e.nextLightningIn = 3.0f + nextRand(e) * 4.0f;
            break;
        case WEATHER_HEAVY_RAIN:
            e.weatherPhase = WEATHER_SUBSIDING;
            e.weatherDuration = 9.0f + nextRand(e) * 4.5f;   // 9-13.5s mulai reda
            break;
        case WEATHER_SUBSIDING:
        default:
            e.weatherPhase = WEATHER_CLEAR;
            e.weatherDuration = 16.0f + nextRand(e) * 10.0f; // 16-26s cerah
            break;
    }
}

static void updateEnvironment(Engine& e, float dt) {
    e.elapsed += dt;

    // 1. Automatic Continuous Day -> Sunset -> Night -> Dawn Cycle (~80 seconds per full day)
    e.timeOfDay = std::fmod(e.timeOfDay + dt / 80.0f, 1.0f);
    float targetNight = 0.0f;
    float targetSunset = 0.0f;
    if (e.timeOfDay < 0.36f) {
        targetNight = 0.0f;
        targetSunset = 0.0f;
    } else if (e.timeOfDay < 0.50f) {
        float p = (e.timeOfDay - 0.36f) / 0.14f;
        targetSunset = std::sin(p * PI);
        targetNight = std::clamp((p - 0.35f) / 0.65f, 0.0f, 1.0f);
    } else if (e.timeOfDay < 0.86f) {
        targetNight = 1.0f;
        targetSunset = 0.0f;
    } else {
        float p = (e.timeOfDay - 0.86f) / 0.14f;
        targetSunset = std::sin(p * PI) * 0.75f;
        targetNight = 1.0f - p;
    }
    e.nightFactor  += (targetNight  - e.nightFactor)  * std::min(1.0f, dt * 1.6f);
    e.sunsetFactor += (targetSunset - e.sunsetFactor) * std::min(1.0f, dt * 1.6f);

    // 2. Automatic Weather State Machine (Cerah -> Mendung -> Gerimis -> Hujan Deras -> Reda -> Cerah)
    e.weatherElapsed += dt;
    if (e.weatherElapsed >= e.weatherDuration) {
        advanceWeatherPhase(e);
    }

    float targetCloud = 0.0f;
    float targetRain  = 0.0f;
    switch (e.weatherPhase) {
        case WEATHER_CLEAR:
            targetCloud = 0.0f;
            targetRain  = 0.0f;
            break;
        case WEATHER_CLOUDY:
            targetCloud = 0.72f;
            targetRain  = 0.0f;
            break;
        case WEATHER_DRIZZLE:
            targetCloud = 0.90f;
            targetRain  = 0.36f;
            break;
        case WEATHER_HEAVY_RAIN:
            targetCloud = 1.0f;
            targetRain  = 1.0f;
            break;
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

    // Asphalt wetness rises during rain, then dries slowly after rain stops (reda)
    if (e.rainFactor > 0.08f) {
        float wetTarget = std::clamp(e.rainFactor * 1.25f, 0.0f, 1.0f);
        e.wetness += (wetTarget - e.wetness) * std::min(1.0f, dt * 0.50f);
    } else {
        e.wetness = std::max(0.0f, e.wetness - dt * 0.055f);
    }

    // 3. Automatic Lightning & Thunder only during Heavy Rain
    e.lightningFlash = std::max(0.0f, e.lightningFlash - dt * 3.8f);
    if (e.rainFactor > 0.72f) {
        e.nextLightningIn -= dt;
        if (e.nextLightningIn <= 0.0f) {
            e.lightningFlash = 1.0f;
            e.audio.sfxThunder.store(0.88f, std::memory_order_relaxed);
            e.nextLightningIn = 6.5f + nextRand(e) * 9.5f;
        }
    }

    // 4. Update 3D Raindrops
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
                    float shininess, float fresnel) {
    glBindTexture(GL_TEXTURE_2D, tex);
    glUniformMatrix4fv(e.uModel, 1, GL_FALSE, model.m);
    glUniform3f(e.uColor, color.x, color.y, color.z);
    glUniform3f(e.uEmissive, emissive.x, emissive.y, emissive.z);
    glUniform2f(e.uUVScale, uvX, uvY);
    glUniform2f(e.uUVOffset, offX, offY);
    glUniform2f(e.uMatProps, shininess, fresnel);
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
    glUniform2f(e.uMatProps, 24.0f, 0.25f);
    glBindVertexArray(e.vaoWheel);
    glDrawArrays(GL_TRIANGLES, 0, e.wheelVertCount);
}

static void drawDetailedVehicle(Engine& e, const Mat4& root, const Vec3& bodyColor,
                                int type, bool isPlayer, bool braking) {
    float headMult = 1.0f + e.nightFactor * 2.4f + e.cloudFactor * 0.55f + e.rainFactor * 0.45f;
    float tailMult = (braking ? 2.8f : 1.0f) + e.nightFactor * 1.4f + e.rainFactor * 0.4f;

    if (type == 2) {
        drawBox(e, root * Mat4::translate(0, 1.55f, 0.35f) * Mat4::scale(2.35f, 2.3f, 5.2f),
                e.texWhite, Vec3(0.90f, 0.91f, 0.93f), {0,0,0}, 1,1,0,0, 32.0f + e.wetness * 40.0f, 0.35f + e.wetness * 0.25f);
        drawBox(e, root * Mat4::translate(0, 1.25f, -2.85f) * Mat4::scale(2.25f, 1.85f, 1.6f),
                e.texWhite, bodyColor, {0,0,0}, 1,1,0,0, 48.0f + e.wetness * 40.0f, 0.55f + e.wetness * 0.25f);
        drawBox(e, root * Mat4::translate(0, 1.55f, -3.66f) * Mat4::scale(2.0f, 0.85f, 0.08f),
                e.texWhite, Vec3(0.08f, 0.12f, 0.18f), {0,0,0}, 1,1,0,0, 96.0f, 0.90f);
        drawBox(e, root * Mat4::translate(-0.85f, 0.72f, 2.96f) * Mat4::scale(0.45f, 0.22f, 0.08f),
                e.texWhite, Vec3(0.95f, 0.1f, 0.1f), Vec3(1.2f, 0.05f, 0.05f) * tailMult, 1,1,0,0, 16.0f, 0.2f);
        drawBox(e, root * Mat4::translate( 0.85f, 0.72f, 2.96f) * Mat4::scale(0.45f, 0.22f, 0.08f),
                e.texWhite, Vec3(0.95f, 0.1f, 0.1f), Vec3(1.2f, 0.05f, 0.05f) * tailMult, 1,1,0,0, 16.0f, 0.2f);
        float wz[2] = {-2.2f, 1.75f};
        for (int i = 0; i < 2; ++i) {
            for (int side = -1; side <= 1; side += 2) {
                Mat4 wm = root * Mat4::translate(side * 1.15f, 0.45f, wz[i])
                               * Mat4::rotateX(-e.wheelSpin) * Mat4::scale(0.32f, 0.9f, 0.9f);
                drawWheel(e, wm, Vec3(0.09f, 0.09f, 0.10f));
            }
        }
        return;
    }

    float hBody = (type == 1) ? 0.78f : 0.62f;
    float hCabin = (type == 1) ? 0.72f : 0.56f;
    float lCabin = (type == 1) ? 2.65f : 2.10f;

    float wetShine = 80.0f + e.wetness * 56.0f;
    float wetFresnel = 0.78f + e.wetness * 0.20f;

    drawBox(e, root * Mat4::translate(0, 0.55f, 0) * Mat4::scale(1.92f, hBody, 4.35f),
            e.texWhite, bodyColor, {0,0,0}, 1,1,0,0, wetShine, wetFresnel);
    drawBox(e, root * Mat4::translate(0, 0.55f + hBody * 0.5f + hCabin * 0.48f, 0.15f)
                    * Mat4::scale(1.56f, hCabin, lCabin),
            e.texWhite, bodyColor * 0.92f, {0,0,0}, 1,1,0,0, wetShine, wetFresnel);
    drawBox(e, root * Mat4::translate(0, 0.55f + hBody * 0.5f + hCabin * 0.45f, 0.15f)
                    * Mat4::scale(1.60f, hCabin * 0.72f, lCabin * 0.96f),
            e.texWhite, Vec3(0.07f, 0.10f, 0.15f), {0,0,0}, 1,1,0,0, 128.0f, 0.95f);

    if (isPlayer) {
        drawBox(e, root * Mat4::translate(0, 1.05f, 1.98f) * Mat4::scale(1.78f, 0.08f, 0.34f),
                e.texWhite, Vec3(0.10f, 0.10f, 0.12f), {0,0,0}, 1,1,0,0, 64.0f, 0.6f);
    }

    Vec3 headGlow = Vec3(1.3f, 1.25f, 1.0f) * headMult;
    drawBox(e, root * Mat4::translate(-0.66f, 0.58f, -2.18f) * Mat4::scale(0.42f, 0.18f, 0.06f),
            e.texWhite, Vec3(1.0f, 0.98f, 0.86f), headGlow, 1,1,0,0, 32.0f, 0.4f);
    drawBox(e, root * Mat4::translate( 0.66f, 0.58f, -2.18f) * Mat4::scale(0.42f, 0.18f, 0.06f),
            e.texWhite, Vec3(1.0f, 0.98f, 0.86f), headGlow, 1,1,0,0, 32.0f, 0.4f);

    Vec3 tailGlow = Vec3(1.2f, 0.06f, 0.05f) * tailMult;
    drawBox(e, root * Mat4::translate(-0.66f, 0.62f, 2.18f) * Mat4::scale(0.48f, 0.16f, 0.06f),
            e.texWhite, Vec3(0.95f, 0.1f, 0.1f), tailGlow, 1,1,0,0, 32.0f, 0.3f);
    drawBox(e, root * Mat4::translate( 0.66f, 0.62f, 2.18f) * Mat4::scale(0.48f, 0.16f, 0.06f),
            e.texWhite, Vec3(0.95f, 0.1f, 0.1f), tailGlow, 1,1,0,0, 32.0f, 0.3f);

    float wz[2] = {-1.38f, 1.38f};
    for (int i = 0; i < 2; ++i) {
        for (int side = -1; side <= 1; side += 2) {
            Mat4 wm = root * Mat4::translate(side * 0.94f, 0.36f, wz[i])
                           * Mat4::rotateX(-e.wheelSpin) * Mat4::scale(0.28f, 0.72f, 0.72f);
            drawWheel(e, wm, Vec3(0.08f, 0.08f, 0.09f));
            Mat4 rim = root * Mat4::translate(side * 0.98f, 0.36f, wz[i])
                            * Mat4::rotateX(-e.wheelSpin) * Mat4::scale(0.24f, 0.44f, 0.44f);
            drawWheel(e, rim, Vec3(0.78f, 0.80f, 0.84f));
        }
    }
}

static void renderRain(Engine& e, const Mat4& vp) {
    if (e.rainFactor <= 0.015f) return;

    int activeDrops = std::clamp((int)(NUM_RAINDROPS * e.rainFactor), 4, NUM_RAINDROPS);
    float* dst = e.rainVertBuf.data();
    float streakLen = 0.85f + e.rainFactor * 0.45f + e.speed * 0.018f;
    float slantZ = e.speed * 0.025f;
    float halfW = 0.022f + e.rainFactor * 0.008f;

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

    // Top-left Speedometer Panel (KM/H)
    drawHudRect(e, 0.025f, 0.82f, 0.20f, 0.14f, 0.05f, 0.08f, 0.12f, 0.68f);
    int kmh = (int)(e.speed * 3.6f);
    drawNumber(e, kmh, 0.042f, 0.855f, 0.028f, 0.075f, 0.18f, 0.92f, 1.0f, 0.98f);

    // Nitro Bar
    drawHudRect(e, 0.025f, 0.775f, 0.20f, 0.032f, 0.08f, 0.10f, 0.14f, 0.72f);
    drawHudRect(e, 0.028f, 0.780f, 0.194f * e.nitro, 0.022f, 1.0f, 0.55f, 0.10f, 0.95f);

    // Top-right Score Panel
    drawHudRect(e, 0.74f, 0.82f, 0.235f, 0.14f, 0.05f, 0.08f, 0.12f, 0.68f);
    drawNumber(e, (int)e.score, 0.758f, 0.855f, 0.024f, 0.070f, 1.0f, 0.90f, 0.28f, 0.98f);

    // Top-Center Near-Miss Combo Flash
    if (e.nearMissFlash > 0.02f) {
        drawHudRect(e, 0.39f, 0.85f, 0.22f, 0.095f, 0.10f, 0.95f, 0.45f, 0.82f * e.nearMissFlash);
        drawNumber(e, e.combo, 0.485f, 0.870f, 0.026f, 0.055f, 1.0f, 1.0f, 1.0f, e.nearMissFlash);
    }

    // Steering Buttons (Bottom-Left)
    drawHudRect(e, 0.025f, 0.05f, 0.135f, 0.24f, 1.0f, 1.0f, 1.0f, e.btnLeft ? 0.45f : 0.18f);
    drawHudRect(e, 0.180f, 0.05f, 0.135f, 0.24f, 1.0f, 1.0f, 1.0f, e.btnRight ? 0.45f : 0.18f);
    drawHudRect(e, 0.065f, 0.155f, 0.055f, 0.030f, 1, 1, 1, 0.85f);
    drawHudRect(e, 0.220f, 0.155f, 0.055f, 0.030f, 1, 1, 1, 0.85f);

    // Horn Button ("Klakson" - Amber button above Brake)
    drawHudRect(e, 0.68f, 0.35f, 0.125f, 0.135f, 1.0f, 0.76f, 0.10f, e.btnHorn ? 0.82f : 0.36f);
    drawHudRect(e, 0.715f, 0.402f, 0.022f, 0.032f, 1, 1, 1, 0.92f);
    drawHudRect(e, 0.745f, 0.388f, 0.012f, 0.060f, 1, 1, 1, 0.92f);
    drawHudRect(e, 0.764f, 0.376f, 0.012f, 0.084f, 1, 1, 1, 0.78f);

    // Brake (Red) & Gas/Nitro (Green) Pedals (Bottom-Right)
    drawHudRect(e, 0.68f, 0.05f, 0.125f, 0.25f, 0.95f, 0.20f, 0.18f, e.btnBrake ? 0.68f : 0.32f);
    drawHudRect(e, 0.83f, 0.05f, 0.145f, 0.32f, 0.12f, 0.85f, 0.38f, e.btnGas ? 0.72f : 0.34f);

    // Game Over Overlay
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

    // 1. Dynamic Sky Backdrop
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

    // 2. Dynamic Lighting & Atmosphere (responds smoothly to day/night, clouds, and rain)
    Vec3 sunCol = lerpVec3(Vec3(1.05f, 0.94f, 0.80f), Vec3(1.10f, 0.56f, 0.30f), e.sunsetFactor);
    sunCol = lerpVec3(sunCol, Vec3(0.24f, 0.32f, 0.52f), e.nightFactor);
    sunCol = sunCol * (1.0f - e.cloudFactor * 0.52f) + Vec3(0.75f, 0.82f, 0.95f) * e.lightningFlash;

    Vec3 ambSky = lerpVec3(Vec3(0.36f, 0.44f, 0.56f), Vec3(0.42f, 0.28f, 0.34f), e.sunsetFactor);
    ambSky = lerpVec3(ambSky, Vec3(0.08f, 0.11f, 0.22f), e.nightFactor);
    ambSky = ambSky * (1.0f - e.cloudFactor * 0.32f) + Vec3(0.35f, 0.40f, 0.50f) * e.lightningFlash;

    Vec3 ambGnd = lerpVec3(Vec3(0.16f, 0.15f, 0.17f), Vec3(0.04f, 0.05f, 0.09f), e.nightFactor);

    Vec3 fogCol = lerpVec3(Vec3(0.76f, 0.81f, 0.88f), Vec3(0.78f, 0.46f, 0.34f), e.sunsetFactor);
    fogCol = lerpVec3(fogCol, Vec3(0.05f, 0.07f, 0.14f), e.nightFactor);
    Vec3 overcastFog = lerpVec3(Vec3(0.42f, 0.46f, 0.52f), Vec3(0.04f, 0.05f, 0.09f), e.nightFactor);
    fogCol = lerpVec3(fogCol, overcastFog, e.cloudFactor * 0.78f) + Vec3(0.32f, 0.38f, 0.48f) * e.lightningFlash;

    float fogDensity = 0.0044f + e.cloudFactor * 0.0018f + e.rainFactor * 0.0032f + e.nightFactor * 0.0012f;
    float headlightStrength = std::clamp(e.nightFactor * 1.15f + e.cloudFactor * 0.32f + e.rainFactor * 0.35f + e.sunsetFactor * 0.35f, 0.0f, 1.35f);

    // 3. Dynamic Chase Camera
    float speedRatio = std::clamp((e.speed - 20.0f) / 55.0f, 0.0f, 1.0f);
    float fovRad = (58.0f + speedRatio * 14.0f) * (PI / 180.0f);
    float shakeX = (e.shakeTime > 0.0f) ? std::sin(e.shakeTime * 75.0f) * 0.45f * e.shakeTime : 0.0f;
    float shakeY = (e.shakeTime > 0.0f) ? std::cos(e.shakeTime * 62.0f) * 0.35f * e.shakeTime : 0.0f;

    Vec3 camPos(e.playerX * 0.62f + shakeX, 3.25f + shakeY, 6.85f + speedRatio * 0.65f);
    Vec3 camTarget(e.playerX * 0.82f, 1.35f, -26.0f);
    Mat4 view = Mat4::lookAt(camPos, camTarget, Vec3(0, 1, 0));
    Mat4 proj = Mat4::perspective(fovRad, aspect, 0.35f, 360.0f);
    Mat4 vp = proj * view;

    glUseProgram(e.progScene);
    glUniformMatrix4fv(e.uViewProj, 1, GL_FALSE, vp.m);
    glUniform3f(e.uCamPos, camPos.x, camPos.y, camPos.z);
    glUniform3f(e.uSunDir, 0.48f, 0.56f - e.sunsetFactor * 0.32f, -0.68f);
    glUniform3f(e.uSunColor, sunCol.x, sunCol.y, sunCol.z);
    glUniform3f(e.uAmbSky, ambSky.x, ambSky.y, ambSky.z);
    glUniform3f(e.uAmbGround, ambGnd.x, ambGnd.y, ambGnd.z);
    glUniform3f(e.uFogColor, fogCol.x, fogCol.y, fogCol.z);
    glUniform1f(e.uFogDensity, fogDensity);
    glUniform3f(e.uHeadlightPos, e.playerX, 0.60f, -2.15f);
    glUniform1f(e.uHeadlightStrength, headlightStrength);
    glActiveTexture(GL_TEXTURE0);
    glUniform1i(e.uTex, 0);

    // 4. Ground & Wet/Dry Main 4-Lane Asphalt Road
    float roadScroll = -e.worldDist * 0.085f;
    drawBox(e, Mat4::translate(0, -0.55f, -150.0f) * Mat4::scale(240.0f, 0.5f, 380.0f),
            e.texConcrete, Vec3(0.32f, 0.34f, 0.33f), {0,0,0}, 24.0f, 36.0f, 0, roadScroll * 0.6f, 8.0f, 0.08f);

    float wetTint = 1.0f - e.wetness * 0.28f;
    float roadShine = 28.0f + e.wetness * 115.0f;
    float roadFresnel = 0.22f + e.wetness * 0.74f;
    drawBox(e, Mat4::translate(0, -0.25f, -150.0f) * Mat4::scale(16.0f, 0.5f, 360.0f),
            e.texAsphalt, Vec3(wetTint, wetTint, wetTint + e.wetness * 0.04f), {0,0,0},
            1.0f, 30.0f, 0.0f, roadScroll, roadShine, roadFresnel);

    for (int side = -1; side <= 1; side += 2) {
        drawBox(e, Mat4::translate(side * 8.55f, 0.35f, -150.0f) * Mat4::scale(0.8f, 0.85f, 360.0f),
                e.texConcrete, Vec3(0.82f, 0.82f, 0.80f), {0,0,0}, 1.0f, 32.0f, 0, roadScroll, 12.0f, 0.12f);
        drawBox(e, Mat4::translate(side * 11.2f, 0.02f, -150.0f) * Mat4::scale(4.6f, 0.35f, 360.0f),
                e.texConcrete, Vec3(0.62f, 0.64f, 0.66f), {0,0,0}, 2.0f, 40.0f, 0, roadScroll, 10.0f, 0.10f);
    }

    // 5. Continuous Elevated Flyovers & Streetlamps
    {
        const float flyX = -12.2f;
        const float flyY = 8.6f;
        drawBox(e, Mat4::translate(flyX, flyY + 0.52f, -150.0f) * Mat4::scale(10.2f, 0.18f, 360.0f),
                e.texAsphalt, Vec3(wetTint, wetTint, wetTint), {0,0,0}, 0.5f, 30.0f, 0.0f, roadScroll, roadShine, roadFresnel);
        drawBox(e, Mat4::translate(flyX, flyY, -150.0f) * Mat4::scale(11.0f, 0.95f, 360.0f),
                e.texConcrete, Vec3(0.84f, 0.84f, 0.82f), {0,0,0}, 2.0f, 36.0f, 0, roadScroll, 14.0f, 0.14f);
        drawBox(e, Mat4::translate(flyX - 5.2f, flyY + 1.05f, -150.0f) * Mat4::scale(0.55f, 1.15f, 360.0f),
                e.texConcrete, Vec3(0.90f, 0.90f, 0.88f), {0,0,0}, 1.0f, 36.0f, 0, roadScroll, 14.0f, 0.12f);
        drawBox(e, Mat4::translate(flyX + 5.2f, flyY + 1.05f, -150.0f) * Mat4::scale(0.55f, 1.15f, 360.0f),
                e.texConcrete, Vec3(0.90f, 0.90f, 0.88f), {0,0,0}, 1.0f, 36.0f, 0, roadScroll, 14.0f, 0.12f);

        const float flyR = 14.5f;
        const float flyRY = 11.2f;
        drawBox(e, Mat4::translate(flyR, flyRY, -150.0f) * Mat4::scale(9.6f, 0.95f, 360.0f),
                e.texConcrete, Vec3(0.82f, 0.83f, 0.85f), {0,0,0}, 2.0f, 36.0f, 0, roadScroll, 14.0f, 0.14f);
        drawBox(e, Mat4::translate(flyR - 4.5f, flyRY + 1.0f, -150.0f) * Mat4::scale(0.5f, 1.1f, 360.0f),
                e.texConcrete, Vec3(0.88f, 0.88f, 0.90f), {0,0,0}, 1.0f, 36.0f, 0, roadScroll, 14.0f, 0.12f);

        float lampPower = 0.25f + e.nightFactor * 3.2f + e.sunsetFactor * 1.4f + e.cloudFactor * 0.85f;
        Vec3 lampGlow = Vec3(1.0f, 0.82f, 0.45f) * lampPower;

        const float pillarSpacing = 26.0f;
        int baseIdx = (int)std::floor(e.worldDist / pillarSpacing);
        float fracOffset = std::fmod(e.worldDist, pillarSpacing);

        for (int i = -1; i < 14; ++i) {
            float z = fracOffset - i * pillarSpacing;
            int segId = baseIdx + i;

            drawBox(e, Mat4::translate(flyX, flyY * 0.5f, z) * Mat4::scale(2.1f, flyY, 2.2f),
                    e.texConcrete, Vec3(0.76f, 0.76f, 0.74f), {0,0,0}, 1.0f, 2.0f, 0, 0, 12.0f, 0.12f);
            drawBox(e, Mat4::translate(flyX, flyY - 0.85f, z) * Mat4::scale(8.8f, 1.15f, 2.4f),
                    e.texConcrete, Vec3(0.82f, 0.82f, 0.80f), {0,0,0}, 2.0f, 1.0f, 0, 0, 12.0f, 0.12f);

            drawBox(e, Mat4::translate(flyR, flyRY * 0.5f, z) * Mat4::scale(2.0f, flyRY, 2.1f),
                    e.texConcrete, Vec3(0.75f, 0.76f, 0.78f), {0,0,0}, 1.0f, 2.5f, 0, 0, 12.0f, 0.12f);
            drawBox(e, Mat4::translate(flyR, flyRY - 0.85f, z) * Mat4::scale(7.8f, 1.1f, 2.2f),
                    e.texConcrete, Vec3(0.80f, 0.81f, 0.83f), {0,0,0}, 2.0f, 1.0f, 0, 0, 12.0f, 0.12f);

            drawBox(e, Mat4::translate(8.8f, 3.6f, z) * Mat4::scale(0.18f, 7.2f, 0.18f),
                    e.texWhite, Vec3(0.45f, 0.48f, 0.52f), {0,0,0}, 1,1,0,0, 48.0f, 0.5f);
            drawBox(e, Mat4::translate(7.9f, 7.1f, z) * Mat4::scale(2.0f, 0.14f, 0.16f),
                    e.texWhite, Vec3(0.45f, 0.48f, 0.52f), {0,0,0}, 1,1,0,0, 48.0f, 0.5f);
            drawBox(e, Mat4::translate(7.1f, 6.95f, z) * Mat4::scale(0.78f, 0.14f, 0.28f),
                    e.texWhite, Vec3(1.0f, 0.94f, 0.78f), lampGlow, 1,1,0,0, 16.0f, 0.2f);

            if (lampPower > 0.8f) {
                drawBox(e, Mat4::translate(flyX + 4.8f, flyY - 0.52f, z) * Mat4::scale(0.8f, 0.12f, 0.35f),
                        e.texWhite, Vec3(1.0f, 0.92f, 0.76f), lampGlow * 0.9f, 1,1,0,0, 16.0f, 0.2f);
            }

            if ((segId % 6) == 0) {
                drawBox(e, Mat4::translate(0.0f, 10.2f, z) * Mat4::scale(58.0f, 1.4f, 8.2f),
                        e.texConcrete, Vec3(0.84f, 0.84f, 0.86f), {0,0,0}, 8.0f, 1.0f, 0, 0, 14.0f, 0.15f);
                drawBox(e, Mat4::translate(0.0f, 11.4f, z + 3.9f) * Mat4::scale(58.0f, 1.1f, 0.5f),
                        e.texConcrete, Vec3(0.90f, 0.90f, 0.92f), {0,0,0}, 8.0f, 1.0f, 0, 0, 14.0f, 0.15f);
                drawBox(e, Mat4::translate(0.0f, 10.4f, z + 4.2f) * Mat4::scale(10.5f, 1.85f, 0.18f),
                        e.texWhite, Vec3(0.08f, 0.48f, 0.22f),
                        Vec3(0.05f, 0.32f, 0.14f) * (0.3f + e.nightFactor * 1.4f), 1,1,0,0, 32.0f, 0.35f);
            }
        }

        for (const auto& fc : e.flyoverTraffic) {
            Mat4 m = Mat4::translate(flyX + fc.laneOffset, flyY + 0.62f, fc.z);
            if (fc.speed < 0) m = m * Mat4::rotateY(PI);
            drawDetailedVehicle(e, m, fc.color, 0, false, false);
        }
    }

    // 6. High-Rise Skyscrapers
    {
        float winGlowStr = 0.08f + e.nightFactor * 1.35f + e.sunsetFactor * 0.55f + e.cloudFactor * 0.28f;
        Vec3 winEmissive = Vec3(1.0f, 0.88f, 0.64f) * winGlowStr;

        const float bSpacing = 22.0f;
        int baseB = (int)std::floor(e.worldDist / bSpacing);
        float fracB = std::fmod(e.worldDist, bSpacing);

        for (int i = -1; i < 16; ++i) {
            float z = fracB - i * bSpacing;
            int id = baseB + i;

            for (int side = -1; side <= 1; side += 2) {
                uint32_t seed = (uint32_t)(id * 131 + (side > 0 ? 7919 : 3571));
                float bw = 11.0f + hashFloat(seed + 1) * 9.0f;
                float bd = 12.0f + hashFloat(seed + 2) * 8.0f;
                float bh = 22.0f + hashFloat(seed + 3) * 52.0f;

                float bx = (side < 0)
                    ? (-21.0f - bw * 0.5f - hashFloat(seed + 4) * 5.0f)
                    : ( 22.5f + bw * 0.5f + hashFloat(seed + 4) * 5.0f);

                float tintR = 0.72f + hashFloat(seed + 5) * 0.28f;
                float tintG = 0.78f + hashFloat(seed + 6) * 0.22f;
                float tintB = 0.85f + hashFloat(seed + 7) * 0.15f;

                drawBox(e, Mat4::translate(bx, bh * 0.5f, z) * Mat4::scale(bw, bh, bd),
                        e.texBuilding, Vec3(tintR, tintG, tintB), winEmissive,
                        bw / 8.0f, bh / 14.0f, 0, 0, 96.0f, 0.72f);

                drawBox(e, Mat4::translate(bx, bh + 1.8f, z) * Mat4::scale(bw * 0.65f, 3.6f, bd * 0.65f),
                        e.texConcrete, Vec3(0.68f, 0.70f, 0.74f), {0,0,0}, 1,1,0,0, 24.0f, 0.25f);
                if (e.nightFactor > 0.35f && (id % 2 == 0)) {
                    float blink = (std::sin(e.elapsed * 3.5f + id) > 0.0f) ? 2.5f : 0.4f;
                    drawBox(e, Mat4::translate(bx, bh + 4.1f, z) * Mat4::scale(0.8f, 0.8f, 0.8f),
                            e.texWhite, Vec3(1.0f, 0.1f, 0.1f), Vec3(1.5f, 0.08f, 0.08f) * blink * e.nightFactor,
                            1,1,0,0, 16.0f, 0.1f);
                }

                float bh2 = 38.0f + hashFloat(seed + 11) * 68.0f;
                float bx2 = bx + side * (bw + 10.0f);
                drawBox(e, Mat4::translate(bx2, bh2 * 0.5f, z - 8.0f) * Mat4::scale(16.0f, bh2, 16.0f),
                        e.texBuilding, Vec3(tintR * 0.88f, tintG * 0.90f, tintB), winEmissive * 0.85f,
                        2.0f, bh2 / 16.0f, 0, 0, 64.0f, 0.55f);
            }
        }
    }

    // 7. Traffic Vehicles
    for (const auto& c : e.traffic) {
        if (c.z < -310.0f || c.z > 25.0f) continue;
        Mat4 m = Mat4::translate(c.x, 0.0f, c.z);
        drawDetailedVehicle(e, m, c.color, c.type, false, c.honkReact > 0.2f);
    }

    // 8. Player Sports Car
    {
        Mat4 playerM = Mat4::translate(e.playerX, 0.0f, 0.0f)
                     * Mat4::rotateZ(e.playerRoll)
                     * Mat4::rotateY(-e.playerVX * 0.015f);
        drawDetailedVehicle(e, playerM, Vec3(0.88f, 0.11f, 0.14f), 0, true, e.btnBrake);

        if (e.btnGas && e.nitro > 0.05f && !e.gameOver) {
            float flameLen = 0.6f + 0.35f * std::sin(e.worldDist * 4.5f);
            drawBox(e, playerM * Mat4::translate(-0.42f, 0.32f, 2.28f + flameLen * 0.4f)
                               * Mat4::scale(0.18f, 0.16f, flameLen),
                    e.texWhite, Vec3(0.25f, 0.72f, 1.0f), Vec3(0.6f, 1.8f, 3.0f), 1,1,0,0, 16.0f, 0.1f);
            drawBox(e, playerM * Mat4::translate( 0.42f, 0.32f, 2.28f + flameLen * 0.4f)
                               * Mat4::scale(0.18f, 0.16f, flameLen),
                    e.texWhite, Vec3(0.25f, 0.72f, 1.0f), Vec3(0.6f, 1.8f, 3.0f), 1,1,0,0, 16.0f, 0.1f);
        }
    }

    // 9. 3D Rain Streaks
    renderRain(e, vp);

    // 10. Clean HUD & Touch Controls
    renderHud(e);

    eglSwapBuffers(e.display, e.surface);
}

// ===================== EGL & ANDROID LIFECYCLE =====================
static int initDisplay(Engine& e) {
    e.display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    eglInitialize(e.display, nullptr, nullptr);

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
    eglChooseConfig(e.display, attribs24, &config, 1, &numConfigs);
    if (numConfigs == 0) eglChooseConfig(e.display, attribs16, &config, 1, &numConfigs);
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

    glClearColor(0.05f, 0.07f, 0.12f, 1.0f);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);

    e.progScene = linkProgram(kSceneVS, kSceneFS);
    e.progSky   = linkProgram(kSkyVS, kSkyFS);
    e.progRain  = linkProgram(kRainVS, kRainFS);
    e.progHud   = linkProgram(kHudVS, kHudFS);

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
    e.progScene = e.progSky = e.progRain = e.progHud = 0;
    e.vaoBox = e.vboBox = e.vaoWheel = e.vboWheel = 0;
    e.vaoQuad = e.vboQuad = e.vaoSky = e.vboSky = e.vaoRain = e.vboRain = 0;
    e.texWhite = e.texAsphalt = e.texBuilding = e.texConcrete = 0;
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
