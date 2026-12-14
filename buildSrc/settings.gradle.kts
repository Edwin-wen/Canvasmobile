// buildSrc 独立于根工程解析依赖（不读根 settings.gradle.kts 的 repositories），
// 因此这里也要声明镜像，否则 Maven Central 429 时限流会直接卡住 buildSrc 编译。
pluginManagement {
    repositories {
        google()
        gradlePluginPortal()
        mavenCentral()
        maven {
            url = uri("https://mirrors.tencent.com/nexus/repository/maven-tencent/")
        }
    }
}

dependencyResolutionManagement {
    repositories {
        google()
        mavenCentral()
        gradlePluginPortal()
        maven {
            url = uri("https://mirrors.tencent.com/nexus/repository/maven-tencent/")
        }
    }
}
