#pragma once
#include "gl_core.h"

namespace fg {

// Anillo de 2 frames RGBA8 a resolución completa, copiados GPU→GPU. La interpolación 2× (etapa 3) necesita
// prev/cur en color. Está desactivado por defecto: el coste de la copia es medible con el HUD (ámbito ME).
class FrameHistory {
 public:
  bool init();
  bool resize(int w, int h);
  void capture(GLuint externalTex, const float* texMatrix, int64_t timestampNs);
  bool ready() const { return count_ >= 2 && tex_[0] != 0 && tex_[1] != 0 && timestamps_[cur_ ^ 1] > 0 && timestamps_[cur_] > timestamps_[cur_ ^ 1]; }
  int width() const { return w_; }
  int height() const { return h_; }
  GLuint current() const { return tex_[cur_]; }
  GLuint previous() const { return tex_[cur_ ^ 1]; }
  unsigned long long count() const { return count_; }
  int64_t currentTimestampNs() const { return timestamps_[cur_]; }
  int64_t previousTimestampNs() const { return timestamps_[cur_ ^ 1]; }
  void destroy();

 private:
  void freeTargets();
  GLuint prog_ = 0, tex_[2] = {}, fbo_[2] = {};
  GLint uTex_ = -1, uSrc_ = -1;
  int w_ = 0, h_ = 0, cur_ = 0;
  unsigned long long count_ = 0;
  int64_t timestamps_[2] = {0, 0};
};

}  // namespace fg
