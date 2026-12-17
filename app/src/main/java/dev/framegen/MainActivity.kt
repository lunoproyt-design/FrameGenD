package dev.framegen

import android.Manifest
import android.app.Activity
import android.content.Intent
import android.content.pm.PackageManager
import android.media.projection.MediaProjectionConfig
import android.media.projection.MediaProjectionManager
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.provider.Settings
import android.view.View
import android.widget.Button
import android.widget.CheckBox
import android.widget.LinearLayout
import android.widget.RadioButton
import android.widget.RadioGroup
import android.widget.ScrollView
import android.widget.TextView
import android.widget.Toast

class MainActivity : Activity() {
    private val reqCapture = 1001
    private lateinit var status: TextView
    private var overlayMode = 0
    private var scaleIdx = 0
    private var viz = 1
    private var history = false
    private val scales = floatArrayOf(1.0f, 0.75f, 0.5f)

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        val pad = (16 * resources.displayMetrics.density).toInt()
        val root = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL; setPadding(pad, pad * 2, pad, pad)
        }
        root.addView(TextView(this).apply { text = "FrameGen Lab · etapas 1+2"; textSize = 20f })
        status = TextView(this).apply { setPadding(0, pad / 2, 0, pad / 2) }
        root.addView(status)
        root.addView(group("Tipo de overlay", arrayOf("App overlay (α 0.8)", "App overlay (opaco)", "Accesibilidad (opaco)"), 0) { overlayMode = it })
        root.addView(group("Escala de captura", arrayOf("100 %", "75 %", "50 %"), 0) { scaleIdx = it })
        root.addView(group("Vista", arrayOf("Espejo", "Flujo de movimiento"), 1) { viz = it })
        root.addView(CheckBox(this).apply {
            text = "Guardar historial a resolución completa (coste de la etapa 3)"
            setOnCheckedChangeListener { _, c -> history = c }
        })
        root.addView(Button(this).apply { text = "Iniciar captura"; setOnClickListener { start() } })
        root.addView(Button(this).apply {
            text = "Detener"
            setOnClickListener {
                startService(Intent(this@MainActivity, CaptureService::class.java).setAction(CaptureService.ACTION_STOP))
            }
        })
        root.addView(Button(this).apply {
            text = "Abrir ajustes de accesibilidad"
            setOnClickListener { startActivity(Intent(Settings.ACTION_ACCESSIBILITY_SETTINGS)) }
        })
        setContentView(ScrollView(this).apply { addView(root) })
    }

    override fun onResume() {
        super.onResume()
        status.text = "Overlay: ${if (Settings.canDrawOverlays(this)) "OK" else "falta permiso"}\n" +
            "Accesibilidad: ${if (A11yOverlayService.instance != null) "activa" else "inactiva"}\n" +
            "Servicio: ${if (CaptureService.running) "en marcha" else "parado"}\n" +
            "Al iniciar, elige \"Una sola app\" y selecciona el juego (ya abierto)."
    }

    private fun group(title: String, opts: Array<String>, sel: Int, onSel: (Int) -> Unit): View {
        val box = LinearLayout(this).apply { orientation = LinearLayout.VERTICAL }
        box.addView(TextView(this).apply { text = title; setPadding(0, 24, 0, 0) })
        val rg = RadioGroup(this)
        opts.forEachIndexed { i, s ->
            rg.addView(RadioButton(this).apply { text = s; id = View.generateViewId(); isChecked = i == sel; tag = i })
        }
        rg.setOnCheckedChangeListener { g, id -> onSel(g.findViewById<View>(id).tag as Int) }
        box.addView(rg)
        return box
    }

    private fun start() {
        if (!Settings.canDrawOverlays(this)) {
            startActivity(Intent(Settings.ACTION_MANAGE_OVERLAY_PERMISSION, Uri.parse("package:$packageName")))
            Toast.makeText(this, "Concede el permiso de overlay y vuelve", Toast.LENGTH_LONG).show(); return
        }
        if (overlayMode == 2 && A11yOverlayService.instance == null) {
            startActivity(Intent(Settings.ACTION_ACCESSIBILITY_SETTINGS))
            Toast.makeText(this, "Activa 'FrameGen overlay' y vuelve", Toast.LENGTH_LONG).show(); return
        }
        if (Build.VERSION.SDK_INT >= 33 &&
            checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED) {
            requestPermissions(arrayOf(Manifest.permission.POST_NOTIFICATIONS), 1)
        }
        val mpm = getSystemService(MediaProjectionManager::class.java)
        val intent = if (Build.VERSION.SDK_INT >= 34)
            mpm.createScreenCaptureIntent(MediaProjectionConfig.createConfigForUserChoice())
        else mpm.createScreenCaptureIntent()
        @Suppress("DEPRECATION")
        startActivityForResult(intent, reqCapture)
    }

    @Deprecated("Deprecated in Java")
    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        super.onActivityResult(requestCode, resultCode, data)
        if (requestCode != reqCapture || resultCode != RESULT_OK || data == null) return
        val i = Intent(this, CaptureService::class.java)
            .putExtra(CaptureService.EXTRA_CODE, resultCode)
            .putExtra(CaptureService.EXTRA_DATA, data)
            .putExtra(CaptureService.EXTRA_OVERLAY, overlayMode)
            .putExtra(CaptureService.EXTRA_SCALE, scales[scaleIdx])
            .putExtra(CaptureService.EXTRA_VIZ, viz)
            .putExtra(CaptureService.EXTRA_HISTORY, history)
        startForegroundService(i)
        moveTaskToBack(true)
    }
}
