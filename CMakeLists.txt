cmake_minimum_required(VERSION 3.20)
project(DeathcoreDesktop VERSION 0.1.0 LANGUAGES CXX)

# Deathcore Studio para escritorio (macOS Apple Silicon y Windows).
# ETAPA 1: núcleo (línea de tiempo, proyecto, deshacer) y sus pruebas, sin GPU.
# ETAPA 2: dibujo Vulkan (compositor + efectos) y ventana de vista previa.
# Aún sin video ni interfaz. Ver README.md para el plan completo.

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

option(DCORE_BUILD_TESTS "Compilar las pruebas del núcleo" ON)
option(DCORE_SANITIZE "Compilar con AddressSanitizer + UBSan (clang/gcc)" OFF)
if(DCORE_BUILD_TESTS)
    enable_testing()
endif()

function(dcore_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /utf-8 /permissive-)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra)
        if(DCORE_SANITIZE)
            target_compile_options(${target} PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
            target_link_options(${target} PRIVATE -fsanitize=address,undefined)
        endif()
    endif()
endfunction()

# ── Núcleo: datos y edición. No dibuja ni decodifica nada. ──────────────────
add_library(dcore_core STATIC
    core/timeline/clip.cpp
    core/timeline/behavior.cpp
    core/timeline/time_map.cpp
    core/timeline/timeline.cpp
    core/timeline/track.cpp
    core/serialize/json.cpp
    core/resilience/project_io.cpp
    core/presets/preset_loader.cpp
    render/vk/effect_node_data.cpp   # mitad de datos de EffectNode (sin llamadas Vulkan)
    engine/edit_session.cpp          # mitad de edición del Engine (escritorio)
)
# Vulkan del sistema si existe (SDK de LunarG, Homebrew, etc.). Sin él, el
# núcleo y sus pruebas siguen compilando con las cabeceras de third_party/,
# y simplemente no se construyen el dibujo ni la ventana.
find_package(Vulkan QUIET)
if(Vulkan_FOUND)
    set(DCORE_VULKAN_INCLUDE ${Vulkan_INCLUDE_DIRS})
else()
    set(DCORE_VULKAN_INCLUDE ${CMAKE_CURRENT_SOURCE_DIR}/third_party/vulkan-headers/include)
endif()
target_include_directories(dcore_core PUBLIC
    # El núcleo solo usa CABECERAS de Vulkan (tipos como VkPipeline); no lo enlaza.
    ${DCORE_VULKAN_INCLUDE}
    # Sustitutos de cabeceras de Android (<android/log.h> -> stderr, assets -> carpeta).
    ${CMAKE_CURRENT_SOURCE_DIR}/platform/shim
    ${CMAKE_CURRENT_SOURCE_DIR}
)
find_package(Threads REQUIRED)
target_link_libraries(dcore_core PUBLIC Threads::Threads)
dcore_warnings(dcore_core)

# ── Dibujo: compositor, efectos y presentación sobre Vulkan (etapa 2) ───────
option(DCORE_BUILD_RENDER "Compilar el dibujo Vulkan y sus programas" ON)
if(DCORE_BUILD_RENDER AND Vulkan_FOUND)
    # FFmpeg (etapa 3: leer video). Se busca por sus cabeceras y bibliotecas,
    # sin depender de pkg-config, para que valga igual en macOS y en Windows.
    # FFmpeg LGPL propio (tools/build_ffmpeg_lgpl.sh): sin x264/x265 ni nada
    # GPL, para poder vender la app con código cerrado. Si no está compilado,
    # se usa el del sistema (Homebrew trae uno GPL: válido solo para desarrollo).
    set(DCORE_FFMPEG_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/ffmpeg-lgpl" CACHE PATH "FFmpeg LGPL propio; vacío = el del sistema")
    set(_ffhints "")
    set(DCORE_FFMPEG_LGPL OFF)
    if(DCORE_FFMPEG_DIR AND EXISTS "${DCORE_FFMPEG_DIR}/include/libavformat/avformat.h")
        set(DCORE_FFMPEG_LGPL ON)
        set(_ffhints HINTS "${DCORE_FFMPEG_DIR}" NO_DEFAULT_PATH)
        foreach(v FFMPEG_INCLUDE_DIR FFMPEG_AVFORMAT FFMPEG_AVCODEC FFMPEG_AVUTIL FFMPEG_SWSCALE FFMPEG_SWRESAMPLE)
            if(${v} AND NOT "${${v}}" MATCHES "^${DCORE_FFMPEG_DIR}")
                unset(${v} CACHE)
            endif()
        endforeach()
        list(APPEND CMAKE_BUILD_RPATH "${DCORE_FFMPEG_DIR}/lib")
    endif()
    find_path(FFMPEG_INCLUDE_DIR libavformat/avformat.h ${_ffhints} PATH_SUFFIXES include)
    find_library(FFMPEG_AVFORMAT avformat ${_ffhints} PATH_SUFFIXES lib)
    find_library(FFMPEG_AVCODEC avcodec ${_ffhints} PATH_SUFFIXES lib)
    find_library(FFMPEG_AVUTIL avutil ${_ffhints} PATH_SUFFIXES lib)
    find_library(FFMPEG_SWSCALE swscale ${_ffhints} PATH_SUFFIXES lib)
    find_library(FFMPEG_SWRESAMPLE swresample ${_ffhints} PATH_SUFFIXES lib)
    if(NOT FFMPEG_INCLUDE_DIR OR NOT FFMPEG_AVFORMAT OR NOT FFMPEG_AVCODEC OR NOT FFMPEG_AVUTIL OR NOT FFMPEG_SWSCALE)
        message(FATAL_ERROR "dcore: no se encontró FFmpeg (libavformat, libavcodec, libavutil, libswscale). "
                            "En macOS: brew install ffmpeg. Para compilar solo el núcleo: -DDCORE_BUILD_RENDER=OFF")
    endif()
    message(STATUS "dcore: FFmpeg en ${FFMPEG_INCLUDE_DIR} (LGPL propio: ${DCORE_FFMPEG_LGPL})")

    add_library(dcore_render STATIC
        render/vk/vulkan_context.cpp
        render/vk/vk_dynamic.cpp
        render/vk/gpu_image.cpp
        render/vk/descriptor_pool.cpp
        render/vk/timeline_sync.cpp
        render/vk/pipeline_util.cpp
        render/vk/compositor.cpp
        render/vk/effect_node.cpp          # mitad GPU de EffectNode
        render/vk/preview_surface.cpp
        render/effects/catalog.cpp
        render/effects/pro_pack.cpp
        render/effects/grade_pack.cpp
        render/frame_renderer.cpp
        platform/desktop/gpu_transfer.cpp
        platform/desktop/video_source.cpp
        platform/desktop/decode_pipeline.cpp
        platform/desktop/audio_decoder.cpp
        platform/desktop/exporter.cpp
        core/audio/audio_mixer.cpp
        platform/desktop/desktop_renderer.cpp
    )
    target_include_directories(dcore_render PRIVATE ${FFMPEG_INCLUDE_DIR})
    target_link_libraries(dcore_render PUBLIC dcore_core Vulkan::Vulkan
        ${FFMPEG_AVFORMAT} ${FFMPEG_AVCODEC} ${FFMPEG_AVUTIL} ${FFMPEG_SWSCALE} ${FFMPEG_SWRESAMPLE})
    dcore_warnings(dcore_render)
    if(DCORE_FFMPEG_LGPL)
        target_compile_definitions(dcore_render PUBLIC DCORE_FFMPEG_LGPL=1)
    endif()
    if(NOT MSVC)
        # El código Vulkan inicializa las estructuras solo con su sType
        # ("VkFoo x{TIPO};"), que es correcto: el resto queda en cero. -Wextra
        # lo marca en cada línea y tapa los avisos que sí importan.
        target_compile_options(dcore_render PUBLIC -Wno-missing-field-initializers)
    endif()

    # Carpeta de shaders compilados. En desarrollo apunta al árbol de fuentes;
    # al empaquetar la aplicación se sustituirá por la carpeta de recursos.
    set(DCORE_ASSETS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/assets")

    add_executable(dcore_render_still tools/render_still.cpp)
    target_link_libraries(dcore_render_still PRIVATE dcore_render)
    target_compile_definitions(dcore_render_still PRIVATE DCORE_ASSETS_DIR="${DCORE_ASSETS_DIR}")
    dcore_warnings(dcore_render_still)

    find_package(glfw3 3.3 QUIET)
    if(glfw3_FOUND)
        add_executable(dcore_preview app/preview_main.cpp)
        target_link_libraries(dcore_preview PRIVATE dcore_render glfw)
        target_compile_definitions(dcore_preview PRIVATE DCORE_ASSETS_DIR="${DCORE_ASSETS_DIR}")
        dcore_warnings(dcore_preview)
    else()
        message(STATUS "dcore: GLFW no encontrado; no se construye la ventana de vista previa")
    endif()

    # Interfaz del editor (etapa 6): Qt Quick 6.5 o posterior.
    find_package(Qt6 6.5 QUIET COMPONENTS Gui Quick QuickControls2 Svg)
    if(Qt6_FOUND)
        message(STATUS "dcore: Qt ${Qt6_VERSION}; se construye Deathcore Studio")
        add_subdirectory(app/studio)
    else()
        message(STATUS "dcore: Qt 6 no encontrado; no se construye la interfaz (brew install qt)")
    endif()

    if(DCORE_BUILD_TESTS)
        # Lector de video: genera un clip de prueba con el ffmpeg del sistema (4 s,
        # H.264 con fotogramas B y un fotograma clave por segundo) y comprueba que
        # cada fotograma es el mismo de corrido que saltando.
        find_program(FFMPEG_EXECUTABLE ffmpeg)
        if(FFMPEG_EXECUTABLE)
            set(DCORE_TEST_CLIP ${CMAKE_CURRENT_BINARY_DIR}/test_clip.mp4)
            add_custom_command(OUTPUT ${DCORE_TEST_CLIP}
                COMMAND ${FFMPEG_EXECUTABLE} -loglevel error -y -f lavfi -i testsrc2=size=640x360:rate=30
                        -t 4 -pix_fmt yuv420p -c:v libx264 -preset veryfast -g 30 -bf 2 ${DCORE_TEST_CLIP}
                COMMENT "Generando el clip de prueba" VERBATIM)
            add_executable(dcore_video_tests tests/video_tests.cpp ${DCORE_TEST_CLIP})
            target_link_libraries(dcore_video_tests PRIVATE dcore_render)
            dcore_warnings(dcore_video_tests)
            add_test(NAME dcore_video_tests COMMAND dcore_video_tests ${DCORE_TEST_CLIP})
        else()
            message(STATUS "dcore: sin el programa ffmpeg no se generan las pruebas de video")
        endif()

        # Dibuja un fotograma real fuera de pantalla con las capas de validación.
        add_test(NAME dcore_render_smoke
                 COMMAND dcore_render_still --out ${CMAKE_CURRENT_BINARY_DIR}/smoke.png --effect vignette)
        if(APPLE)
            # Las capas de validación de Homebrew se cargan por nombre: hay que
            # decirle al sistema dónde buscarlas.
            get_filename_component(DCORE_VULKAN_LIBDIR "${Vulkan_LIBRARY}" DIRECTORY)
            set_tests_properties(dcore_render_smoke PROPERTIES
                ENVIRONMENT "DYLD_FALLBACK_LIBRARY_PATH=${DCORE_VULKAN_LIBDIR}")
        endif()

        if(TARGET dcore_studio)
            add_executable(dcore_studio_ui_tests tests/studio_ui_tests.cpp)
            dcore_warnings(dcore_studio_ui_tests)
            if(APPLE)
                set(DCORE_STUDIO_BIN "$<TARGET_FILE_DIR:dcore_studio>/../MacOS/Deathcore Studio")
            else()
                set(DCORE_STUDIO_BIN "$<TARGET_FILE:dcore_studio>")
            endif()
            add_test(NAME dcore_studio_ui_tests COMMAND dcore_studio_ui_tests "${DCORE_STUDIO_BIN}" "${DCORE_TEST_CLIP}")
            set_tests_properties(dcore_studio_ui_tests PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
        endif()
    endif()
elseif(DCORE_BUILD_RENDER)
    message(STATUS "dcore: Vulkan no encontrado; solo se construyen el núcleo y sus pruebas")
endif()

# engine/engine.cpp (el Engine de Android) está copiado pero NO se compila: en
# escritorio lo sustituyen edit_session, decode_pipeline, exporter y audio_mixer.

# ── Pruebas ────────────────────────────────────────────────────────────────
if(DCORE_BUILD_TESTS)
    add_executable(dcore_core_tests
        tests/core_tests.cpp
        platform/null/effect_gpu_null.cpp   # "GPU nula": nunca junto a render/vk/effect_node.cpp
    )
    target_link_libraries(dcore_core_tests PRIVATE dcore_core)
    dcore_warnings(dcore_core_tests)
    add_test(NAME dcore_core_tests COMMAND dcore_core_tests)

    add_executable(dcore_edit_tests
        tests/edit_tests.cpp
        platform/null/effect_gpu_null.cpp
    )
    target_link_libraries(dcore_edit_tests PRIVATE dcore_core)
    dcore_warnings(dcore_edit_tests)
    add_test(NAME dcore_edit_tests COMMAND dcore_edit_tests)

    add_executable(dcore_blend_tests
        tests/blend_tests.cpp
        platform/null/effect_gpu_null.cpp
    )
    target_link_libraries(dcore_blend_tests PRIVATE dcore_core)
    dcore_warnings(dcore_blend_tests)
    add_test(NAME dcore_blend_tests COMMAND dcore_blend_tests)
endif()
