precision mediump float;
varying vec4 v_texCoord;
uniform sampler2D u_sampler0;
uniform sampler2D u_sampler1;
uniform sampler2D u_sampler2;
uniform vec4 u_aOpacity;
uniform mat4 u_ccMatrix;
void main() {
   vec4 ccYUV = vec4(0.0, 0.0, 0.0, 1.0);
   vec2 texUV = v_texCoord.xy;
   ccYUV.x = texture2D(u_sampler0, texUV).r;
   ccYUV.y = texture2D(u_sampler1, texUV).r - 0.5;
   ccYUV.z = texture2D(u_sampler2, texUV).r - 0.5;
   vec4 tColor = clamp(u_ccMatrix * ccYUV, 0.0, 1.0);
   tColor *= u_aOpacity.x;
   gl_FragColor = tColor;
}