#include "presenter.h"
#include "shaders.h"

namespace fg {

bool Presenter::init() {
  prog_ = buildProgram(shaders::fullscreenVS(), shaders::presentFS());
  if (!prog_) return false;
  uTex_ = glGetUniformLocation(prog_, "uTex");
  uSrc_ = glGetUniformLocation(prog_, "uSrc");
  uMv_ = glGetUniformLocation(prog_, "uMv");
  uMode_ = glGetUniformLocation(prog_, "uMode");
  uOut_ = glGetUniformLocation(prog_, "uOutSize");
  uGrid_ = glGetUniformLocation(prog_, "uGrid");
  uGridI_ = glGetUniformLocation(prog_, "uGridI");
  uMax_ = glGetUniformLocation(prog_, "uMaxMv");
  return true;
}

void Presenter::draw(GLuint externalTex, const float* m, const MotionEstimator& me, int mode, int outW, int outH) {
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  // Framebuffer por defecto: invalidar evita cargar el contenido anterior en el tile (ahorra ancho de banda).
  const GLenum att[] = {GL_COLOR};
  glInvalidateFramebuffer(GL_FRAMEBUFFER, 1, att);
  glViewport(0, 0, outW, outH);
  glUseProgram(prog_);
  glActiveTexture(GL_TEXTURE0);
  glBindTexture(GL_TEXTURE_EXTERNAL_OES, externalTex);
  glUniform1i(uSrc_, 0);
  glActiveTexture(GL_TEXTURE1);
  glBindTexture(GL_TEXTURE_2D, me.mvTexture());
  glUniform1i(uMv_, 1);
  glUniformMatrix4fv(uTex_, 1, GL_FALSE, m);
  glUniform1i(uMode_, mode);
  glUniform2f(uOut_, float(outW), float(outH));
  glUniform2f(uGrid_, float(me.lumaW()) / MotionEstimator::kBlock, float(me.lumaH()) / MotionEstimator::kBlock);
  glUniform2i(uGridI_, me.gridW(), me.gridH());
  glUniform1f(uMax_, float(me.radius()));
  glDrawArrays(GL_TRIANGLES, 0, 3);
  glActiveTexture(GL_TEXTURE0);
}

void Presenter::destroy() {
  if (prog_) glDeleteProgram(prog_);
  prog_ = 0;
}

}  // namespace fg
