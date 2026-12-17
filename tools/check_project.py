#!/usr/bin/env python3
"""Static preflight checker for FrameGen Android project. Does not replace an Android build/device test."""
from __future__ import annotations
import re, sys, xml.etree.ElementTree as ET
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
errors: list[str] = []
warnings: list[str] = []
checks = 0

def check(condition: bool, message: str):
    global checks
    checks += 1
    if not condition: errors.append(message)

def warn(condition: bool, message: str):
    global checks
    checks += 1
    if not condition: warnings.append(message)

# Required project files
required = [
    'settings.gradle.kts','build.gradle.kts','app/build.gradle.kts',
    'app/src/main/AndroidManifest.xml','app/src/main/java/dev/framegen/MainActivity.kt',
    'app/src/main/java/dev/framegen/CaptureService.kt','app/src/main/java/dev/framegen/NativeBridge.kt',
    'native/CMakeLists.txt','native/src/jni_bridge.cpp','native/src/engine.cpp',
    'native/src/gl_core.cpp','native/src/motion_estimator.cpp','native/src/presenter.cpp',
    'native/src/frame_history.cpp','native/src/metrics.cpp','native/src/shaders.h',
    '.github/workflows/build.yml'
]
for f in required: check((ROOT/f).is_file(), f'Missing required file: {f}')

# Manifest well-formedness and platform declarations
try:
    tree = ET.parse(ROOT/'app/src/main/AndroidManifest.xml')
    root = tree.getroot()
    A = '{http://schemas.android.com/apk/res/android}'
    uses = {e.get(A+'name'): e for e in root.findall('uses-permission')}
    check(root.find('application') is not None, 'Manifest has no application element')
    check('android.permission.FOREGROUND_SERVICE' in uses, 'Missing FOREGROUND_SERVICE permission')
    check('android.permission.FOREGROUND_SERVICE_MEDIA_PROJECTION' in uses, 'Missing FOREGROUND_SERVICE_MEDIA_PROJECTION permission')
    features = root.findall('uses-feature')
    check(any(e.get(A+'glEsVersion') == '0x00030001' for e in features), 'Manifest must require GLES 3.1')
    app = root.find('application')
    services = {e.get(A+'name'): e for e in app.findall('service')}
    cap = services.get('.CaptureService')
    check(cap is not None and cap.get(A+'foregroundServiceType') == 'mediaProjection', 'CaptureService must declare foregroundServiceType=mediaProjection')
    a11y = services.get('.A11yOverlayService')
    check(a11y is not None and a11y.get(A+'permission') == 'android.permission.BIND_ACCESSIBILITY_SERVICE', 'Accessibility service binding permission missing')
    check(a11y is not None and a11y.get(A+'exported') == 'true', 'Accessibility service must be exported for system binding')
except Exception as e:
    errors.append(f'Manifest XML parse failed: {e}')

# CMake source list coverage
cmake = (ROOT/'native/CMakeLists.txt').read_text() if (ROOT/'native/CMakeLists.txt').exists() else ''
for src in ['jni_bridge.cpp','engine.cpp','gl_core.cpp','motion_estimator.cpp','presenter.cpp','frame_history.cpp','metrics.cpp']:
    check(src in cmake, f'CMake does not include native source {src}')
check('cxx_std_17' in cmake, 'Native target must compile as C++17')
check('GLESv3' in cmake and 'EGL' in cmake and 'android' in cmake, 'Native link libraries missing Android/EGL/GLESv3')

# Kotlin JNI bridge declarations vs exported JNI names
bridge = (ROOT/'app/src/main/java/dev/framegen/NativeBridge.kt').read_text()
jni = (ROOT/'native/src/jni_bridge.cpp').read_text()
methods = re.findall(r'external fun\s+(\w+)\s*\(', bridge)
for method in methods:
    check(f'Java_dev_framegen_NativeBridge_{method}' in jni, f'JNI export missing for NativeBridge.{method}()')

# GLES / shader invariants
shader = (ROOT/'native/src/shaders.h').read_text()
check('#version 310 es' in shader, 'Compute shader must declare GLSL ES 3.10')
check('layout(local_size_x = 64' in shader, 'Motion compute workgroup declaration missing')
check('GL_RGBA8I' in (ROOT/'native/src/motion_estimator.cpp').read_text(), 'Motion output texture format missing')
check('GL_R8UI' in (ROOT/'native/src/motion_estimator.cpp').read_text(), 'Integer luma texture format missing')
check('glMemoryBarrier(GL_TEXTURE_FETCH_BARRIER_BIT)' in (ROOT/'native/src/motion_estimator.cpp').read_text(), 'Missing image-write to texture-fetch barrier')

# Build configuration sanity
appgradle = (ROOT/'app/build.gradle.kts').read_text()
check('compileSdk = 35' in appgradle, 'Expected compileSdk 35')
check('ndkVersion = "27.0.12077973"' in appgradle, 'Unexpected NDK version')
check('version = "3.22.1"' in appgradle, 'Expected CMake 3.22.1')
workflow = (ROOT/'.github/workflows/build.yml').read_text()
check('gradle :app:assembleDebug' in workflow, 'CI workflow does not build debug APK')
check('upload-artifact@v4' in workflow, 'CI workflow does not upload APK artifact')

# Explicitly warn about things that static inspection cannot prove
warn((ROOT/'gradlew').exists(), 'No Gradle wrapper is included; CI uses installed Gradle, local builds need Gradle installed or wrapper generation.')
warn(False, 'Static checks cannot compile Kotlin/C++ or validate shader compilation on Adreno hardware.')
warn(False, 'MediaProjection capture, overlay touch-through, SurfaceTexture transform, EGL timestamps and frame pacing require device tests.')

print(f'FrameGen preflight: {checks} checks')
print(f'Errors: {len(errors)} | Warnings: {len(warnings)}')
for e in errors: print('ERROR: '+e)
for w in warnings: print('WARN: '+w)
if errors:
    print('RESULT: FAIL')
    sys.exit(1)
print('RESULT: STATIC PASS (not a build or device validation)')
