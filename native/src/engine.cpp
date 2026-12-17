#include "engine.h"
#include <android/surface_texture.h>
#include <sys/resource.h>
#include <unistd.h>
#include <chrono>
#include <cstring>
#include "frame_history.h"
#include "gl_core.h"
#include "metrics.h"
#include "motion_estimator.h"
#include "presenter.h"

namespace fg {

bool Engine::start(ANativeWindow* window, ASurfaceTexture* st, const EngineConfig& cfg) {
  stop();
  window_ = window; st_ = st; cfg_ = cfg;
  viz_ = cfg.vizMode; history_ = cfg.keepHistory;
  capW_ = cfg.captureW; capH_ = cfg.captureH; sizeDirty_ = false;
  { std::lock_guard<std::mutex> lk(mu_); pending_ = false; }
  lastCaptureTs_ = 0;
  for (double& v : stats_) v = -1;
  running_ = true;
  std::promise<bool> ready;
  std::future<bool> fut = ready.get_future();
  thread_ = std::thread([this, p = std::move(ready)]() mutable { run(std::move(p)); });
  bool ok = fut.get();
  if (!ok) { running_ = false; if (thread_.joinable()) thread_.join(); }
  return ok;
}

void Engine::stop() {
  if (running_.exchange(false)) cv_.notify_all();
  if (thread_.joinable()) thread_.join();
  if (st_) { ASurfaceTexture_release(st_); st_ = nullptr; }
  if (window_) { ANativeWindow_release(window_); window_ = nullptr; }
}

void Engine::onFrameAvailable() {
  { std::lock_guard<std::mutex> lk(mu_); pending_ = true; }
  cv_.notify_one();
}

void Engine::setCaptureSize(int w, int h) { if (w <= 0 || h <= 0) return; capW_ = w; capH_ = h; sizeDirty_ = true; }

void Engine::getStats(double* out) const {
  std::lock_guard<std::mutex> lk(statsMu_);
  memcpy(out, stats_, sizeof(stats_));
}

void Engine::run(std::promise<bool> ready) {
  if (setpriority(PRIO_PROCESS, 0, -8) != 0) LOGW("setpriority(-8) denegado (esperable sin root)");

  EglContext egl;
  if (!egl.init(window_)) { ready.set_value(false); egl.destroy(); return; }

  GLuint extTex = 0;
  glGenTextures(1, &extTex);
  if (ASurfaceTexture_attachToGLContext(st_, extTex) != 0) {
    LOGE("ASurfaceTexture_attachToGLContext falló");
    ready.set_value(false); egl.destroy(); return;
  }
  glBindTexture(GL_TEXTURE_EXTERNAL_OES, extTex);
  glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

  GLuint vao = 0;
  glGenVertexArrays(1, &vao);
  glBindVertexArray(vao);
  glDisable(GL_BLEND); glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE);

  MotionEstimator me;
  Presenter pres;
  FrameHistory hist;
  GpuTimer timer;
  LatencyTracker lat;
  if (!me.init(cfg_.searchRadius, cfg_.lambda) || !pres.init() || !hist.init()) {
    LOGE("Fallo inicializando pipeline GL");
    ready.set_value(false);
    ASurfaceTexture_detachFromGLContext(st_);
    egl.destroy();
    return;
  }
  timer.init();
  lat.init(egl);
  if (!me.resize(capW_, capH_)) {
    LOGE("No se pudo reservar el pipeline de movimiento");
    ready.set_value(false);
    me.destroy(); pres.destroy(); hist.destroy();
    ASurfaceTexture_detachFromGLContext(st_);
    glDeleteVertexArrays(1, &vao); glDeleteTextures(1, &extTex);
    egl.destroy(); return;
  }
  const int caps = (timer.supported() ? 1 : 0) | (lat.supported() ? 2 : 0) | (egl.highPriority() ? 4 : 0);
  ready.set_value(true);

  uint64_t frame = 0, total = 0;
  int64_t winStart = nowNs(), cpuStart = threadCpuNs();
  unsigned nCap = 0, nPres = 0;
  double subSum = 0;
  int subN = 0;
  float mtx[16];

