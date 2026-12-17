# FrameGen Lab — etapas 1 + 2

Prototipo Android (sin root) para capturar un juego, analizar su movimiento en GPU y medir el coste.
Dispositivo objetivo: Xiaomi 12T Pro (Snapdragon 8+ Gen 1, Adreno 730, Android 15).

## Estado real (honesto)

| Parte | Estado |
|---|---|
| Código Kotlin + C++/GLES 3.1 | Revisado y con primera pasada correctiva aplicada. **Aún no compilado ni ejecutado** en este entorno. |
| Etapa 1: captura → overlay (espejo) | Implementada, sin probar en dispositivo. |
| Etapa 2: estimación de movimiento (compute) + visualización | Implementada, sin probar en dispositivo. |
| Etapa 3: interpolación 2× y pacing por vsync | **No implementada.** Solo existe el contrato (`interpolator.h`). |
| Métricas (FPS, latencia, GPU) | Implementadas. **Ningún número de este README es medido.** |

## Construir

**GitHub Actions (sin instalar nada):** sube la carpeta a un repo → pestaña Actions → `build-apk` → descarga el artefacto `framegen-debug-apk` (APK debug firmado con clave debug, instalable).

**Android Studio:** abrir la carpeta; si falta el wrapper, `gradle wrapper --gradle-version 8.9`. Requiere NDK 27.0.12077973 y CMake 3.22.1.

Si la compilación falla, pega el error completo y lo corrijo.

## Uso

1. Instala el APK y abre el juego en **horizontal** (ya en ejecución).
2. Abre FrameGen Lab, concede overlay y notificaciones.
3. Elige tipo de overlay (ver "Riesgo nº 1"), escala y vista. Pulsa *Iniciar captura*.
4. En el diálogo del sistema elige **"Una sola app"** y selecciona el juego. Esto es imprescindible: con pantalla completa se captura tu propio overlay (bucle de realimentación) y las métricas no valen.
5. Lee el HUD. Cada segundo también se escribe en logcat: `adb logcat -s FrameGen | grep STATS`.

## Arquitectura

```
MediaProjection ─▶ VirtualDisplay ─▶ SurfaceTexture (buffers GPU, sin copia a CPU)
                                           │ onFrameAvailable
                                           ▼
                         Hilo GL nativo (EGL, GLES 3.1, contexto prioridad HIGH)
   ASurfaceTexture.updateTexImage (una adquisición del buffer más reciente por señal pendiente; timestamps repetidos se ignoran)
     ├─ [opcional] FrameHistory: copia RGBA completa ×2 (para etapa 3)
     ├─ MotionEstimator: luma 1/4 (R8UI) → compute SAD 8×8 ±R → campo RGBA8I
     └─ Presenter: espejo o espejo + flujo coloreado → eglSwapBuffers → SurfaceView overlay
```

| Módulo | Archivo | Limitaciones |
|---|---|---|
| Captura/servicio | `CaptureService.kt` | Un token de MediaProjection = una sesión; hay que reconceder al reiniciar. `FLAG_SECURE` sale negro. |
| Overlay | `OverlayWindow.kt` | Ver riesgo nº 1. |
| Motor | `engine.cpp` | Presenta 1 frame por frame capturado (sin interpolar). Un VirtualDisplay solo emite cuando el contenido cambia. |
| ME | `motion_estimator.cpp`, `shaders.h` | Bloques de 32 px (luma 1/4 × 8), búsqueda completa ±5 luma px (±20 px de pantalla), movimiento entero, sin refinado subpíxel ni coherencia espacial/temporal. Falla con transparencias, partículas y HUD estático. |
| Métricas | `metrics.cpp` | Ver abajo. |
| Historial | `frame_history.cpp` | 2 × RGBA8 a resolución completa; coste medible activándolo. |

### Decisiones para Adreno 730 (hipótesis a verificar con el HUD, no resultados)
- Compute con workgroup de 64 hilos y datos en memoria compartida: cada bloque lee texturas una sola vez.
- `glInvalidateFramebuffer` antes de cada pasada para evitar cargar el tile desde memoria.
- Luma a 1/4 con 4 taps bilineales; ME sobre R8UI (8 bits).
- Contexto con `EGL_IMG_context_priority` HIGH para pelear menos con el juego.
- Cero `glReadPixels`/mapeos: nada de CPU por frame.
- No usa fp16 todavía; es candidato para la etapa 3.

## Métricas: qué miden y qué NO

