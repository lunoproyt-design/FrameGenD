#pragma once
#include "gl_core.h"

namespace fg {

// Etapa 2: luma 1/4 (R8UI, ping-pong) + block matching en compute. Todo en GPU, sin lecturas a CPU.
class MotionEstimator {
 public:
  static constexpr int kBlock = 8;  // en píxeles de luma (= 32 px de pantalla)

  bool init(int searchRadius, int lambda);
  bool resize(int captureW, int captureH);
  // Renderiza la luma del frame actual y, si hay frame previo, calcula el campo de movimiento.
  // Devuelve true si mvTexture() contiene un campo válido para este frame.
  bool process(GLuint externalTex, const float* texMatrix);
  void destroy();

  GLuint mvTexture() const { return mv_; }
  int lumaW() const { return lumaW_; }
  int lumaH() const { return lumaH_; }
  int gridW() const { return gridW_; }
  int gridH() const { return gridH_; }
  int radius() const { return radius_; }
  GLuint lumaTexture(bool current) const { return luma_[current ? cur_ : cur_ ^ 1]; }

 private:
  void freeTargets();
  GLuint lumaProg_ = 0, meProg_ = 0;
  GLint uTex_ = -1, uSrc_ = -1, uTexel_ = -1;
  GLint uPrev_ = -1, uCur_ = -1, uSize_ = -1, uLambda_ = -1;
  GLuint luma_[2] = {}, lumaFbo_[2] = {}, mv_ = 0;
  int cur_ = 0, capW_ = 0, capH_ = 0, lumaW_ = 0, lumaH_ = 0, gridW_ = 0, gridH_ = 0;
  int radius_ = 5;
  unsigned lambda_ = 2;
  bool havePrev_ = false, targetsValid_ = false;
};

}  // namespace fg
