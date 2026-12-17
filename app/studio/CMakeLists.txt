# Deathcore Studio — interfaz Qt Quick (etapa 6). Lo incluye el CMakeLists
# principal solo si encuentra Qt 6.5 o posterior y el motor de dibujo.

# Widgets: los menús contextuales nativos (Qt.labs.platform) caen a QMenu donde no hay
# implementación nativa (Windows); exige QApplication.
# CorePrivate: el lector de archivos comprimidos de Qt (una API privada del
# módulo ✓) lo usa la transcripción para descomprimir el modelo de voz ✓.
find_package(Qt6 REQUIRED COMPONENTS Multimedia Network Widgets)
if(Qt6_VERSION VERSION_GREATER_EQUAL "6.10.0")
    find_package(Qt6 REQUIRED COMPONENTS CorePrivate)
endif()
qt_standard_project_setup(REQUIRES 6.5)

qt_add_executable(dcore_studio MACOSX_BUNDLE WIN32
    main.cpp
)

# Theme.qml es un singleton: debe marcarse ANTES de crear el módulo.
set_source_files_properties(Theme.qml Project.qml InspectorState.qml TrackerState.qml ShortcutRegistry.qml WorkspaceLayout.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)

qt_add_qml_module(dcore_studio
    URI DeathcoreStudio
    VERSION 1.0
    SOURCES
        studio_controller.h studio_controller.cpp
        preview_worker.h preview_worker.cpp preview_worker_state.cpp
        preview_item.h preview_item.cpp
        fx_thumbs.h
        app_log.h app_log.cpp
        live_audio.h live_audio.cpp
        media_strips.h media_strips.cpp
        text_render.h text_render.cpp text_letters.cpp
        vosk_transcriber.h vosk_transcriber.cpp
        shape_render.h shape_render.cpp
        shader_elements.h shader_elements.cpp
        model3d_render.h model3d_render.cpp
        extrude3d.h extrude3d.cpp
        mask_render.h mask_render.cpp
        preview_worker_masks.cpp
        preview_worker_tracks.cpp
        preview_worker_extra.cpp
        preview_worker_cmds.cpp
        preview_worker_shapes.cpp
    preview_worker_menu.cpp
    speech.cpp
    color_tools.h color_tools.cpp
    preview_worker_color.cpp
    expressions.h expressions.cpp
    preview_worker_layers.cpp
    preview_worker_comp.cpp
    preview_worker_subtitles.cpp
    preview_worker_proxy.cpp
    proxy_manager.h proxy_manager.cpp
        commands.h commands.cpp commands_builtin.cpp
        commands_media.cpp commands_autoedit.cpp commands_interchange.cpp
        commands_roto.cpp commands_history.cpp commands_workspace.cpp
        perception.h perception.cpp
        mcp_server.h mcp_server.cpp
        magic_controller.h magic_controller.cpp
        timeline_layout.h timeline_layout.cpp
        timeline_canvas.h timeline_canvas.cpp
        timeline_hit.h timeline_hit.cpp
        work_area.h
        text_editing.h text_editing.cpp
    QML_FILES
        Main.qml
        ManualDialog.qml
        TourDialog.qml
        Theme.qml
        Project.qml
        TopBar.qml
        LibraryPanel.qml
        ViewerPanel.qml
        TrackerOverlay.qml
        InspectorPanel.qml
        TimelinePanel.qml
        TimelineRuler.qml
        TimelineTrackHeaders.qml
        TimelineRangeBars.qml
        StatusBar.qml
        IconButton.qml
        TextButton.qml
        Toast.qml
        ShortcutsDialog.qml
        ShortcutRegistry.qml
        PropertyRow.qml
        TransitionDialog.qml
        LogWindow.qml
        ExportDialog.qml
        SettingsDialog.qml
        WelcomeDialog.qml
        ConfirmDialog.qml
        ChoiceChip.qml
        AnimationPanel.qml
        TextPanel.qml
        CurveChip.qml
        BehaviorsPanel.qml
        LettersPanel.qml
        ShapePanel.qml
        TransformOverlay.qml
        ScopesPanel.qml
        CurvesEditor.qml
        ColorWheels.qml
        ColorPanel.qml
        AudioPanel.qml
        SubtitlesPanel.qml
        GraphEditor.qml
        LayerTimeline.qml
        CompositionDialog.qml
        AppSwitch.qml
        CommandPalette.qml
        InspSection.qml
        InspectorState.qml
        TrackerState.qml
        LayerInOut.qml
        InspTransformTab.qml
        InspTextTab.qml
        InspEffectsTab.qml
        InspAnimationTab.qml
        InspMasksTab.qml
        InspTrackTab.qml
        Insp3DTab.qml
        InspClipTab.qml
        MotionToolsPanel.qml
        TrackInspector.qml
        ProjectHub.qml
        MagicPopover.qml
        MagicOverlay.qml
        ShapePenOverlay.qml
        WorkspaceLayout.qml
        DockArea.qml
        SourceMonitorPanel.qml
        AlignBar.qml
    RESOURCES
        fonts/Manrope-Variable.ttf
        fonts/IBMPlexMono-Regular.ttf
        fonts/IBMPlexMono-Medium.ttf
        icons/alert.svg icons/chevron-down.svg icons/chevron-up.svg icons/close-gap.svg
        icons/close.svg icons/cut.svg icons/eye.svg icons/layers.svg
        icons/film.svg icons/frame-next.svg icons/frame-prev.svg icons/fullscreen.svg
        icons/help.svg icons/image.svg icons/import.svg icons/keyframe.svg icons/lock.svg
        icons/loop.svg icons/magnet.svg icons/pause.svg icons/play.svg icons/plus.svg
        icons/redo.svg icons/ripple.svg icons/search.svg icons/select.svg icons/skip-end.svg
        icons/skip-start.svg icons/sparkle.svg icons/split.svg icons/sync.svg icons/target.svg
        icons/text.svg
        icons/trash.svg icons/undo.svg icons/unlock.svg icons/volume.svg icons/zoom-in.svg
        icons/zoom-out.svg
        icons/move.svg icons/color.svg icons/anim.svg icons/mask.svg icons/cube.svg
        icons/clock.svg icons/captions.svg icons/shape.svg icons/track.svg icons/chevron-right.svg
        icons/mt-linear.svg icons/mt-hold.svg icons/mt-ease.svg icons/mt-ease_in.svg icons/mt-ease_out.svg icons/mt-back.svg icons/mt-elastic.svg icons/mt-bounce.svg icons/mt-clone.svg icons/mt-clone_reverse.svg icons/mt-snap.svg icons/mt-down.svg icons/mt-up.svg icons/mt-random.svg icons/mt-chain.svg icons/mt-toggle_3d.svg icons/mt-distribute.svg icons/mt-reset_rotation.svg
        icons/mt-bezier.svg icons/mt-cycle.svg icons/mt-pingpong.svg icons/mt-offset.svg icons/mt-continue.svg
        icons/camera.svg
        icons/app_icon.png
)