- **adquiridos fps / swap OK fps / descartados**: timestamps únicos efectivamente adquiridos y swaps EGL exitosos. Descartados muestra `n/d`: SurfaceTexture no expone aquí un contador fiable de buffers sustituidos.
- **GPU propia ME / present (ms)**: `GL_EXT_disjoint_timer_query`; tiempo de GPU de tus pasadas, no del juego.
- **Captura→retorno swap**: timestamp del buffer capturado hasta el retorno CPU de `eglSwapBuffers`; no es un timestamp de submit de hardware.
- **Lat. captura→pantalla**: hasta el `DISPLAY_PRESENT_TIME` real (`EGL_ANDROID_get_frame_timestamps`). Si el dispositivo no lo expone, el HUD lo indica.
- **No incluye**: el tramo juego→composición previo a la captura, ni táctil→fotón. Para latencia extremo a extremo hace falta cámara de alta velocidad o un fotodiodo.
- **GPU sistema %**: lectura de `/sys/class/kgsl/...`. Lo normal en Android 15 es que SELinux la bloquee (mostrará `n/d`). Alternativa: Perfetto/Snapdragon Profiler vía adb.
- **CPU hilo GL**: debería ser bajo; si no, algo fuerza sincronización.

## Riesgos y limitaciones conocidos

1. **Toques a través del overlay (riesgo nº 1).** Desde Android 12 el sistema puede bloquear los toques que atraviesan una ventana de otra app si es demasiado opaca. Las tres opciones son hipótesis a probar: `α 0.8` (pasa, pero se verá 20 % del juego "fantasma"), opaco (puede bloquear), accesibilidad (ventana de confianza; requiere activar el servicio). **Prueba 1: ¿llegan los toques al juego?** Si ninguna opción funciona, el enfoque overlay sin root no es viable tal cual.
2. **Latencia estructural.** Interpolar exige retener un frame; el espejo ya añade captura + composición + presentación.
3. **Coste.** Captura + overlay + ME compiten con el juego por la GPU: puede bajar los FPS reales y subir temperatura/consumo.
4. **Sincronización.** El overlay se alinea al vsync del compositor, no al ritmo del juego. Frame pacing irregular del juego = salida irregular.
5. **Android 14/15.** Aviso de grabación visible, consentimiento por sesión, captura de app única.
6. Lo no verificado en dispositivo: `ASurfaceTexture` en modo detached con VirtualDisplay, timestamps EGL en Adreno, y los shaders. Un fallo de shader aparece en logcat como `Shader (...) no compila`.

## Primera pasada correctiva (fuentes; pendiente de compilación)

- La inicialización nativa EGL/GL se mueve a un `HandlerThread`; el hilo principal solo recibe el resultado y crea el `VirtualDisplay` después de que el contexto GL haya adjuntado la `SurfaceTexture`.
- `SurfaceTexture` se actualiza una vez por señal pendiente y solo se cuenta un buffer si su timestamp es nuevo. Las notificaciones se coalescen; no se convierten artificialmente en FPS ni en descartes.
- Los swaps solo incrementan el contador de presentación si `eglSwapBuffers` devuelve éxito. Los errores EGL se registran.
- EGL solicita explícitamente GLES 3.1 mediante `EGL_KHR_create_context` y verifica la versión real. Si la extensión no existe, falla con un diagnóstico explícito en vez de fingir que solicitó 3.1.
- Los FBOs del estimador y del historial se validan. El historial conserva los timestamps de ambas capturas y `ready()` exige dos timestamps crecientes.
- Las métricas no disponibles permanecen en `-1`/`n/d`; el porcentaje KGSL se descarta si está fuera de 0–100.

Esta pasada **no valida** todavía el comportamiento de los shaders, la orientación/crop de la matriz de `SurfaceTexture`, los timestamps EGL del Adreno ni la interacción de overlays. Requiere build y prueba en dispositivo.

## Protocolo de pruebas (para que mediciones sean válidas)

Registra siempre modelo, modo de rendimiento de MIUI/HyperOS, temperatura inicial y juego. Para cada caso, 60 s y pega las líneas `STATS`:
1. Toques: ¿llegan al juego con cada tipo de overlay?
2. Baseline: espejo (vista 0), escala 100 %, historial off.
3. Vista de flujo (1): ¿el color sigue el movimiento real? Cámara girando a izquierda/derecha debe dar un solo matiz dominante.
4. Escalas 75 % y 50 %.
5. Historial on: diferencia en `GPU ME ms`.
6. Con y sin captura, FPS del juego (con su propio contador) para medir el coste sobre el juego.

## Etapa 3 (pendiente)

1. Refinado: vectores por píxel con mediana/propagación; subpíxel.
2. Warp bidireccional a t=0.5 con tratamiento de oclusiones y fallback a mezcla.
3. Pacing: planificar la presentación con `eglPresentationTimeANDROID` / `ASurfaceTransaction` y `ANativeWindow_setFrameRate`; presentar cur_interp en t+½ intervalo del juego.
4. fp16 en los shaders; presupuesto GPU objetivo.
