// The APK of the port: SDL's activity (through NUE's NueActivity) around libmain.so, which the repository's CMake build makes. No game data inside:
// the data and the touch assets go to the phone with adb (android/README.md).
plugins {
    id("com.android.application")
}

val nueRoot: File = rootProject.file(providers.gradleProperty("nue.dir").get()).canonicalFile
val nativeLibs: File = rootProject.file(providers.gradleProperty("nfsu2.libs").get()).canonicalFile

android {
    namespace = "org.nue.nfsu2"
    compileSdk = 36

    defaultConfig {
        applicationId = "org.nue.nfsu2"
        // Same floor and target as the engine (docs/PLATFORM_ANDROID.md of the engine): Android 10, edge-to-edge handled by the engine, 16 KB pages.
        minSdk = 29
        targetSdk = 35
        versionCode = 1
        versionName = "0.1.0"
        ndk {
            abiFilters += listOf("arm64-v8a")
        }
    }

    sourceSets {
        getByName("main") {
            // org.nue.engine.* and SDL3's own classes: the same sources the engine's AAR is made of.
            java.srcDir(File(nueRoot, "android/nue-engine/src/main/java"))
            java.srcDir(File(nueRoot, "third_party/SDL/android-project/app/src/main/java"))
            // libmain.so (+ libc++_shared.so when it needs it): <nfsu2.libs>/arm64-v8a/*.so
            jniLibs.srcDir(nativeLibs)
        }
    }

    buildTypes {
        // A test APK: debuggable (adb shell run-as org.nue.nfsu2 reads the app's private files) and signed with the debug key.
        debug {
            isDebuggable = true
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }

    packaging {
        jniLibs {
            useLegacyPackaging = false // stored uncompressed and 16 KB aligned inside the APK
        }
    }
}

// Fails early and clearly when the native library was not made (a Gradle run without the CMake build before it).
tasks.register("checkNativeLibrary") {
    doLast {
        val so = File(nativeLibs, "arm64-v8a/libmain.so")
        if (!so.isFile) throw GradleException("libmain.so not found: " + so + " (build target nfsu2_launcher64 for arm64-v8a and pass -Pnfsu2.libs=<folder>)")
    }
}
tasks.named("preBuild") { dependsOn("checkNativeLibrary") }