target_link_libraries(dcore_studio PRIVATE
    dcore_render
    Qt6::Gui Qt6::Widgets Qt6::Quick Qt6::QuickControls2 Qt6::Svg Qt6::Multimedia Qt6::Network
    # El lector de archivos comprimidos de Qt (una API privada del módulo ✓):
    # lo usa la transcripción para descomprimir el modelo de voz ✓.
    Qt6::CorePrivate
)
# FFmpeg: el registro escucha sus avisos (av_log_set_callback).
target_include_directories(dcore_studio PRIVATE ${FFMPEG_INCLUDE_DIR})
target_compile_definitions(dcore_studio PRIVATE DCORE_ASSETS_DIR="${DCORE_ASSETS_DIR}" DCORE_VERSION="${PROJECT_VERSION}")
dcore_warnings(dcore_studio)

set_target_properties(dcore_studio PROPERTIES
    OUTPUT_NAME "Deathcore Studio"
    MACOSX_BUNDLE_GUI_IDENTIFIER com.deathcore.studio
    MACOSX_BUNDLE_BUNDLE_NAME "Deathcore Studio"
    MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION}
)
if(APPLE)
    target_sources(dcore_studio PRIVATE icons/DeathcoreStudio.icns)
    set_source_files_properties(icons/DeathcoreStudio.icns PROPERTIES MACOSX_PACKAGE_LOCATION "Resources")
    set_target_properties(dcore_studio PROPERTIES MACOSX_BUNDLE_ICON_FILE "DeathcoreStudio.icns")
endif()

# Windows: el icono del .exe va como recurso (si no, el Explorador muestra el genérico).
if(WIN32)
    enable_language(RC)
    target_sources(dcore_studio PRIVATE icons/deathcore.rc)
endif()

# FFmpeg LGPL: sus bibliotecas viajan dentro del paquete (la LGPL exige que se
# puedan sustituir: van como .dylib aparte, no enlazadas estáticamente).
if(APPLE AND DCORE_FFMPEG_LGPL)
    set_property(TARGET dcore_studio APPEND PROPERTY BUILD_RPATH "@executable_path/../Frameworks")
    set_property(TARGET dcore_studio APPEND PROPERTY INSTALL_RPATH "@executable_path/../Frameworks")
    add_custom_command(TARGET dcore_studio POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_BUNDLE_CONTENT_DIR:dcore_studio>/Frameworks"
        COMMAND sh -c "cp -a '${DCORE_FFMPEG_DIR}'/lib/*.dylib '$<TARGET_BUNDLE_CONTENT_DIR:dcore_studio>/Frameworks/'"
        COMMENT "FFmpeg LGPL dentro del paquete")
endif()

