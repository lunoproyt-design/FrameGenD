package dev.framegen

import android.accessibilityservice.AccessibilityService
import android.content.Intent
import android.view.accessibility.AccessibilityEvent

/**
 * Servicio vacío cuyo único fin es ofrecer un WindowManager capaz de crear
 * TYPE_ACCESSIBILITY_OVERLAY (ventana "de confianza" para el sistema de input).
 * No lee ni procesa eventos.
 */
class A11yOverlayService : AccessibilityService() {
    companion object { @Volatile var instance: A11yOverlayService? = null }

    override fun onServiceConnected() { instance = this }
    override fun onUnbind(intent: Intent?): Boolean { instance = null; return super.onUnbind(intent) }
    override fun onDestroy() { instance = null; super.onDestroy() }
    override fun onAccessibilityEvent(event: AccessibilityEvent?) {}
    override fun onInterrupt() {}
}
