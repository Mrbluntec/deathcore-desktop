pragma Singleton
import QtQuick

// Tokens de diseño de Deathcore Studio (lienzo "Sistema"). Ningún componente
// usa valores sueltos: color, tipo, espacio, radio y tiempo salen de aquí.
QtObject {
    // superficies
    readonly property color ink: "#0a0b0f"
    readonly property color surface0: "#0d0f14"
    readonly property color surface1: "#111319"
    readonly property color surface2: "#171a22"
    readonly property color surface3: "#1f2330"
    readonly property color line: Qt.rgba(1, 1, 1, 0.07)
    readonly property color lineStrong: Qt.rgba(1, 1, 1, 0.12)

    // texto (contraste sobre surface0: 17,4 · 9,8 · 6,1 · 3,2)
    readonly property color text1: "#f3f4f8"
    readonly property color text2: "#b4b9c8"
    readonly property color text3: "#8b91a3"
    readonly property color text4: "#5d6275"     // solo estados inactivos

    // papeles
    readonly property color interactive: "#34e5a0"
    readonly property color interactiveTint: "#13241e"
    readonly property color accent: "#8b5cf6"
    readonly property color danger: "#ff5a6e"
    readonly property color dangerTint: "#2a1218"
    readonly property color snap: "#ffb547"
    readonly property color warnTint: "#261f12"

    // pistas: color de cabecera y relleno oscuro de clip (texto blanco ≥ 8,6:1)
    function trackColor(kind) {
        switch (kind) {
        case "text": return "#ffb547"
        case "layer": return "#8b5cf6"
        case "fx": return "#ff7ab6"
        case "audio": return "#5ab4ff"
        case "camera": return "#54d6ff"   // fase B1: las capas de cámara
        default: return "#34e5a0"
        }
    }
    function clipFill(kind) {
        switch (kind) {
        case "text": return "#5a3d0e"
        case "layer": return "#4a3591"
        case "fx": return "#5c1f3e"
        case "audio": return "#12304d"
        case "camera": return "#0e3a52"   // fase B1: las capas de cámara
        default: return "#123a2c"
        }
    }

    // Nombre visible de un efecto del catálogo (el id del motor va en la ayuda).
    function effectLabel(id) {
        const known = {
            "sepia": qsTr("Sepia"), "black_white": qsTr("Blanco y negro"), "glitch_vhs": qsTr("VHS glitch"),
            "kaleidoscope": qsTr("Caleidoscopio"), "color_invert": qsTr("Invertir"), "wave_warp": qsTr("Ondas"),
            "edge_detect": qsTr("Bordes"), "filter_day_night": qsTr("Día a noche"), "cinematic": qsTr("Cinemático"),
            "neon_outline": qsTr("Contorno neón"), "look_teal_orange": qsTr("Teal y naranja"), "fx_fisheye": qsTr("Ojo de pez"),
            "vignette": qsTr("Viñeta"), "glow": qsTr("Resplandor"),
            "color_wheels": qsTr("Ruedas de color"), "curves": qsTr("Curvas"), "lut": qsTr("LUT"), "hsl": qsTr("HSL por color"), "color_grade": qsTr("Corrección de color"),
            "time_warp": qsTr("Timewarp"), "echo": qsTr("Eco temporal"), "time_difference": qsTr("Diferencia temporal"),
            "channel_grain": qsTr("Grano por canal"), "film_grain": qsTr("Grano de película"),
            "turbulent_displace": qsTr("Desplazamiento turbulento"), "channel_shuffle": qsTr("Permutar canales"),
            "channel_mixer": qsTr("Mezclador de canales"), "mesh_warp": qsTr("Malla elástica"),
            "twirl": qsTr("Remolino"), "bulge": qsTr("Abombar"), "roughen": qsTr("Bordes ásperos"),
            "saber": qsTr("Sable de luz")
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
            "shadowWeight": qsTr("En sombras"), "highlightWeight": qsTr("En altas luces")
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
    readonly property int fontTitle: 16
    readonly property int fontBase: 13
    readonly property int fontSmall: 12
    readonly property int fontMeta: 11

    // espacio (múltiplos de 4) y radios
    readonly property int s1: 4
    readonly property int s2: 8
    readonly property int s3: 12
    readonly property int s4: 16
    readonly property int s5: 20
    readonly property int radiusClip: 5
    readonly property int radiusControl: 6
    readonly property int radiusButton: 8
    readonly property int radiusCard: 12

    // movimiento (ms). La edición directa nunca se anima.
    readonly property int quick: 120
    readonly property int medium: 200
    readonly property int slow: 280

    // tamaños de la disposición
    readonly property int topBarHeight: 48
    readonly property int libraryWidth: 300
    readonly property int inspectorWidth: 368
    readonly property int timelineHeight: 360
    readonly property int statusHeight: 24
    readonly property int trackHeaderWidth: 168
}
