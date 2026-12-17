package dev.framegen

import android.content.Context
import android.graphics.Color
import android.graphics.PixelFormat
import android.graphics.Typeface
import android.view.Gravity
import android.view.SurfaceHolder
import android.view.SurfaceView
import android.view.Surface
import android.view.WindowManager
import android.widget.TextView
import java.util.Locale

/** Ventana a pantalla completa con un SurfaceView sobre el que dibuja el hilo GL nativo. */
class OverlayWindow(
    private val ctx: Context,
    private val wm: WindowManager,
    private val type: Int,
    private val alpha: Float,
    private val listener: Listener
) {
    interface Listener {
        fun onSurfaceReady(surface: Surface, w: Int, h: Int)
        fun onSurfaceLost()
    }

    private var view: SurfaceView? = null
    private var started = false

    fun show() {
        val sv = SurfaceView(ctx)
        sv.holder.addCallback(object : SurfaceHolder.Callback {
            override fun surfaceCreated(holder: SurfaceHolder) {}
            override fun surfaceChanged(holder: SurfaceHolder, format: Int, w: Int, h: Int) {
                if (!started) { started = true; listener.onSurfaceReady(holder.surface, w, h) }
            }
            override fun surfaceDestroyed(holder: SurfaceHolder) {
                if (started) { started = false; listener.onSurfaceLost() }
            }
        })
        val p = WindowManager.LayoutParams(
            WindowManager.LayoutParams.MATCH_PARENT, WindowManager.LayoutParams.MATCH_PARENT, type,
            WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE or
                WindowManager.LayoutParams.FLAG_NOT_TOUCHABLE or
                WindowManager.LayoutParams.FLAG_LAYOUT_IN_SCREEN or
                WindowManager.LayoutParams.FLAG_LAYOUT_NO_LIMITS,
            PixelFormat.OPAQUE
        )
        p.alpha = alpha
        p.gravity = Gravity.TOP or Gravity.START
        p.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_ALWAYS
        p.setFitInsetsTypes(0)
        p.title = "FrameGenOverlay"
        wm.addView(sv, p)
        view = sv
    }

    fun hide() {
        view?.let { runCatching { wm.removeViewImmediate(it) } }
        view = null
        started = false
    }
}

/** HUD de métricas (ventana pequeña, no táctil). */
class HudWindow(private val ctx: Context, private val wm: WindowManager, private val type: Int) {
    private var tv: TextView? = null

    fun show() {
        val t = TextView(ctx).apply {
            setTextColor(Color.rgb(120, 255, 120)); setBackgroundColor(Color.argb(170, 0, 0, 0))
            typeface = Typeface.MONOSPACE; textSize = 10f; setPadding(12, 8, 12, 8)
        }
        val p = WindowManager.LayoutParams(
            WindowManager.LayoutParams.WRAP_CONTENT, WindowManager.LayoutParams.WRAP_CONTENT, type,
            WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE or WindowManager.LayoutParams.FLAG_NOT_TOUCHABLE or
                WindowManager.LayoutParams.FLAG_LAYOUT_NO_LIMITS,
            PixelFormat.TRANSLUCENT
        )
        p.alpha = 0.8f
        p.gravity = Gravity.TOP or Gravity.START
        p.y = 60
        p.title = "FrameGenHud"
        wm.addView(t, p)
        tv = t
    }

    fun setText(s: String) { tv?.text = s }
    fun hide() { tv?.let { runCatching { wm.removeViewImmediate(it) } }; tv = null }
}

fun formatStats(s: DoubleArray): String {
    if (s.size < 13) return "sin datos"
    val caps = s[10].toInt()
    fun ms(v: Double) = if (v < 0) "n/d" else String.format(Locale.US, "%.2f ms", v)
    return buildString {
        append(String.format(Locale.US, "adquiridos %.1f fps | swap OK %.1f fps | descartados %s\n", s[0], s[1], if (s[2] < 0) "n/d" else "%.1f/s".format(Locale.US, s[2])))
        append("GPU propia: ME ${ms(s[3])} | present ${ms(s[4])}")
        if ((caps and 1) == 0) append(" (timer no soportado)")
        append("\nCaptura→retorno swap ${ms(s[7])}\n")
        append("Lat. captura→pantalla ${ms(s[5])} (máx ${ms(s[6])})")
        if ((caps and 2) == 0) append(" (sin EGL timestamps)")
        append(String.format(Locale.US, "\nGPU sistema %s | CPU hilo GL %.1f%%", if (s[8] < 0) "n/d" else "%.0f%%".format(Locale.US, s[8]), s[9]))
    }
}
