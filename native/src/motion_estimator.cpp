#include "motion_estimator.h"
#include <algorithm>
#include "shaders.h"

namespace fg {

static void clearGlErrors() { while (glGetError() != GL_NO_ERROR) {} }


bool MotionEstimator::init(int searchRadius, int lambda) {
  radius_ = std::clamp(searchRadius, 1, 7);  // NC <= 255 (el índice cabe en 8 bits)
  lambda_ = unsigned(std::max(lambda, 0));
  lumaProg_ = buildProgram(shaders::fullscreenVS(), shaders::lumaFS());
  meProg_ = buildCompute(shaders::motionCS(radius_));
  if (!lumaProg_ || !meProg_) return false;
  uTex_ = glGetUniformLocation(lumaProg_, "uTex");
  uSrc_ = glGetUniformLocation(lumaProg_, "uSrc");
  uTexel_ = glGetUniformLocation(lumaProg_, "uTexel");
  uPrev_ = glGetUniformLocation(meProg_, "uPrev");
  uCur_ = glGetUniformLocation(meProg_, "uCur");
  uSize_ = glGetUniformLocation(meProg_, "uLumaSize");
  uLambda_ = glGetUniformLocation(meProg_, "uLambda");
  if (uTex_ < 0 || uSrc_ < 0 || uTexel_ < 0 || uPrev_ < 0 || uCur_ < 0 || uSize_ < 0 || uLambda_ < 0) {
    LOGE("Falta una uniform requerida en MotionEstimator"); return false;
  }
  return true;
}

void MotionEstimator::freeTargets() {
  if (luma_[0] || luma_[1]) glDeleteTextures(2, luma_);
  if (lumaFbo_[0] || lumaFbo_[1]) glDeleteFramebuffers(2, lumaFbo_);
  if (mv_) glDeleteTextures(1, &mv_);
  luma_[0] = luma_[1] = 0; lumaFbo_[0] = lumaFbo_[1] = 0; mv_ = 0;
}

bool MotionEstimator::resize(int captureW, int captureH) {
  freeTargets();
  clearGlErrors();
  targetsValid_ = false; havePrev_ = false;
  if (captureW <= 0 || captureH <= 0) { LOGE("Dimensiones inválidas para ME: %dx%d", captureW, captureH); return false; }
  capW_ = captureW; capH_ = captureH;
  lumaW_ = std::max(1, (capW_ + 3) / 4);
  lumaH_ = std::max(1, (capH_ + 3) / 4);
  gridW_ = (lumaW_ + kBlock - 1) / kBlock;
  gridH_ = (lumaH_ + kBlock - 1) / kBlock;

  glGenTextures(2, luma_);
  glGenFramebuffers(2, lumaFbo_);
  for (int i = 0; i < 2; i++) {
    glBindTexture(GL_TEXTURE_2D, luma_[i]);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_R8UI, lumaW_, lumaH_);
    const GLenum allocErr = glGetError();
    if (allocErr != GL_NO_ERROR) { LOGE("Error reservando luma[%d]: 0x%x", i, allocErr); glBindFramebuffer(GL_FRAMEBUFFER, 0); freeTargets(); return false; }
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindFramebuffer(GL_FRAMEBUFFER, lumaFbo_[i]);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, luma_[i], 0);
    if (!luma_[i] || !lumaFbo_[i] || glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
      LOGE("FBO luma[%d] incompleto o sin recursos", i);
      glBindFramebuffer(GL_FRAMEBUFFER, 0); freeTargets(); return false;
    }
  }
  glGenTextures(1, &mv_);
  glBindTexture(GL_TEXTURE_2D, mv_);
  glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8I, gridW_, gridH_);
  const GLenum mvAllocErr = glGetError();
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  if (!mv_ || mvAllocErr != GL_NO_ERROR) { LOGE("No se pudo reservar la textura de movimiento (GL 0x%x)", mvAllocErr); freeTargets(); return false; }
  havePrev_ = false;
  cur_ = 0;
  targetsValid_ = true;
  LOGI("MotionEstimator: captura %dx%d → luma %dx%d → rejilla %dx%d bloques, radio ±%d (luma px)", capW_, capH_,
       lumaW_, lumaH_, gridW_, gridH_, radius_);
  return true;
}

bool MotionEstimator::process(GLuint externalTex, const float* texMatrix) {
  if (!targetsValid_ || !externalTex || !texMatrix) return false;
  clearGlErrors();
  cur_ ^= 1;
  // Pasada 1: luma 1/4 al FBO. Se invalida antes: el tile de GMEM no necesita cargar contenido previo.
  glBindFramebuffer(GL_FRAMEBUFFER, lumaFbo_[cur_]);
  const GLenum att = GL_COLOR_ATTACHMENT0;
  glInvalidateFramebuffer(GL_FRAMEBUFFER, 1, &att);
  glViewport(0, 0, lumaW_, lumaH_);
  glUseProgram(lumaProg_);
  glActiveTexture(GL_TEXTURE0);
  glBindTexture(GL_TEXTURE_EXTERNAL_OES, externalTex);
  glUniform1i(uSrc_, 0);
  glUniformMatrix4fv(uTex_, 1, GL_FALSE, texMatrix);
  glUniform2f(uTexel_, 1.0f / float(capW_), 1.0f / float(capH_));
  glDrawArrays(GL_TRIANGLES, 0, 3);
  GLenum glErr = glGetError();
  if (glErr != GL_NO_ERROR) { LOGE("Error GL en pasada luma: 0x%x", glErr); havePrev_ = false; return false; }

  bool valid = false;
  if (havePrev_) {
    // Pasada 2: compute. El texelFetch posterior al render a FBO está ordenado por GL.
    glUseProgram(meProg_);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, luma_[cur_ ^ 1]);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, luma_[cur_]);
    glUniform1i(uPrev_, 0);
    glUniform1i(uCur_, 1);
    glUniform2i(uSize_, lumaW_, lumaH_);
    glUniform1ui(uLambda_, lambda_);
    glBindImageTexture(0, mv_, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA8I);
    glDispatchCompute(GLuint(gridW_), GLuint(gridH_), 1);
    // Escritura por imagen → lectura por textura en el fragment de presentación.
    glMemoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT);
    glErr = glGetError();
    if (glErr != GL_NO_ERROR) { LOGE("Error GL en compute ME/barrier: 0x%x", glErr); havePrev_ = false; return false; }
    glActiveTexture(GL_TEXTURE0);
    valid = true;
  }
  havePrev_ = true;
  return valid;
}

void MotionEstimator::destroy() {
  freeTargets();
  if (lumaProg_) glDeleteProgram(lumaProg_);
  if (meProg_) glDeleteProgram(meProg_);
  lumaProg_ = meProg_ = 0;
}

}  // namespace fg
