attribute vec4 a_position;
attribute vec4 a_texCoord;
varying vec4 v_uvCoord0;
varying vec4 v_uvCoord1;
uniform mat4 u_mvpMatrix;
uniform mat4 u_uvMatrix0;
uniform mat4 u_uvMatrix1;
void main() {
    gl_Position = u_mvpMatrix * a_position;
    vec4 texuv = vec4(a_texCoord.xy, 0.0, 1.0);
    v_uvCoord0 = u_uvMatrix0 * texuv;
    v_uvCoord1 = u_uvMatrix1 * texuv;
    v_uvCoord0.zw = a_texCoord.zw;
    v_uvCoord1.zw = a_texCoord.zw;
}