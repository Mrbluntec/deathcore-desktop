#version 450
layout(set=0,binding=0) uniform sampler2D inputTex;
layout(location=0) in vec2 vUv;
layout(location=0) out vec4 outColor;
layout(push_constant) uniform Params {
    float intensity; float time;
    float contrast; float saturation; float exposure; float temperature; float tint; float fade;
    float shadowR; float shadowG; float shadowB;
    float highlightR; float highlightG; float highlightB;
    float vignette; float grain;
} p;
float hash(vec2 v){return fract(sin(dot(v,vec2(127.1,311.7)))*43758.5453);}
void main(){
    vec4 original=texture(inputTex,vUv);
    if(p.intensity<=0.0||original.a<0.00001){outColor=original;return;}
    vec3 rgb=original.rgb/original.a;
    rgb*=exp2(p.exposure);
    rgb*=vec3(1.0+p.temperature*.18+p.tint*.04,1.0-p.tint*.10,1.0-p.temperature*.18+p.tint*.04);
    float luma=dot(rgb,vec3(.2126,.7152,.0722));
    float shadows=1.0-smoothstep(.05,.65,luma),highlights=smoothstep(.35,.95,luma);
    rgb+=vec3(p.shadowR,p.shadowG,p.shadowB)*shadows+vec3(p.highlightR,p.highlightG,p.highlightB)*highlights;
    rgb=(rgb-.18)*p.contrast+.18;
    float y=dot(rgb,vec3(.2126,.7152,.0722));rgb=mix(vec3(y),rgb,p.saturation);
    rgb=rgb*(1.0-p.fade)+vec3(p.fade*.28);
    vec2 pos=vUv*2.0-1.0;rgb*=1.0-p.vignette*smoothstep(.25,1.6,dot(pos,pos));
    float noise=hash(floor(vUv*vec2(textureSize(inputTex,0)))+floor(p.time*24.0))-.5;
    rgb+=vec3(noise*p.grain*.18);
    outColor=vec4(mix(original.rgb,clamp(rgb,0.0,1.0)*original.a,p.intensity),original.a);
}
