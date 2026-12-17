#include "metrics.h"
#include <cstdio>
#include <cstring>
#include <ctime>

namespace fg {

static bool hasGlExtension(const char* list, const char* token) {
  if (!list || !token || !*token || strchr(token, ' ')) return false;
  const size_t n = strlen(token);
  const char* p = list;
  while ((p = strstr(p, token)) != nullptr) {
    if ((p == list || p[-1] == ' ') && (p[n] == '\0' || p[n] == ' ')) return true;
    p += n;
  }
  return false;
}

int64_t threadCpuNs() {
  timespec ts;
  clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
  return int64_t(ts.tv_sec) * 1000000000LL + ts.tv_nsec;
}

double readKgslBusyPct() {
  static const char* kPaths[] = {"/sys/class/kgsl/kgsl-3d0/gpu_busy_percentage",
                                 "/sys/class/kgsl/kgsl-3d0/devfreq/gpu_load"};
  for (const char* p : kPaths) {
    FILE* f = fopen(p, "r");
    if (!f) continue;
    int v = -1;
    int r = fscanf(f, "%d", &v);
    fclose(f);
    if (r == 1 && v >= 0 && v <= 100) return v;
  }
  return -1;
}

// ---------------------------------------------------------------------------------------------
bool GpuTimer::init() {
  const char* ext = reinterpret_cast<const char*>(glGetString(GL_EXTENSIONS));
  if (!hasGlExtension(ext, "GL_EXT_disjoint_timer_query")) { LOGW("GL_EXT_disjoint_timer_query no disponible"); return false; }
  genQ_ = (PFNGLGENQUERIESEXTPROC)eglGetProcAddress("glGenQueriesEXT");
  delQ_ = (PFNGLDELETEQUERIESEXTPROC)eglGetProcAddress("glDeleteQueriesEXT");
  beginQ_ = (PFNGLBEGINQUERYEXTPROC)eglGetProcAddress("glBeginQueryEXT");
  endQ_ = (PFNGLENDQUERYEXTPROC)eglGetProcAddress("glEndQueryEXT");
  getQ_ = (PFNGLGETQUERYOBJECTUIVEXTPROC)eglGetProcAddress("glGetQueryObjectuivEXT");
  getQ64_ = (PFNGLGETQUERYOBJECTUI64VEXTPROC)eglGetProcAddress("glGetQueryObjectui64vEXT");
  if (!genQ_ || !delQ_ || !beginQ_ || !endQ_ || !getQ_ || !getQ64_) return false;
  ok_ = true;  // Permite liberar también una reserva parcial si el driver falla.
  for (int s = 0; s < kScopes; s++) {
    genQ_(kRing, q_[s]);
    for (int i = 0; i < kRing; ++i) {
      if (!q_[s][i]) { LOGW("No se pudieron reservar queries GPU"); destroy(); return false; }
    }
  }
  GLint dummy = 0;
  glGetIntegerv(GL_GPU_DISJOINT_EXT, &dummy);  // limpia el flag
  ok_ = true;
  return true;
}

void GpuTimer::begin(int scope, uint64_t frame) {
  if (!ok_ || scope < 0 || scope >= kScopes || active_[scope]) return;
  int i = int(frame % kRing);
  if (busy_[scope][i]) { active_[scope] = false; return; }  // resultado aún sin leer: saltar muestra
  beginQ_(GL_TIME_ELAPSED_EXT, q_[scope][i]);
  cur_[scope] = i;
  active_[scope] = true;
}

void GpuTimer::end(int scope) {
  if (!ok_ || scope < 0 || scope >= kScopes || !active_[scope]) return;
  endQ_(GL_TIME_ELAPSED_EXT);
  busy_[scope][cur_[scope]] = true;
  active_[scope] = false;
}

void GpuTimer::poll() {
  if (!ok_) return;
  GLint disjoint = 0;
  glGetIntegerv(GL_GPU_DISJOINT_EXT, &disjoint);
  for (int s = 0; s < kScopes; s++)
    for (int i = 0; i < kRing; i++) {
      if (!busy_[s][i] || (active_[s] && cur_[s] == i)) continue;
      GLuint avail = 0;
      getQ_(q_[s][i], GL_QUERY_RESULT_AVAILABLE_EXT, &avail);
      if (!avail) continue;
      GLuint64 ns = 0;
      getQ64_(q_[s][i], GL_QUERY_RESULT_EXT, &ns);
      busy_[s][i] = false;
      if (!disjoint) { sum_[s] += double(ns) / 1e6; cnt_[s]++; }
    }
}

void GpuTimer::takeAverages(double out[2]) {
  for (int s = 0; s < kScopes; s++) {
    out[s] = cnt_[s] ? sum_[s] / cnt_[s] : -1.0;
    sum_[s] = 0; cnt_[s] = 0;
  }
}

void GpuTimer::destroy() {
  if (!ok_) return;
  for (int s = 0; s < kScopes; s++) { delQ_(kRing, q_[s]); for (int i = 0; i < kRing; ++i) q_[s][i] = 0; }
  ok_ = false;
}

// ---------------------------------------------------------------------------------------------
bool LatencyTracker::init(const EglContext& egl) {
  if (!egl.hasExtension("EGL_ANDROID_get_frame_timestamps")) { LOGW("EGL_ANDROID_get_frame_timestamps no disponible"); return false; }
  getNext_ = (PFNEGLGETNEXTFRAMEIDANDROIDPROC)eglGetProcAddress("eglGetNextFrameIdANDROID");
  getTs_ = (PFNEGLGETFRAMETIMESTAMPSANDROIDPROC)eglGetProcAddress("eglGetFrameTimestampsANDROID");
  if (!getNext_ || !getTs_) return false;
  dpy_ = egl.display();
  surf_ = egl.surface();
  if (!eglSurfaceAttrib(dpy_, surf_, EGL_TIMESTAMPS_ANDROID, EGL_TRUE)) { LOGW("No se pudo activar EGL_TIMESTAMPS_ANDROID"); return false; }
  ok_ = true;
  return true;
}

void LatencyTracker::beforeSwap() {
  if (!ok_) return;
  EGLuint64KHR id = 0;
  haveId_ = getNext_(dpy_, surf_, &id) == EGL_TRUE;
  pendingId_ = id;
}

void LatencyTracker::afterSwap(int64_t captureTsNs) {
  if (!ok_ || !haveId_) return;
  ring_[pendingId_ % kRing] = {pendingId_, captureTsNs, true};
  lastId_ = pendingId_;
}

void LatencyTracker::poll() {
  if (!ok_) return;
  for (Entry& e : ring_) {
    if (!e.used || e.id + 3 > lastId_) continue;
    EGLint names[1] = {EGL_DISPLAY_PRESENT_TIME_ANDROID};
    EGLnsecsANDROID vals[1] = {0};
    if (getTs_(dpy_, surf_, e.id, 1, names, vals) != EGL_TRUE) { e.used = false; continue; }
    if (vals[0] > 0) {
      double ms = double(vals[0] - e.capTs) / 1e6;
      if (ms > 0 && ms < 2000) { sum_ += ms; if (ms > max_) max_ = ms; n_++; }
      e.used = false;
    } else if (vals[0] == EGL_TIMESTAMP_INVALID_ANDROID || e.id + kRing - 2 <= lastId_) {
      e.used = false;
    }
  }
}

void LatencyTracker::take(double* avg, double* mx) {
  *avg = n_ ? sum_ / n_ : -1.0;
  *mx = n_ ? max_ : -1.0;
  sum_ = 0; max_ = 0; n_ = 0;
}

}  // namespace fg
