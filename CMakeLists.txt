cmake_minimum_required(VERSION 3.20)
project(DeathcoreDesktop VERSION 1.1.0 LANGUAGES CXX)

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
# compile_commands.json: lo usa el chequeo de capas (tools/check_layers.py) y
# cualquier editor con clangd.
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
# Sanitizers: OFF, address (ASan + UBSan; ON es sinónimo) o thread (TSan).
# Se aplican a TODO el árbol, no solo a las pruebas: TSan da falsos positivos
# si una parte del código no está instrumentada, y ASan no ve un desborde en
# una biblioteca compilada sin él.
set(DCORE_SANITIZE "OFF" CACHE STRING "Sanitizers: OFF, address (ASan + UBSan) o thread (TSan)")
set_property(CACHE DCORE_SANITIZE PROPERTY STRINGS OFF address thread)
if(DCORE_SANITIZE AND NOT MSVC)
    if(DCORE_SANITIZE STREQUAL "thread")
        set(DCORE_SANITIZE_FLAGS -fsanitize=thread)
    else()
        set(DCORE_SANITIZE_FLAGS -fsanitize=address,undefined -fno-sanitize-recover=undefined)
    endif()
    add_compile_options(${DCORE_SANITIZE_FLAGS} -fno-omit-frame-pointer -g)
    add_link_options(${DCORE_SANITIZE_FLAGS})
    message(STATUS "dcore: sanitizers ${DCORE_SANITIZE_FLAGS}")
elseif(DCORE_SANITIZE STREQUAL "address" AND MSVC)
    # ASan de MSVC (componente «C++ AddressSanitizer» de Visual Studio): sin /RTC1
    # (usar RelWithDebInfo o Release) y sin enlazado incremental. UBSan y TSan no
    # existen en MSVC. En ejecución hace falta clang_rt.asan_dynamic-x86_64.dll
    # (VC\Tools\MSVC\<v>\bin\Hostx64\x64) en el PATH.
    add_compile_options(/fsanitize=address /Zi)
    add_link_options(/INCREMENTAL:NO /DEBUG)
    message(STATUS "dcore: ASan de MSVC activado")
endif()
if(DCORE_BUILD_TESTS)
    enable_testing()
endif()
if(WIN32)
    add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN)
endif()

