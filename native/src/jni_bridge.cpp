#include <android/native_window_jni.h>
#include <android/surface_texture_jni.h>
#include <jni.h>
#include <memory>
#include <mutex>
#include "engine.h"
#include "gl_core.h"

static std::mutex g_mu;
static std::unique_ptr<fg::Engine> g_engine;

extern "C" {

JNIEXPORT jboolean JNICALL Java_dev_framegen_NativeBridge_start(JNIEnv* env, jclass, jobject surface, jobject st,
                                                                jint w, jint h, jint viz, jboolean history,
                                                                jint radius, jint lambda) {
  std::lock_guard<std::mutex> lk(g_mu);
  g_engine.reset();
  ANativeWindow* win = ANativeWindow_fromSurface(env, surface);
  ASurfaceTexture* ast = ASurfaceTexture_fromSurfaceTexture(env, st);
  if (!win || !ast) {
    LOGE("No se pudo obtener ANativeWindow/ASurfaceTexture");
    if (win) ANativeWindow_release(win);
    if (ast) ASurfaceTexture_release(ast);
    return JNI_FALSE;
  }
  fg::EngineConfig cfg;
  cfg.captureW = w; cfg.captureH = h; cfg.vizMode = viz; cfg.keepHistory = history;
  cfg.searchRadius = radius; cfg.lambda = lambda;
  g_engine = std::make_unique<fg::Engine>();
  if (!g_engine->start(win, ast, cfg)) {  // start() libera win/ast vía stop() solo si llegaron a asignarse
    g_engine.reset();
    return JNI_FALSE;
  }
  return JNI_TRUE;
}

JNIEXPORT void JNICALL Java_dev_framegen_NativeBridge_stop(JNIEnv*, jclass) {
  std::lock_guard<std::mutex> lk(g_mu);
  g_engine.reset();
}

JNIEXPORT void JNICALL Java_dev_framegen_NativeBridge_onFrameAvailable(JNIEnv*, jclass) {
  std::lock_guard<std::mutex> lk(g_mu);
  if (g_engine) g_engine->onFrameAvailable();
}

JNIEXPORT void JNICALL Java_dev_framegen_NativeBridge_setCaptureSize(JNIEnv*, jclass, jint w, jint h) {
  std::lock_guard<std::mutex> lk(g_mu);
  if (g_engine) g_engine->setCaptureSize(w, h);
}

JNIEXPORT void JNICALL Java_dev_framegen_NativeBridge_setViz(JNIEnv*, jclass, jint mode) {
  std::lock_guard<std::mutex> lk(g_mu);
  if (g_engine) g_engine->setViz(mode);
}

JNIEXPORT void JNICALL Java_dev_framegen_NativeBridge_setKeepHistory(JNIEnv*, jclass, jboolean on) {
  std::lock_guard<std::mutex> lk(g_mu);
  if (g_engine) g_engine->setKeepHistory(on);
}

JNIEXPORT jdoubleArray JNICALL Java_dev_framegen_NativeBridge_getStats(JNIEnv* env, jclass) {
  double s[fg::S_COUNT];
  for (double& v : s) v = -1;
  {
    std::lock_guard<std::mutex> lk(g_mu);
    if (g_engine) g_engine->getStats(s);
  }
  jdoubleArray arr = env->NewDoubleArray(fg::S_COUNT);
  env->SetDoubleArrayRegion(arr, 0, fg::S_COUNT, s);
  return arr;
}

}  // extern "C"
