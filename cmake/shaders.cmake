# SPIR-V offline con glslc → assets del APK. Si glslc no está en PATH, el build
# nativo continúa y los shaders se compilan con: bash tools/build_shaders.sh
#
# FIX: Android Studio (app GUI de macOS) no hereda el PATH del shell
# interactivo del usuario — Homebrew en Apple Silicon instala en
# /opt/homebrew/bin, que normalmente NO está en el PATH que ve un proceso
# lanzado desde Finder/Dock/Spotlight. find_program(GLSLC glslc) fallaba en
# silencio por esto (glslc SÍ estaba instalado, confirmado por el usuario
# con `which glslc` -> /opt/homebrew/bin/glslc, pero invisible para el
# build de Gradle/CMake). Se agregan HINTS con las rutas típicas de
# instalación (Homebrew Apple Silicon/Intel, y el shader-tools que trae el
# propio NDK) para que lo encuentre sin depender del PATH heredado.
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
set(SHADER_SRCS
    fullscreen.vert compositor.vert copy.frag export_final.frag
    gaussian_blur.frag color_grade.frag chroma_key.frag vignette.frag
    black_white.frag sharpen.frag film_grain.frag rgb_split.frag
    pixelate.frag glow.frag uv_warp.frag hsl.frag curves.frag mask_composite.frag
    sepia.frag cinematic.frag lut.frag glitch_vhs.frag
    mirror.frag kaleidoscope.frag edge_detect.frag wave_warp.frag crt_tv.frag color_invert.frag
    dream_blur.frag neon_outline.frag duo_tone.frag chromatic_shift.frag
    old_film.frag ripple.frag ascii_art.frag heat_haze.frag
    filter_film_portra.frag filter_bleach_bypass.frag filter_infrared.frag filter_day_night.frag filter_anime.frag
    mask_shape.frag pro_looks.frag pro_fx.frag color_wheels.frag)
set(SPV_OUT_DIR ${CMAKE_CURRENT_SOURCE_DIR}/assets/shaders)

if(GLSLC)
    foreach(src ${SHADER_SRCS})
        get_filename_component(name ${src} NAME)
        set(spv ${SPV_OUT_DIR}/${name}.spv)
        add_custom_command(OUTPUT ${spv}
            COMMAND ${CMAKE_COMMAND} -E make_directory ${SPV_OUT_DIR}
            COMMAND ${GLSLC} --target-env=vulkan1.3 -O
                    ${CMAKE_CURRENT_SOURCE_DIR}/shaders/${src} -o ${spv}
            DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/shaders/${src})
        list(APPEND SPV_FILES ${spv})
    endforeach()
    add_custom_target(deathcore_shaders ALL DEPENDS ${SPV_FILES})
    add_dependencies(deathcore deathcore_shaders)
else()
    # FIX: antes esto era message(WARNING ...) y el build native seguía
    # "exitoso" empaquetando los .spv viejos que ya estuvieran en
    # assets/shaders/ (o ninguno, si era la primera vez) sin que nadie se
    # enterara — causó exports/preview con shaders desactualizados en
    # silencio (ver sesión: "SPIR-V ausente en assets" y export en negro
    # tras portar transiciones/LUT/linealización sRGB, ninguno de los dos
    # por bug de código sino por .spv stale). Un FATAL_ERROR obliga a
    # resolver glslc (o correr tools/build_shaders.sh manualmente) antes
    # de poder generar un APK, en vez de fallar silenciosamente en runtime.
    message(FATAL_ERROR
        "glslc no encontrado en PATH: no se pueden generar los shaders .spv. "
        "Instalá shaderc (viene con el NDK en $ANDROID_NDK_HOME/shader-tools/<host>/bin/glslc) "
        "o corré manualmente tools/build_shaders.sh antes de compilar.")
endif()
