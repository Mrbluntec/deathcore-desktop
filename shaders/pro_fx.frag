#version 450
layout(set=0,binding=0) uniform sampler2D inputTex;
layout(location=0) in vec2 vUv;
layout(location=0) out vec4 outColor;
layout(push_constant) uniform Params {float intensity;float time;float mode;float scale;} p;
const float PI=3.14159265359;
vec4 sampleAt(vec2 uv){return texture(inputTex,clamp(uv,vec2(.0001),vec2(.9999)));}
vec3 straight(vec4 c){return c.a>.00001?c.rgb/c.a:vec3(0);}
float lum(vec3 c){return dot(c,vec3(.2126,.7152,.0722));}
float noise(vec2 x){return fract(sin(dot(x,vec2(127.1,311.7)))*43758.5453);}
void main(){
    vec4 src=sampleAt(vUv);if(p.intensity<=0.0){outColor=src;return;}
    vec3 rgb=straight(src);vec3 fx=rgb;float alpha=src.a;int mode=int(p.mode);
    vec2 pixel=1.0/vec2(textureSize(inputTex,0)),uv=vUv;
    if(mode==0){ // ink halftone, with luminance-driven dot radius
        vec2 grid=uv*vec2(100.0,100.0*pixel.x/pixel.y);vec2 cell=fract(grid)-.5;
        float dotMask=1.0-smoothstep(sqrt(max(0.0,1.0-lum(rgb)))*.55-.035,sqrt(max(0.0,1.0-lum(rgb)))*.55+.035,length(cell));fx=vec3(1.0-dotMask);
    }else if(mode==1){float l=lum(rgb);float a=step(.3,abs(sin((uv.x+uv.y)*650.0)));float b=step(.3,abs(sin((uv.x-uv.y)*650.0)));fx=vec3(mix(1.0,a,1.0-smoothstep(.35,.8,l))*mix(1.0,b,1.0-smoothstep(.05,.4,l)));
    }else if(mode==2){fx=vec3(rgb.r<.5?rgb.r*2.0:2.0*(1.0-rgb.r),rgb.g<.5?rgb.g*2.0:2.0*(1.0-rgb.g),rgb.b<.5?rgb.b*2.0:2.0*(1.0-rgb.b));
    }else if(mode==3){fx=floor(rgb*6.0+.5)/6.0;
    }else if(mode==4){vec3 a=straight(sampleAt(uv-pixel*2.0)),b=straight(sampleAt(uv+pixel*2.0));fx=vec3(.5)+vec3(lum(b)-lum(a))*2.5;
    }else if(mode==5){vec4 total=vec4(0);vec2 dir=uv-.5;for(int i=0;i<9;i++)total+=sampleAt(uv-dir*(float(i)-4.0)*.012);total/=9.0;fx=straight(total);alpha=total.a;
    }else if(mode==6||mode==10){float blur=mode==6?smoothstep(.10,.36,abs(uv.y-.5)):smoothstep(.38,.55,uv.x);vec4 total=src*2.0;for(int i=0;i<8;i++){float angle=float(i)*PI/4.0;total+=sampleAt(uv+vec2(cos(angle),sin(angle))*pixel*10.0*blur);}total/=10.0;fx=straight(total);alpha=total.a;
    }else if(mode==7){float zoom=1.0+.10*(.5+.5*sin(p.time*PI*2.0));vec4 c=sampleAt((uv-.5)/zoom+.5);fx=straight(c);alpha=c.a;
    }else if(mode==8){vec4 c=sampleAt(abs(uv*2.0-1.0));fx=straight(c);alpha=c.a;
    }else if(mode==9){vec2 q=uv-.5;float r=dot(q,q);vec4 c=sampleAt(.5+q*(.7+.7*r));fx=straight(c);alpha=c.a;
    }else if(mode==11){vec3 a=straight(sampleAt(uv+vec2(.008,0))),b=straight(sampleAt(uv-vec2(.008,0)));fx=vec3(lum(a),b.g,b.b);
    }else if(mode==12){vec2 center=vec2(.5+.7*sin(p.time*.43),.5+.4*cos(p.time*.31));float light=exp(-dot(uv-center,uv-center)*9.0)*(.4+.2*sin(p.time*.7));fx=1.0-(1.0-rgb)*(1.0-vec3(light,light*.35,light*.08));
    }else if(mode==13){fx*=smoothstep(.105,.11,uv.y)*(1.0-smoothstep(.89,.895,uv.y));
    }else if(mode==14){float border=step(.045,uv.x)*step(uv.x,.955)*step(.025,uv.y)*step(uv.y,.975);fx*=border;float holes=(1.0-step(.025,abs(uv.x-.022)))+(1.0-step(.025,abs(uv.x-.978)));fx+=vec3(.72)*clamp(holes,0.0,1.0)*step(.35,fract(uv.y*18.0))*step(fract(uv.y*18.0),.7)*(1.0-border);
    }else if(mode==15){float n=noise(floor(uv*vec2(textureSize(inputTex,0))));fx=rgb*vec3(.98,.95,.88)*(.93+.1*n)+.035;}
    vec4 processed=vec4(clamp(fx,0.0,1.0)*alpha,alpha);outColor=mix(src,processed,clamp(p.intensity,0.0,1.0));
}
