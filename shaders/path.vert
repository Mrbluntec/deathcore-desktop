#version 450
// Renderizador de caminos: los triángulos llegan en coordenadas de la capa
// (origen en el centro, unidad = píxel). El push constant los lleva a NDC;
// el mismo shader sirve para el relleno y para el trazo (stencil).
//
// El bloque push son OCHO vec4 (128 bytes: lo que Vulkan garantiza en TODA
// máquina ✓): el color, los puntos del degradado y hasta cuatro paradas con
// su alfa llenan el resto (el mismo bloque en path.frag ✓).
layout(location = 0) in vec2 aPos;
layout(push_constant) uniform Push {
    vec4 frame;      // xy = escala (2/ancho, -2/alto), zw = desplazamiento NDC
    vec4 grad;       // xy = p0, zw = p1 (el espacio de los caminos ✓)
    vec4 gmode;      // x = tipo (0 plano, 1 lineal, 2 radial), y = nº paradas,
                     // z = alfa global (la opacidad del draw, que multiplica
                     // al degradado entero ✓), w = reserva
    vec4 stops[4];   // x = posición, yzw = rgb (con el color plano, el hueco
                     // de la primera: x = alfa, yzw = rgb premultiplicado ✓)
    vec4 stopAlpha;  // xyzw = el alfa de cada parada
} pc;
layout(location = 0) out vec2 vPos;
void main() {
    gl_Position = vec4(aPos * pc.frame.xy + pc.frame.zw, 0.0, 1.0);
    vPos = aPos;   // el degradado se calcula en el PUNTO del fragmento ✓
}
