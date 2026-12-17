package dev.framegen

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.Context
import android.content.Intent
import android.content.pm.ServiceInfo
import android.graphics.SurfaceTexture
import android.hardware.display.DisplayManager
import android.hardware.display.VirtualDisplay
import android.media.projection.MediaProjection
import android.media.projection.MediaProjectionManager
import android.os.Build
import android.os.Handler
import android.os.HandlerThread
import android.os.IBinder
import android.os.Looper
import android.util.Log
import android.view.Display
import android.view.Surface
import android.view.WindowManager
import android.widget.Toast

/**
 * Orquesta: MediaProjection → VirtualDisplay → SurfaceTexture (GPU, sin CPU) → motor nativo GL → overlay.
 * Orden crítico: overlay → motor nativo (adjunta la textura) → VirtualDisplay.
 */
class CaptureService : Service(), OverlayWindow.Listener {
    companion object {
        @Volatile var running = false
        const val ACTION_STOP = "dev.framegen.STOP"
        const val ACTION_VIZ = "dev.framegen.VIZ"
        const val EXTRA_CODE = "code"
        const val EXTRA_DATA = "data"
        const val EXTRA_OVERLAY = "overlay"
        const val EXTRA_SCALE = "scale"
        const val EXTRA_VIZ = "viz"
        const val EXTRA_HISTORY = "history"
        private const val CHANNEL = "framegen"
        private const val TAG = "FrameGen"
        const val SEARCH_RADIUS = 5
        const val LAMBDA = 2
    }

    private val main = Handler(Looper.getMainLooper())
    private val cbThread = HandlerThread("fg-frame-cb").also { it.start() }
    private val cbHandler = Handler(cbThread.looper)
    // EGL, compilación de shaders y creación de recursos GL se ejecutan fuera del hilo UI.
    private val nativeThread = HandlerThread("fg-native-init").also { it.start() }
    private val nativeHandler = Handler(nativeThread.looper)
    @Volatile private var stopping = false

    private var projection: MediaProjection? = null
    private var virtualDisplay: VirtualDisplay? = null
    private var surfaceTexture: SurfaceTexture? = null
    private var captureSurface: Surface? = null
    private var overlay: OverlayWindow? = null
    private var hud: HudWindow? = null
    private var overlayWm: WindowManager? = null
    private var overlayType = 0
    private var overlayAlpha = 1f

    private var scale = 1f
    private var viz = 1
    private var history = false
    private var capW = 0
    private var capH = 0
    private var dpi = 0

    private val hudTick = object : Runnable {
        override fun run() {
            hud?.setText(formatStats(NativeBridge.getStats()))
            main.postDelayed(this, 500)
        }
    }

    private val displayListener = object : DisplayManager.DisplayListener {
        override fun onDisplayAdded(id: Int) {}
        override fun onDisplayRemoved(id: Int) {}
        override fun onDisplayChanged(id: Int) {
            if (id != Display.DEFAULT_DISPLAY || virtualDisplay == null) return
            val (w, h) = computeCaptureSize()
            if (w != capW || h != capH) {
                capW = w; capH = h
                surfaceTexture?.setDefaultBufferSize(w, h)
                virtualDisplay?.resize(w, h, dpi)
                NativeBridge.setCaptureSize(w, h)
                Log.i(TAG, "Rotación/cambio de tamaño → captura $w x $h")
            }
        }
    }

    override fun onBind(intent: Intent?): IBinder? = null

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        when (intent?.action) {
            ACTION_STOP -> { stopSelf(); return START_NOT_STICKY }
            ACTION_VIZ -> { viz = (viz + 1) % 2; val mode = viz; nativeHandler.post { NativeBridge.setViz(mode) }; return START_NOT_STICKY }
        }
        if (running || intent == null) return START_NOT_STICKY

        val code = intent.getIntExtra(EXTRA_CODE, 0)
        @Suppress("DEPRECATION")
        val data: Intent? = if (Build.VERSION.SDK_INT >= 33)
            intent.getParcelableExtra(EXTRA_DATA, Intent::class.java) else intent.getParcelableExtra(EXTRA_DATA)
        if (data == null) { stopSelf(); return START_NOT_STICKY }

        scale = intent.getFloatExtra(EXTRA_SCALE, 1f)
        viz = intent.getIntExtra(EXTRA_VIZ, 1)
        history = intent.getBooleanExtra(EXTRA_HISTORY, false)
        val overlayMode = intent.getIntExtra(EXTRA_OVERLAY, 0)

        startForegroundCompat()
        running = true

        val mpm = getSystemService(MediaProjectionManager::class.java)
        projection = mpm.getMediaProjection(code, data).also {
            it.registerCallback(object : MediaProjection.Callback() {
                override fun onStop() { main.post { stopSelf() } }
            }, main)
        }

