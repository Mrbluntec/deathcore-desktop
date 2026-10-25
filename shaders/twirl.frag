#version 450
// Twirl — distorsión en espiral alrededor de un punto central.
// Efecto tipo "embudo": los píxeles giran proporcionalmente a su distancia al
// centro, como si se estuviera retorciento una tela.
layout(set = 0, binding = 0) uniform sampler2D inputTex;
layout(push_constant) uniform Push {
    float strength;       // intensidad del giro (-360..360 grados)
    float radius;         // radio de influencia (0.1..1.0)
    float centerX;        // eje X del centro (0..1)
    float centerY;        // eje Y del centro (0..1)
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
    
    // Factor de rotación: decrece cuadráticamente desde el centro.
    float factor = (1.0 - dist / pc.radius);
    float angle = pc.strength * 3.14159265 / 180.0 * factor * factor;
    
    float ca = cos(angle), sa = sin(angle);
    vec2 rotated = vec2(
        delta.x * ca - delta.y * sa,
        delta.x * sa + delta.y * ca
    );
    
    vec2 sampledUv = center + rotated;
    outColor = texture(inputTex, clamp(sampledUv, 0.0, 1.0));
}
