pragma Singleton
import QtQuick

// Tokens de diseño de Deathcore Studio (lienzo "Sistema"). Ningún componente
// usa valores sueltos: color, tipo, espacio, radio y tiempo salen de aquí.
QtObject {
    // superficies (Obsidian Liquid Glass: cristal ahumado con profundidad ambiental)
    readonly property color ink: "#05070e"
    readonly property color surface0: Qt.rgba(14 / 255, 19 / 255, 32 / 255, 0.76)
    readonly property color surface1: Qt.rgba(22 / 255, 30 / 255, 48 / 255, 0.68)
    readonly property color surface2: Qt.rgba(34 / 255, 46 / 255, 72 / 255, 0.74)
    readonly property color surface3: Qt.rgba(48 / 255, 64 / 255, 98 / 255, 0.80)
    readonly property color line: Qt.rgba(210 / 255, 226 / 255, 255 / 255, 0.11)
    readonly property color lineStrong: Qt.rgba(224 / 255, 236 / 255, 255 / 255, 0.22)

    // tokens Glassmorphism dedicados
    readonly property color glassBg: Qt.rgba(15 / 255, 21 / 255, 36 / 255, 0.72)
    readonly property color glassBgStrong: Qt.rgba(18 / 255, 25 / 255, 42 / 255, 0.84)
    readonly property color glassBgSoft: Qt.rgba(255 / 255, 255 / 255, 255 / 255, 0.045)
    readonly property color glassHover: Qt.rgba(255 / 255, 255 / 255, 255 / 255, 0.095)
    readonly property color glassBorder: Qt.rgba(215 / 255, 230 / 255, 255 / 255, 0.15)
    readonly property color glassBorderStrong: Qt.rgba(230 / 255, 240 / 255, 255 / 255, 0.28)
    readonly property color glassSpecular: Qt.rgba(255 / 255, 255 / 255, 255 / 255, 0.18)
    readonly property color glassAccentBg: Qt.rgba(139 / 255, 92 / 255, 246 / 255, 0.26)
    readonly property color glassInteractiveBg: Qt.rgba(6 / 255, 214 / 255, 160 / 255, 0.18)

    // texto (alto contraste sobre cristal oscuro)
    readonly property color text1: "#f6f8fc"
    readonly property color text2: "#cdd3e2"
    readonly property color text3: "#9aa3b8"
    readonly property color text4: "#666e85"     // solo estados inactivos

    // papeles (violeta para controles activos · esmeralda solo para Play / Export / Timecode / Audio)
    readonly property color interactive: "#06d6a0"
    readonly property color interactiveTint: "#0b2922"
    readonly property color accent: "#8b5cf6"
    readonly property color accentLight: "#b9a0ff"
    readonly property color accentTint: "#241b40"
    readonly property color danger: "#ff5a6e"
    readonly property color dangerTint: "#2a1218"
    readonly property color snap: "#ffb547"
    readonly property color warnTint: "#261f12"

    // pistas: color de cabecera y relleno de clip alineado con las referencias
    function trackColor(kind) {
        switch (kind) {
        case "text": return "#a855f7"
        case "layer": return "#8b5cf6"
        case "fx": return "#c084fc"
        case "audio": return "#06d6a0"
        case "camera": return "#38bdf8"   // fase B1: las capas de cámara
        default: return "#38bdf8"
        }
    }
    function clipFill(kind) {
        switch (kind) {
        case "text": return "#43247a"
        case "layer": return "#3a216b"
        case "fx": return "#4a1d6a"
        case "audio": return "#0b2c25"
        case "camera": return "#0e3a52"   // fase B1: las capas de cámara
        default: return "#0e2236"
        }
    }

    // Nombre visible de un efecto del catálogo (el id del motor va en la ayuda).
    function effectLabel(id) {
        const known = {
            "sepia": qsTr("Sepia"), "black_white": qsTr("Blanco y negro"), "glitch_vhs": qsTr("VHS glitch"),
            "kaleidoscope": qsTr("Caleidoscopio"), "color_invert": qsTr("Invertir"), "wave_warp": qsTr("Ondas"),
            "edge_detect": qsTr("Bordes"), "filter_day_night": qsTr("Día a noche"), "cinematic": qsTr("Cinemático"),
            "neon_outline": qsTr("Contorno neón"), "look_teal_orange": qsTr("Teal y naranja"), "fx_fisheye": qsTr("Ojo de pez"),
            "vignette": qsTr("Viñeta"), "glow": qsTr("Resplandor"), "round_corners": qsTr("Esquinas redondas"),
            "color_wheels": qsTr("Ruedas de color"), "curves": qsTr("Curvas"), "lut": qsTr("LUT"), "hsl": qsTr("HSL por color"), "color_grade": qsTr("Corrección de color"),
            "time_warp": qsTr("Timewarp"), "echo": qsTr("Eco temporal"), "time_difference": qsTr("Diferencia temporal"),
            "channel_grain": qsTr("Grano por canal"), "film_grain": qsTr("Grano de película"),
            "turbulent_displace": qsTr("Desplazamiento turbulento"), "channel_shuffle": qsTr("Permutar canales"),
            "channel_mixer": qsTr("Mezclador de canales"), "mesh_warp": qsTr("Malla elástica"),
            "twirl": qsTr("Remolino"), "bulge": qsTr("Abombar"), "roughen": qsTr("Bordes ásperos"),
            "particles": qsTr("Partículas"), "motion_tile": qsTr("Mosaico en movimiento"),
            "brush_strokes": qsTr("Pinceladas animadas"),
            "light_sweep": qsTr("Barrido de luz"), "directional_blur": qsTr("Desenfoque direccional"),
            "drop_shadow": qsTr("Sombra paralela"), "linear_wipe": qsTr("Barrido lineal"),
            "venetian_blinds": qsTr("Persianas venecianas"), "bend_it": qsTr("Curvar capa"),
            "deep_glow": qsTr("Resplandor profundo (Deep Glow)"),
            "saber": qsTr("Sable de luz"),
            "light_wrap": qsTr("Envoltura de luz (Light Wrap)"),
            "corner_pin": qsTr("Perspectiva 4 esquinas (Corner Pin)"),
            "bevel_alpha": qsTr("Bisel Alfa 3D (Bevel Alpha)"),
            "lens_flare": qsTr("Destello óptico (Lens Flare)"),
            "radial_blur": qsTr("Desenfoque radial (Radial Blur)"),
            "cc_glass": qsTr("Vidrio líquido (CC Glass)"),
            "cc_light_burst": qsTr("Estallido de luz (CC Light Burst)"),
            "cc_toner": qsTr("Tritono cinematográfico (CC Toner)"),
            "cc_page_turn": qsTr("Doblez de página 3D (CC Page Turn)"),
            "cel_toon": qsTr("Dibujo animado / Cómic (Cartoon)")
        }
        if (known[id] !== undefined) return known[id]
        const words = id.replace(/^(fx|filter|look)_/, "").split("_")
        const w = words.join(" ")
        return w.charAt(0).toUpperCase() + w.slice(1)
    }

    // Nombre visible de un parámetro de efecto.
    function paramLabel(id) {
        const known = {
            "intensity": qsTr("Intensidad"), "amount": qsTr("Cantidad"), "strength": qsTr("Fuerza"),
            "radius": qsTr("Radio"), "speed": qsTr("Velocidad"), "contrast": qsTr("Contraste"),
            "saturation": qsTr("Saturación"), "exposure": qsTr("Exposición"), "temperature": qsTr("Temperatura"),
            "tint": qsTr("Matiz"), "shadows": qsTr("Sombras"), "highlights": qsTr("Luces"),
            "smoothness": qsTr("Suavidad"), "softness": qsTr("Suavidad"), "feather": qsTr("Difuminado"),
            "threshold": qsTr("Umbral"), "thickness": qsTr("Grosor"), "size": qsTr("Tamaño"),
            "frequency": qsTr("Frecuencia"), "amplitude": qsTr("Amplitud"), "angle": qsTr("Ángulo"),
            "angleDeg": qsTr("Ángulo"), "rotation": qsTr("Giro"), "segments": qsTr("Segmentos"),
            "centerX": qsTr("Centro X"), "centerY": qsTr("Centro Y"), "scaleX": qsTr("Escala X"), "scaleY": qsTr("Escala Y"),
            "anamorphic": qsTr("Anamórfico"), "warmth": qsTr("Calidez"), "spin": qsTr("Giro"),
            "tlX": qsTr("Sup. Izq. X"), "tlY": qsTr("Sup. Izq. Y"),
            "trX": qsTr("Sup. Der. X"), "trY": qsTr("Sup. Der. Y"),
            "blX": qsTr("Inf. Izq. X"), "blY": qsTr("Inf. Izq. Y"),
            "brX": qsTr("Inf. Der. X"), "brY": qsTr("Inf. Der. Y"),
            "offset": qsTr("Desplazamiento"), "pixelSize": qsTr("Píxel"), "blockSize": qsTr("Bloque"),
            "scanlines": qsTr("Líneas"), "scratches": qsTr("Rayas"), "glow": qsTr("Brillo"), "vignette": qsTr("Viñeta"),
            "curvature": qsTr("Curvatura"), "roundness": qsTr("Redondez"), "similarity": qsTr("Similitud"),
            "spill": qsTr("Derrame"), "solarize": qsTr("Solarizar"), "mixBg": qsTr("Mezcla fondo"),
            "inverted": qsTr("Invertido"), "mode": qsTr("Modo"), "type": qsTr("Tipo"),
            "r": qsTr("Rojo"), "g": qsTr("Verde"), "b": qsTr("Azul"),
            "keyR": qsTr("Clave R"), "keyG": qsTr("Clave G"), "keyB": qsTr("Clave B"),
            "offset_r": qsTr("Offset R"), "offset_g": qsTr("Offset G"), "offset_b": qsTr("Offset B"),
            "echoes": qsTr("Ecos"), "decay": qsTr("Decaimiento"), "startingIntensity": qsTr("Intensidad inicial"),
            "operatorMode": qsTr("Operador"), "offsetX": qsTr("Paso X"), "offsetY": qsTr("Paso Y"),
            "absolute": qsTr("Absoluto"), "mixOriginal": qsTr("Mezcla original"),
            "amountR": qsTr("Grano R"), "amountG": qsTr("Grano G"), "amountB": qsTr("Grano B"),
            "shadowWeight": qsTr("En sombras"), "highlightWeight": qsTr("En altas luces"),
            "rate": qsTr("Partículas / s"), "life": qsTr("Vida"), "lifeVar": qsTr("Var. vida"), "speedVar": qsTr("Var. velocidad"),
            "spread": qsTr("Apertura"), "gravity": qsTr("Gravedad"), "drag": qsTr("Fricción"), "jitter": qsTr("Dispersión"),
            "sizeVar": qsTr("Var. tamaño"), "turbulence": qsTr("Turbulencia"), "turbulenceScale": qsTr("Escala turbulencia"),
            "emitX": qsTr("Emisor X"), "emitY": qsTr("Emisor Y"), "shape": qsTr("Forma"), "inheritColor": qsTr("Color de capa"), "seed": qsTr("Semilla"),
            "tileCenterX": qsTr("Centro baldosa X"), "tileCenterY": qsTr("Centro baldosa Y"), "tileWidth": qsTr("Ancho baldosa"), "tileHeight": qsTr("Alto baldosa"),
            "mirrorEdges": qsTr("Bordes en espejo"), "phase": qsTr("Fase"), "horizontalPhase": qsTr("Fase horizontal"),
            "strokeAngle": qsTr("Ángulo de trazo"), "brushSize": qsTr("Tamaño de pincel"), "strokeLength": qsTr("Longitud de trazo"),
            "strokeDensity": qsTr("Densidad"), "strokeRandomness": qsTr("Aleatoriedad"), "animateFps": qsTr("Animación FPS"), "blendOriginal": qsTr("Mezcla original"),
            "width": qsTr("Ancho"), "length": qsTr("Longitud"), "samples": qsTr("Muestras"),
            "distance": qsTr("Distancia"), "shadowOnly": qsTr("Solo sombra"), "completion": qsTr("Progreso"),
            "opacity": qsTr("Opacidad"), "edgeIntensity": qsTr("Brillo borde"), "edgeThickness": qsTr("Grosor borde"),
            "bend": qsTr("Curvatura"), "startX": qsTr("Inicio X"), "startY": qsTr("Inicio Y"),
            "endX": qsTr("Fin X"), "endY": qsTr("Fin Y"),
            "colorR": qsTr("Color R"), "colorG": qsTr("Color G"), "colorB": qsTr("Color B"),
            "thresholdSmooth": qsTr("Suavidad umbral"), "falloff": qsTr("Caída óptica"),
            "aspectRatio": qsTr("Anamórfico"), "chromaticAb": qsTr("Aberración cromática"),
            "tintR": qsTr("Tinte R"), "tintG": qsTr("Tinte G"), "tintB": qsTr("Tinte B"),
            "unmult": qsTr("Solo resplandor"),
            "bumpHeight": qsTr("Relieve"), "displacement": qsTr("Refracción"), "lightAngle": qsTr("Ángulo de luz"), "specular": qsTr("Especular"),
            "rayLength": qsTr("Largo de rayo"), "blend": qsTr("Mezcla"), "hueShift": qsTr("Rotación de tono"),
            "foldProgress": qsTr("Progreso doblez"), "backOpacity": qsTr("Opacidad reverso"),
            "levels": qsTr("Bandas de color"), "edgeStrength": qsTr("Tinta de borde"), "edgeThreshold": qsTr("Umbral de borde")
        }
        return known[id] !== undefined ? known[id] : id
    }

    // Transiciones que entiende el motor (Clip::transitionOutType): 1 = fundido,
    // 102–141 = ramas de shaders/copy.frag.
    readonly property var transitions: [
        { type: 1, name: qsTr("Fundido") }, { type: 118, name: qsTr("Destello") }, { type: 128, name: qsTr("Desenfoque") },
        { type: 102, name: qsTr("Deslizar") }, { type: 113, name: qsTr("Empujar") }, { type: 114, name: qsTr("Caída") },
        { type: 103, name: qsTr("Barrido") }, { type: 110, name: qsTr("Barrido diagonal") }, { type: 111, name: qsTr("Empuje de color") },
        { type: 104, name: qsTr("Zoom") }, { type: 109, name: qsTr("Zoom cruzado") }, { type: 122, name: qsTr("Vértigo") },
        { type: 116, name: qsTr("Latigazo") }, { type: 115, name: qsTr("Giro") }, { type: 125, name: qsTr("Enrollar") },
        { type: 105, name: qsTr("Glitch") }, { type: 126, name: qsTr("Neón") }, { type: 107, name: qsTr("Quemado") },
        { type: 108, name: qsTr("Píxeles") }, { type: 123, name: qsTr("Mosaico") }, { type: 127, name: qsTr("Estallido") },
        { type: 106, name: qsTr("Iris") }, { type: 121, name: qsTr("Corazón") }, { type: 124, name: qsTr("Estrella") },
        { type: 112, name: qsTr("Molinete") }, { type: 117, name: qsTr("Pasar página") }, { type: 119, name: qsTr("Telón") },
        { type: 129, name: qsTr("Cortina ondulada") }, { type: 120, name: qsTr("Caleidoscopio") },
        { type: 130, name: qsTr("Rombo") }, { type: 139, name: qsTr("Caja") }, { type: 138, name: qsTr("Apertura") },
        { type: 131, name: qsTr("Persiana horizontal") }, { type: 132, name: qsTr("Persiana vertical") },
        { type: 133, name: qsTr("Damero") }, { type: 134, name: qsTr("Espiral") }, { type: 135, name: qsTr("Reloj") },
        { type: 136, name: qsTr("Rayas") }, { type: 137, name: qsTr("Ladrillos") }, { type: 140, name: qsTr("Zigzag") },
        { type: 141, name: qsTr("Ruido") }
    ]
    function transitionLabel(type) {
        for (const t of transitions) if (t.type === type) return t.name
        return qsTr("Transición %1").arg(type)
    }

    // tipografía (escala 1,2 sobre base 13 px)
    readonly property string sans: "Manrope"
    readonly property string mono: "IBM Plex Mono"
    readonly property int fontDisplay: 30
    readonly property int fontTitle: 17
    readonly property int fontBase: 13
    readonly property int fontSmall: 12
    readonly property int fontMeta: 11

    // espacio (múltiplos de 4) y radios
    readonly property int s1: 4
    readonly property int s2: 10
    readonly property int s3: 14
    readonly property int s4: 18
    readonly property int s5: 24
    readonly property int radiusClip: 6
    readonly property int radiusControl: 8
    readonly property int radiusButton: 10
    readonly property int radiusCard: 14
    readonly property int radiusPanel: 14

    // movimiento (ms). La edición directa nunca se anima.
    readonly property int quick: 120
    readonly property int medium: 200
    readonly property int slow: 280

    // tamaños de la disposición
    readonly property int topBarHeight: 54
    readonly property int libraryWidth: 328
    readonly property int inspectorWidth: 400
    readonly property int timelineHeight: 356
    readonly property int statusHeight: 28
    readonly property int trackHeaderWidth: 184
}
