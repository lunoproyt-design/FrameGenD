#include "gl_core.h"
#include <ctime>
#include <vector>
#include <cstring>

namespace fg {

int64_t nowNs() {
  timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return int64_t(ts.tv_sec) * 1000000000LL + ts.tv_nsec;
}

static bool hasToken(const char* list, const char* token) {
  if (!list || !token || !*token || strchr(token, ' ')) return false;
  const size_t n = strlen(token);
  const char* p = list;
  while ((p = strstr(p, token)) != nullptr) {
    const bool left = (p == list) || p[-1] == ' ';
    const bool right = p[n] == '\0' || p[n] == ' ';
    if (left && right) return true;
    p += n;
  }
  return false;
}

bool EglContext::init(ANativeWindow* window) {
  if (!window) { LOGE("ANativeWindow nulo"); return false; }
  dpy_ = eglGetDisplay(EGL_DEFAULT_DISPLAY);
  if (dpy_ == EGL_NO_DISPLAY || !eglInitialize(dpy_, nullptr, nullptr)) {
    LOGE("eglInitialize falló: 0x%x", eglGetError());
    dpy_ = EGL_NO_DISPLAY;  // No llamar eglTerminate sobre un display no inicializado.
    return false;
  }
  const char* displayExts = eglQueryString(dpy_, EGL_EXTENSIONS);
  exts_ = displayExts ? displayExts : "";
  if (!hasExtension("EGL_KHR_create_context")) {
    LOGE("EGL_KHR_create_context no disponible; no se puede solicitar GLES 3.1 explícitamente");
    destroy(); return false;
  }

  const EGLint cfgAttrs[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT_KHR,
      EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8,
      EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 0, EGL_DEPTH_SIZE, 0,
      EGL_STENCIL_SIZE, 0, EGL_NONE};
  EGLint n = 0;
  if (!eglChooseConfig(dpy_, cfgAttrs, &cfg_, 1, &n) || n < 1) {
    LOGE("eglChooseConfig GLES3 falló: 0x%x", eglGetError()); destroy(); return false;
  }

  std::vector<EGLint> ctxAttrs = {EGL_CONTEXT_MAJOR_VERSION_KHR, 3,
                                  EGL_CONTEXT_MINOR_VERSION_KHR, 1};
  if (hasExtension("EGL_IMG_context_priority")) {
    ctxAttrs.push_back(EGL_CONTEXT_PRIORITY_LEVEL_IMG);
    ctxAttrs.push_back(EGL_CONTEXT_PRIORITY_HIGH_IMG);
  }
  ctxAttrs.push_back(EGL_NONE);
  ctx_ = eglCreateContext(dpy_, cfg_, EGL_NO_CONTEXT, ctxAttrs.data());
  if (ctx_ == EGL_NO_CONTEXT && ctxAttrs.size() > 5) {
    LOGW("No se pudo crear GLES 3.1 con prioridad alta; reintentando prioridad normal (EGL 0x%x)", eglGetError());
    highPrio_ = false;
    const EGLint plain[] = {EGL_CONTEXT_MAJOR_VERSION_KHR, 3,
                            EGL_CONTEXT_MINOR_VERSION_KHR, 1, EGL_NONE};
    ctx_ = eglCreateContext(dpy_, cfg_, EGL_NO_CONTEXT, plain);
  } else if (ctx_ != EGL_NO_CONTEXT && hasExtension("EGL_IMG_context_priority")) {
    EGLint actualPriority = EGL_CONTEXT_PRIORITY_MEDIUM_IMG;
    highPrio_ = eglQueryContext(dpy_, ctx_, EGL_CONTEXT_PRIORITY_LEVEL_IMG, &actualPriority) == EGL_TRUE &&
                actualPriority == EGL_CONTEXT_PRIORITY_HIGH_IMG;
    if (!highPrio_) LOGW("Contexto creado, pero prioridad HIGH no confirmada por eglQueryContext");
  }
  if (ctx_ == EGL_NO_CONTEXT) { LOGE("eglCreateContext GLES 3.1 falló: 0x%x", eglGetError()); destroy(); return false; }

  surf_ = eglCreateWindowSurface(dpy_, cfg_, window, nullptr);
  if (surf_ == EGL_NO_SURFACE) { LOGE("eglCreateWindowSurface falló: 0x%x", eglGetError()); destroy(); return false; }
  if (!eglMakeCurrent(dpy_, surf_, surf_, ctx_)) { LOGE("eglMakeCurrent falló: 0x%x", eglGetError()); destroy(); return false; }
  if (!eglSwapInterval(dpy_, 1)) LOGW("eglSwapInterval(1) no aceptado: 0x%x", eglGetError());

  GLint major = 0, minor = 0;
  glGetIntegerv(GL_MAJOR_VERSION, &major);
  glGetIntegerv(GL_MINOR_VERSION, &minor);
  glesMajor_ = major; glesMinor_ = minor;
  LOGI("GL_RENDERER=%s | GL_VERSION=%s | ES %d.%d | ctx prioridad alta=%d",
       glGetString(GL_RENDERER), glGetString(GL_VERSION), major, minor, highPrio_);
  if (major < 3 || (major == 3 && minor < 1)) {
    LOGE("El contexto entregado es GLES %d.%d; se requiere GLES 3.1", major, minor);
    destroy(); return false;
  }
  return true;
}

void EglContext::destroy() {
  if (dpy_ == EGL_NO_DISPLAY) return;
  eglMakeCurrent(dpy_, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
  if (surf_ != EGL_NO_SURFACE) eglDestroySurface(dpy_, surf_);
  if (ctx_ != EGL_NO_CONTEXT) eglDestroyContext(dpy_, ctx_);
  eglTerminate(dpy_);
  dpy_ = EGL_NO_DISPLAY; surf_ = EGL_NO_SURFACE; ctx_ = EGL_NO_CONTEXT;
  cfg_ = nullptr; exts_.clear(); highPrio_ = false; glesMajor_ = glesMinor_ = 0;
}

bool EglContext::swap() {
  if (dpy_ == EGL_NO_DISPLAY || surf_ == EGL_NO_SURFACE) return false;
  if (eglSwapBuffers(dpy_, surf_) == EGL_TRUE) return true;
  const EGLint err = eglGetError();
  LOGE("eglSwapBuffers falló: 0x%x%s", err,
       err == EGL_BAD_SURFACE ? " (BAD_SURFACE)" :
       err == EGL_CONTEXT_LOST ? " (CONTEXT_LOST)" : "");
  return false;
}

void EglContext::surfaceSize(int* w, int* h) const {
  EGLint ew = 0, eh = 0;
  eglQuerySurface(dpy_, surf_, EGL_WIDTH, &ew);
  eglQuerySurface(dpy_, surf_, EGL_HEIGHT, &eh);
  *w = ew; *h = eh;
}

bool EglContext::hasExtension(const char* name) const { return hasToken(exts_.c_str(), name); }

static GLuint compile(GLenum type, const std::string& src) {
  GLuint s = glCreateShader(type);
  if (!s) { LOGE("glCreateShader devolvió 0"); return 0; }
  const char* p = src.c_str();
  glShaderSource(s, 1, &p, nullptr);
  glCompileShader(s);
  GLint ok = 0;
  glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
  if (!ok) {
    char log[4096];
    glGetShaderInfoLog(s, sizeof(log), nullptr, log);
    LOGE("Shader (%s) no compila:\n%s", type == GL_COMPUTE_SHADER ? "compute" : "gfx", log);
    glDeleteShader(s);
    return 0;
  }
  return s;
}

static GLuint link(GLuint a, GLuint b) {
  GLuint p = glCreateProgram();
  if (!p) { LOGE("glCreateProgram devolvió 0"); glDeleteShader(a); if (b) glDeleteShader(b); return 0; }
  glAttachShader(p, a);
  if (b) glAttachShader(p, b);
  glLinkProgram(p);
  GLint ok = 0;
  glGetProgramiv(p, GL_LINK_STATUS, &ok);
  glDeleteShader(a);
  if (b) glDeleteShader(b);
  if (!ok) {
    char log[4096];
    glGetProgramInfoLog(p, sizeof(log), nullptr, log);
    LOGE("Programa no enlaza:\n%s", log);
    glDeleteProgram(p);
    return 0;
  }
  return p;
}

GLuint buildProgram(const std::string& vs, const std::string& fs) {
  GLuint v = compile(GL_VERTEX_SHADER, vs);
  GLuint f = compile(GL_FRAGMENT_SHADER, fs);
  if (!v || !f) { if (v) glDeleteShader(v); if (f) glDeleteShader(f); return 0; }
  return link(v, f);
}

GLuint buildCompute(const std::string& cs) {
  GLuint c = compile(GL_COMPUTE_SHADER, cs);
  return c ? link(c, 0) : 0;
}

}  // namespace fg
