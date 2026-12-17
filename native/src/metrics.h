#pragma once
#include "gl_core.h"

namespace fg {

int64_t threadCpuNs();
// Carga de GPU del sistema vía kgsl. En Android 15 el SELinux de apps normales suele denegarla → -1.
double readKgslBusyPct();

// Tiempo de GPU real (ms) de dos ámbitos por frame con GL_EXT_disjoint_timer_query (Adreno lo soporta).
// Ámbito 0 = ingesta + estimación de movimiento (+ historial). Ámbito 1 = presentación.
// Anillo de 4 queries: se leen sin bloquear la GPU (resultado con ~2-3 frames de retraso).
class GpuTimer {
 public:
  bool init();
  bool supported() const { return ok_; }
  void begin(int scope, uint64_t frame);
  void end(int scope);
  void poll();
  void takeAverages(double outMs[2]);  // -1 si no hubo muestras; reinicia acumuladores
  void destroy();

 private:
  static constexpr int kScopes = 2, kRing = 4;
  bool ok_ = false;
  GLuint q_[kScopes][kRing] = {};
  bool busy_[kScopes][kRing] = {};
  bool active_[kScopes] = {};
  int cur_[kScopes] = {};
  double sum_[kScopes] = {};
  int cnt_[kScopes] = {};
  PFNGLGENQUERIESEXTPROC genQ_ = nullptr;
  PFNGLDELETEQUERIESEXTPROC delQ_ = nullptr;
  PFNGLBEGINQUERYEXTPROC beginQ_ = nullptr;
  PFNGLENDQUERYEXTPROC endQ_ = nullptr;
  PFNGLGETQUERYOBJECTUIVEXTPROC getQ_ = nullptr;
  PFNGLGETQUERYOBJECTUI64VEXTPROC getQ64_ = nullptr;
};

// Latencia "timestamp de captura → presentación real en pantalla" con EGL_ANDROID_get_frame_timestamps.
// OJO: no incluye el tramo juego→SurfaceFlinger ni el táctil→foton. Ver README.
class LatencyTracker {
 public:
  bool init(const EglContext& egl);
  bool supported() const { return ok_; }
  void beforeSwap();
  void afterSwap(int64_t captureTsNs);
  void poll();
  void take(double* avgMs, double* maxMs);  // -1 si no hubo muestras; reinicia

 private:
  struct Entry { uint64_t id; int64_t capTs; bool used; };
  static constexpr int kRing = 16;
  bool ok_ = false, haveId_ = false;
  EGLDisplay dpy_ = EGL_NO_DISPLAY;
  EGLSurface surf_ = EGL_NO_SURFACE;
  uint64_t pendingId_ = 0, lastId_ = 0;
  Entry ring_[kRing] = {};
  double sum_ = 0, max_ = 0;
  int n_ = 0;
  PFNEGLGETNEXTFRAMEIDANDROIDPROC getNext_ = nullptr;
  PFNEGLGETFRAMETIMESTAMPSANDROIDPROC getTs_ = nullptr;
};

}  // namespace fg