  while (running_) {
    bool hasPending = false;
    {
      std::unique_lock<std::mutex> lk(mu_);
      cv_.wait_for(lk, std::chrono::milliseconds(100), [&] { return !running_ || pending_; });
      if (!running_) break;
      hasPending = pending_; pending_ = false;
    }

    if (hasPending) {
      // SurfaceTexture entrega el buffer más reciente; una notificación no equivale a un buffer único.
      // Adquirimos una sola vez y contamos solo timestamps estrictamente nuevos.
      glActiveTexture(GL_TEXTURE0);
      glBindTexture(GL_TEXTURE_EXTERNAL_OES, extTex);
      if (ASurfaceTexture_updateTexImage(st_) == 0) {
        const int64_t capTs = ASurfaceTexture_getTimestamp(st_);
        const int64_t prevTs = lastCaptureTs_.load();
        if (capTs > 0 && capTs > prevTs) {
          lastCaptureTs_.store(capTs);
          nCap++;
          ASurfaceTexture_getTransformMatrix(st_, mtx);

          if (sizeDirty_.exchange(false)) {
            if (!me.resize(capW_, capH_)) {
              LOGE("No se pudo recrear ME tras cambio de tamaño; se detiene el motor para evitar usar recursos inválidos");
              running_ = false;
              break;
            }
            if (hist.width() > 0) hist.resize(capW_, capH_);
          }
          const bool keep = history_;
          if (keep && (hist.width() != capW_ || hist.height() != capH_)) {
            if (!hist.resize(capW_, capH_)) LOGE("Historial deshabilitado: no se pudieron crear sus FBOs");
          }

          int ow = 0, oh = 0;
          egl.surfaceSize(&ow, &oh);
          if (ow <= 0 || oh <= 0) {
            LOGW("Surface EGL sin dimensiones válidas (%dx%d); se omite la presentación", ow, oh);
            continue;
          }

          timer.begin(0, frame);
          if (keep && hist.width() == capW_ && hist.height() == capH_) hist.capture(extTex, mtx, capTs);
          const bool mvValid = me.process(extTex, mtx);
          timer.end(0);

          timer.begin(1, frame);
          pres.draw(extTex, mtx, me, mvValid ? viz_.load() : 0, ow, oh);
          timer.end(1);

          lat.beforeSwap();
          const bool swapped = egl.swap();
          const int64_t sub = nowNs();
          if (swapped) {
            lat.afterSwap(capTs);
            const double subMs = double(sub - capTs) / 1e6;
            if (subMs > 0 && subMs < 2000) { subSum += subMs; subN++; }
            frame++; total++; nPres++;
          } else {
            LOGE("Se detiene el motor tras fallo de eglSwapBuffers");
            running_ = false;
          }
        }
      }
    }

    timer.poll();
    lat.poll();

    const int64_t now = nowNs();
    if (now - winStart >= 1000000000LL) {
      const double dt = double(now - winStart) / 1e9;
      double gpu[2], latAvg, latMax;
      timer.takeAverages(gpu);
      lat.take(&latAvg, &latMax);
      double s[S_COUNT];
      s[S_CAPTURE_FPS] = nCap / dt;
      s[S_PRESENT_FPS] = nPres / dt;
      s[S_DROP_FPS] = -1.0;  // No hay contador fiable de buffers sustituidos en SurfaceTexture.
      s[S_GPU_ME_MS] = gpu[0];
      s[S_GPU_PRESENT_MS] = gpu[1];
      s[S_LAT_DISPLAY_MS] = latAvg;
      s[S_LAT_DISPLAY_MAX] = latMax;
      s[S_LAT_SUBMIT_MS] = subN ? subSum / subN : -1.0;
      s[S_GPU_BUSY_PCT] = readKgslBusyPct();
      s[S_CPU_PCT] = 100.0 * double(threadCpuNs() - cpuStart) / double(now - winStart);
      s[S_CAPS] = caps;
      s[S_TOTAL_FRAMES] = double(total);
      s[S_HISTORY_ON] = history_ ? 1 : 0;
      {
        std::lock_guard<std::mutex> lk(statsMu_);
        memcpy(stats_, s, sizeof(s));
      }
      LOGI("STATS cap=%.1f pres=%.1f drop=%.1f gpuME=%.2fms gpuPres=%.2fms latDisp=%.1f(max %.1f)ms latSub=%.1fms "
           "gpuSys=%.0f%% cpuGL=%.1f%% hist=%d",
           s[0], s[1], s[2], s[3], s[4], s[5], s[6], s[7], s[8], s[9], history_ ? 1 : 0);
      winStart = now; cpuStart = threadCpuNs();
      nCap = nPres = 0; subSum = 0; subN = 0;
    }
  }

  glFinish();
  me.destroy(); pres.destroy(); hist.destroy(); timer.destroy();
  glDeleteVertexArrays(1, &vao);
  ASurfaceTexture_detachFromGLContext(st_);
  glDeleteTextures(1, &extTex);
  egl.destroy();
}

}  // namespace fg
