cmake_minimum_required(VERSION 3.15)
project(launcher Java)
find_package(Java 1.7 REQUIRED COMPONENTS Development)

include(UseJava)
set(CMAKE_JAVA_JAR_ENTRY_POINT org.prismlauncher.EntryPoint)
set(CMAKE_JAVA_COMPILE_FLAGS -target 7 -source 7)

set(SRC
    org/prismlauncher/EntryPoint.java
    org/prismlauncher/launcher/Launcher.java
    org/prismlauncher/launcher/impl/AbstractLauncher.java
    org/prismlauncher/launcher/impl/StandardLauncher.java
    org/prismlauncher/exception/ParameterNotFoundException.java
    org/prismlauncher/exception/ParseException.java
    org/prismlauncher/utils/Parameters.java
    org/prismlauncher/utils/ReflectionUtils.java
    org/prismlauncher/utils/logging/Level.java
    org/prismlauncher/utils/logging/Log.java
    org/prismlauncher/legacy/LegacyProxy.java
)

set(LEGACY_SRC
    legacy/org/prismlauncher/legacy/LegacyFrame.java
    legacy/org/prismlauncher/legacy/LegacyLauncher.java
    legacy/org/prismlauncher/legacy/fix/online/Handler.java
    legacy/org/prismlauncher/legacy/fix/online/OnlineFixes.java
    legacy/org/prismlauncher/legacy/fix/online/OnlineModeFix.java
    legacy/org/prismlauncher/legacy/fix/online/SkinFix.java
    legacy/org/prismlauncher/legacy/utils/Base64.java
    legacy/org/prismlauncher/legacy/utils/api/MojangApi.java
    legacy/org/prismlauncher/legacy/utils/api/Texture.java
    legacy/org/prismlauncher/legacy/utils/json/JsonParseException.java
    legacy/org/prismlauncher/legacy/utils/json/JsonParser.java
    legacy/org/prismlauncher/legacy/utils/url/ByteArrayUrlConnection.java
    legacy/org/prismlauncher/legacy/utils/url/UrlUtils.java
    legacy/net/minecraft/Launcher.java
    legacy/org/prismlauncher/legacy/LegacyProxy.java
)

if(WIN32 AND Launcher_NIIJIMA_BRANDING)
    # Compile only. Forge supplies both libraries on the game class path.
    function(niijima_asm artifact sha256)
        set(jar "${CMAKE_CURRENT_BINARY_DIR}/${artifact}-9.7.1.jar")
        file(DOWNLOAD "https://repo.maven.apache.org/maven2/org/ow2/asm/${artifact}/9.7.1/${artifact}-9.7.1.jar"
             "${jar}" EXPECTED_HASH SHA256=${sha256} TLS_VERIFY ON)
        set(asm_jars ${asm_jars} "${jar}" PARENT_SCOPE)
    endfunction()
    niijima_asm(asm 8cadd43ac5eb6d09de05faecca38b917a040bb9139c7edeb4cc81c740b713281)
    niijima_asm(asm-tree 9929881f59eb6b840e86d54570c77b59ce721d104e6dfd7a40978991c2d3b41f)
    list(APPEND SRC org/prismlauncher/BackgroundAgent.java org/prismlauncher/AutomationDemo.java)
    set(agent_options INCLUDE_JARS ${asm_jars} MANIFEST BackgroundAgent.mf)
endif()
add_jar(NewLaunch ${SRC} ${agent_options})
add_jar(NewLaunchLegacy ${LEGACY_SRC} INCLUDE_JARS NewLaunch)
install_jar(NewLaunch "${JARS_DEST_DIR}")
install_jar(NewLaunchLegacy "${JARS_DEST_DIR}")