# En Windows las DLL de FFmpeg tienen que estar JUNTO al ejecutable: el
# enlazado es por nombre (no hay @rpath) y sin ellas la app no arranca. Se
# copian de la carpeta donde se encontraron las bibliotecas de importación.
if(WIN32)
    set(_dcore_ff_dlls "")
    foreach(_lib ${FFMPEG_AVFORMAT} ${FFMPEG_AVCODEC} ${FFMPEG_AVUTIL} ${FFMPEG_SWSCALE} ${FFMPEG_SWRESAMPLE})
        get_filename_component(_libdir "${_lib}" DIRECTORY)
        get_filename_component(_libname "${_lib}" NAME_WE)
        file(GLOB _cand_dlls "${_libdir}/${_libname}*.dll" "${_libdir}/../bin/${_libname}*.dll")
        if(_cand_dlls)
            list(APPEND _dcore_ff_dlls ${_cand_dlls})
        endif()
    endforeach()
    if(_dcore_ff_dlls)
        list(REMOVE_DUPLICATES _dcore_ff_dlls)
        add_custom_command(TARGET dcore_studio POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different ${_dcore_ff_dlls} $<TARGET_FILE_DIR:dcore_studio>
            COMMENT "DLL de FFmpeg junto al ejecutable")
    else()
        message(WARNING "dcore: no se encontraron las DLL de FFmpeg (${FFMPEG_AVFORMAT}); la app no arrancará sin ellas")
    endif()
endif()

# ── Traducciones ───────────────────────────────────────────────────────────
# La interfaz usa qsTr()/tr() en todo (1170 cadenas), pero sin catálogos la
# app solo podía publicarse en español. Aquí se compilan los .ts a .qm y se
# incrustan en el binario.
#
#   cmake --build build --target update_translations   (tras tocar textos)
#   cmake --build build --target release_translations  (compila los .qm)
# LinguistTools trae lupdate/lrelease: sin él no se pueden compilar los .qm.
find_package(Qt6 QUIET COMPONENTS LinguistTools)
set(DCORE_TS_FILES
    translations/deathcore_es.ts
    translations/deathcore_en.ts
)
# Qt6LinguistTools recorre la lista de .ts SIN comillas (foreach(ts_file
# ${ts_files}) dentro de qt6_add_lrelease), así que una ruta con espacios se
# parte en dos: el .qm acaba en un sitio imposible, los .ts se escriben
# DENTRO del repo en un árbol fantasma y la configuración aborta. Se
# compila cada .ts con su propia orden, que cita bien los argumentos.
set(DCORE_QM_FILES "")
if(TARGET Qt6::lrelease)
    set(DCORE_I18N_DIR "${CMAKE_CURRENT_BINARY_DIR}/i18n")
    set(DCORE_TS_ABS "")
    foreach(_ts ${DCORE_TS_FILES})
        get_filename_component(_ts_abs "${CMAKE_CURRENT_SOURCE_DIR}/${_ts}" ABSOLUTE)
        list(APPEND DCORE_TS_ABS "${_ts_abs}")
        get_filename_component(_ts_stem "${_ts_abs}" NAME_WE)
        set(_qm "${DCORE_I18N_DIR}/${_ts_stem}.qm")
        add_custom_command(
            OUTPUT "${_qm}"
            COMMAND "${CMAKE_COMMAND}" -E make_directory "${DCORE_I18N_DIR}"
            COMMAND Qt6::lrelease "${_ts_abs}" -qm "${_qm}"
            DEPENDS "${_ts_abs}"
            COMMENT "Compilando ${_ts_stem}.qm"
            VERBATIM)
        list(APPEND DCORE_QM_FILES "${_qm}")
    endforeach()
    # "update_translations": vuelve a extraer las cadenas de la interfaz a los
    # .ts. "release_translations": solo compila los .qm.
    # OJO con la sintaxis: lupdate toma los FUENTES como argumentos y los
    #catálogos con «-ts»; si los .ts van como fuentes, lupdate avisa «no TS
    # files specified» y no extrae nada (el catálogo se queda congelado sin
    # que nada lo delate).
    add_custom_target(update_translations
        COMMAND Qt6::lupdate -locations relative -no-obsolete
                ${CMAKE_CURRENT_SOURCE_DIR}
                -ts ${DCORE_TS_ABS}
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
        COMMENT "Extrayendo las cadenas de la interfaz a los .ts"
        VERBATIM)
    add_custom_target(release_translations
        DEPENDS ${DCORE_QM_FILES}
        COMMENT "Compilados los .qm")
endif()

# Los .qm van como recursos en /i18n. El alias hace que la ruta dentro del
# recurso sea relativa (los .qm se generan en la carpeta de compilación).
if(DCORE_QM_FILES)
    set_source_files_properties(${DCORE_QM_FILES} PROPERTIES QT_RESOURCE_ALIAS
        "${DCORE_QM_FILES}")
    foreach(_qm ${DCORE_QM_FILES})
        get_filename_component(_qm_name "${_qm}" NAME)
        set_source_files_properties("${_qm}" PROPERTIES QT_RESOURCE_ALIAS "${_qm_name}")
    endforeach()
    qt_add_resources(dcore_studio "deathcore_translations" PREFIX "/i18n" FILES ${DCORE_QM_FILES})
endif()

