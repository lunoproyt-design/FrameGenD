# FrameGen preflight checker

Run from the project root:

```bash
python3 tools/check_project.py
```

This validates project structure, manifest declarations, CMake source coverage, JNI name coverage, key GLES declarations and CI build configuration. It deliberately does **not** claim to compile the app, link the native library, compile shaders on the GPU, or validate capture/overlay behavior. A successful result is only a static preflight pass.

For a real APK build, use Android Studio or run the repository's GitHub Actions workflow (`build-apk`). Preserve the complete Gradle output. Device validation must then be done on the target phone.
