attribute vec4 a_position;
attribute vec4 a_texCoord;
varying vec4 v_texCoord;
uniform mat4 u_mvpMatrix;
uniform mat4 u_uvMatrix0;
void main() {
    gl_Position = u_mvpMatrix * a_position;
    v_texCoord = u_uvMatrix0 * vec4(a_texCoord.xy, 0.0, 1.0);
    v_texCoord.zw = a_texCoord.zw;
}
