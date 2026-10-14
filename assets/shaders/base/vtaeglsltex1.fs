precision mediump float;
varying vec4 v_texCoord;

#ifdef VTG_TEXEL0_EXTS
uniform samplerExternalOES u_sampler0;
#else
uniform sampler2D u_sampler0;
#endif
uniform vec4 u_aOpacity;
void main() {
    vec4 color0 = texture2D(u_sampler0, v_texCoord.xy);
#if defined(VTG_TEXEL0_RGBX)
    color0.a = 1.0;
#elif defined(VTG_TEXEL0_BGRX)
    color0 = vec4(color0.bgr, 1.0);
#elif defined(VTG_TEXEL0_BGRA)
    color0 = color0.bgra;
#endif
    gl_FragColor = color0 * u_aOpacity.x;
}
