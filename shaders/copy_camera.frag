#version 450
// La capa del compositor en el ESPACIO DE LA CÁMARA (After Effects ✓).
//
// Es una COPIA de copy.frag con una diferencia: la capa se muestrea con la
// UV del espacio de la cámara (el patrón sin la deformación de la
// perspectiva ✓), de modo que su mezcla ocurre en el espacio de la cámara ✓.
//
// Está en un shader aparte A PROPÓSITO ✓: copy.frag es el camino de todas las
// capas y no debe cambiar ni un píxel (el golden es de hash bit-exacto ✓ y
// cualquier retoque del compilador lo mueve ✓). Con un shader aparte, el
// camino 2D y el 3D normal quedan intactos ✓ y solo las capas 3D con
// fusión usan este ✓.
//
// Capa del compositor: sample × opacity (premultiplicado: multiplica TODO),
// más — si pc.filterType >= 102 — el shader de transición correspondiente
// (ver Clip::transitionOutType, render/vk/compositor.h). Un solo fragment
// shader sirve para TODAS las capas (transición o no) porque el resto de
// los campos son 0 cuando no hay transición activa: filterType==0 cae
// directo al passthrough de siempre, cero costo extra medible.
//
// uIsIncoming distingue el clip que se va (0, "outgoing") del que entra (1,
// "incoming") de la MISMA transición — FrameRenderer::render() dibuja ambos
// como dos layers consecutivos con el mismo filterType/intensity. discard
// dentro de las ramas deja pasar lo que sea que haya debajo (el otro layer,
// dibujado antes u después según corresponda) sin escribir nada.
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Push {
    layout(offset = 0)  mat3 transform;  // no usado acá, solo reserva offsets
    layout(offset = 48) float opacity;
    layout(offset = 52) float lightShade;
    layout(offset = 76) float lightSpec;
    layout(offset = 80) float filterType;
    layout(offset = 84) float intensity;
    layout(offset = 88) float isIncoming;
    layout(offset = 92) float uTime;
    // Z-BUFFER del 3D: 1 = esta capa participates del z-buffer (es 3D).
    layout(offset = 96) float depthEnable;
    layout(offset = 100) float depthInvD;  // 1/D (D = distancia focal de la cámara)
    // La MEZCLA EN EL ESPACIO DE LA CÁMARA (After Effects ✓).
    layout(offset = 116) float invZA;       // 1/Z_cam = invZA + invZB·x + invZC·y
    layout(offset = 120) float invZB;
    layout(offset = 124) float invZC;
    // El tamaño del destino (para sacar las coordenadas de pantalla del
    // fragmento ✓).
    layout(offset = 64) vec2 dstSize;
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

void main() {
    vec2 uv = vUv;

    // LA MEZCLA EN EL ESPACIO DE LA CÁMARA (After Effects ✓).
    //
    // En AE, una capa 3D con un modo de fusión distinto de Normal se mezcla
    // en el espacio de la cámara: el patrón es el que ve la cámara, sin la
    // deformación de la perspectiva ✓. Aquí se consigue muestreando la capa
    // con la UV del espacio de la cámara en vez de con la de la perspectiva ✓:
    //
    //   uv_cámara = 0,5 + (uv_perspectiva - 0,5)·(Z_cam / D)
    //
    // (la proyección divide por Z_cam/D ✓; al deshacerla, la UV se escala
    // desde el centro por Z_cam/D ✓). La profundidad del punto del plano que
    // se ve en este píxel sale de 1/Z_cam, que para un PLANO es afín en la
    // pantalla ✓ (por eso el z-buffer lleva 1/Z_cam y no Z_cam ✓).
    vec2 ndc = vec2(gl_FragCoord.x / max(pc.dstSize.x, 1.0) * 2.0 - 1.0,
                    gl_FragCoord.y / max(pc.dstSize.y, 1.0) * 2.0 - 1.0);
    float invZ = pc.invZA + pc.invZB * ndc.x + pc.invZC * ndc.y;
    float k = pc.depthInvD / max(invZ, 1e-6);   // Z_cam / D
    vec2 uvCam = 0.5 + (uv - 0.5) * k;

    // El COLOR sale del patrón de cámara (sin la deformación de la
    // perspectiva ✓) y el ALFA, de la silueta PROYECTADA ✓: una capa 3D
    // tiene que verse en perspectiva (es lo que la hace 3D ✓), pero su
    // mezcla se calcula sobre lo que ve la cámara ✓.
    //
    // El texto va premultiplicado ✓: se des-premultiplica el patrón y se
    // vuelve a premultiplicar con el alfa proyectado ✓.
    vec4 cam = texture(inputTex, uvCam);
    vec4 proj = texture(inputTex, uv);
    vec3 rgb = cam.a > 1e-5 ? cam.rgb / cam.a : vec3(0.0);
    vec4 color = vec4(rgb * proj.a, proj.a) * pc.opacity;
    if (pc.depthEnable > 0.5 && color.a <= 0.0 &&
        color.r <= 0.0 && color.g <= 0.0 && color.b <= 0.0) {
        // Un fragment totalmente transparente no escribe NADA: ni color ni
        // profundidad. Si escribiera profundidad, el hueco transparente de
        // una capa taparía en el z-buffer a la capa que va detrás. La
        // condición de color también es 0 (el lienzo es premultiplicado) para
        // no descartar un fragment que sí aportaría color.
        discard;
    }
    if (pc.lightShade > 0.0) {
        // Sombreado 3D (Lambert + Blinn-Phong con caída suave radial para el brillo especular).
        float radial = clamp(1.0 - dot(uv - 0.5, uv - 0.5) * 1.6, 0.25, 1.0);
        color.rgb = clamp(color.rgb * pc.lightShade + vec3(pc.lightSpec * radial) * color.a, 0.0, 16.0);
    }

    int uFilterType = int(pc.filterType);
    float uIntensity = pc.intensity;
    int uIsIncoming = int(pc.isIncoming);
    float uTime = pc.uTime;

    // Additive transition pack. Existing transition branches remain unchanged.
    // The outgoing layer stays complete; incoming reveals over it with premultiplied alpha.
    if (uFilterType >= 130 && uFilterType <= 141) {
        float p = clamp(uIntensity, 0.0, 1.0);
        if (uIsIncoming == 0) { outColor = color; return; }
        if (p <= 0.0) { outColor = vec4(0.0); return; }
        if (p >= 1.0) { outColor = color; return; }
        vec2 q = uv - .5;
        float field = uv.x;
        if (uFilterType == 130) field = abs(q.x) + abs(q.y);
        else if (uFilterType == 131) field = fract(uv.y * 10.0);
        else if (uFilterType == 132) field = fract(uv.x * 10.0);
        else if (uFilterType == 133) { vec2 cell = floor(uv*10.0); field = .5*mod(cell.x+cell.y,2.0)+.5*fract(uv.x*10.0); }
        else if (uFilterType == 134) field = fract((atan(q.y,q.x)+3.14159265)/6.2831853+length(q)*2.0);
        else if (uFilterType == 135) field = (atan(q.y,q.x)+3.14159265)/6.2831853;
        else if (uFilterType == 136) field = fract((uv.x+uv.y)*8.0);
        else if (uFilterType == 137) { vec2 cell=floor(vec2(uv.x*14.0+mod(floor(uv.y*12.0),2.0)*.5,uv.y*12.0)); field=fract(sin(dot(cell,vec2(127.1,311.7)))*43758.5453); }
        else if (uFilterType == 138) field = abs(q.y)*2.0;
        else if (uFilterType == 139) field = length(min(uv,1.0-uv))*1.41421356;
        else if (uFilterType == 140) { float row=floor(min(uv.y,.99999)*12.0); field=(row+(mod(row,2.0)<1.0?uv.x:1.0-uv.x))/12.0; }
        else if (uFilterType == 141) { vec2 cell=floor(uv*80.0); field=uv.x*.65+.35*fract(sin(dot(cell,vec2(127.1,311.7)))*43758.5453); }
        float coverage = 1.0-smoothstep(p-.025,p+.025,clamp(field,0.0,1.0));
        outColor = color*coverage;
        return;
    }

    if (uFilterType == 0) {
        // sin transición: passthrough de siempre
    // ----------------------------------------------------------------------
    // 102. Slide Transition (Motion Blur Direccional + Parallax Suave)
    // ----------------------------------------------------------------------
    } else if (uFilterType == 102) {
        float pRaw = clamp(uIntensity, 0.0, 1.0);
        float p = pRaw * pRaw * (3.0 - 2.0 * pRaw);
        float motionBlur = sin(p * 3.14159265) * 0.018;
        if (uIsIncoming == 1) {
            vec2 slideUv = uv - vec2(1.0 - p, 0.0);
            if (slideUv.x < 0.0 || slideUv.x > 1.0) discard;
            vec4 col0 = texture(inputTex, slideUv);
            vec4 col1 = texture(inputTex, clamp(slideUv + vec2(motionBlur, 0.0), 0.0, 1.0));
            vec4 col2 = texture(inputTex, clamp(slideUv - vec2(motionBlur, 0.0), 0.0, 1.0));
            color = (col0 * 0.5 + col1 * 0.25 + col2 * 0.25) * pc.opacity;
        } else {
            vec2 slideUv = uv + vec2(p * 0.35, 0.0);
            vec4 col0 = texture(inputTex, clamp(slideUv, 0.0, 1.0));
            vec4 col1 = texture(inputTex, clamp(slideUv + vec2(motionBlur, 0.0), 0.0, 1.0));
            vec4 col2 = texture(inputTex, clamp(slideUv - vec2(motionBlur, 0.0), 0.0, 1.0));
            color = (col0 * 0.5 + col1 * 0.25 + col2 * 0.25) * pc.opacity;
        }
    // ----------------------------------------------------------------------
    // 103. Wipe Transition (Barrido con Destello de Luz Anti-Aliased)
    // ----------------------------------------------------------------------
    } else if (uFilterType == 103) {
        float pRaw = clamp(uIntensity, 0.0, 1.0);
        float p = pRaw * pRaw * (3.0 - 2.0 * pRaw);
        float lineGlow = smoothstep(0.04, 0.0, abs(uv.x - p)) * 0.35 * sin(pRaw * 3.14159265);
        if (uIsIncoming == 1) {
            if (uv.x > p + 0.02) discard;
            float alpha = smoothstep(p + 0.02, p - 0.02, uv.x);
            color = texture(inputTex, uv) * pc.opacity * alpha;
            color.rgb += vec3(lineGlow);
        } else {
            color = texture(inputTex, uv) * pc.opacity;
            color.rgb += vec3(lineGlow * 0.5);
        }
    // ----------------------------------------------------------------------
    // 104. Zoom Transition (Radial Motion Blur + Flash de Exposición)
    // ----------------------------------------------------------------------
    } else if (uFilterType == 104) {
        float pRaw = clamp(uIntensity, 0.0, 1.0);
        float p = pRaw * pRaw * (3.0 - 2.0 * pRaw);
        float blurAmt = sin(p * 3.14159265) * 0.025;
        float flash = sin(p * 3.14159265) * 0.25;
        if (uIsIncoming == 1) {
            float scaleAmt = 1.0 + (1.0 - p) * 0.5;
            vec2 centerUv = (uv - 0.5) / scaleAmt + 0.5;
            if (centerUv.x < 0.0 || centerUv.x > 1.0 || centerUv.y < 0.0 || centerUv.y > 1.0) discard;
            vec2 dir = centerUv - 0.5;
            vec4 s0 = texture(inputTex, centerUv);
            vec4 s1 = texture(inputTex, centerUv - dir * blurAmt);
            vec4 s2 = texture(inputTex, centerUv + dir * blurAmt);
            color = (s0 * 0.5 + s1 * 0.25 + s2 * 0.25) * pc.opacity * p;
            color.rgb = clamp(color.rgb + vec3(flash * p), 0.0, 1.0);
        } else {
            float scaleAmt = 1.0 + p * 0.5;
            vec2 centerUv = (uv - 0.5) / scaleAmt + 0.5;
            vec2 dir = (uv - 0.5);
            vec4 s0 = texture(inputTex, clamp(centerUv, 0.0, 1.0));
            vec4 s1 = texture(inputTex, clamp(centerUv - dir * blurAmt, 0.0, 1.0));
            vec4 s2 = texture(inputTex, clamp(centerUv + dir * blurAmt, 0.0, 1.0));
            color = (s0 * 0.5 + s1 * 0.25 + s2 * 0.25) * pc.opacity;
            color.rgb = clamp(color.rgb + vec3(flash * (1.0 - p)), 0.0, 1.0);
        }
    // ----------------------------------------------------------------------
    // 105. Glitch Cyber Transition (VHS Scanlines + Aberración Cromática RGB)
    // ----------------------------------------------------------------------
    } else if (uFilterType == 105) {
        float pRaw = clamp(uIntensity, 0.0, 1.0);
        float p = pRaw * pRaw * (3.0 - 2.0 * pRaw);
        float glitchZone = sin(p * 3.14159265);
        float row = floor(uv.y * 45.0);
        float shift = (fract(sin(dot(vec2(row, uTime * 60.0), vec2(12.9898, 78.233))) * 43758.5453) - 0.5) * 0.14 * glitchZone;
        vec2 gUv = vec2(clamp(uv.x + shift, 0.001, 0.999), uv.y);
        float r = texture(inputTex, vec2(clamp(gUv.x + shift * 1.8, 0.001, 0.999), gUv.y)).r;
        float g = texture(inputTex, gUv).g;
        float b = texture(inputTex, vec2(clamp(gUv.x - shift * 1.5, 0.001, 0.999), gUv.y)).b;
        float scanline = sin(uv.y * 200.0) * 0.04 * glitchZone;
        vec3 rgb = clamp(vec3(r, g, b) - vec3(scanline), 0.0, 1.0);
        if (uIsIncoming == 1) {
            color = vec4(rgb, 1.0) * pc.opacity * p;
        } else {
            color = vec4(rgb, 1.0) * pc.opacity;
        }
    // ----------------------------------------------------------------------
    // 106. Iris Transition (Apertura Circular con Anillo Luminoso)
    // ----------------------------------------------------------------------
    } else if (uFilterType == 106) {
        float pRaw = clamp(uIntensity, 0.0, 1.0);
        float p = pRaw * pRaw * (3.0 - 2.0 * pRaw);
        float dist = distance(uv, vec2(0.5, 0.5));
        float radius = p * 0.85;
        float ringGlow = smoothstep(0.04, 0.0, abs(dist - radius)) * 0.35 * sin(pRaw * 3.14159265);
        if (uIsIncoming == 1) {
            if (dist > radius + 0.02) discard;
            float alpha = smoothstep(radius + 0.02, radius - 0.02, dist);
            color = texture(inputTex, uv) * pc.opacity * alpha;
            color.rgb += vec3(ringGlow);
        } else {
            color = texture(inputTex, uv) * pc.opacity;
            color.rgb += vec3(ringGlow * 0.5);
        }
    // ----------------------------------------------------------------------
    // 107. Luma Dissolve (Borde de Fuego / Burn Edge Transition)
    // ----------------------------------------------------------------------
    } else if (uFilterType == 107) {
        float pRaw = clamp(uIntensity, 0.0, 1.0);
        float p = pRaw * pRaw * (3.0 - 2.0 * pRaw);
        vec4 texCol = texture(inputTex, uv);
        float luma = dot(texCol.rgb, vec3(0.2126, 0.7152, 0.0722));
        float threshold = 1.0 - p;
        float burnEdge = smoothstep(0.08, 0.0, abs(luma - threshold)) * sin(p * 3.14159265);
        vec3 fireColor = vec3(1.0, 0.45, 0.1) * burnEdge * 1.5;
        if (uIsIncoming == 1) {
            float alpha = smoothstep(threshold - 0.05, threshold + 0.05, luma);
            color = vec4(clamp(texCol.rgb + fireColor, 0.0, 1.0), texCol.a) * pc.opacity * alpha;
        } else {
            color = vec4(clamp(texCol.rgb + fireColor * 0.5, 0.0, 1.0), texCol.a) * pc.opacity;
        }
    // ----------------------------------------------------------------------
    // 108. Pixel Dissolve (Mosaico de Malla Animado por Ruido Sintético)
    // ----------------------------------------------------------------------
    } else if (uFilterType == 108) {
        float pRaw = clamp(uIntensity, 0.0, 1.0);
        float p = pRaw * pRaw * (3.0 - 2.0 * pRaw);
        vec2 pixelGrid = floor(uv * 90.0);
        float noise = fract(sin(dot(pixelGrid, vec2(127.1, 311.7))) * 43758.5453);
        if (uIsIncoming == 1) {
            if (noise > p + 0.05) discard;
            float alpha = smoothstep(p + 0.05, p - 0.05, noise);
            color = texture(inputTex, uv) * pc.opacity * alpha;
        } else {
            color = texture(inputTex, uv) * pc.opacity;
        }
    // ----------------------------------------------------------------------
    // 109. Cross-Zoom (Centered Zoom Blur + Flash de Fuga de Luz)
    // ----------------------------------------------------------------------
    } else if (uFilterType == 109) {
        float pRaw = clamp(uIntensity, 0.0, 1.0);
        float p = pRaw * pRaw * (3.0 - 2.0 * pRaw);
        float flash = sin(p * 3.14159265) * 0.32;
        float blurAmt = sin(p * 3.14159265) * 0.022;
        if (uIsIncoming == 1) {
            float zoomFactor = 1.0 + (1.0 - p) * 0.4;
            vec2 zoomedUv = (uv - 0.5) / zoomFactor + 0.5;
            if (zoomedUv.x < 0.0 || zoomedUv.x > 1.0 || zoomedUv.y < 0.0 || zoomedUv.y > 1.0) discard;
            vec2 dir = zoomedUv - 0.5;
            vec4 z0 = texture(inputTex, zoomedUv);
            vec4 z1 = texture(inputTex, clamp(zoomedUv - dir * blurAmt, 0.0, 1.0));
            vec4 z2 = texture(inputTex, clamp(zoomedUv + dir * blurAmt, 0.0, 1.0));
            color = (z0 * 0.5 + z1 * 0.25 + z2 * 0.25) * pc.opacity * p;
            color.rgb = clamp(color.rgb + vec3(flash, flash * 0.85, flash * 0.6) * p, 0.0, 1.0);
        } else {
            float zoomFactor = 1.0 + p * 0.4;
            vec2 zoomedUv = (uv - 0.5) / zoomFactor + 0.5;
            vec2 dir = uv - 0.5;
            vec4 z0 = texture(inputTex, clamp(zoomedUv, 0.0, 1.0));
            vec4 z1 = texture(inputTex, clamp(zoomedUv - dir * blurAmt, 0.0, 1.0));
            vec4 z2 = texture(inputTex, clamp(zoomedUv + dir * blurAmt, 0.0, 1.0));
            color = (z0 * 0.5 + z1 * 0.25 + z2 * 0.25) * pc.opacity;
            color.rgb = clamp(color.rgb + vec3(flash, flash * 0.85, flash * 0.6) * (1.0 - p), 0.0, 1.0);
        }
    // ----------------------------------------------------------------------
    // 110. Diagonal Wipe (Barrido 45° con Borde Luminoso)
    // ----------------------------------------------------------------------
    } else if (uFilterType == 110) {
        float pRaw = clamp(uIntensity, 0.0, 1.0);
        float p = pRaw * pRaw * (3.0 - 2.0 * pRaw);
        float diagPos = (uv.x + uv.y) * 0.5;
        float lineGlow = smoothstep(0.04, 0.0, abs(diagPos - p)) * 0.3 * sin(pRaw * 3.14159265);
        if (uIsIncoming == 1) {
            if (diagPos > p + 0.02) discard;
            float alpha = smoothstep(p + 0.02, p - 0.02, diagPos);
            color = texture(inputTex, uv) * pc.opacity * alpha;
            color.rgb += vec3(lineGlow);
        } else {
            color = texture(inputTex, uv) * pc.opacity;
            color.rgb += vec3(lineGlow * 0.5);
        }
    // ----------------------------------------------------------------------
    // 111. Color Push (Barrido con Impulso Cromático de Saturación)
    // ----------------------------------------------------------------------
    } else if (uFilterType == 111) {
        float pRaw = clamp(uIntensity, 0.0, 1.0);
        float p = pRaw * pRaw * (3.0 - 2.0 * pRaw);
        float distToEdge = abs(uv.x - p);
        float satBoost = 1.0 + smoothstep(0.12, 0.0, distToEdge) * 1.2;
        vec4 baseCol = texture(inputTex, uv);
        float lumaCP = dot(baseCol.rgb, vec3(0.2126, 0.7152, 0.0722));
        vec3 satCol = clamp(mix(vec3(lumaCP), baseCol.rgb, satBoost), 0.0, 1.0);
        if (uIsIncoming == 1) {
            if (uv.x > p + 0.02) discard;
            float alpha = smoothstep(p + 0.02, p - 0.02, uv.x);
            color = vec4(satCol, baseCol.a) * pc.opacity * alpha;
        } else {
            color = vec4(satCol, baseCol.a) * pc.opacity;
        }
    // ----------------------------------------------------------------------
    // 112. Pinwheel (Persiana Giratoria — N gajos angulares desde el centro)
    // El outgoing muestra el fondo base; el incoming aparece en los gajos que
    // se van abriendo. Esto evita el hueco negro en los gajos todavía cerrados.
    // ----------------------------------------------------------------------
    } else if (uFilterType == 112) {
        float pRaw = clamp(uIntensity, 0.0, 1.0);
        float p = pRaw * pRaw * (3.0 - 2.0 * pRaw);
        const float PI = 3.14159265359;
        vec2 dir = uv - vec2(0.5, 0.5);
        float angle = atan(dir.y, dir.x);
        float normAngle = (angle + PI) / (2.0 * PI);
        float blades = 8.0;
        float bladePhase = fract(normAngle * blades);
        if (uIsIncoming == 1) {
            // Gajo abierto → muestra el incoming
            if (bladePhase > p) discard;
            color = texture(inputTex, uv) * pc.opacity;
        } else {
            // El outgoing siempre renderiza; el incoming lo cubre en gajos
            color = texture(inputTex, uv) * pc.opacity;
        }
    // ----------------------------------------------------------------------
    // 113. Push (Empuje Horizontal — B empuja a A fuera de cuadro)
    // A y B se trasladan juntos sin solapamiento: A sale por izq, B entra
    // por derecha. Regiones: outgoing en [0, 1-p), incoming en [1-p, 1].
    // ----------------------------------------------------------------------
    } else if (uFilterType == 113) {
        float pRaw = clamp(uIntensity, 0.0, 1.0);
        float p = pRaw * pRaw * (3.0 - 2.0 * pRaw);
        if (uIsIncoming == 1) {
            // Incoming: aparece en la derecha, de ancho = p
            if (uv.x < 1.0 - p) discard;
            vec2 uvB = uv - vec2(1.0 - p, 0.0);
            color = texture(inputTex, clamp(uvB, 0.0, 1.0)) * pc.opacity;
        } else {
            // Outgoing: ocupa sólo [0, 1-p), se desplaza hacia izquierda
            if (uv.x >= 1.0 - p) discard;
            vec2 uvA = uv + vec2(p, 0.0);
            color = texture(inputTex, clamp(uvA, 0.0, 1.0)) * pc.opacity;
        }
    // ----------------------------------------------------------------------
    // 114. Drop (Caída Vertical — B cae desde arriba empujando a A)
    // A y B se trasladan juntos sin solapamiento: A baja, B cae desde arriba.
    // Regiones: incoming en [0, p), outgoing en [p, 1].
    // ----------------------------------------------------------------------
    } else if (uFilterType == 114) {
        float pRaw = clamp(uIntensity, 0.0, 1.0);
        float p = pRaw * pRaw * (3.0 - 2.0 * pRaw);
        if (uIsIncoming == 1) {
            // Incoming: aparece en la parte superior, de alto = p
            if (uv.y >= p) discard;
            vec2 uvB = uv + vec2(0.0, 1.0 - p);
            color = texture(inputTex, clamp(uvB, 0.0, 1.0)) * pc.opacity;
        } else {
            // Outgoing: ocupa sólo [p, 1], desplazado hacia abajo
            if (uv.y < p) discard;
            vec2 uvA = uv - vec2(0.0, p);
            color = texture(inputTex, clamp(uvA, 0.0, 1.0)) * pc.opacity;
        }

    // ----------------------------------------------------------------------
    // 115. Spin (Giro 360° — A rota saliendo, B rota entrando)
    // ----------------------------------------------------------------------
    } else if (uFilterType == 115) {
        float pRaw = clamp(uIntensity, 0.0, 1.0);
        float p = pRaw * pRaw * (3.0 - 2.0 * pRaw);
        float angle = p * 3.14159265359 * 2.0;
        float rotAngle = uIsIncoming == 1 ? (angle - 3.14159265359) : angle;
        vec2 center = vec2(0.5, 0.5);
        vec2 pnt = uv - center;
        float s = sin(rotAngle);
        float c = cos(rotAngle);
        vec2 rotUv = vec2(pnt.x * c - pnt.y * s, pnt.x * s + pnt.y * c) + center;
        if (uIsIncoming == 1) {
            if (rotUv.x < 0.0 || rotUv.x > 1.0 || rotUv.y < 0.0 || rotUv.y > 1.0) discard;
            color = texture(inputTex, rotUv) * pc.opacity * smoothstep(0.0, 0.5, p);
        } else {
            if (rotUv.x < 0.0 || rotUv.x > 1.0 || rotUv.y < 0.0 || rotUv.y > 1.0) discard;
            color = texture(inputTex, rotUv) * pc.opacity * smoothstep(1.0, 0.5, p);
        }

    // ----------------------------------------------------------------------
    // 116. Whip Pan (Latigazo Cinemático + Motion Blur + Aberración RGB)
    // ----------------------------------------------------------------------
    } else if (uFilterType == 116) {
        float pRaw = clamp(uIntensity, 0.0, 1.0);
        float invP = -2.0 * pRaw + 2.0;
        float p = pRaw < 0.5 ? 4.0 * pRaw * pRaw * pRaw : 1.0 - (invP * invP * invP) / 2.0;
        float speed = sin(pRaw * 3.14159265);
        float blur = speed * 0.04;
        if (uIsIncoming == 1) {
            vec2 whipUv = uv - vec2(1.0 - p, 0.0);
            if (whipUv.x < 0.0 || whipUv.x > 1.0) discard;
            float r = texture(inputTex, clamp(whipUv + vec2(blur * 1.3, 0.0), 0.0, 1.0)).r;
            float g = texture(inputTex, clamp(whipUv, 0.0, 1.0)).g;
            float b = texture(inputTex, clamp(whipUv - vec2(blur * 1.3, 0.0), 0.0, 1.0)).b;
            color = vec4(r, g, b, 1.0) * pc.opacity;
        } else {
            vec2 whipUv = uv + vec2(p, 0.0);
            float r = texture(inputTex, clamp(whipUv + vec2(blur * 1.3, 0.0), 0.0, 1.0)).r;
            float g = texture(inputTex, clamp(whipUv, 0.0, 1.0)).g;
            float b = texture(inputTex, clamp(whipUv - vec2(blur * 1.3, 0.0), 0.0, 1.0)).b;
            color = vec4(r, g, b, 1.0) * pc.opacity;
        }
    // ----------------------------------------------------------------------
    // 117. Page Peel (Vuelta de Página 3D con Sombra y Enrollado)
    // ----------------------------------------------------------------------
    } else if (uFilterType == 117) {
        float pRaw = clamp(uIntensity, 0.0, 1.0);
        float p = pRaw * pRaw * (3.0 - 2.0 * pRaw);
        vec2 peelCenter = vec2(1.0 - p * 1.4, 1.0 - p * 1.4);
        float dist = dot(uv - peelCenter, normalize(vec2(1.0, 1.0)));
        if (uIsIncoming == 1) {
            if (dist < 0.0) discard;
            color = texture(inputTex, uv) * pc.opacity;
        } else {
            float shadow = smoothstep(0.0, 0.15, dist);
            color = texture(inputTex, uv) * pc.opacity * (0.6 + 0.4 * shadow);
        }
    // ----------------------------------------------------------------------
    // 118. Flash Dissolve (Disolución con Destello de Sobreexposición Blanco)
    // ----------------------------------------------------------------------
    } else if (uFilterType == 118) {
        float pRaw = clamp(uIntensity, 0.0, 1.0);
        float flash = sin(pRaw * 3.14159265);
        if (uIsIncoming == 1) {
            color = texture(inputTex, uv) * pc.opacity * pRaw;
            color.rgb += vec3(flash * 0.85, flash * 0.85, flash * 0.9);
            color.rgb = clamp(color.rgb, 0.0, 1.0);
        } else {
            color = texture(inputTex, uv) * pc.opacity;
            color.rgb += vec3(flash * 0.85, flash * 0.85, flash * 0.9);
            color.rgb = clamp(color.rgb, 0.0, 1.0);
        }
    // ----------------------------------------------------------------------
    // 119. Split Curtain (Apertura de Cortina / Puertas Horizontales)
    // ----------------------------------------------------------------------
    } else if (uFilterType == 119) {
        float pRaw = clamp(uIntensity, 0.0, 1.0);
        float p = pRaw * pRaw * (3.0 - 2.0 * pRaw);
        float distCenter = abs(uv.x - 0.5);
        float openDist = p * 0.5;
        float edgeLine = smoothstep(0.015, 0.0, abs(distCenter - openDist)) * 0.35 * sin(pRaw * 3.14159265);
        if (uIsIncoming == 1) {
            if (distCenter > openDist) discard;
            color = texture(inputTex, uv) * pc.opacity;
            color.rgb += vec3(edgeLine);
        } else {
            vec2 doorUv = uv;
            doorUv.x += (uv.x < 0.5 ? -openDist : openDist);
            color = texture(inputTex, clamp(doorUv, 0.0, 1.0)) * pc.opacity;
            color.rgb += vec3(edgeLine * 0.5);
        }
    // ----------------------------------------------------------------------
    // 120. Kaleidoscope Transition (Desdoblamiento Prismático Fractal)
    // ----------------------------------------------------------------------
    } else if (uFilterType == 120) {
        float pRaw = clamp(uIntensity, 0.0, 1.0);
        float p = pRaw * pRaw * (3.0 - 2.0 * pRaw);
        vec2 center = uv - vec2(0.5);
        float radius = length(center);
        float angle = atan(center.y, center.x);
        float segs = 6.0 + floor(sin(pRaw * 3.14159265) * 6.0);
        float segAngle = 6.28318530718 / segs;
        angle += pRaw * 2.0;
        angle = mod(angle, segAngle);
        if (angle > segAngle * 0.5) angle = segAngle - angle;
        vec2 kUv = fract(vec2(cos(angle), sin(angle)) * radius + vec2(0.5));
        if (uIsIncoming == 1) {
            color = texture(inputTex, mix(uv, kUv, 1.0 - p)) * pc.opacity * p;
        } else {
            color = texture(inputTex, mix(uv, kUv, p)) * pc.opacity;
        }
    // ----------------------------------------------------------------------
    // 121. Heart / Shape Iris (Apertura de Corazón Cinemático con Glow)
    // ----------------------------------------------------------------------
    } else if (uFilterType == 121) {
        float pRaw = clamp(uIntensity, 0.0, 1.0);
        float p = pRaw * pRaw * (3.0 - 2.0 * pRaw);
        vec2 hUv = (uv - vec2(0.5, 0.45)) * 1.6;
        float x = hUv.x;
        float y = -hUv.y;
        float heart = (x*x + y*y - 1.0);
        float heartDist = heart*heart*heart - x*x*y*y*y;
        float threshold = (1.0 - p) * 1.5 - 0.2;
        float glow = smoothstep(0.06, 0.0, abs(heartDist - threshold)) * 0.35 * sin(pRaw * 3.14159265);
        if (uIsIncoming == 1) {
            if (heartDist > threshold + 0.03) discard;
            float edge = smoothstep(threshold + 0.03, threshold - 0.03, heartDist);
            color = texture(inputTex, uv) * pc.opacity * edge;
            color.rgb += vec3(glow, glow * 0.4, glow * 0.7);
        } else {
            color = texture(inputTex, uv) * pc.opacity;
            color.rgb += vec3(glow * 0.5, glow * 0.2, glow * 0.35);
        }
    // ----------------------------------------------------------------------
    // 122. Vertigo Zoom (Zoom-in + Fade: el outgoing se aleja mientras el incoming crece)
    // ----------------------------------------------------------------------
    } else if (uFilterType == 122) {
        float pRaw = clamp(uIntensity, 0.0, 1.0);
        float p = pRaw * pRaw * (3.0 - 2.0 * pRaw);
        float radBlur = sin(pRaw * 3.14159265) * 0.018;
        vec2 dir = uv - 0.5;
        if (uIsIncoming == 1) {
            float scale = 0.6 + p * 0.4;
            vec2 zUv = (uv - 0.5) / scale + 0.5;
            if (zUv.x < 0.0 || zUv.x > 1.0 || zUv.y < 0.0 || zUv.y > 1.0) discard;
            vec4 s1 = texture(inputTex, clamp(zUv - dir * radBlur, 0.0, 1.0));
            vec4 s2 = texture(inputTex, clamp(zUv + dir * radBlur, 0.0, 1.0));
            vec4 s0 = texture(inputTex, zUv);
            color = (s0 * 0.5 + s1 * 0.25 + s2 * 0.25) * pc.opacity * p;
        } else {
            float scale = 1.0 + p * 0.5;
            vec2 zUv = (uv - 0.5) / scale + 0.5;
            vec4 s1 = texture(inputTex, clamp(zUv - dir * radBlur, 0.0, 1.0));
            vec4 s2 = texture(inputTex, clamp(zUv + dir * radBlur, 0.0, 1.0));
            vec4 s0 = texture(inputTex, clamp(zUv, 0.0, 1.0));
            color = (s0 * 0.5 + s1 * 0.25 + s2 * 0.25) * pc.opacity;
        }
    // ----------------------------------------------------------------------
    // 123. Mosaic Push (Pixelado dinámico estilo CapCut Mosaic)
    // ----------------------------------------------------------------------
    } else if (uFilterType == 123) {
        float pRaw = clamp(uIntensity, 0.0, 1.0);
        float p = pRaw * pRaw * (3.0 - 2.0 * pRaw);
        float blockSize = mix(2.0, 56.0, sin(pRaw * 3.14159265));
        vec2 pixelUv = floor(uv * blockSize) / blockSize + 0.5 / blockSize;
        if (uIsIncoming == 1) {
            color = texture(inputTex, clamp(pixelUv, 0.0, 1.0)) * pc.opacity * p;
        } else {
            color = texture(inputTex, clamp(pixelUv, 0.0, 1.0)) * pc.opacity;
        }
    // ----------------------------------------------------------------------
    // 124. Star Iris (Apertura en estrella de 5 puntas desde el centro)
    // ----------------------------------------------------------------------
    } else if (uFilterType == 124) {
        float pRaw = clamp(uIntensity, 0.0, 1.0);
        float p = pRaw * pRaw * (3.0 - 2.0 * pRaw);
        const float PI = 3.14159265359;
        vec2 centered = uv - vec2(0.5);
        float angle = atan(centered.y, centered.x);
        float dist = length(centered);
        float starPoints = 5.0;
        float starAngle = mod(angle, 2.0 * PI / starPoints);
        if (starAngle > PI / starPoints) starAngle = 2.0 * PI / starPoints - starAngle;
        float starRadius = cos(PI / starPoints) / cos(starAngle);
        float threshold = p * 0.75 * starRadius;
        float edgeGlow = smoothstep(0.04, 0.0, abs(dist - threshold)) * 0.35 * sin(pRaw * PI);
        if (uIsIncoming == 1) {
            if (dist > threshold + 0.02) discard;
            float alpha = smoothstep(threshold + 0.02, threshold - 0.02, dist);
            color = texture(inputTex, uv) * pc.opacity * alpha;
            color.rgb += vec3(edgeGlow * 1.0, edgeGlow * 0.9, edgeGlow * 0.2);
        } else {
            color = texture(inputTex, uv) * pc.opacity;
            color.rgb += vec3(edgeGlow * 0.5, edgeGlow * 0.45, edgeGlow * 0.1);
        }
    // ----------------------------------------------------------------------
    // 125. Roll (Enrollado horizontal estilo pergamino)
    // ----------------------------------------------------------------------
    } else if (uFilterType == 125) {
        float pRaw = clamp(uIntensity, 0.0, 1.0);
        float p = pRaw * pRaw * (3.0 - 2.0 * pRaw);
        float rollX = 1.0 - p;
        float edgeSheen = smoothstep(0.02, 0.0, abs(uv.x - rollX)) * 0.45 * sin(pRaw * 3.14159265);
        if (uIsIncoming == 1) {
            if (uv.x < rollX) discard;
            color = texture(inputTex, uv) * pc.opacity;
            color.rgb += vec3(edgeSheen);
        } else {
            vec2 rollUv = uv;
            if (uv.x >= rollX) {
                float curl = sin(((uv.x - rollX) / max(p, 0.001)) * 3.14159) * 0.02;
                rollUv.y = clamp(rollUv.y + curl, 0.0, 1.0);
            }
            float shadow = smoothstep(rollX - 0.08, rollX, uv.x);
            color = texture(inputTex, clamp(rollUv, 0.0, 1.0)) * pc.opacity * (0.6 + 0.4 * shadow);
        }
    // ----------------------------------------------------------------------
    // 126. Neon Blaze (Destello de color eléctrico entre clips)
    // ----------------------------------------------------------------------
    } else if (uFilterType == 126) {
        float pRaw = clamp(uIntensity, 0.0, 1.0);
        float neonFlash = sin(pRaw * 3.14159265);
        vec3 neonColor = vec3(0.48 + sin(pRaw * 6.28) * 0.2, 0.1, 0.95 + cos(pRaw * 6.28) * 0.05);
        float glowStrength = neonFlash * neonFlash * 1.2;
        if (uIsIncoming == 1) {
            color = texture(inputTex, uv) * pc.opacity * pRaw;
            color.rgb = clamp(color.rgb + neonColor * glowStrength, 0.0, 1.0);
        } else {
            color = texture(inputTex, uv) * pc.opacity;
            color.rgb = clamp(color.rgb + neonColor * glowStrength, 0.0, 1.0);
        }
    // ----------------------------------------------------------------------
    // 127. Shatter (Fragmentación en bloques con caída por gravedad)
    // ----------------------------------------------------------------------
    } else if (uFilterType == 127) {
        float pRaw = clamp(uIntensity, 0.0, 1.0);
        float p = pRaw * pRaw * (3.0 - 2.0 * pRaw);
        float cells = 12.0;
        vec2 cellId = floor(uv * cells);
        float cellRand = fract(sin(dot(cellId, vec2(127.1, 311.7))) * 43758.5453);
        float cellDelay = cellRand * 0.4;
        float cellP = clamp((p - cellDelay) / 0.6, 0.0, 1.0);
        float fallX = (fract(cellRand * 13.7) - 0.5) * 0.3 * cellP;
        float fallY = cellP * 0.7;
        if (uIsIncoming == 1) {
            color = texture(inputTex, uv) * pc.opacity * p;
        } else {
            vec2 shatterUv = uv - vec2(fallX, fallY);
            if (shatterUv.x < 0.0 || shatterUv.x > 1.0 || shatterUv.y < 0.0 || shatterUv.y > 1.0) discard;
            float alpha = 1.0 - cellP;
            color = texture(inputTex, shatterUv) * pc.opacity * alpha;
        }
    // ----------------------------------------------------------------------
    // 128. Blur Dissolve (Desenfoque radial y fundido suave constante)
    // ----------------------------------------------------------------------
    } else if (uFilterType == 128) {
        float pRaw = clamp(uIntensity, 0.0, 1.0);
        float p = pRaw * pRaw * (3.0 - 2.0 * pRaw);
        float blurAmount = sin(pRaw * 3.14159265) * 0.022;
        vec2 dir = uv - vec2(0.5);
        if (uIsIncoming == 1) {
            vec4 s0 = texture(inputTex, uv);
            vec4 s1 = texture(inputTex, clamp(uv - dir * blurAmount, 0.0, 1.0));
            vec4 s2 = texture(inputTex, clamp(uv + dir * blurAmount, 0.0, 1.0));
            vec4 blurred = (s0 * 0.5 + s1 * 0.25 + s2 * 0.25);
            color = blurred * pc.opacity * p;
        } else {
            vec4 s0 = texture(inputTex, uv);
            vec4 s1 = texture(inputTex, clamp(uv - dir * blurAmount, 0.0, 1.0));
            vec4 s2 = texture(inputTex, clamp(uv + dir * blurAmount, 0.0, 1.0));
            vec4 blurred = (s0 * 0.5 + s1 * 0.25 + s2 * 0.25);
            color = blurred * pc.opacity;
        }
    // ----------------------------------------------------------------------
    // 129. Wave Curtain (Cortina ondulada vertical)
    // ----------------------------------------------------------------------
    } else if (uFilterType == 129) {
        float pRaw = clamp(uIntensity, 0.0, 1.0);
        float p = pRaw * pRaw * (3.0 - 2.0 * pRaw);
        float waveFreq = 8.0;
        float waveAmp = 0.04;
        float waveEdge = p + sin(uv.y * waveFreq * 3.14159265) * waveAmp * sin(pRaw * 3.14159265);
        float edgeGlow = smoothstep(0.03, 0.0, abs(uv.x - waveEdge)) * 0.35 * sin(pRaw * 3.14159265);
        if (uIsIncoming == 1) {
            if (uv.x > waveEdge + 0.02) discard;
            float alpha = smoothstep(waveEdge + 0.02, waveEdge - 0.02, uv.x);
            color = texture(inputTex, uv) * pc.opacity * alpha;
            color.rgb += vec3(edgeGlow * 0.5, edgeGlow * 0.8, edgeGlow);
        } else {
            color = texture(inputTex, uv) * pc.opacity;
            color.rgb += vec3(edgeGlow * 0.25, edgeGlow * 0.4, edgeGlow * 0.5);
        }
    }

    outColor = color;
}
