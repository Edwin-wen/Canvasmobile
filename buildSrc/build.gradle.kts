import org.gradle.kotlin.dsl.`kotlin-dsl`

plugins {
    `kotlin-dsl`
}

repositories {
    // 优先走镜像，失败再回落到 Maven Central（CI 上 Maven Central 偶发 429）
    maven {
        url = uri("https://mirrors.tencent.com/nexus/repository/maven-tencent/")
    }
    mavenCentral()
    gradlePluginPortal()
}