#version 450
// Bulge — distorsión de domo / lente convexa.
// Los píxeles se desplazan radialmente hacia fuera (bulge > 0) o hacia dentro
// (bulge < 0) desde el centro, creando un efecto tipo "ojo de pez" invertido.
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Push {
    float radius;       // radio de la zona bulge (0.1..1.0)
    float amount;       // intensidad (-3.0 .. 3.0). Positivo = abultar, negativo = hundir
    float centerX;      // eje X del centro (0..1)
    float centerY;      // eje Y del centro (0..1)
} pc;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;

void main() {
    vec2 center = vec2(pc.centerX, pc.centerY);
    vec2 delta = vUv - center;
    float dist = length(delta);
    
    if (dist > pc.radius || dist < 0.0001) {
        outColor = texture(inputTex, vUv);
        return;
    }
    
    // Mapeo radial: el ángulo se mantiene, el radio se deforma.
    vec2 dir = delta / dist;
    float originalAngle = atan(delta.y, delta.x);
    
    // Factor de deformación: más fuerte en el centro, cero en el borde.
    float normalizedDist = dist / pc.radius;
    float factor = pow(1.0 - normalizedDist, 2.0);
    
    // Nuevo radio según la cantidad de bulge.
    float newRadius = dist + pc.amount * dist * factor;
    
    // Coordenadas muestreadas usando el nuevo radio manteniendo el ángulo.
    vec2 sampledUv = center + vec2(cos(originalAngle), sin(originalAngle)) * newRadius;
    outColor = texture(inputTex, clamp(sampledUv, 0.0, 1.0));
}
