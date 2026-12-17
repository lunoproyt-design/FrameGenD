#pragma once
// Todos los shaders del proyecto. Se construyen como std::string para inyectar #define (p. ej. radio de búsqueda).
#include <string>

namespace fg::shaders {

// Triángulo a pantalla completa sin vertex buffers (gl_VertexID). uTex = matriz de SurfaceTexture.
inline std::string fullscreenVS() {
  return R"GLSL(#version 300 es
uniform mat4 uTex;
out vec2 vUv;
void main() {
  vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
  vUv = (uTex * vec4(p, 0.0, 1.0)).xy;
  gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)GLSL";
}

// Copia RGBA (historial a resolución completa).
inline std::string copyFS() {
  return R"GLSL(#version 300 es
#extension GL_OES_EGL_image_external_essl3 : require
precision mediump float;
uniform mediump samplerExternalOES uSrc;
in vec2 vUv;
out vec4 oColor;
void main() { oColor = texture(uSrc, vUv); }
)GLSL";
}

// Luma submuestreada 4x4 con 4 taps bilineales (cada tap promedia 2x2 → caja 4x4 exacta). Salida R8UI.
inline std::string lumaFS() {
  return R"GLSL(#version 300 es
#extension GL_OES_EGL_image_external_essl3 : require
precision mediump float;
precision highp int;
uniform mediump samplerExternalOES uSrc;
uniform vec2 uTexel;   // 1 / tamaño de captura
in vec2 vUv;
out uvec4 oLuma;
void main() {
  vec3 c = texture(uSrc, vUv + vec2(-uTexel.x, -uTexel.y)).rgb;
  c += texture(uSrc, vUv + vec2( uTexel.x, -uTexel.y)).rgb;
  c += texture(uSrc, vUv + vec2(-uTexel.x,  uTexel.y)).rgb;
  c += texture(uSrc, vUv + vec2( uTexel.x,  uTexel.y)).rgb;
  float y = dot(c * 0.25, vec3(0.299, 0.587, 0.114));
  oLuma = uvec4(uint(y * 255.0 + 0.5), 0u, 0u, 255u);
}
)GLSL";
}

// Estimación de movimiento por bloques (SAD, búsqueda completa ±R) en compute.
// 1 workgroup (64 hilos) = 1 bloque de 8x8 px de luma (32x32 px de pantalla).
// Bloque actual + ventana de búsqueda del frame previo se cargan UNA vez a memoria compartida (local memory
// de Adreno); los SAD se calculan sin más lecturas de textura. Mejor candidato por atomicMin sobre
// (coste<<8 | índice). Salida RGBA8I: (movX, movY, confianza=|diff| medio, 0). Movimiento = prev→cur.
inline std::string motionCS(int radius) {
  return std::string("#version 310 es\n#define R ") + std::to_string(radius) + "\n" + R"GLSL(
#define BS 8
#define WIN (BS + 2 * R)
#define W2 (2 * R + 1)
#define NC (W2 * W2)
layout(local_size_x = 64, local_size_y = 1, local_size_z = 1) in;
precision highp int;
precision highp usampler2D;
precision highp iimage2D;
uniform usampler2D uPrev;
uniform usampler2D uCur;
uniform ivec2 uLumaSize;
uniform uint uLambda;
layout(rgba8i, binding = 0) writeonly uniform iimage2D uOut;
shared uint sCur[BS * BS];
shared uint sPrev[WIN * WIN];
shared uint sBest;

void main() {
  int tid = int(gl_LocalInvocationIndex);
  ivec2 org = ivec2(gl_WorkGroupID.xy) * BS;
  ivec2 maxP = uLumaSize - 1;
  if (tid == 0) sBest = 0xFFFFFFFFu;
  for (int i = tid; i < BS * BS; i += 64) {
    ivec2 p = org + ivec2(i % BS, i / BS);
    sCur[i] = texelFetch(uCur, min(p, maxP), 0).r;
  }
  for (int i = tid; i < WIN * WIN; i += 64) {
    ivec2 q = org - ivec2(R) + ivec2(i % WIN, i / WIN);
    sPrev[i] = texelFetch(uPrev, clamp(q, ivec2(0), maxP), 0).r;
  }
  memoryBarrierShared();
  barrier();
  for (int c = tid; c < NC; c += 64) {
    ivec2 d = ivec2(c % W2 - R, c / W2 - R);
    uint sad = 0u;
    for (int y = 0; y < BS; y++) {
      int rowP = (y + R + d.y) * WIN + (R + d.x);
      int rowC = y * BS;
      for (int x = 0; x < BS; x++) {
        uint a = sCur[rowC + x];
        uint b = sPrev[rowP + x];
        sad += (a > b) ? (a - b) : (b - a);
      }
    }
    uint cost = sad + uint(abs(d.x) + abs(d.y)) * uLambda;  // sesgo hacia movimiento nulo en zonas planas
    atomicMin(sBest, (cost << 8) | uint(c));
  }
  barrier();
  if (tid == 0) {
    uint key = sBest;
    int c = int(key & 255u);
    ivec2 d = ivec2(c % W2 - R, c / W2 - R);
    int conf = int(min((key >> 8) / 64u, 127u));
    imageStore(uOut, ivec2(gl_WorkGroupID.xy), ivec4(-d.x, -d.y, conf, 0));
  }
}
)GLSL";
}

// Presentación: modo 0 espejo, modo 1 espejo atenuado + campo de movimiento coloreado (matiz = dirección).
inline std::string presentFS() {
  return R"GLSL(#version 300 es
#extension GL_OES_EGL_image_external_essl3 : require
precision mediump float;
precision highp int;
precision highp isampler2D;
uniform mediump samplerExternalOES uSrc;
uniform isampler2D uMv;
uniform int uMode;
uniform vec2 uOutSize;
uniform vec2 uGrid;     // tamaño de luma / bloque (float)
uniform ivec2 uGridI;
uniform float uMaxMv;
in vec2 vUv;
out vec4 oColor;
vec3 hsv2rgb(vec3 c) {
  vec4 K = vec4(1.0, 2.0 / 3.0, 1.0 / 3.0, 3.0);
  vec3 p = abs(fract(c.xxx + K.xyz) * 6.0 - K.www);
  return c.z * mix(K.xxx, clamp(p - K.xxx, 0.0, 1.0), c.y);
}
void main() {
  vec3 img = texture(uSrc, vUv).rgb;
  if (uMode == 0) { oColor = vec4(img, 1.0); return; }
  vec2 uv = gl_FragCoord.xy / uOutSize;
  ivec2 b = clamp(ivec2(uv * uGrid), ivec2(0), uGridI - 1);
  ivec4 mv = texelFetch(uMv, b, 0);
  vec2 m = vec2(mv.xy);
  float mag = clamp(length(m) / uMaxMv, 0.0, 1.0);
  float ang = mag > 0.0 ? atan(m.y, m.x) / 6.2831853 + 0.5 : 0.0;
  float ok = mv.z < 40 ? 1.0 : 0.0;
  float a = ok * smoothstep(0.0, 0.2, mag) * 0.65;
  oColor = vec4(mix(img * 0.6, hsv2rgb(vec3(ang, 1.0, 1.0)), a), 1.0);
}
)GLSL";
}

}  // namespace fg::shaders
