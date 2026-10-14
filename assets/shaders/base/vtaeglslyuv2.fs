precision mediump float;
varying vec4 v_texCoord;
uniform sampler2D u_sampler0;
uniform sampler2D u_sampler1;
uniform vec4 u_aOpacity;
uniform mat4 u_ccMatrix;
void main() {
   vec4 ccYUV = vec4(0.0, 0.0, 0.0, 1.0);
   vec2 texUV = v_texCoord.xy;
   ccYUV.x  = texture2D(u_sampler0, texUV).r;
   ccYUV.yz = texture2D(u_sampler1, texUV).ra  - vec2(0.5, 0.5);
   vec4 tColor = clamp(u_ccMatrix * ccYUV, 0.0, 1.0);
   tColor *= u_aOpacity.x;
   gl_FragColor = tColor;
}