        if (overlayMode == 2) {
            val a11y = A11yOverlayService.instance
            if (a11y == null) {
                Toast.makeText(this, "Activa el servicio de accesibilidad 'FrameGen overlay'", Toast.LENGTH_LONG).show()
                stopSelf(); return START_NOT_STICKY
            }
            overlayWm = a11y.getSystemService(Context.WINDOW_SERVICE) as WindowManager
            overlayType = WindowManager.LayoutParams.TYPE_ACCESSIBILITY_OVERLAY
            overlayAlpha = 1f
        } else {
            overlayWm = getSystemService(WindowManager::class.java)
            overlayType = WindowManager.LayoutParams.TYPE_APPLICATION_OVERLAY
            overlayAlpha = if (overlayMode == 0) 0.8f else 1f
        }

        val (w, h) = computeCaptureSize()
        capW = w; capH = h
        dpi = resources.displayMetrics.densityDpi

        overlay = OverlayWindow(this, overlayWm!!, overlayType, overlayAlpha, this).also { it.show() }
        return START_NOT_STICKY
    }

    // --- OverlayWindow.Listener ---------------------------------------------------------
    override fun onSurfaceReady(surface: Surface, w: Int, h: Int) {
        val st = SurfaceTexture(false)          // modo "detached": el hilo GL nativo lo adjunta a su contexto
        st.setDefaultBufferSize(capW, capH)
        st.setOnFrameAvailableListener({ NativeBridge.onFrameAvailable() }, cbHandler)
        surfaceTexture = st

        nativeHandler.post {
            if (stopping) return@post
            val started = NativeBridge.start(surface, st, capW, capH, viz, history, SEARCH_RADIUS, LAMBDA)
            main.post {
                if (stopping) return@post
                if (!started) {
                    Toast.makeText(this, "Fallo al iniciar el motor GL (ver logcat: FrameGen)", Toast.LENGTH_LONG).show()
                    stopSelf(); return@post
                }
                captureSurface = Surface(st)
                virtualDisplay = projection?.createVirtualDisplay(
                    "framegen-capture", capW, capH, dpi,
                    DisplayManager.VIRTUAL_DISPLAY_FLAG_AUTO_MIRROR, captureSurface, null, null
                )
                if (virtualDisplay == null) {
                    Toast.makeText(this, "No se pudo crear VirtualDisplay", Toast.LENGTH_LONG).show()
                    stopSelf(); return@post
                }
                getSystemService(DisplayManager::class.java).registerDisplayListener(displayListener, main)
                hud = HudWindow(this, overlayWm!!, overlayType).also { it.show() }
                main.post(hudTick)
                Log.i(TAG, "Captura iniciada ${capW}x${capH} dpi=$dpi viz=$viz history=$history")
            }
        }
    }

    override fun onSurfaceLost() { if (running) stopSelf() }

    // --- util -----------------------------------------------------------------------------
    private fun computeCaptureSize(): Pair<Int, Int> {
        val b = getSystemService(WindowManager::class.java).maximumWindowMetrics.bounds
        val w = ((b.width() * scale).toInt()) and 1.inv()
        val h = ((b.height() * scale).toInt()) and 1.inv()
        return Pair(w, h)
    }

    private fun startForegroundCompat() {
        val nm = getSystemService(NotificationManager::class.java)
        nm.createNotificationChannel(NotificationChannel(CHANNEL, "FrameGen", NotificationManager.IMPORTANCE_LOW))
        fun pi(action: String) = PendingIntent.getService(
            this, action.hashCode(), Intent(this, CaptureService::class.java).setAction(action),
            PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT
        )
        val n = Notification.Builder(this, CHANNEL)
            .setContentTitle("FrameGen Lab activo")
            .setContentText("Capturando y analizando movimiento")
            .setSmallIcon(android.R.drawable.ic_menu_camera)
            .addAction(Notification.Action.Builder(android.R.drawable.ic_menu_view, "Modo vista", pi(ACTION_VIZ)).build())
            .addAction(Notification.Action.Builder(android.R.drawable.ic_menu_close_clear_cancel, "Detener", pi(ACTION_STOP)).build())
            .build()
        startForeground(1, n, ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PROJECTION)
    }

    override fun onDestroy() {
        running = false
        main.removeCallbacks(hudTick)
        runCatching { getSystemService(DisplayManager::class.java).unregisterDisplayListener(displayListener) }
        stopping = true
        hud?.hide(); hud = null
        virtualDisplay?.release(); virtualDisplay = null
        surfaceTexture?.setOnFrameAvailableListener(null)
        projection?.stop(); projection = null
        // Se encola detrás de start(): incluso si onDestroy llega durante la inicialización,
        // el motor se detiene en su propio hilo antes de liberar SurfaceTexture/ANativeWindow.
        nativeHandler.post {
            NativeBridge.stop()
            main.post {
                overlay?.hide(); overlay = null
                captureSurface?.release(); captureSurface = null
                surfaceTexture?.release(); surfaceTexture = null
                nativeThread.quitSafely()
            }
        }
        cbThread.quitSafely()
        super.onDestroy()
    }
}
