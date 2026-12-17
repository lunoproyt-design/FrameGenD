#pragma once
// Utilidades EGL/GL comunes. Contexto GLES 3.1+ con prioridad HIGH si EGL_IMG_context_priority existe
// (Adreno lo expone): reduce la espera frente al juego, que compite por la misma GPU.
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl31.h>
#include <GLES2/gl2ext.h>
#include <android/log.h>
#include <android/native_window.h>
#include <cstdint>
#include <string>

#define FG_TAG "FrameGen"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, FG_TAG, __VA_ARGS__)
#define LOGW(...) __android_log_print(ANDROID_LOG_WARN, FG_TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, FG_TAG, __VA_ARGS__)

#ifndef EGL_CONTEXT_PRIORITY_LEVEL_IMG
#define EGL_CONTEXT_PRIORITY_LEVEL_IMG 0x3100
#define EGL_CONTEXT_PRIORITY_HIGH_IMG 0x3101
#define EGL_CONTEXT_PRIORITY_MEDIUM_IMG 0x3102
#endif

namespace fg {

int64_t nowNs();  // CLOCK_MONOTONIC

class EglContext {
 public:
  bool init(ANativeWindow* window);
  void destroy();
  bool swap();
  void surfaceSize(int* w, int* h) const;
  bool hasExtension(const char* name) const;
  EGLDisplay display() const { return dpy_; }
  EGLSurface surface() const { return surf_; }
  bool highPriority() const { return highPrio_; }

 private:
  EGLDisplay dpy_ = EGL_NO_DISPLAY;
  EGLContext ctx_ = EGL_NO_CONTEXT;
  EGLSurface surf_ = EGL_NO_SURFACE;
  EGLConfig cfg_ = nullptr;
  std::string exts_;
  bool highPrio_ = false;
  int glesMajor_ = 0, glesMinor_ = 0;
};

GLuint buildProgram(const std::string& vs, const std::string& fs);
GLuint buildCompute(const std::string& cs);

}  // namespace fg
