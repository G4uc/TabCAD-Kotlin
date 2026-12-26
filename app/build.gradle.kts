plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
    id("org.jetbrains.kotlin.plugin.compose")
}

android {
    namespace = "io.github.g4uc.tabcad.kt"
    compileSdk = 35
    ndkVersion = System.getenv("ANDROID_NDK_ROOT")?.let { File(it).name } ?: "27.3.13750724"

    defaultConfig {
        applicationId = "io.github.g4uc.tabcad.kt"
        minSdk = 29 // the first Android that lets an app keep files in Documents without a permission
        targetSdk = 35
        versionCode = 15
        versionName = "4.5.0"
        externalNativeBuild {
            cmake {
                targets += "tabcad"
                arguments += listOf("-DANDROID_STL=c++_static", "-DTABCAD_OCCT_ROOT=" + (System.getenv("TABCAD_OCCT_ROOT") ?: ""))
            }
        }
    }
    externalNativeBuild { cmake { path = file("../CMakeLists.txt"); version = "3.22.1" } }
    splits { abi { isEnable = true; reset(); include("arm64-v8a", "x86_64"); isUniversalApk = false } } // x86_64: Chromebooks and emulators

    buildTypes {
        release {
            isMinifyEnabled = true
            isShrinkResources = true
            proguardFiles(getDefaultProguardFile("proguard-android-optimize.txt"))
        }
    }
    compileOptions { sourceCompatibility = JavaVersion.VERSION_17; targetCompatibility = JavaVersion.VERSION_17 }
    kotlinOptions { jvmTarget = "17" }
    buildFeatures { compose = true }
    lint { checkOnly += "NewApi"; abortOnError = true } // nothing that the oldest Android does not have
    androidResources { localeFilters += "en" }
    dependenciesInfo { includeInApk = false; includeInBundle = false }
    packaging { resources { excludes += listOf("META-INF/*.version", "kotlin/**", "DebugProbesKt.bin", "kotlin-tooling-metadata.json") } }
}

dependencies {
    implementation(platform("androidx.compose:compose-bom:2025.04.01"))
    implementation("androidx.compose.foundation:foundation")
    implementation("androidx.activity:activity-compose:1.10.1")
}
