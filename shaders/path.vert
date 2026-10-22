#version 450
// Renderizador de caminos: los triángulos llegan en coordenadas de la capa
// (origen en el centro, unidad = píxel). El push constant los lleva a NDC;
// el mismo shader sirve para el relleno y para el trazo (stencil).
layout(location = 0) in vec2 aPos;
layout(push_constant) uniform Push {
    vec2 scale;    // 2/ancho, -2/alto
    vec2 offset;   // desplazamiento en NDC
    vec4 color;    // premultiplicado (solo lo usa el pase de color)
} pc;
layout(location = 0) out vec4 vColor;
void main() {
    gl_Position = vec4(aPos * pc.scale + pc.offset, 0.0, 1.0);
    vColor = pc.color;
}
