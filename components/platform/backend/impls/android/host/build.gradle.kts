plugins {
    id("com.android.library")
}

android {
    namespace = "com.nxr.platform"
    compileSdk = providers.gradleProperty("nxrPlatformCompileSdk").orElse("35").get().toInt()

    defaultConfig {
        minSdk = 21
        consumerProguardFiles("consumer-rules.pro")
    }
}
