#pragma once
#include "gl_core.h"
#include "motion_estimator.h"

namespace fg {

// Dibuja al EGLSurface del overlay. Hoy: espejo + visualización del flujo. En la etapa 3 aquí se
// intercalarán los frames interpolados (ver interpolator.h) con pacing sincronizado a vsync.
class Presenter {
 public:
  bool init();
  void draw(GLuint externalTex, const float* texMatrix, const MotionEstimator& me, int mode, int outW, int outH);
  void destroy();

 private:
  GLuint prog_ = 0;
  GLint uTex_ = -1, uSrc_ = -1, uMv_ = -1, uMode_ = -1, uOut_ = -1, uGrid_ = -1, uGridI_ = -1, uMax_ = -1;
};

}  // namespace fg
