// A filter region mixes processed premultiplied RGBA with the exact pre-filter
// image. It never cuts the alpha of the object itself. Owner-thread GPU only.
bool VisualizerRenderTargets::beginEffectMask(int x,int y,int width,int height,int vw,int vh) {
    auto& p=*m;if(!p.init() || p.effectRegionActive)return false;Restore restore(p.gl);
    const int rx=std::max(0,x),ry=std::max(0,y),w=std::min(x+width,vw)-rx,h=std::min(y+height,vh)-ry;
    if(w<1 || h<1){p.effectRegion={};p.effectRegionActive=true;return true;}
    if(!p.target(p.effectOriginal,w,h) || !p.target(p.effectResult,w,h))return false;
    p.gl.BindFramebuffer(GL_READ_FRAMEBUFFER,restore.state.draw);
    p.gl.ActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_2D,p.effectOriginal.texture);
    glCopyTexSubImage2D(GL_TEXTURE_2D,0,0,0,rx,vh-ry-h,w,h);
    p.effectRegion={{x,y,width,height,rx,ry,w,h,vh}};p.effectRegionActive=true;return true;
}
bool VisualizerRenderTargets::endEffectMask(const viz::LayerMask& mask) {
    auto& p=*m;if(!p.effectRegionActive)return false;p.effectRegionActive=false;
    const auto r=p.effectRegion;if(!r[6] || !r[7])return true;
    Restore restore(p.gl);const int x=r[4],y=r[5],w=r[6],h=r[7],bottom=r[8]-y-h;
    p.gl.BindFramebuffer(GL_READ_FRAMEBUFFER,restore.state.draw);
    p.gl.ActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_2D,p.effectResult.texture);
    glCopyTexSubImage2D(GL_TEXTURE_2D,0,0,0,x,bottom,w,h);
    static const char* fragment=R"GLSL(#version 330 core
in vec3 vUV;out vec4 FragColor;
uniform sampler2D uOriginal,uProcessed;
uniform vec2 uOffset,uScale,uCanvas,uCenter,uSize;
uniform float uAngle,uFeather,uAmount,uInvert;
uniform int uShape;
void main(){
 vec2 uv=vUV.xy;
 vec2 canvas=uOffset+vec2(uv.x,1.-uv.y)*uScale;
 vec2 d=(canvas-uCenter)*uCanvas;
 float c=cos(uAngle),s=sin(uAngle);d=mat2(c,-s,s,c)*d;
 vec2 halfSize=max(vec2(.001),uSize*uCanvas*.5);
 float distanceToEdge=uShape==3?(length(d/halfSize)-1.)*min(halfSize.x,halfSize.y):max(abs(d.x)-halfSize.x,abs(d.y)-halfSize.y);
 float coverage=uFeather>0.?1.-smoothstep(-uFeather*.5,uFeather*.5,distanceToEdge):float(distanceToEdge<=0.);
 coverage=mix(coverage,1.-coverage,uInvert)*uAmount;
 FragColor=mix(texture(uOriginal,uv),texture(uProcessed,uv),coverage);
})GLSL";
    const GLuint shader=p.program(-4500,fragment);if(!shader)return false;
    p.gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER,restore.state.draw);glViewport(x,bottom,w,h);glDisable(GL_SCISSOR_TEST);p.gl.UseProgram(shader);
    p.sampler(shader,"uOriginal",0,p.effectOriginal.texture);p.sampler(shader,"uProcessed",1,p.effectResult.texture);
    p.gl.Uniform2f(p.location(shader,"uOffset"),float(x-r[0])/std::max(1,r[2]),float(y-r[1])/std::max(1,r[3]));
    p.gl.Uniform2f(p.location(shader,"uScale"),float(w)/std::max(1,r[2]),float(h)/std::max(1,r[3]));
    p.gl.Uniform2f(p.location(shader,"uCanvas"),float(r[2]),float(r[3]));
    p.gl.Uniform2f(p.location(shader,"uCenter"),mask.centerX,mask.centerY);p.gl.Uniform2f(p.location(shader,"uSize"),mask.width,mask.height);
    p.uniform(shader,"uAngle",mask.rotation*.01745329252f);p.uniform(shader,"uFeather",mask.feather);
    p.uniform(shader,"uAmount",std::clamp(mask.amount,0.f,1.f));p.uniform(shader,"uInvert",mask.inverted?1.f:0.f);
    p.gl.Uniform1i(p.location(shader,"uShape"),mask.mode);p.draw();return true;
}
