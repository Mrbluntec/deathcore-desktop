# Compilación de los shaders a SPIR-V con glslc.
#
# HISTORIA (auditoría 2026-10-20): este archivo NUNCA lo incluía ninguna
# compilación. Los .spv estaban versionados en el repositorio y se compilaban a
# mano, una vez, con un script que además no existía (tools/build_shaders.sh).
# El resultado: editar shaders/foo.frag no tenía ningún efecto hasta que
# alguien ejecutaba glslc a mano, y el .spv versionado podía ser más viejo que
# su fuente (pasó con color_grade). La lista de shaders además estaba escrita
# a mano y le faltaban blend_composite y matte_composite, los dos shaders
# propios del escritorio.
#
# AHORA:
#   - La lista se obtiene con GLOB sobre shaders/: es imposible olvidar uno.
#   - El SPIR-V se genera en la carpeta de compilación, no en el árbol de
#     fuentes: lo que se ejecuta es siempre lo que se acaba de compilar.
#   - Si falta glslc, se avisa en voz alta y se usan los .spv versionados.
#
# Uso manual (fuera de CMake): bash tools/build_shaders.sh [carpeta de salida]

find_program(GLSLC glslc
    HINTS
        ${ANDROID_NDK}/shader-tools/linux-x86_64
        ${ANDROID_NDK}/shader-tools/darwin-x86_64
        ${ANDROID_NDK}/shader-tools/windows-x86_64
        ${CMAKE_ANDROID_NDK}/shader-tools/linux-x86_64
        ${CMAKE_ANDROID_NDK}/shader-tools/darwin-x86_64
        ${CMAKE_ANDROID_NDK}/shader-tools/windows-x86_64
        /opt/homebrew/bin
        /usr/local/bin
        $ENV{ANDROID_NDK_HOME}/shader-tools/darwin-x86_64
        $ENV{ANDROID_NDK_HOME}/shader-tools/darwin-arm64
        $ENV{ANDROID_NDK_ROOT}/shader-tools/darwin-x86_64
        $ENV{ANDROID_NDK_ROOT}/shader-tools/darwin-arm64
)

# Todos los shaders del proyecto, sin lista escrita a mano: si se añade un
# .frag nuevo, se compila solo.
# CONFIGURE_DEPENDS: si se añade un shader nuevo, CMake vuelve a configurar
# solo (sin esto, el .spv no se generaba hasta reconfigurar a mano).
file(GLOB DCORE_SHADER_FILES CONFIGURE_DEPENDS
     "${CMAKE_CURRENT_SOURCE_DIR}/shaders/*.vert"
     "${CMAKE_CURRENT_SOURCE_DIR}/shaders/*.frag")
# En volúmenes exFAT macOS escribe un fichero AppleDouble (._nombre) junto a
# cada archivo; el GLOB los recoge y glslang los compila como shaders.
list(FILTER DCORE_SHADER_FILES EXCLUDE REGEX "/\\._")
list(SORT DCORE_SHADER_FILES)

# Salida: en la carpeta de compilación. Así el binario usa SIEMPRE el SPIR-V
# recién compilado y el repositorio deja de guardar binarios que se pueden
# quedar viejos. DCORE_ASSETS_DIR apunta aquí (ver CMakeLists.txt).
if(NOT DEFINED DCORE_SHADER_OUT_DIR)
    set(DCORE_SHADER_OUT_DIR "${CMAKE_BINARY_DIR}/assets/shaders")
endif()

set(SPV_FILES "")
if(GLSLC AND DCORE_SHADER_FILES)
    foreach(src ${DCORE_SHADER_FILES})
        get_filename_component(name ${src} NAME)
        set(spv "${DCORE_SHADER_OUT_DIR}/${name}.spv")
        add_custom_command(OUTPUT ${spv}
            COMMAND ${CMAKE_COMMAND} -E make_directory ${DCORE_SHADER_OUT_DIR}
            # target-env=vulkan1.2 (SPIR-V 1.5) y no vulkan1.3 (SPIR-V 1.6):
            # con Vulkan 1.3, glslang declara la capacidad
            # DemoteToHelperInvocation en los shaders de fragmento, y el
            # dispositivo tiene que exponer shaderDemoteToHelperInvocation.
            # MoltenVK en Apple Silicon no la expone y el módulo se rechazaba
            # con VUID-VkShaderModuleCreateInfo-pCode-08740. Estos shaders son
            # GLSL 450 y no usan nada de SPIR-V 1.6.
            COMMAND ${GLSLC} --target-env=vulkan1.2 -O ${src} -o ${spv}
            DEPENDS ${src}
            COMMENT "SPIR-V ${name}"
            VERBATIM)
        list(APPEND SPV_FILES ${spv})
    endforeach()
    add_custom_target(dcore_shaders ALL DEPENDS ${SPV_FILES})
    set(DCORE_SHADERS_BUILT 1)
    message(STATUS "dcore: ${CMAKE_CURRENT_SOURCE_DIR}/shaders -> SPIR-V en ${DCORE_SHADER_OUT_DIR} (${GLSLC})")
else()
    if(NOT GLSLC)
        # Sin glslc se usan los .spv versionados en assets/shaders. Se avisa
        # en voz alta (antes el fallo era silencioso en tiempo de ejecución:
        # "el efecto no hace nada" sin diagnóstico).
        message(WARNING
            "dcore: no se encontró glslc; se usarán los .spv versionados en assets/shaders. "
            "Si editaste un shader, sus cambios NO se aplicarán. Instalá shaderc "
            "(brew install shaderc) o corré bash tools/build_shaders.sh.")
    endif()
    set(DCORE_SHADERS_BUILT 0)
endif()
