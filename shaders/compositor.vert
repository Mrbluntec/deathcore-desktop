#version 450
// Quad real (6 vértices): PiP exige geometría, no triángulo infinito.
// Contain: el source completo es visible, centrado, sin distorsión de aspect
// (como object-fit: contain). El transform del clip se aplica DESPUÉS del fit,
// así PiP/escala/rotación operan sobre el contenido ya encajado.
layout(push_constant) uniform Push {
    mat3 transform;  // std430: stride de columna 16
    float opacity;
    vec2 srcSize;    // dims del frame YA rotadas (swap w/h si rotationDeg 90/270)
    vec2 dstSize;    // dims del destino/render target (px)
    float rotationDeg; // metadata de contenedor: 0/90/180/270
    float is3D;        // 1 = la capa es 3D (su transform es una homografía)
} pc;
layout(location = 0) out vec2 vUv;

void main() {
    // (0,0)(1,0)(0,1) (0,1)(1,0)(1,1) de gl_VertexIndex, sin VB
    // vi:  0   1   2   3   4   5
    vec2 corner = vec2(gl_VertexIndex == 1 || gl_VertexIndex == 4 || gl_VertexIndex == 5 ? 1.0 : 0.0,
                       gl_VertexIndex == 2 || gl_VertexIndex == 3 || gl_VertexIndex == 5 ? 1.0 : 0.0);

    // El buffer decodificado está en orientación "codificada" (sin rotar); la
    // geometría (ndc/fit, abajo) ya usa srcSize visual (post-swap). Para
    // muestrear el texel correcto hay que rotar el UV de vuelta al espacio del
    // buffer real, en sentido inverso a rotationDeg, alrededor del centro.
    float rad = radians(-pc.rotationDeg);
    float c = cos(rad), s = sin(rad);
    vec2 centered = corner - 0.5;
    vec2 rotated = vec2(centered.x * c - centered.y * s,
                        centered.x * s + centered.y * c);
    vUv = rotated + 0.5;

    vec2 ndc = corner * 2.0 - 1.0;

    // contain: escala uniforme = min(dstW/srcW, dstH/srcH), centrado en NDC
    vec2 src = max(pc.srcSize, vec2(1.0));
    vec2 dst = max(pc.dstSize, vec2(1.0));
    float scale = min(dst.x / src.x, dst.y / src.y);
    // El quad NDC ocupa [-1,1] = dst px. Un objeto de src*scale px → en NDC
    // ocupa (src*scale)/dst del rango [-1,1] → factor = scale*src/dst por eje.
    vec2 fit = ndc * vec2(scale * src.x / dst.x,
                          scale * src.y / dst.y);

    if (pc.is3D > 0.5) {
        // La capa 3D: su PLANO (en píxeles del lienzo, con la Y hacia
        // arriba) se proyecta con la homografía ✓. La profundidad (w) va en
        // el w de gl_Position: el hardware divide por ella al rasterizar y
        // la UV se interpola CON perspectiva (si no, la textura se
        // deformaría al girar la capa ✓).
        vec2 local = vec2(fit.x * dst.x * 0.5, -fit.y * dst.y * 0.5);
        vec3 h = pc.transform * vec3(local, 1.0);
        gl_Position = vec4(h.xy, 0.0, h.z);
    } else {
        vec3 t = pc.transform * vec3(fit, 1.0);
        gl_Position = vec4(t.xy, 0.0, 1.0);
    }
}
