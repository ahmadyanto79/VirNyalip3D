#include <jni.h>
#include <cmath>
#include <algorithm>
#include <string>

extern "C" {

JNIEXPORT jstring JNICALL
Java_com_vir_nyalip3d_MainActivity_nativeGetEngineSignature(JNIEnv* env, jobject /*thiz*/) {
    std::string sig = "VirNyalip3D Ultra Engine v3.0 (C++17 NDK + Three.js WebGL2 PBR)";
    return env->NewStringUTF(sig.c_str());
}

JNIEXPORT jint JNICALL
Java_com_vir_nyalip3d_MainActivity_nativeCalcComboBonus(
        JNIEnv* /*env*/, jobject /*thiz*/,
        jint combo, jfloat speedKmh, jboolean raining) {
    float c = static_cast<float>(std::max(1, static_cast<int>(combo)));
    float spdFactor = std::clamp(speedKmh / 120.0f, 0.8f, 2.6f);
    float rainBonus = raining ? 1.35f : 1.0f;
    int pts = static_cast<int>(std::round((160.0f + c * 55.0f) * spdFactor * rainBonus));
    return static_cast<jint>(pts);
}

} // extern "C"
