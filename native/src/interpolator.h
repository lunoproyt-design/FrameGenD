#pragma once
#include "gl_core.h"

namespace fg {

// ------------------------------------------------------------------------------------------------
// CONTRATO DE LA ETAPA 3 (interpolación 2×). Todavía NO hay implementación: no se simula nada.
//
// Entradas disponibles hoy en el motor:
//   - FrameHistory: color prev/cur a resolución completa (si keepHistory=true).
//   - MotionEstimator: campo de bloques 32x32 px, movimiento prev→cur, confianza por bloque.
// Falta para implementarla: refinado del campo (propagación/mediana, vectores por píxel),
// warp bidireccional con oclusiones, y planificación de presentación (ver README, "Etapa 3").
// ------------------------------------------------------------------------------------------------
struct InterpolationInput {
  GLuint prevColor = 0;
  GLuint curColor = 0;
  GLuint motion = 0;  // RGBA8I (movX, movY, confianza, 0) por bloque
  int gridW = 0, gridH = 0, blockPx = 32;
  float t = 0.5f;  // posición temporal del frame generado entre prev y cur
};

class IInterpolator {
 public:
  virtual ~IInterpolator() = default;
  virtual bool init() = 0;
  // Debe escribir un frame completo en `targetFbo` (viewport w x h) sin lecturas a CPU.
  virtual void render(const InterpolationInput& in, GLuint targetFbo, int w, int h) = 0;
};

}  // namespace fg
