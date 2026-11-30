plugins {
    id("com.android.application")
}

android {
    namespace = "spock.samples"
    compileSdk = 36
    ndkVersion = "27.3.13750724"

    defaultConfig {
        applicationId = "spock.samples"
        // Android 10 reports a rotation by returning eSuboptimalKHR from present.
        minSdk = 29
        targetSdk = 36
        versionCode = 1
        versionName = "0.1"

        ndk {
            abiFilters += listOf("arm64-v8a", "x86_64")
        }

        externalNativeBuild {
            cmake {
                arguments += listOf("-DSPOCK_BUILD_TESTS=OFF")
                // Each sample is a library named by an activity in the manifest.
                targets += listOf("s01_cube")
            }
        }
    }

    externalNativeBuild {
        cmake {
            path = file("../../CMakeLists.txt")
            version = "3.22.1"
        }
    }
}
