#version 450
// Color plano del camino. En el pase de stencil la escritura de color está
// desactivada; en el pase de cobertura se pinta el color del relleno/trazo.
layout(location = 0) in vec4 vColor;
layout(location = 0) out vec4 outColor;
void main() { outColor = vColor; }