function(dcore_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /utf-8 /permissive-)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra)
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
    core/interchange/lottie.cpp          # exportación a Lottie
    core/interchange/lottie_import.cpp   # importación a Lottie
    core/interchange/lottie_shapes.cpp   # formas vectoriales de Lottie
    core/interchange/path_trim.cpp       # recorte de trazados por longitud de arco
    core/interchange/subtitles.cpp       # leer/escribir SRT y WebVTT (subtítulos)
    core/interchange/fcpxml.cpp          # exportación a FCPXML (Resolve, Premiere)
    core/audio/audio_mixer.cpp           # el mezclador (no depende de la plataforma: solo del contrato)
    core/audio/loudness.cpp              # sonoridad EBU R128 (medidor + normalización)
    core/graphics/path.cpp               # caminos vectoriales (Bézier) del núcleo
    core/graphics/mesh3d.cpp             # mallas 3D (.obj/.mtl, .glb glTF 2.0 y primitivas)
    core/graphics/scene3d.cpp            # escena 3D unificada (cámara AE, multi-luz y matrices)
    core/effects/particles.cpp           # la simulación de partículas (fase 6, sin GPU)
    core/effects/deepglow2.cpp           # matemática y pirámide de Deep Glow 2 (sin GPU)
    core/effects/saber.cpp               # el sable de luz: la matemática pura (sin GPU)
    core/tracking/image_pyramid.cpp      # la imagen en gris y su pirámide (Fase 4)
    core/tracking/correlation.cpp         # la correlación normalizada (Fase 4)
    core/tracking/point_tracker.cpp       # el tracker de un punto (Fase 4)
    core/tracking/planar_tracker.cpp       # el tracker planar y la estabilizacion (Fase 4)
    core/media/media_analysis.cpp           # lo que se MIDE del material (sin GPU ni plataforma)
    core/media/auto_edit.cpp                # la auto-edición determinista (sin modelo)
    core/media/color_match.cpp              # igualar el color de un plano al de otro (inversa del shader de ruedas)
    core/presets/preset_loader.cpp
    core/timeline/effect_node.cpp     # datos de los efectos (sin Vulkan: el núcleo no lo conoce)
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
        render/vk/effect_node_data.cpp    # cache de pipelines y clonado
        render/vk/preview_surface.cpp
        render/effects/catalog.cpp
        render/effects/particles.cpp        # el efecto de partículas (fase 6)
        render/effects/mask_refine.cpp
        render/effects/dof_bokeh.cpp
        render/effects/deepglow2.cpp
        render/effects/saber.cpp           # el sable de luz (el nodo de Vulkan)
        render/effects/pro_pack.cpp
        render/effects/grade_pack.cpp
        render/frame_renderer.cpp
        render/frame_history.cpp
        render/vk/path_renderer.cpp
        render/vk/mesh3d_renderer.cpp
        platform/desktop/gpu_transfer.cpp
        platform/desktop/video_source.cpp
        platform/desktop/decode_pipeline.cpp
        platform/desktop/audio_decoder.cpp
        platform/desktop/audio_pcm.cpp
        platform/desktop/exporter.cpp
        platform/desktop/export_job.cpp      # la cola de exportación (fase A2)
        platform/desktop/desktop_renderer.cpp
        platform/desktop/proxy_generator.cpp
    )
    target_include_directories(dcore_render PRIVATE ${FFMPEG_INCLUDE_DIR})
    target_link_libraries(dcore_render PUBLIC dcore_core Vulkan::Vulkan
        ${FFMPEG_AVFORMAT} ${FFMPEG_AVCODEC} ${FFMPEG_AVUTIL} ${FFMPEG_SWSCALE} ${FFMPEG_SWRESAMPLE})
    if(DCORE_SHADERS_BUILT)
        # El dibujo usa el SPIR-V recién compilado: sin esta dependencia se
        # podría compilar el motor con shaders viejos en la carpeta de compilación.
        add_dependencies(dcore_render dcore_shaders)
    endif()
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

    # En Windows, los ejecutables de PRUEBA viven en la RAÍZ del build y enlazan
    # contra FFmpeg por nombre. Sin las DLL a su lado, `ctest` sólo funciona si
    # alguien dejó el bin de FFmpeg en el PATH; si no, Windows muestra un
    # diálogo modal («no se encontró avcodec-63.dll») que además BLOQUEA la
    # prueba hasta que alguien pulsa Aceptar. Se copian junto a los .exe.
    if(WIN32)
        set(_dcore_ff_dlls_root "")
        foreach(_lib ${FFMPEG_AVFORMAT} ${FFMPEG_AVCODEC} ${FFMPEG_AVUTIL}
                     ${FFMPEG_SWSCALE} ${FFMPEG_SWRESAMPLE})
            get_filename_component(_libdir "${_lib}" DIRECTORY)
            get_filename_component(_libname "${_lib}" NAME_WE)
            file(GLOB _cand_dll
                 "${_libdir}/${_libname}*.dll" "${_libdir}/../bin/${_libname}*.dll")
            if(_cand_dll)
                list(APPEND _dcore_ff_dlls_root ${_cand_dll})
            endif()
        endforeach()
        if(_dcore_ff_dlls_root)
            list(REMOVE_DUPLICATES _dcore_ff_dlls_root)
            add_custom_target(dcore_ffmpeg_dlls ALL
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                        ${_dcore_ff_dlls_root} ${CMAKE_BINARY_DIR}
                COMMENT "DLL de FFmpeg en la raíz del build (pruebas)")
        endif()
    endif()

    # Shaders: se compilan a SPIR-V como parte del build (ver cmake/shaders.cmake).
    include(cmake/shaders.cmake)

    # Carpeta de shaders compilados. Si se pudieron compilar, es la carpeta de
    # compilación (lo que se ejecuta es lo recién compilado); si no, el árbol
    # de fuentes con los .spv versionados.
    if(DCORE_SHADERS_BUILT)
        set(DCORE_ASSETS_DIR "${CMAKE_BINARY_DIR}/assets")
    else()
        set(DCORE_ASSETS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/assets")
    endif()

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
        # El área de trabajo (In/Out) y la línea de tiempo: el tirador NO puede
        # tapar los clips, el mínimo del rango es UN fotograma del proyecto en
        # las dos capas (lienzo y motor) y la bandera sigue al arrastre. El
        # núcleo de estas reglas es puro (sin QML, sin GPU): la prueba corre en
        # cualquier máquina.
        if(Qt6_FOUND)
            add_executable(dcore_timeline_work_tests tests/timeline_work_tests.cpp
                                                         app/studio/timeline_hit.cpp
                                                         app/studio/timeline_layout.cpp
                                                         app/studio/text_editing.cpp)
            target_include_directories(dcore_timeline_work_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/app/studio)
            target_link_libraries(dcore_timeline_work_tests PRIVATE Qt6::Core)
            set_target_properties(dcore_timeline_work_tests PROPERTIES AUTOMOC ON)
            dcore_warnings(dcore_timeline_work_tests)
            add_test(NAME dcore_timeline_work_tests COMMAND dcore_timeline_work_tests)
            # La prueba vigila el código de la regla: necesita el árbol de
            # fuentes delante (no el directorio de compilación).
            set_tests_properties(dcore_timeline_work_tests PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
        endif()
        # Dibujo de formas (y su recorte de trazados): necesita Qt (QPainter).
        if(Qt6_FOUND)
            add_executable(dcore_shape_tests tests/shape_tests.cpp app/studio/shape_render.cpp
                                                app/studio/text_render.cpp app/studio/text_letters.cpp
                                                app/studio/mask_render.cpp)
            target_include_directories(dcore_shape_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/app/studio)
            target_link_libraries(dcore_shape_tests PRIVATE Qt6::Gui dcore_core)
            dcore_warnings(dcore_shape_tests)
            add_test(NAME dcore_shape_tests COMMAND dcore_shape_tests)
            # Las formas EN LA GPU: la imagen nueva (el rasterizador de
            # caminos) contra la vieja (QPainter en CPU) ✓, con una
            # tolerancia declarada ✓. Necesita la GPU (Vulkan) ✓.
            add_executable(dcore_shape_gpu_tests tests/shape_gpu_tests.cpp app/studio/shape_render.cpp
                                                   app/studio/text_render.cpp app/studio/text_letters.cpp)
            target_include_directories(dcore_shape_gpu_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/app/studio)
            target_link_libraries(dcore_shape_gpu_tests PRIVATE Qt6::Gui dcore_render)
            target_compile_definitions(dcore_shape_gpu_tests PRIVATE DCORE_ASSETS_DIR="${DCORE_ASSETS_DIR}")
            dcore_warnings(dcore_shape_gpu_tests)
            add_test(NAME dcore_shape_gpu_tests COMMAND dcore_shape_gpu_tests)
            set_tests_properties(dcore_shape_gpu_tests PROPERTIES SKIP_RETURN_CODE 77)
            if(APPLE)
                get_filename_component(DCORE_VULKAN_LIBDIR "${Vulkan_LIBRARY}" DIRECTORY)
                set_tests_properties(dcore_shape_gpu_tests PROPERTIES
                    ENVIRONMENT "DYLD_FALLBACK_LIBRARY_PATH=${DCORE_VULKAN_LIBDIR}")
            endif()

            add_executable(dcore_mesh3d_gpu_tests tests/mesh3d_gpu_tests.cpp)
            target_link_libraries(dcore_mesh3d_gpu_tests PRIVATE dcore_render)
            target_compile_definitions(dcore_mesh3d_gpu_tests PRIVATE DCORE_ASSETS_DIR="${DCORE_ASSETS_DIR}")
            dcore_warnings(dcore_mesh3d_gpu_tests)
            add_test(NAME dcore_mesh3d_gpu_tests COMMAND dcore_mesh3d_gpu_tests)
            set_tests_properties(dcore_mesh3d_gpu_tests PROPERTIES SKIP_RETURN_CODE 77)
            if(APPLE)
                get_filename_component(DCORE_VULKAN_LIBDIR "${Vulkan_LIBRARY}" DIRECTORY)
                set_tests_properties(dcore_mesh3d_gpu_tests PROPERTIES
                    ENVIRONMENT "DYLD_FALLBACK_LIBRARY_PATH=${DCORE_VULKAN_LIBDIR}")
            endif()
            # Expresiones: código no confiable (también lo escribe la IA). Se
            # prueban los plazos, el reciclado del motor y el coste por evaluación.
            # (AppLog lo sustituye la propia prueba: el real arrastra FFmpeg.)
            add_executable(dcore_expressions_tests tests/expressions_tests.cpp app/studio/expressions.cpp)
            target_include_directories(dcore_expressions_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/app/studio)
            target_link_libraries(dcore_expressions_tests PRIVATE Qt6::Gui Qt6::Qml dcore_core)
            dcore_warnings(dcore_expressions_tests)
            add_test(NAME dcore_expressions_tests COMMAND dcore_expressions_tests)
        endif()
        # Lector de video: genera un clip de prueba con el ffmpeg del sistema (4 s,
        # H.264 con fotogramas B y un fotograma clave por segundo) y comprueba que
        # cada fotograma es el mismo de corrido que saltando.
        find_program(FFMPEG_EXECUTABLE ffmpeg)
        set(_dcore_has_libx264 FALSE)
        if(FFMPEG_EXECUTABLE)
            execute_process(
                COMMAND "${FFMPEG_EXECUTABLE}" -hide_banner -encoders
                OUTPUT_VARIABLE _dcore_ff_encoders
                ERROR_QUIET)
            if(_dcore_ff_encoders MATCHES "libx264")
                set(_dcore_has_libx264 TRUE)
            endif()
        endif()
        if(_dcore_has_libx264)
            set(DCORE_TEST_CLIP ${CMAKE_CURRENT_BINARY_DIR}/test_clip.mp4)
            add_custom_command(OUTPUT ${DCORE_TEST_CLIP}
                COMMAND ${FFMPEG_EXECUTABLE} -loglevel error -y -f lavfi -i testsrc2=size=640x360:rate=30
                        -t 4 -pix_fmt yuv420p -c:v libx264 -preset veryfast -g 30 -bf 2 ${DCORE_TEST_CLIP}
                COMMENT "Generando el clip de prueba" VERBATIM)
            add_executable(dcore_video_tests tests/video_tests.cpp ${DCORE_TEST_CLIP})
            target_link_libraries(dcore_video_tests PRIVATE dcore_render)
            dcore_warnings(dcore_video_tests)
            add_test(NAME dcore_video_tests COMMAND dcore_video_tests ${DCORE_TEST_CLIP})
            set(DCORE_UI_TEST_CLIP ${DCORE_TEST_CLIP})
        else()
            message(STATUS "dcore: sin ffmpeg con libx264 no se generan las pruebas de video")
            # La prueba de interfaz solo necesita un vídeo que se pueda IMPORTAR
            # (no las particularidades de H.264 que miden las pruebas de vídeo).
            # Un FFmpeg LGPL (el de Windows) no trae libx264, pero sí el
            # codificador nativo MPEG-4 parte 2 (también con fotogramas B).
            if(FFMPEG_EXECUTABLE)
                set(DCORE_UI_TEST_CLIP ${CMAKE_CURRENT_BINARY_DIR}/test_clip.mp4)
                add_custom_command(OUTPUT ${DCORE_UI_TEST_CLIP}
                    COMMAND ${FFMPEG_EXECUTABLE} -loglevel error -y -f lavfi -i testsrc2=size=640x360:rate=30
                            -t 4 -pix_fmt yuv420p -c:v mpeg4 -q:v 4 -g 30 -bf 2 ${DCORE_UI_TEST_CLIP}
                    COMMENT "Generando el clip de prueba de la interfaz (MPEG-4)" VERBATIM)
            endif()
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

        # Regresión golden: 60 casos (30 efectos × 2 instantes) comparados por
        # hash EXACTO de los píxeles. Si un shader o el compositor cambian un
        # solo píxel, el build falla. Referencia en tests/golden/hashes.txt;
        # se regenera a propósito con: bash tools/golden.sh --update
        # Los hashes dependen de la GPU y del driver: DCORE_GOLDEN_REF elige una
        # referencia concreta. Vacía: macOS/Linux usan tests/golden/hashes.txt y
        # Windows la de su GPU (tests/golden/hashes-windows-<fabricante>.txt,
        # la elige golden.sh); si no la hay, el caso se OMITE (77) y lo dice.
        set(DCORE_GOLDEN_REF "" CACHE STRING
            "Referencia golden (relativa al repositorio). Vacía: la de la plataforma y la GPU.")
        set(DCORE_GOLDEN_ENV BUILD=${CMAKE_CURRENT_BINARY_DIR})
        if(DCORE_GOLDEN_REF)
            list(APPEND DCORE_GOLDEN_ENV GOLDEN_REF=${DCORE_GOLDEN_REF})
        endif()
        if(NOT WIN32)
            add_test(NAME dcore_golden
                     COMMAND ${CMAKE_COMMAND} -E env ${DCORE_GOLDEN_ENV}
                             ${CMAKE_SOURCE_DIR}/tools/golden.sh)
        else()
            # El bash de Git for Windows (nunca el de System32: ese es WSL y no
            # ve los binarios de este build). Se busca junto al git que haya.
            find_package(Git QUIET)
            set(DCORE_GIT_BASH_HINTS "C:/Program Files/Git/bin")
            if(GIT_EXECUTABLE)
                get_filename_component(DCORE_GIT_ROOT "${GIT_EXECUTABLE}" DIRECTORY)
                get_filename_component(DCORE_GIT_ROOT "${DCORE_GIT_ROOT}" DIRECTORY)
                list(PREPEND DCORE_GIT_BASH_HINTS "${DCORE_GIT_ROOT}/bin")
            endif()
            find_program(DCORE_GIT_BASH NAMES bash PATHS ${DCORE_GIT_BASH_HINTS} NO_DEFAULT_PATH)
            if(DCORE_GIT_BASH)
                add_test(NAME dcore_golden
                         COMMAND ${CMAKE_COMMAND} -E env ${DCORE_GOLDEN_ENV}
                                 "${DCORE_GIT_BASH}" "${CMAKE_SOURCE_DIR}/tools/golden.sh")
            else()
                add_test(NAME dcore_golden
                         COMMAND cmd /c "echo golden: no se encontro el bash de Git for Windows: OMITIDA (no aprobada). Instala Git for Windows o define DCORE_GIT_BASH. & exit /b 77")
            endif()
        endif()
        set_tests_properties(dcore_golden PROPERTIES TIMEOUT 900 SKIP_RETURN_CODE 77)
        # Sin GPU (p. ej. un runner de CI): OMITIDAS, nunca aprobadas (ver tests/gpu_skip.h).
        set_tests_properties(dcore_render_smoke PROPERTIES SKIP_RETURN_CODE 77)

        if(TARGET dcore_studio)
            # El clip va como fuente: así se genera antes de la prueba.
            add_executable(dcore_studio_ui_tests tests/studio_ui_tests.cpp ${DCORE_UI_TEST_CLIP})
            # El motor de dibujo: la prueba necesita saber si hay GPU (para
            # OMITIRSE sin ella ✓, igual que las demás pruebas de dibujo).
            # Qt6::Core: la app se lanza con QProcess (sin shell: portable a
            # Windows) y las rutas de datos salen de QStandardPaths.
            target_link_libraries(dcore_studio_ui_tests PRIVATE dcore_render Qt6::Core)
            dcore_warnings(dcore_studio_ui_tests)
            if(APPLE)
                set(DCORE_STUDIO_BIN "$<TARGET_FILE_DIR:dcore_studio>/../MacOS/Deathcore Studio")
            else()
                set(DCORE_STUDIO_BIN "$<TARGET_FILE:dcore_studio>")
            endif()
            add_test(NAME dcore_studio_ui_tests COMMAND dcore_studio_ui_tests "${DCORE_STUDIO_BIN}" "${DCORE_UI_TEST_CLIP}")
            # Sin GPU: OMITIDA, nunca aprobada (como las de dibujo ✓).
            set_tests_properties(dcore_studio_ui_tests PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
                                 SKIP_RETURN_CODE 77)

            # El registro de atajos: se reasigna, se guarda en QSettings y
            # sobrevive a la sesión. Se comprueba con la app de verdad.
            add_executable(dcore_shortcut_tests tests/shortcut_tests.cpp)
            target_link_libraries(dcore_shortcut_tests PRIVATE dcore_render Qt6::Core)
            dcore_warnings(dcore_shortcut_tests)
            add_test(NAME dcore_shortcut_tests COMMAND dcore_shortcut_tests "${DCORE_STUDIO_BIN}")
            set_tests_properties(dcore_shortcut_tests PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
                                 SKIP_RETURN_CODE 77 TIMEOUT 120)

            # Servidor MCP: el protocolo se prueba de verdad, mandando
            # peticiones JSON-RPC a la aplicación por sus tres puertas (stdio,
            # HTTP en vivo y el puente). En C++ con QProcess: corre igual en
            # macOS, Linux y Windows (antes era un script de bash).
            find_package(Qt6 REQUIRED COMPONENTS Network)   # el cliente HTTP de la prueba
            add_executable(dcore_mcp_tests tests/mcp_tests.cpp)
            target_link_libraries(dcore_mcp_tests PRIVATE dcore_render Qt6::Core Qt6::Network)
            dcore_warnings(dcore_mcp_tests)
            add_test(NAME dcore_mcp_tests COMMAND dcore_mcp_tests "${DCORE_STUDIO_BIN}")
            set_tests_properties(dcore_mcp_tests PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
                                 SKIP_RETURN_CODE 77 TIMEOUT 300)

            # Traducciones: se comprueba que el catálogo llega al binario y
            # que el traductor se instala (si no, la app arranca en español
            # sin avisar y nadie lo nota hasta que alguien traduce).
            add_executable(dcore_i18n_tests tests/i18n_tests.cpp)
            target_link_libraries(dcore_i18n_tests PRIVATE dcore_render Qt6::Core)
            dcore_warnings(dcore_i18n_tests)
            add_test(NAME dcore_i18n_tests COMMAND dcore_i18n_tests "${DCORE_STUDIO_BIN}")
            set_tests_properties(dcore_i18n_tests PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
                                 SKIP_RETURN_CODE 77 TIMEOUT 300)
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

    # El registro de atajos y los `Shortcut {}` del QML no pueden separarse:
    # nadie puede escribir una secuencia a mano ni añadir un atajo sin
    # registrarlo. No necesita la app, sólo leer los ficheros.
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        add_test(NAME dcore_shortcut_registry_test
                 COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/check_shortcuts.py ${CMAKE_SOURCE_DIR})
    endif()

    # El parser JSON y el pool de hilos no tenían ninguna prueba directa.
    add_executable(dcore_json_tests tests/json_tests.cpp)
    target_link_libraries(dcore_json_tests PRIVATE dcore_core)
    dcore_warnings(dcore_json_tests)
    add_test(NAME dcore_json_tests COMMAND dcore_json_tests)

    add_executable(dcore_thread_pool_tests tests/thread_pool_tests.cpp)
    target_link_libraries(dcore_thread_pool_tests PRIVATE dcore_core)
    dcore_warnings(dcore_thread_pool_tests)
    add_test(NAME dcore_thread_pool_tests COMMAND dcore_thread_pool_tests)

    # DSP de audio (EQ, puerta, reverberación, tono): corre en el hilo de
    # audio en tiempo real y no tenía ninguna prueba.
    add_executable(dcore_audio_fx_tests tests/audio_fx_tests.cpp)
    target_link_libraries(dcore_audio_fx_tests PRIVATE dcore_core)
    dcore_warnings(dcore_audio_fx_tests)
    add_test(NAME dcore_audio_fx_tests COMMAND dcore_audio_fx_tests)

    # Sonoridad EBU R128: el medidor y el plan de normalización (targets de
    # las redes). Es DSP puro: se prueba con señales de referencia.
    add_executable(dcore_audio_loudness_tests tests/audio_loudness_tests.cpp)
    target_link_libraries(dcore_audio_loudness_tests PRIVATE dcore_core)
    dcore_warnings(dcore_audio_loudness_tests)
    add_test(NAME dcore_audio_loudness_tests COMMAND dcore_audio_loudness_tests)

    # Sidechain del ducking: qué pista cede ante la voz y cuál no.
    add_executable(dcore_audio_sidechain_tests tests/audio_sidechain_tests.cpp)
    target_link_libraries(dcore_audio_sidechain_tests PRIVATE dcore_core)
    dcore_warnings(dcore_audio_sidechain_tests)
    add_test(NAME dcore_audio_sidechain_tests COMMAND dcore_audio_sidechain_tests)

    # El plegado de 5.1/7.1 a estéreo (BS.775, porte de FilmCraft): antes el
    # mezclador tiraba el canal central (los diálogos) de las fuentes 5.1.
    add_executable(dcore_audio_channels_tests tests/audio_channels_tests.cpp)
    target_link_libraries(dcore_audio_channels_tests PRIVATE dcore_core)
    dcore_warnings(dcore_audio_channels_tests)
    add_test(NAME dcore_audio_channels_tests COMMAND dcore_audio_channels_tests)

    # El tracker de un punto (fase 4): la pirámide, la correlación
    # normalizada y el seguimiento. Es lógica pura: se prueba sin GPU ✓.
    add_executable(dcore_tracking_tests tests/tracking_tests.cpp)
    target_link_libraries(dcore_tracking_tests PRIVATE dcore_core)
    dcore_warnings(dcore_tracking_tests)
    add_test(NAME dcore_tracking_tests COMMAND dcore_tracking_tests)

    # El tracker planar (la homografia y la estabilizacion de camara): nucleo
    # puro, sin GPU ✓.
    add_executable(dcore_planar_tracking_tests tests/planar_tracking_tests.cpp)
    target_link_libraries(dcore_planar_tracking_tests PRIVATE dcore_core)
    dcore_warnings(dcore_planar_tracking_tests)
    add_test(NAME dcore_planar_tracking_tests COMMAND dcore_planar_tracking_tests)

    # El historial de fotogramas y la matemática del Timewarp (fase 6): la
    # pieza de datos que faltaba para los efectos de tiempo. Es lógica pura:
    # se prueba sin GPU.
    add_executable(dcore_frame_history_tests tests/frame_history_tests.cpp)
    target_link_libraries(dcore_frame_history_tests PRIVATE dcore_core)
    dcore_warnings(dcore_frame_history_tests)
    add_test(NAME dcore_frame_history_tests COMMAND dcore_frame_history_tests)

    # La simulación de partículas (fase 6, primera rebanada): función pura
    # del instante, sin GPU. El determinismo se prueba bit a bit.
    add_executable(dcore_particle_tests tests/particle_tests.cpp)
    target_link_libraries(dcore_particle_tests PRIVATE dcore_core)
    dcore_warnings(dcore_particle_tests)
    add_test(NAME dcore_particle_tests COMMAND dcore_particle_tests)

    # Motion Tools: secuencia, claves, anclaje y profundidad, sin GPU.
    add_executable(dcore_motion_tools_tests tests/motion_tools_tests.cpp platform/null/effect_gpu_null.cpp)
    target_link_libraries(dcore_motion_tools_tests PRIVATE dcore_core)
    dcore_warnings(dcore_motion_tools_tests)
    add_test(NAME dcore_motion_tools_tests COMMAND dcore_motion_tools_tests)

    # Deep Glow 2: pirámide Kawase, umbral suave y pesos físicos, sin GPU.
    add_executable(dcore_deepglow2_tests tests/deepglow2_tests.cpp)
    target_link_libraries(dcore_deepglow2_tests PRIVATE dcore_core)
    dcore_warnings(dcore_deepglow2_tests)
    add_test(NAME dcore_deepglow2_tests COMMAND dcore_deepglow2_tests)

    # La matemática 3D del compositor (Fase 3): matrices 4×4, cuaterniones y
    # la cámara. Es el cimiento del 3D (las fórmulas son estándar; lo nuestro
    # es escribirlas y comprobarlas).
    add_executable(dcore_transform3d_tests tests/transform3d_tests.cpp)
    target_link_libraries(dcore_transform3d_tests PRIVATE dcore_core)
    dcore_warnings(dcore_transform3d_tests)
    add_test(NAME dcore_transform3d_tests COMMAND dcore_transform3d_tests)

    # Conversión de color (HDR → pantalla): las constantes de la curva PQ
    # tienen una aritmática fácil de equivocar, y el error sale en negro o
    # lavado sin que nada falle. La prueba lee las constantes del shader.
    add_executable(dcore_color_tests tests/color_tests.cpp)
    target_link_libraries(dcore_color_tests PRIVATE dcore_core)
    dcore_warnings(dcore_color_tests)
    add_test(NAME dcore_color_tests COMMAND dcore_color_tests)
    set_tests_properties(dcore_color_tests PROPERTIES
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

    # Canal alfa: el compositor compone en premultiplicado y los formatos de
    # entrega con transparencia (ProRes 4444, PNG) quieren alfa recta.
    add_executable(dcore_alpha_tests tests/alpha_tests.cpp)
    target_link_libraries(dcore_alpha_tests PRIVATE dcore_core)
    dcore_warnings(dcore_alpha_tests)
    add_test(NAME dcore_alpha_tests COMMAND dcore_alpha_tests)

    # Exportación a Lottie: el documento tiene que ser JSON válido y con la
    # forma que espera un reproductor de Lottie.
    add_executable(dcore_lottie_tests tests/lottie_tests.cpp)
    target_link_libraries(dcore_lottie_tests PRIVATE dcore_core)
    dcore_warnings(dcore_lottie_tests)
    add_test(NAME dcore_lottie_tests COMMAND dcore_lottie_tests)

    # Subtítulos SRT/WebVTT: el formato de intercambio con reproductores.
    add_executable(dcore_subtitle_tests tests/subtitles_tests.cpp)
    target_link_libraries(dcore_subtitle_tests PRIVATE dcore_core)
    dcore_warnings(dcore_subtitle_tests)
    add_test(NAME dcore_subtitle_tests COMMAND dcore_subtitle_tests)

    # El análisis del material y la auto-edición determinista: núcleo puro.
    add_executable(dcore_media_analysis_tests tests/media_analysis_tests.cpp)
    target_link_libraries(dcore_media_analysis_tests PRIVATE dcore_core)
    dcore_warnings(dcore_media_analysis_tests)
    add_test(NAME dcore_media_analysis_tests COMMAND dcore_media_analysis_tests)

    add_executable(dcore_auto_edit_tests tests/auto_edit_tests.cpp)
    target_link_libraries(dcore_auto_edit_tests PRIVATE dcore_core)
    dcore_warnings(dcore_auto_edit_tests)
    add_test(NAME dcore_auto_edit_tests COMMAND dcore_auto_edit_tests)

    add_executable(dcore_color_match_tests tests/color_match_tests.cpp)
    target_link_libraries(dcore_color_match_tests PRIVATE dcore_core)
    dcore_warnings(dcore_color_match_tests)
    add_test(NAME dcore_color_match_tests COMMAND dcore_color_match_tests)

    # FCPXML: el formato con el que Resolve y Premiere abren una línea de tiempo.
    add_executable(dcore_fcpxml_tests tests/fcpxml_tests.cpp)
    target_link_libraries(dcore_fcpxml_tests PRIVATE dcore_core)
    dcore_warnings(dcore_fcpxml_tests)
    add_test(NAME dcore_fcpxml_tests COMMAND dcore_fcpxml_tests)

    # La rotoscopia: la máscara que persigue al rasgo seguido.
    add_executable(dcore_rotoscope_tests tests/rotoscope_tests.cpp)
    target_link_libraries(dcore_rotoscope_tests PRIVATE dcore_core)
    dcore_warnings(dcore_rotoscope_tests)
    add_test(NAME dcore_rotoscope_tests COMMAND dcore_rotoscope_tests)

    # El historial con nombre: se sabe qué se va a deshacer.
    add_executable(dcore_undo_label_tests tests/undo_label_tests.cpp)
    target_link_libraries(dcore_undo_label_tests PRIVATE dcore_core)
    dcore_warnings(dcore_undo_label_tests)
    add_test(NAME dcore_undo_label_tests COMMAND dcore_undo_label_tests)

    # El sable de luz: la matemática del efecto, sin GPU.
    add_executable(dcore_saber_tests tests/saber_tests.cpp)
    target_link_libraries(dcore_saber_tests PRIVATE dcore_core)
    dcore_warnings(dcore_saber_tests)
    add_test(NAME dcore_saber_tests COMMAND dcore_saber_tests)

    add_executable(dcore_edit_tests
        tests/edit_tests.cpp
        platform/null/effect_gpu_null.cpp
    )
    target_link_libraries(dcore_edit_tests PRIVATE dcore_core)
    dcore_warnings(dcore_edit_tests)
    add_test(NAME dcore_edit_tests COMMAND dcore_edit_tests)

    # El renderizador de caminos en la GPU (stencil + MSAA): necesita
    # dibujar, así que también depende de que haya Vulkan.
    if(DCORE_BUILD_RENDER AND Vulkan_FOUND)
        add_executable(dcore_path_render_tests tests/path_render_tests.cpp)
        target_link_libraries(dcore_path_render_tests PRIVATE dcore_render)
        target_compile_definitions(dcore_path_render_tests PRIVATE DCORE_ASSETS_DIR="${DCORE_ASSETS_DIR}")
        dcore_warnings(dcore_path_render_tests)
        add_test(NAME dcore_path_render_tests COMMAND dcore_path_render_tests)
        set_tests_properties(dcore_path_render_tests PROPERTIES SKIP_RETURN_CODE 77)
        if(APPLE)
            get_filename_component(DCORE_VULKAN_LIBDIR "${Vulkan_LIBRARY}" DIRECTORY)
            set_tests_properties(dcore_path_render_tests PROPERTIES
                ENVIRONMENT "DYLD_FALLBACK_LIBRARY_PATH=${DCORE_VULKAN_LIBDIR}")
        endif()
    endif()

    # La COLA DE EXPORTACIÓN (fase A2): dos trabajos encadenados, la
    # cancelación y el archivo que queda. El codificador es de verdad (los
    # archivos se abren y se miran ✓); las imágenes las pinta el propio
    # trabajo, así que la cola se prueba sin GPU ✓. Con GPU, además, se
    # comprueba que el trabajo de exportación lee el ORIGINAL mientras el
    # visor puede seguir con su PROXY (dos tuberías separadas ✓).
    if(DCORE_BUILD_RENDER AND Vulkan_FOUND)
        add_executable(dcore_export_tests tests/dcore_export_tests.cpp ${DCORE_TEST_CLIP})
        target_link_libraries(dcore_export_tests PRIVATE dcore_render)
        target_compile_definitions(dcore_export_tests PRIVATE DCORE_ASSETS_DIR="${DCORE_ASSETS_DIR}")
        dcore_warnings(dcore_export_tests)
        add_test(NAME dcore_export_tests COMMAND dcore_export_tests ${DCORE_TEST_CLIP})
        if(APPLE)
            get_filename_component(DCORE_VULKAN_LIBDIR "${Vulkan_LIBRARY}" DIRECTORY)
            set_tests_properties(dcore_export_tests PROPERTIES
                ENVIRONMENT "DYLD_FALLBACK_LIBRARY_PATH=${DCORE_VULKAN_LIBDIR}")
        endif()
    endif()

    # La paridad de los modos de fusión se comprueba DIBUJANDO (el shader
    # real en la GPU), así que esta prueba necesita el motor: sin dibujo no
    # se registra.
    if(DCORE_BUILD_RENDER AND Vulkan_FOUND)
        add_executable(dcore_blend_tests
            tests/blend_tests.cpp
        )
        target_link_libraries(dcore_blend_tests PRIVATE dcore_render)
        target_compile_definitions(dcore_blend_tests PRIVATE DCORE_ASSETS_DIR="${DCORE_ASSETS_DIR}")
        dcore_warnings(dcore_blend_tests)
        add_test(NAME dcore_blend_tests COMMAND dcore_blend_tests)
        set_tests_properties(dcore_blend_tests PROPERTIES SKIP_RETURN_CODE 77)
        if(APPLE)
            get_filename_component(DCORE_VULKAN_LIBDIR "${Vulkan_LIBRARY}" DIRECTORY)
            set_tests_properties(dcore_blend_tests PROPERTIES
                ENVIRONMENT "DYLD_FALLBACK_LIBRARY_PATH=${DCORE_VULKAN_LIBDIR}")
        endif()
    endif()

    # ── Qt en el PATH de las PRUEBAS (Windows) ─────────────────────────────
    # Los ejecutables de prueba se enlazan con Qt POR NOMBRE: si el bin de Qt no
    # está en el PATH aparece un diálogo modal («no se encontró Qt6Core.dll»)
    # que BLOQUEA la prueba hasta que alguien pulsa Aceptar — y `ctest` se
    # queda colgado sin decir por qué. Se les da el PATH del Qt con el que se
    # compiló. (Las DLL de FFmpeg no hacen falta aquí: se copian junto a los
    # .exe, que es más robusto que depender del entorno del shell.)
    #
    # Van por nombre y no por "todas las pruebas": las de núcleo no enlazan Qt
    # y no necesitan nada. Si alguien añade una prueba con Qt, la añade aquí.
    if(WIN32 AND TARGET Qt6::Core)
        set(_dcore_qt_bin "")
        foreach(_cfg RELEASE DEBUG RELWITHDEBINFO MINSIZEREL)
            get_target_property(_qt_core_loc Qt6::Core IMPORTED_LOCATION_${_cfg})
            if(_qt_core_loc AND NOT _qt_core_loc MATCHES "-NOTFOUND$")
                get_filename_component(_dcore_qt_bin "${_qt_core_loc}" DIRECTORY)
                break()
            endif()
        endforeach()
        if(_dcore_qt_bin)
            foreach(_t dcore_shape_tests dcore_shape_gpu_tests dcore_expressions_tests
                       dcore_studio_ui_tests dcore_shortcut_tests dcore_mcp_tests
                       dcore_i18n_tests dcore_timeline_work_tests)
                if(TEST "${_t}")
                    set_tests_properties(${_t} PROPERTIES
                        ENVIRONMENT "PATH=${_dcore_qt_bin};$ENV{PATH}")
                endif()
            endforeach()
            message(STATUS "dcore: PATH de Qt para las pruebas: ${_dcore_qt_bin}")
        endif()
    endif()
endif()
