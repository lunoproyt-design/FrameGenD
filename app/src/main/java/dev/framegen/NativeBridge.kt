package dev.framegen

import android.graphics.SurfaceTexture
import android.view.Surface

/** Puente JNI hacia libframegen.so (ver native/src/jni_bridge.cpp). */
object NativeBridge {
    init { System.loadLibrary("framegen") }

    /** Arranca y espera la inicialización GL nativa. Es bloqueante: invocar en un hilo de trabajo, antes del VirtualDisplay. */
    @JvmStatic external fun start(
        overlaySurface: Surface, captureTexture: SurfaceTexture,
        captureW: Int, captureH: Int, vizMode: Int, keepHistory: Boolean,
        searchRadius: Int, lambda: Int
    ): Boolean

    @JvmStatic external fun stop()
    @JvmStatic external fun onFrameAvailable()
    @JvmStatic external fun setCaptureSize(w: Int, h: Int)
    @JvmStatic external fun setViz(mode: Int)
    @JvmStatic external fun setKeepHistory(on: Boolean)

    /** Ver StatIndex en engine.h. */
    @JvmStatic external fun getStats(): DoubleArray
}
