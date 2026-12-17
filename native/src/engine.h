#pragma once
#include <android/native_window.h>
#include <android/surface_texture.h>
#include <atomic>
#include <cstdint>
#include <condition_variable>
#include <future>
#include <mutex>
#include <thread>

namespace fg {

struct EngineConfig {
  int captureW = 0, captureH = 0;
  int vizMode = 1;
  int searchRadius = 5;
  int lambda = 2;
  bool keepHistory = false;
};

// Índices del vector de estadísticas devuelto a Kotlin (getStats).
enum StatIndex {
  S_CAPTURE_FPS = 0,   // buffers únicos adquiridos (timestamp nuevo) por segundo
  S_PRESENT_FPS,       // frames presentados por segundo
  S_DROP_FPS,          // -1: no se puede inferir buffers descartados solo desde callbacks SurfaceTexture
  S_GPU_ME_MS,         // GPU: ingesta + ME (+ historial)
  S_GPU_PRESENT_MS,    // GPU: presentación
  S_LAT_DISPLAY_MS,    // media captura→presentación en pantalla (EGL timestamps)
  S_LAT_DISPLAY_MAX,
  S_LAT_SUBMIT_MS,     // media captura→retorno de eglSwapBuffers (no timestamp HW de submit)
  S_GPU_BUSY_PCT,      // kgsl (−1 si no accesible)
  S_CPU_PCT,           // CPU del hilo GL
  S_CAPS,              // bit0 timer GPU, bit1 EGL timestamps, bit2 prioridad de contexto alta
  S_TOTAL_FRAMES,
  S_HISTORY_ON,
  S_COUNT
};

class Engine {
 public:
  ~Engine() { stop(); }
  bool start(ANativeWindow* window, ASurfaceTexture* st, const EngineConfig& cfg);
  void stop();
  void onFrameAvailable();
  void setCaptureSize(int w, int h);
  void setViz(int m) { viz_ = m; }
  void setKeepHistory(bool on) { history_ = on; }
  void getStats(double* out) const;

 private:
  void run(std::promise<bool> ready);

  ANativeWindow* window_ = nullptr;
  ASurfaceTexture* st_ = nullptr;
  EngineConfig cfg_;
  std::thread thread_;
  std::atomic<bool> running_{false};
  std::mutex mu_;
  std::condition_variable cv_;
  bool pending_ = false;
  std::atomic<int64_t> lastCaptureTs_{0};
  std::atomic<int> viz_{1};
  std::atomic<bool> history_{false};
  std::atomic<int> capW_{0}, capH_{0};
  std::atomic<bool> sizeDirty_{false};
  mutable std::mutex statsMu_;
  double stats_[S_COUNT];
};

}  // namespace fg
