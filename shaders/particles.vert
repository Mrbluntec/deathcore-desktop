#version 450
// PARTÍCULAS · vértice: quad instanciado sin vertex buffers.
//
// 6 vértices por partícula (gl_VertexIndex 0..5, un triángulo-lista de 2
// triángulos) y UNA instancia por partícula (gl_InstanceIndex → SSBO).
// Los datos por partícula los escribe la CPU cada fotograma en un buffer
// de storage (ver render/effects/particles.cpp): la simulación es función
// pura del instante (core/effects/particles.h) y aquí solo se pintan.
//
// El quad gira con el giro de la partícula y se escala a su tamaño, en
// píxeles del lienzo. Y de pantalla hacia ABAJO → NDC Y hacia ARRIBA.
struct Particle {
    vec4 posVel;   // x, y, vx, vy        (posición y velocidad ACTUALES, px)
    vec4 look;     // age01, size, rot, spin   (age01: 0 nace → 1 muere)
    vec4 extra;    // seedF, birthX, birthY, pad2
};
layout(set = 0, binding = 0) readonly buffer Parts {
    Particle parts[];
};

layout(push_constant) uniform Push {
    vec4 meta;   // canvasW, canvasH, shape (0..6), inheritColor (0..1)
    vec4 tint;   // rgb, alpha global (el shader multiplica y premultiplica)
} pc;

layout(location = 0) out vec2 vLocal;   // -1..1 dentro del quad (sin girar)
layout(location = 1) out vec4 vLook;    // age01, size, giro integrado, seedF
layout(location = 2) out vec2 vBirthUv; // UV normalizada del punto de nacimiento en la capa

void main() {
    const vec2 corners[6] = vec2[6](vec2(-1.0, -1.0), vec2(1.0, -1.0), vec2(-1.0, 1.0),
                                    vec2(1.0, -1.0), vec2(1.0, 1.0), vec2(-1.0, 1.0));
    Particle p = parts[gl_InstanceIndex];
    vec2 c = corners[gl_VertexIndex];
    // Giro integrado en el núcleo: rot0 + spin·age01 (el shader no integra).
    float ang = p.look.z + p.extra.x * p.look.w * p.look.x;
    float cs = cos(ang), sn = sin(ang);
    vec2 local = vec2(c.x * cs - c.y * sn, c.x * sn + c.y * cs) * (p.look.y * 0.5);
    // px del lienzo → NDC. En Vulkan el NDC Y crece hacia ABAJO, igual que
    // los píxeles (fullscreen.vert muestrea vUv == ndc/2+0.5 sin flip): no
    // se invierte nada. Un flip aquí pone el emisor del revés (visto en el
    // primer render: emitY 0.2 aparecía a 0.8).
    vec2 ndc = (p.posVel.xy + local) / (0.5 * pc.meta.xy) - 1.0;
    gl_Position = vec4(ndc, 0.0, 1.0);
    vLocal = c;
    vLook = vec4(p.look.x, p.look.y, ang, p.extra.x);
    vBirthUv = p.extra.yz / max(pc.meta.xy, vec2(1.0));
}
