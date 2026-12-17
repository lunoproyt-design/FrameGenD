#include "frame_history.h"
#include "shaders.h"

namespace fg {

static void clearGlErrors() { while (glGetError() != GL_NO_ERROR) {} }


bool FrameHistory::init() {
  prog_ = buildProgram(shaders::fullscreenVS(), shaders::copyFS());
  if (!prog_) return false;
  uTex_ = glGetUniformLocation(prog_, "uTex");
  uSrc_ = glGetUniformLocation(prog_, "uSrc");
  if (uTex_ < 0 || uSrc_ < 0) { LOGE("Falta una uniform requerida en FrameHistory"); return false; }
  return true;
}

void FrameHistory::freeTargets() {
  if (tex_[0] || tex_[1]) glDeleteTextures(2, tex_);
  if (fbo_[0] || fbo_[1]) glDeleteFramebuffers(2, fbo_);
  tex_[0] = tex_[1] = 0; fbo_[0] = fbo_[1] = 0;
}

bool FrameHistory::resize(int w, int h) {
  freeTargets();
  clearGlErrors();
  w_ = 0; h_ = 0; count_ = 0; cur_ = 0; timestamps_[0] = timestamps_[1] = 0;
  if (w <= 0 || h <= 0) { LOGE("Dimensiones inválidas para historial: %dx%d", w, h); return false; }
  glGenTextures(2, tex_);
  glGenFramebuffers(2, fbo_);
  for (int i = 0; i < 2; i++) {
    glBindTexture(GL_TEXTURE_2D, tex_[i]);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, w, h);
    const GLenum allocErr = glGetError();
    if (allocErr != GL_NO_ERROR) { LOGE("Error reservando historial[%d]: 0x%x", i, allocErr); glBindFramebuffer(GL_FRAMEBUFFER, 0); freeTargets(); return false; }
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo_[i]);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex_[i], 0);
    if (!tex_[i] || !fbo_[i] || glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
      LOGE("FBO historial[%d] incompleto", i);
      glBindFramebuffer(GL_FRAMEBUFFER, 0); freeTargets(); return false;
    }
  }
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  w_ = w; h_ = h;
  return true;
}

void FrameHistory::capture(GLuint externalTex, const float* m, int64_t timestampNs) {
  if (!w_ || !h_ || !prog_ || !timestampNs || !externalTex || !m) return;
  clearGlErrors();
  cur_ ^= 1;
  glBindFramebuffer(GL_FRAMEBUFFER, fbo_[cur_]);
  const GLenum att = GL_COLOR_ATTACHMENT0;
  glInvalidateFramebuffer(GL_FRAMEBUFFER, 1, &att);
  glViewport(0, 0, w_, h_);
  glUseProgram(prog_);
  glActiveTexture(GL_TEXTURE0);
  glBindTexture(GL_TEXTURE_EXTERNAL_OES, externalTex);
  glUniform1i(uSrc_, 0);
  glUniformMatrix4fv(uTex_, 1, GL_FALSE, m);
  glDrawArrays(GL_TRIANGLES, 0, 3);
  const GLenum err = glGetError();
  if (err != GL_NO_ERROR) { LOGE("Error GL al capturar historial: 0x%x", err); return; }
  timestamps_[cur_] = timestampNs;
  count_++;
}

void FrameHistory::destroy() {
  freeTargets();
  if (prog_) glDeleteProgram(prog_);
  prog_ = 0;
}

}  // namespace fg
