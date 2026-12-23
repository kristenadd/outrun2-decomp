#include "gl_d3d9.hpp"
#include "pc_gl_shaders.hpp"
#include "platform/texture_pack.hpp"
#include "gl_stream.hpp"
#include <algorithm>
#include <set>
#include <sstream>
#include <fstream>
#include <chrono>
#include <array>
#include <cstdlib>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <stdexcept>
namespace outrun::ps5_runtime {
using namespace platform::d3d9;
namespace {
constexpr unsigned KTexture=5,KSurface=6;
struct UberVs {std::string header,main;std::vector<std::string> blobs;};
// An uber shader cut into header, one function per blob (fN, id N, in order) and main.
UberVs split_uber(const std::string& text){
    UberVs r;
    const auto first=text.find("\nvoid f0(){");const auto run=text.find("\nvoid run(int id)");const auto main=text.find("\nvoid main(){");
    if(first==std::string::npos||run==std::string::npos||main==std::string::npos)throw std::runtime_error("uber shader layout");
    r.header=text.substr(0,first+1);r.main=text.substr(main+1);
    for(std::size_t at=first;at<run;){
        const auto next=text.find("\nvoid f",at+1);const auto end=next<run?next:run;
        const auto body=text.substr(at+1,end-at);
        if(std::atoi(body.c_str()+6)!=int(r.blobs.size()))throw std::runtime_error("uber shader blob order");
        r.blobs.push_back(body);at=end;
    }
    return r;
}
// The pixel program's GLSL: the uber shader's header and main with only this program's blobs,
// called in order (material, constants and textures stay dynamic). The whole uber shader with its
// dispatch switch took the Mali about 1.2 s per program; a shader of a few blobs compiles quickly.
std::string pixel_source_for(unsigned kind,const std::vector<std::uint32_t>& blobs){
    if(blobs.size()>16)throw std::runtime_error("PS program exceeds 16 blobs");
    static const UberVs ps11=split_uber(gl_shaders::ps11),ps14=split_uber(gl_shaders::ps14);
    const auto& u=kind==1?ps11:ps14;
    std::string source=u.header,direct;std::vector<bool> used(u.blobs.size());
    for(auto b:blobs){if(b>=u.blobs.size())throw std::runtime_error("pixel program blob "+std::to_string(b)+" not in the uber shader");
        if(!used[b]){source+=u.blobs[b];used[b]=true;}direct+="f"+std::to_string(b)+"();";}
    std::string main=u.main;
    const auto dispatch=main.find("    if(program[0].x>=0)run(");if(dispatch==std::string::npos)throw std::runtime_error("pixel uber shader dispatch");
    main.replace(dispatch,main.find('\n',dispatch)-dispatch,"    "+direct);
    return source+main;
}
// A program as a line of the precompile list (shader_list.txt): n (vertex program on the GPU) with
// its blobs, or c (CPU vertices); then ffp, or p11 / p14 with the pixel program's blobs.
std::string blob_list(const std::vector<std::uint32_t>& b){std::string s;for(auto v:b){if(!s.empty())s+='.';s+=std::to_string(v);}return s;}
std::string vertex(bool ffp){
    std::string s="#version 450\nlayout(location=0) in vec4 p;layout(location=1) in vec4 d0;layout(location=2) in vec4 d1;\n";
    for(unsigned k=0;k<8;++k)s+="layout(location="+std::to_string(3+k)+") in vec4 t"+std::to_string(k)+";\n";
    s+="layout(location=11) in float fog;layout(location=0) out vec4 od0;layout(location=1) out vec4 od1;\n";
    for(unsigned k=0;k<(ffp?4u:8u);++k)s+="layout(location="+std::to_string(2+k)+") out vec4 ot"+std::to_string(k)+";\n";
    #ifdef OR2_GLES
    // No glClipControl in GLES: D3D's top-left origin by negating y (the rows land as with
    // GL_UPPER_LEFT, front faces turn CCW) and its 0..1 depth by z' = 2z - w.
    s+="layout(location="+std::to_string(ffp?6:10)+") out float ofog;void main(){gl_Position=vec4(p.x,-p.y,2.0*p.z-p.w,p.w);od0=d0;od1=d1;ofog=fog;";
#else
    s+="layout(location="+std::to_string(ffp?6:10)+") out float ofog;void main(){gl_Position=p;od0=d0;od1=d1;ofog=fog;";
#endif
    for(unsigned k=0;k<(ffp?4u:8u);++k)s+="ot"+std::to_string(k)+"=t"+std::to_string(k)+";";
    return s+"}\n";
}
GLenum comparison(unsigned f){return GL_NEVER+std::clamp(f,1u,8u)-1u;}
GLenum stencil_op(unsigned v){const GLenum ops[]{GL_KEEP,GL_KEEP,GL_ZERO,GL_REPLACE,GL_INCR,GL_DECR,GL_INVERT,GL_INCR_WRAP,GL_DECR_WRAP};return ops[std::min(v,8u)];}
GLenum blend_factor(unsigned v){const GLenum factors[]{GL_ONE,GL_ZERO,GL_ONE,GL_SRC_COLOR,GL_ONE_MINUS_SRC_COLOR,GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA,GL_DST_ALPHA,GL_ONE_MINUS_DST_ALPHA,GL_DST_COLOR,GL_ONE_MINUS_DST_COLOR,GL_SRC_ALPHA_SATURATE};return factors[std::min(v,11u)];}
GLenum blend_op(unsigned v){const GLenum ops[]{GL_FUNC_ADD,GL_FUNC_ADD,GL_FUNC_SUBTRACT,GL_FUNC_REVERSE_SUBTRACT,GL_MIN,GL_MAX};return ops[std::min(v,5u)];}
#ifdef GL_MIRROR_CLAMP_TO_EDGE
GLenum address(unsigned v){return v==2?GL_MIRRORED_REPEAT:v==3?GL_CLAMP_TO_EDGE:v==4?GL_CLAMP_TO_BORDER:v==5?GL_MIRROR_CLAMP_TO_EDGE:GL_REPEAT;}
#else   // GLES 3.2: no mirror-once mode (D3DTADDRESS_MIRRORONCE): mirrored repeat is the nearest
GLenum address(unsigned v){return v==2||v==5?GL_MIRRORED_REPEAT:v==3?GL_CLAMP_TO_EDGE:v==4?GL_CLAMP_TO_BORDER:GL_REPEAT;}
#endif
// Port post-process (not original code): switch/shaders/fxaa_fsh.glsl over the
// whole back buffer before the 2D layer (full-screen triangle, no vertex buffer).
constexpr const char* FxaaVertex="#version 450\nvoid main(){vec2 p=vec2(float((gl_VertexID<<1)&2),float(gl_VertexID&2));gl_Position=vec4(p*2.0-1.0,0.0,1.0);}\n";
constexpr const char* FxaaFragment=R"(#version 450
layout(location=0) out vec4 outColor;
layout(binding=0) uniform sampler2D scene;
vec4 at(vec2 q){vec2 size=vec2(textureSize(scene,0));q=clamp(q,vec2(0.5),size-0.5);return textureLod(scene,q/size,0.0);}
float luma(vec3 c){return dot(c,vec3(0.299,0.587,0.114));}
void main(){
    vec2 q=gl_FragCoord.xy;
    vec4 cM=at(q);
    float lNW=luma(at(q+vec2(-1.0,-1.0)).rgb),lNE=luma(at(q+vec2(1.0,-1.0)).rgb);
    float lSW=luma(at(q+vec2(-1.0,1.0)).rgb),lSE=luma(at(q+vec2(1.0,1.0)).rgb);
    float lM=luma(cM.rgb);
    float lMin=min(lM,min(min(lNW,lNE),min(lSW,lSE)));
    float lMax=max(lM,max(max(lNW,lNE),max(lSW,lSE)));
    vec2 dir=vec2(-((lNW+lNE)-(lSW+lSE)),(lNW+lSW)-(lNE+lSE));
    float reduce=max((lNW+lNE+lSW+lSE)*(0.25/8.0),1.0/128.0);
    float rcpMin=1.0/(min(abs(dir.x),abs(dir.y))+reduce);
    dir=clamp(dir*rcpMin,vec2(-8.0),vec2(8.0));
    vec3 a=0.5*(at(q+dir*(1.0/3.0-0.5)).rgb+at(q+dir*(2.0/3.0-0.5)).rgb);
    vec3 b=a*0.5+0.25*(at(q+dir*-0.5).rgb+at(q+dir*0.5).rgb);
    float lB=luma(b);
    vec3 aa=(lB<lMin||lB>lMax)?a:b;
    outColor=vec4((lMax-lMin<max(0.0312,lMax*0.125))?cM.rgb:aa,cM.a);
}
)";
}
GlD3D9Device::GlD3D9Device(unsigned w,unsigned h,bool frame_queries):PcSoftD3D9Device(w,h),frame_queries_(frame_queries){
    programs_[0]=gl_program(vertex(true),gl_shaders::ffp);
    glGenVertexArrays(1,&vao_);glGenBuffers(1,&vbo_);glGenVertexArrays(1,&native_vao_);
    glGenSamplers(6,samplers_);
    if(frame_queries_){glGenQueries(1,&query_);glGenQueries(1,&timer_);}
    glGenFramebuffers(1,&framebuffer_);glGenTextures(1,&back_texture_);glGenRenderbuffers(1,&back_depth_);
    allocate_back(w,h);
    fxaa_program_=gl_program(FxaaVertex,FxaaFragment);glGenVertexArrays(1,&fxaa_vao_);
    const unsigned char black[4]{0,0,0,0};glGenTextures(1,&dummy2d_);glBindTexture(GL_TEXTURE_2D,dummy2d_);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,1,1,0,GL_RGBA,GL_UNSIGNED_BYTE,black);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
    glGenTextures(1,&dummycube_);glBindTexture(GL_TEXTURE_CUBE_MAP,dummycube_);
    for(unsigned face=0;face<6;++face)glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X+face,0,GL_RGBA8,1,1,0,GL_RGBA,GL_UNSIGNED_BYTE,black);
    glTexParameteri(GL_TEXTURE_CUBE_MAP,GL_TEXTURE_MIN_FILTER,GL_NEAREST);glTexParameteri(GL_TEXTURE_CUBE_MAP,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
    bind_target();gl_require("D3D9 GPU initialization");
}
GlD3D9Device::~GlD3D9Device(){
#ifndef OR2_GLES
    if(query_live_){glEndQuery(GL_SAMPLES_PASSED);glEndQuery(GL_TIME_ELAPSED);}
#endif
    for(auto& [_,t]:textures_gl_)glDeleteTextures(1,&t.id);for(auto& [_,d]:depth_gl_)glDeleteRenderbuffers(1,&d);
    for(auto p:programs_)glDeleteProgram(p);glDeleteVertexArrays(1,&native_vao_);
    for(auto& [_,b]:buffers_gl_)if(b.id)glDeleteBuffers(1,&b.id);for(const auto& [_,p]:program_pool_)glDeleteProgram(p);glDeleteBuffers(1,&vbo_);if(ibo_)glDeleteBuffers(1,&ibo_);glDeleteVertexArrays(1,&vao_);glDeleteQueries(1,&query_);
    glDeleteFramebuffers(1,&framebuffer_);glDeleteTextures(1,&back_texture_);glDeleteRenderbuffers(1,&back_depth_);
    glDeleteTextures(1,&dummy2d_);glDeleteTextures(1,&dummycube_);
    glDeleteSamplers(6,samplers_);
    glDeleteProgram(fxaa_program_);glDeleteVertexArrays(1,&fxaa_vao_);if(fxaa_copy_)glDeleteTextures(1,&fxaa_copy_);
    if(msaa_fbo_){glDeleteFramebuffers(1,&msaa_fbo_);glDeleteRenderbuffers(1,&msaa_colour_);glDeleteRenderbuffers(1,&msaa_depth_);}
    glDeleteQueries(1,&timer_);
}
void GlD3D9Device::allocate_back(unsigned w,unsigned h){
    if(!w||!h||w>16384||h>16384)throw std::runtime_error("invalid GPU back buffer size");
    invalidate_cache();
    glBindTexture(GL_TEXTURE_2D,back_texture_);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,int(w),int(h),0,GL_RGBA,GL_UNSIGNED_BYTE,nullptr);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    glBindRenderbuffer(GL_RENDERBUFFER,back_depth_);glRenderbufferStorage(GL_RENDERBUFFER,GL_DEPTH24_STENCIL8,int(w),int(h));
    back_w_=w;back_h_=h;gl_require("GPU back buffer");
}
void GlD3D9Device::resize_back_buffer(unsigned w,unsigned h){if(w!=back_w_||h!=back_h_)allocate_back(w,h);}
void GlD3D9Device::finish_scene(){
    if(scene_finished_||count_only||colour_target_!=BackBuffer)return;
    if(msaa_live_){   // resolve into the back buffer, whose depth/stencil is cleared for the 2D layer
        msaa_live_=false;scene_finished_=true;bind_target();
        glBindFramebuffer(GL_READ_FRAMEBUFFER,msaa_fbo_);
        glBlitFramebuffer(0,0,int(back_w_),int(back_h_),0,0,int(back_w_),int(back_h_),GL_COLOR_BUFFER_BIT,GL_NEAREST);
        glBindFramebuffer(GL_FRAMEBUFFER,framebuffer_);
        glDisable(GL_SCISSOR_TEST);glDepthMask(GL_TRUE);glStencilMask(0xff);glClearDepthf(1.0f);glClearStencil(0);
        glClear(GL_DEPTH_BUFFER_BIT|GL_STENCIL_BUFFER_BIT);
        ++msaa_resolves;gl_require("MSAA resolve");invalidate_cache();return;
    }
    if(!fxaa_)return;
    scene_finished_=true;
    if(!fxaa_copy_||fxaa_copy_w_!=back_w_||fxaa_copy_h_!=back_h_){
        if(!fxaa_copy_)glGenTextures(1,&fxaa_copy_);
        glBindTexture(GL_TEXTURE_2D,fxaa_copy_);glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,int(back_w_),int(back_h_),0,GL_RGBA,GL_UNSIGNED_BYTE,nullptr);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,0);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        fxaa_copy_w_=back_w_;fxaa_copy_h_=back_h_;
    }
    glCopyImageSubData(back_texture_,GL_TEXTURE_2D,0,0,0,0,fxaa_copy_,GL_TEXTURE_2D,0,0,0,0,int(back_w_),int(back_h_),1);
    bind_target();
    glDisable(GL_SCISSOR_TEST);glDisable(GL_DEPTH_TEST);glDisable(GL_STENCIL_TEST);glDisable(GL_BLEND);glDisable(GL_CULL_FACE);glDisable(GL_POLYGON_OFFSET_FILL);
    glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);glViewport(0,0,int(back_w_),int(back_h_));
    glUseProgram(fxaa_program_);glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_2D,fxaa_copy_);glBindSampler(0,0);
    glBindVertexArray(fxaa_vao_);glDrawArrays(GL_TRIANGLES,0,3);
    ++fxaa_passes;gl_require("FXAA");invalidate_cache();
}
void GlD3D9Device::begin_frame(){
    invalidate_cache();   // the display drew with GL since the last frame
    ring_begin_frame();
    scene_finished_=false;msaa_live_=msaa_>1&&!count_only;
    if(msaa_live_){   // (re)allocated for a new sample count or back buffer size
        GLint w=0,h=0;
        if(msaa_fbo_){glBindRenderbuffer(GL_RENDERBUFFER,msaa_colour_);glGetRenderbufferParameteriv(GL_RENDERBUFFER,GL_RENDERBUFFER_WIDTH,&w);glGetRenderbufferParameteriv(GL_RENDERBUFFER,GL_RENDERBUFFER_HEIGHT,&h);}
        if(!msaa_fbo_||msaa_samples_!=msaa_||unsigned(w)!=back_w_||unsigned(h)!=back_h_){
            if(!msaa_fbo_){glGenFramebuffers(1,&msaa_fbo_);glGenRenderbuffers(1,&msaa_colour_);glGenRenderbuffers(1,&msaa_depth_);}
            glBindRenderbuffer(GL_RENDERBUFFER,msaa_colour_);glRenderbufferStorageMultisample(GL_RENDERBUFFER,int(msaa_),GL_RGBA8,int(back_w_),int(back_h_));
            glBindRenderbuffer(GL_RENDERBUFFER,msaa_depth_);glRenderbufferStorageMultisample(GL_RENDERBUFFER,int(msaa_),GL_DEPTH24_STENCIL8,int(back_w_),int(back_h_));
            glBindFramebuffer(GL_FRAMEBUFFER,msaa_fbo_);
            glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_RENDERBUFFER,msaa_colour_);
            glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_DEPTH_STENCIL_ATTACHMENT,GL_RENDERBUFFER,msaa_depth_);
            if(glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE)throw std::runtime_error("MSAA render target incomplete");
            msaa_samples_=msaa_;gl_require("MSAA targets");
        }
    }
    // Frame-wide sample counting is a desktop pixel-test diagnostic. On PS5 it
    // allocates an occlusion buffer per draw, and the SDK timer measures CPU wall
    // time with submission drains rather than hardware GPU timestamps.
#ifndef OR2_GLES   // GLES has no sample-count or timer queries (frame_queries is off there)
    if(!count_only&&frame_queries_){glBeginQuery(GL_SAMPLES_PASSED,query_);glBeginQuery(GL_TIME_ELAPSED,timer_);query_live_=true;}
#endif
}
void GlD3D9Device::end_frame(){
    ring_end_frame();
    {static const bool trace=std::getenv("OR2_TRACE")!=nullptr;static unsigned frames=0;
     if(trace&&++frames%300u==0u)std::fprintf(stderr,"[gl] frame %u: draws gpu-vertex %llu cpu-vertex %llu, uniforms uploaded %llu reused %llu, ring overflows %llu, state calls skipped %llu\n",frames,
        (unsigned long long)native_draws,(unsigned long long)cpu_vertex_draws,(unsigned long long)uniform_uploads,(unsigned long long)uniform_reuses,0ull,
        (unsigned long long)state_calls_skipped);}
    if(msaa_live_){const auto target=colour_target_;colour_target_=BackBuffer;finish_scene();colour_target_=target;}   // no 2D layer this frame
#ifndef OR2_GLES
    if(query_live_){glEndQuery(GL_SAMPLES_PASSED);glEndQuery(GL_TIME_ELAPSED);query_live_=false;GLuint64 passed=0;glGetQueryObjectui64v(query_,GL_QUERY_RESULT,&passed);pixels_shaded+=passed;glGetQueryObjectui64v(timer_,GL_QUERY_RESULT,&gpu_ns_);}
#endif
    gl_require("D3D9 GPU frame");
}
bool GlD3D9Device::supports_astc()const{
#ifdef OR2_GLES
    static const bool astc=[]{
        GLint n=0;glGetIntegerv(GL_NUM_EXTENSIONS,&n);
        for(GLint i=0;i<n;++i){const auto* e=reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS,GLuint(i)));
            if(e&&std::strcmp(e,"GL_KHR_texture_compression_astc_ldr")==0)return true;}
        return false;}();
    return astc;
#else
    return false;
#endif
}
unsigned GlD3D9Device::texture(std::uint32_t handle){
    auto* o=object(handle);if(!o||o->kind!=KTexture)return 0;
    if(auto it=textures_gl_.find(handle);it!=textures_gl_.end())return it->second.id;
    Texture t{};t.target=o->texture.cube?GL_TEXTURE_CUBE_MAP:GL_TEXTURE_2D;glGenTextures(1,&t.id);glBindTexture(t.target,t.id);glPixelStorei(GL_UNPACK_ALIGNMENT,1);
    cache_.texture.fill(0);   // bound on the active unit directly
    if(!o->astc.empty()){   // ASTC pack texture: the blocks as they are; the CPU copy goes once uploaded
        const auto format=platform::astc_gl_format(o->astc_block,o->astc_block);
        for(unsigned face=0;face<o->astc.size();++face)for(unsigned level=0;level<o->astc[face].size()&&level<o->texture.levels;++level){
            const auto& size=o->texture.faces[face][level];const auto& blocks=o->astc[face][level];
            glCompressedTexImage2D(o->texture.cube?GL_TEXTURE_CUBE_MAP_POSITIVE_X+face:GL_TEXTURE_2D,int(level),format,int(size.width),int(size.height),0,GLsizei(blocks.size()),blocks.data());
        }
        std::vector<std::vector<std::vector<std::uint8_t>>>().swap(o->astc);
        glTexParameteri(t.target,GL_TEXTURE_MAX_LEVEL,int(o->texture.levels)-1);glTexParameteri(t.target,GL_TEXTURE_MIN_FILTER,GL_LINEAR);glTexParameteri(t.target,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
        textures_gl_[handle]=t;gl_require("ASTC texture upload");return t.id;
    }
    for(unsigned face=0;face<o->rgba.size();++face)for(unsigned level=0;level<o->rgba[face].size();++level){
        const auto& size=o->texture.faces[face][level];const auto& rgba=o->rgba[face][level];
        glTexImage2D(o->texture.cube?GL_TEXTURE_CUBE_MAP_POSITIVE_X+face:GL_TEXTURE_2D,int(level),GL_RGBA8,int(size.width),int(size.height),0,GL_RGBA,GL_UNSIGNED_BYTE,rgba.empty()?nullptr:rgba.data());
    }
    glTexParameteri(t.target,GL_TEXTURE_MAX_LEVEL,int(o->texture.levels)-1);glTexParameteri(t.target,GL_TEXTURE_MIN_FILTER,GL_LINEAR);glTexParameteri(t.target,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    if(o->gpu_only)std::vector<std::vector<std::vector<std::uint8_t>>>().swap(o->rgba);   // a replacement: never read back
    textures_gl_[handle]=t;gl_require("D3D9 texture upload");return t.id;
}
std::size_t GlD3D9Device::warm(std::uint32_t handle){
#ifdef OR2_GLES
    auto* o=object(handle);if(!o)return 0;
    std::size_t bytes=0;
    if(o->kind==KTexture){
        if(textures_gl_.count(handle))return 0;
        for(const auto& f:o->astc)for(const auto& l:f)bytes+=l.size();
        for(const auto& f:o->rgba)for(const auto& l:f)bytes+=l.size();
        if(bytes)texture(handle);
    }else if(!o->bytes.empty()){
        const auto it=buffers_gl_.find(handle);
        if(it!=buffers_gl_.end()&&!it->second.dirty&&it->second.size==o->bytes.size())return 0;
        gl_buffer(handle,GL_ARRAY_BUFFER);bytes=o->bytes.size();   // (an index buffer too: no vertex array touched)
    }
    return bytes;
#else
    (void)handle;return 0;
#endif
}
unsigned GlD3D9Device::depth(std::uint32_t handle){
    if(handle==DepthBuffer)return back_depth_;if(!handle)return 0;
    if(auto it=depth_gl_.find(handle);it!=depth_gl_.end())return it->second;
    auto* o=object(handle);if(!o||o->kind!=KSurface||o->parent)throw std::runtime_error("invalid GPU depth surface");
    unsigned id=0;glGenRenderbuffers(1,&id);glBindRenderbuffer(GL_RENDERBUFFER,id);glRenderbufferStorage(GL_RENDERBUFFER,GL_DEPTH24_STENCIL8,int(o->width),int(o->height));
    depth_gl_[handle]=id;return id;
}
// ---- GL state cache (cache_): each setter skips the call when that value is already set ----
namespace {
enum StateBit : unsigned {SbViewport,SbScissor,SbDepthRange,SbOffset,SbFront,SbCull,SbDepthFunc,SbDepthMask,SbStencilFunc,SbStencilMask,
    SbStencilOp,SbColourMask,SbBlendFunc,SbBlendEq,SbProgram,SbVao,SbArrayBuffer,SbElementBuffer,SbTarget,SbActiveUnit,SbCaps,SbCount=SbCaps+6};
static_assert(SbCount<=64,"state bits");
}
#define OR2_CACHED(bit,field,value,call) do{const auto want_=value;const auto bit_=std::uint64_t(1)<<(bit); \
    if((cache_.known&bit_)&&std::memcmp(&cache_.field,&want_,sizeof want_)==0){++state_calls_skipped;break;} \
    cache_.field=want_;cache_.known|=bit_;call;}while(0)
void GlD3D9Device::cached_use_program(unsigned p){OR2_CACHED(SbProgram,program,p,glUseProgram(p));}
void GlD3D9Device::cached_vao(unsigned v){
    OR2_CACHED(SbVao,vao,v,(glBindVertexArray(v),cache_.known&=~(std::uint64_t(1)<<SbElementBuffer)));}   // the element buffer is VAO state
void GlD3D9Device::cached_buffer(unsigned target,unsigned id){
    if(target==GL_ELEMENT_ARRAY_BUFFER)OR2_CACHED(SbElementBuffer,element_buffer,id,glBindBuffer(target,id));
    else if(target==GL_ARRAY_BUFFER)OR2_CACHED(SbArrayBuffer,array_buffer,id,glBindBuffer(target,id));
    else glBindBuffer(target,id);
}
void GlD3D9Device::cached_active_unit(unsigned unit){OR2_CACHED(SbActiveUnit,active_unit,unit,glActiveTexture(GL_TEXTURE0+unit));}
void GlD3D9Device::cached_texture(unsigned unit,unsigned target,unsigned id){
    // texture[] holds 0 for "unknown" (ids are never 0 here: dummies stand in for no texture).
    if(cache_.texture[unit]==id){++state_calls_skipped;return;}
    cached_active_unit(unit);glBindTexture(target,id);cache_.texture[unit]=id;
}
void GlD3D9Device::bind_target(){
    if(colour_target_==BackBuffer&&msaa_live_){   // the multisampled scene (its own depth/stencil)
        if(depth_target_!=DepthBuffer&&depth_target_)throw std::runtime_error("MSAA scene with a separate depth surface");
        const std::array<unsigned,5> want{msaa_fbo_,0,0,0,0};OR2_CACHED(SbTarget,target,want,glBindFramebuffer(GL_FRAMEBUFFER,msaa_fbo_));return;
    }
    unsigned colour=back_texture_,colour_target=GL_TEXTURE_2D,level=0;
    if(colour_target_!=BackBuffer){auto* s=object(colour_target_);if(!s||!s->parent)throw std::runtime_error("invalid GPU colour surface");
        auto* parent=object(s->parent);if(!parent)throw std::runtime_error("GPU surface has no parent");
        colour=texture(s->parent);colour_target=parent->texture.cube?GL_TEXTURE_CUBE_MAP_POSITIVE_X+s->face:GL_TEXTURE_2D;level=s->level;}
    const auto depth_id=depth(depth_target_);
    // The same attachments as the last draw: nothing to bind or check (glCheckFramebufferStatus is costly per draw).
    const std::array<unsigned,5> want{framebuffer_,colour,colour_target,level,depth_id};
    OR2_CACHED(SbTarget,target,want,(
        glBindFramebuffer(GL_FRAMEBUFFER,framebuffer_),
        glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,colour_target,colour,int(level)),
        glFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_DEPTH_STENCIL_ATTACHMENT,GL_RENDERBUFFER,depth_id),
        glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE?throw std::runtime_error("GPU render target incomplete"):void()));
}
void GlD3D9Device::set_render_target(std::uint32_t index,std::uint32_t handle){PcSoftD3D9Device::set_render_target(index,handle);/* attachments bound once both surfaces agree */}
void GlD3D9Device::set_depth_stencil_surface(std::uint32_t handle){PcSoftD3D9Device::set_depth_stencil_surface(handle);}
void GlD3D9Device::release(std::uint32_t handle){
    const auto* was=object(handle);const bool shader=was&&(was->kind==3||was->kind==4);
    PcSoftD3D9Device::release(handle);if(object(handle))return;
    index_ranges_.erase(handle);
    if(auto it=textures_gl_.find(handle);it!=textures_gl_.end()){glDeleteTextures(1,&it->second.id);textures_gl_.erase(it);}
    if(auto it=depth_gl_.find(handle);it!=depth_gl_.end()){glDeleteRenderbuffers(1,&it->second);depth_gl_.erase(it);}
    if(auto it=shader_programs_.find(handle);it!=shader_programs_.end())shader_programs_.erase(it);
    if(auto it=buffers_gl_.find(handle);it!=buffers_gl_.end()){if(it->second.id)glDeleteBuffers(1,&it->second.id);buffers_gl_.erase(it);}
    ps_sources_.erase(handle);
    if(shader)for(auto it=native_programs_.begin();it!=native_programs_.end();)
        if(std::uint32_t(it->first>>32)==handle||std::uint32_t(it->first)==handle)it=native_programs_.erase(it);else ++it;
}
void GlD3D9Device::unlock_rect(std::uint32_t handle){
    auto* s=object(handle);const auto parent=s?s->parent:0;PcSoftD3D9Device::unlock_rect(handle);
    if(!parent||!textures_gl_.count(parent))return;
    s=object(handle);auto* p=object(parent);auto& t=textures_gl_.at(parent);glBindTexture(t.target,t.id);cache_.texture.fill(0);
    glTexSubImage2D(p->texture.cube?GL_TEXTURE_CUBE_MAP_POSITIVE_X+s->face:GL_TEXTURE_2D,int(s->level),0,0,int(s->width),int(s->height),GL_RGBA,GL_UNSIGNED_BYTE,p->rgba[s->face][s->level].data());
    gl_require("D3D9 surface unlock");
}
void GlD3D9Device::clear(std::uint32_t flags,std::uint32_t colour,float z,std::uint32_t stencil){
    if(count_only)return;bind_target();glDisable(GL_SCISSOR_TEST);glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);glDepthMask(GL_TRUE);glStencilMask(0xff);
    glClearColor(float((colour>>16)&255)/255,float((colour>>8)&255)/255,float(colour&255)/255,float(colour>>24)/255);glClearDepthf(z);glClearStencil(int(stencil));
    glClear((flags&1?GL_COLOR_BUFFER_BIT:0)|(flags&2?GL_DEPTH_BUFFER_BIT:0)|(flags&4?GL_STENCIL_BUFFER_BIT:0));gl_require("D3D9 clear");
    const auto target=cache_.target;const bool target_known=cache_.known&(std::uint64_t(1)<<SbTarget);
    invalidate_cache();if(target_known){cache_.target=target;cache_.known|=std::uint64_t(1)<<SbTarget;}   // masks / scissor set directly above
}
GlD3D9Device::Vertex GlD3D9Device::gpu_vertex(const Vertex& source)const{
    auto v=source;
    if(pretransformed_){const float w=1.f/v.pos[3];v.pos[0]=(2*(v.pos[0]+.5f-soft_viewport_.x)/soft_viewport_.w-1)*w;
        v.pos[1]=(1-2*(v.pos[1]+.5f-soft_viewport_.y)/soft_viewport_.h)*w;v.pos[2]=v.pos[2]*w;v.pos[3]=w;}
    else{v.pos[0]+=v.pos[3]/soft_viewport_.w;v.pos[1]-=v.pos[3]/soft_viewport_.h;}
    return v;
}
void GlD3D9Device::raster(const Vertex* vertices,unsigned count){
    if(count<3)return;
    batch_rhw_=pretransformed_;
    for(unsigned k=1;k+1<count;++k){batch_.push_back(gpu_vertex(vertices[0]));batch_.push_back(gpu_vertex(vertices[k]));batch_.push_back(gpu_vertex(vertices[k+1]));++triangles_drawn;}
}
void GlD3D9Device::indexed_batch(const Vertex* vertices,unsigned vertex_count,const std::uint16_t* indices,unsigned index_count){
    // Each vertex once, drawn by index (flush): the GPU clips against D3D's depth range
    // (z' = 2z - w in the vertex shader) and culls, as triangle() / raster() did on the CPU.
    batch_rhw_=pretransformed_;
    batch_.resize(vertex_count);for(unsigned k=0;k<vertex_count;++k)batch_[k]=gpu_vertex(vertices[k]);
    if(&batch_indices_.front()!=indices)batch_indices_.assign(indices,indices+index_count);
    triangles_drawn+=index_count/3;
}
std::uint32_t GlD3D9Device::draw_indexed_primitive(std::uint32_t type,std::int32_t base,std::uint32_t min,std::uint32_t vertices,std::uint32_t start,std::uint32_t count){
    batch_.clear();
    // The vertex program on the GPU when possible (native_supported), else shaded on the CPU.
    auto* ib=object(indices);
    const std::size_t total=type==5||type==6?std::size_t(count)+2:type==4?std::size_t(count)*3:0;
    if(ib&&total&&(std::size_t(start)+total)*2<=ib->bytes.size()&&native_supported(type,base,start,total)){
        note_dip_state(count);if(count_only)return 0;
        if(!targets_consistent()){errors.push_back("draw with the depth surface smaller than the render target");return 1;}
        triangles_drawn+=count;native_draw(type,base,start,total);return 0;
    }
    ++cpu_vertex_draws;const auto result=PcSoftD3D9Device::draw_indexed_primitive(type,base,min,vertices,start,count);flush();return result;
}
void GlD3D9Device::draw_primitive_up(std::uint32_t type,std::uint32_t count,const void* data,std::uint32_t stride){
    batch_.clear();
    if(type!=1){PcSoftD3D9Device::draw_primitive_up(type,count,data,stride);flush();return;}
    if(!data||!count||count_only)return;
    // Retail 41A6F0 / 41AE40: XYZ + D3DCOLOR point sprites (FVF 0x42), as the Metal device:
    // each point expanded to a quad in clip space, so material, alpha test, blending and depth
    // apply as for any draw. D3D clips a point's centre before expanding it.
    if(!(fvf_==0x42&&stride>=16&&vertex_shader==0))throw std::runtime_error("unsupported point sprite vertex layout");
    const auto matrix=transform_wvp();
    auto transform=[](const float* v,const std::array<float,16>& m){
        std::array<float,4> out{};
        for(unsigned k=0;k<4;++k)out[k]=v[0]*m[k]+v[1]*m[4+k]+v[2]*m[8+k]+v[3]*m[12+k];
        return out;
    };
    const auto* bytes=static_cast<const std::uint8_t*>(data);
    const float minimum=render[155]?f(render[155]):1.f,maximum=render[166]?f(render[166]):64.f;
    if(!(std::isfinite(minimum)&&std::isfinite(maximum)&&minimum>=0&&maximum>=minimum))throw std::runtime_error("invalid point sprite size limits");
    pretransformed_=false;
    for(unsigned i=0;i<count;++i){
        float xyz[4]{0,0,0,1};std::uint32_t c;
        std::memcpy(xyz,bytes+std::size_t(i)*stride,12);std::memcpy(&c,bytes+std::size_t(i)*stride+12,4);
        const auto clip=transform(xyz,matrix);
        if(!(clip[3]>0)||clip[2]<0||clip[2]>clip[3]||std::abs(clip[0])>clip[3]||std::abs(clip[1])>clip[3])continue;
        float size=render[154]?f(render[154]):1.f;
        if(render[157]){   // D3DRS_POINTSCALEENABLE: size by eye distance (A, B, C)
            const auto world=transform(xyz,transform_world);const auto eye=transform(world.data(),transform_view);
            const float distance=std::sqrt(eye[0]*eye[0]+eye[1]*eye[1]+eye[2]*eye[2]);
            const float denominator=f(render[158])+f(render[159])*distance+f(render[160])*distance*distance;
            size=denominator>0?soft_viewport_.h*size/std::sqrt(denominator):maximum;
        }
        if(!std::isfinite(size))throw std::runtime_error("invalid point sprite size");
        size=std::clamp(size,minimum,maximum);
        const float dx=size*clip[3]/soft_viewport_.w,dy=size*clip[3]/soft_viewport_.h;
        Vertex q[4]{};
        for(unsigned k=0;k<4;++k){
            auto& v=q[k];std::copy(clip.begin(),clip.end(),v.pos);
            v.pos[0]+=(k&1)?dx:-dx;v.pos[1]+=(k&2)?-dy:dy;
            v.d[0]={float((c>>16)&255)/255.f,float((c>>8)&255)/255.f,float(c&255)/255.f,float(c>>24)/255.f};v.fog=1;
            for(auto& uv:v.t)uv=render[156]?platform::pc_shader::V4{float(k&1),float((k>>1)&1),0,1}:platform::pc_shader::V4{0,0,0,1};
        }
        const Vertex a[]{q[0],q[1],q[2]},b[]{q[2],q[1],q[3]};raster(a,3);raster(b,3);
    }
    const auto cull=render[RS_CULLMODE];render[RS_CULLMODE]=CULL_NONE;
    flush();render[RS_CULLMODE]=cull;
}
void GlD3D9Device::uniform(unsigned binding,const void* data,std::size_t bytes){
    auto& last=last_uniform_[binding];
    if(last.size()==bytes&&std::memcmp(last.data(),data,bytes)==0){++uniform_reuses;return;}   // the block bound there already holds these bytes
    last.assign(static_cast<const std::uint8_t*>(data),static_cast<const std::uint8_t*>(data)+bytes);++uniform_uploads;
    or2gl::uniform_block(binding,data,bytes);   // the persistent uniform ring (gl_stream.cpp), on the GL thread
}
void GlD3D9Device::ring_begin_frame(){
    or2gl::uniform_frame_begin();
    for(auto& l:last_uniform_)l.clear();   // a new ring region: bind afresh
    vs_uploaded_=false;
}
void GlD3D9Device::ring_end_frame(){or2gl::uniform_frame_end();}
void GlD3D9Device::apply_state(){
    // The logical PC target stretched to the back buffer's pixels; with the UI
    // rectangle, pretransformed (2D) draws keep a centred 4:3 area.
    const bool back=colour_target_==BackBuffer;
    double sx=back?double(back_w_)/back_width_:1,sy=back?double(back_h_)/back_height_:1,ox=0;
    if(back&&ui_rect_&&batch_rhw_){const double w=double(back_h_)*4/3;ox=std::floor((back_w_-w)/2);sx=w/back_width_;}
    auto cap=[&](unsigned k,GLenum which,bool on){
        const unsigned want=on?1u:0u;const auto bit=std::uint64_t(1)<<(SbCaps+k);
        if((cache_.known&bit)&&cache_.caps[k]==want){++state_calls_skipped;return;}
        cache_.caps[k]=want;cache_.known|=bit;if(on)glEnable(which);else glDisable(which);};
    const std::array<int,4> rect{int(std::lround(ox+soft_viewport_.x*sx)),int(std::lround(soft_viewport_.y*sy)),int(std::lround(soft_viewport_.w*sx)),int(std::lround(soft_viewport_.h*sy))};
#ifdef OR2_GLES   // clip control emulated in the vertex shader (vertex())
    OR2_CACHED(SbViewport,viewport,rect,glViewport(rect[0],rect[1],rect[2],rect[3]));
    const std::array<float,2> range{soft_viewport_.min_z,soft_viewport_.max_z};
    OR2_CACHED(SbDepthRange,depth_range,range,glDepthRangef(range[0],range[1]));
#else
    glClipControl(GL_UPPER_LEFT,GL_ZERO_TO_ONE);
    glViewportIndexedf(0,float(ox+soft_viewport_.x*sx),float(soft_viewport_.y*sy),float(soft_viewport_.w*sx),float(soft_viewport_.h*sy));glDepthRange(soft_viewport_.min_z,soft_viewport_.max_z);
#endif
    cap(0,GL_SCISSOR_TEST,true);OR2_CACHED(SbScissor,scissor,rect,glScissor(rect[0],rect[1],rect[2],rect[3]));
    if(render[RS_CULLMODE]==CULL_NONE)cap(1,GL_CULL_FACE,false);
    else{cap(1,GL_CULL_FACE,true);
#ifdef OR2_GLES
        OR2_CACHED(SbFront,front,unsigned(GL_CCW),glFrontFace(GL_CCW));   // y negated in the vertex shader (no GL_UPPER_LEFT clip control)
#else
        OR2_CACHED(SbFront,front,unsigned(GL_CW),glFrontFace(GL_CW));
#endif
        const unsigned face=render[RS_CULLMODE]==CULL_CCW?GL_BACK:GL_FRONT;OR2_CACHED(SbCull,cull,face,glCullFace(face));}
    cap(2,GL_DEPTH_TEST,render[RS_ZENABLE]!=0);
    OR2_CACHED(SbDepthMask,depth_mask,unsigned(render[RS_ZWRITEENABLE]?1:0),glDepthMask(render[RS_ZWRITEENABLE]?GL_TRUE:GL_FALSE));
    OR2_CACHED(SbDepthFunc,depth_func,unsigned(comparison(render[RS_ZFUNC])),glDepthFunc(comparison(render[RS_ZFUNC])));
    cap(3,GL_STENCIL_TEST,render[52]!=0);
    const std::array<unsigned,3> sfunc{unsigned(comparison(render[56])),render[57]&255,render[58]};
    OR2_CACHED(SbStencilFunc,stencil_func,sfunc,glStencilFunc(sfunc[0],int(sfunc[1]),sfunc[2]));
    OR2_CACHED(SbStencilMask,stencil_mask,unsigned(render[59]),glStencilMask(render[59]));
    const std::array<unsigned,3> sop{unsigned(stencil_op(render[53])),unsigned(stencil_op(render[54])),unsigned(stencil_op(render[55]))};
    OR2_CACHED(SbStencilOp,stencil_op,sop,glStencilOp(sop[0],sop[1],sop[2]));
    const auto mask=render[RS_COLORWRITEENABLE];const std::array<unsigned,4> cm{mask&1?1u:0u,mask&2?1u:0u,mask&4?1u:0u,mask&8?1u:0u};
    OR2_CACHED(SbColourMask,colour_mask,cm,glColorMask(GLboolean(cm[0]),GLboolean(cm[1]),GLboolean(cm[2]),GLboolean(cm[3])));
    cap(4,GL_BLEND,render[RS_ALPHABLENDENABLE]!=0);
    const bool separate=render[RS_SEPARATEALPHABLENDENABLE]!=0;
    const std::array<unsigned,4> bf{unsigned(blend_factor(render[RS_SRCBLEND])),unsigned(blend_factor(render[RS_DESTBLEND])),
        unsigned(blend_factor(render[separate?RS_SRCBLENDALPHA:RS_SRCBLEND])),unsigned(blend_factor(render[separate?RS_DESTBLENDALPHA:RS_DESTBLEND]))};
    OR2_CACHED(SbBlendFunc,blend_func,bf,glBlendFuncSeparate(bf[0],bf[1],bf[2],bf[3]));
    const std::array<unsigned,2> be{unsigned(blend_op(render[RS_BLENDOP])),unsigned(blend_op(render[separate?RS_BLENDOPALPHA:RS_BLENDOP]))};
    OR2_CACHED(SbBlendEq,blend_eq,be,glBlendEquationSeparate(be[0],be[1]));
    const float bias=f(render[RS_DEPTHBIAS]),slope=f(render[RS_SLOPESCALEDEPTHBIAS]);
    if(bias!=0||slope!=0){cap(5,GL_POLYGON_OFFSET_FILL,true);const std::array<float,2> po{slope,bias*16777215.f};OR2_CACHED(SbOffset,offset,po,glPolygonOffset(po[0],po[1]));}
    else cap(5,GL_POLYGON_OFFSET_FILL,false);
}
void GlD3D9Device::bind_textures(){
    for(unsigned s=0;s<6;++s){
        // As the last draw left this stage: the same texture and sampler words, still bound.
        auto& last=bound_stage_[s];
        if(last.gl2d&&last.handle==textures[s]&&cache_.texture[s]==last.gl2d&&cache_.texture[6+s]==last.cube&&cache_.sampler[s]==samplers_[s]&&cache_.sampler[6+s]==samplers_[s]
           &&(!textures[s]||(cache_.sampler_known&(1u<<s)))&&std::memcmp(last.words.data(),sampler[s].data(),sizeof last.words)==0){state_calls_skipped+=5;continue;}
        auto* o=object(textures[s]);const auto id=texture(textures[s]);const bool cube=o&&o->kind==KTexture&&o->texture.cube;
        cached_texture(s,GL_TEXTURE_2D,id&&!cube?id:dummy2d_);
        cached_texture(6+s,GL_TEXTURE_CUBE_MAP,id&&cube?id:dummycube_);
        last.handle=textures[s];last.gl2d=cache_.texture[s];last.cube=cache_.texture[6+s];std::memcpy(last.words.data(),sampler[s].data(),sizeof last.words);
        for(unsigned unit:{s,6+s})if(cache_.sampler[unit]!=samplers_[s]){glBindSampler(unit,samplers_[s]);cache_.sampler[unit]=samplers_[s];}else ++state_calls_skipped;
        if(!id)continue;
        const auto& p=sampler[s];const bool linear=p[SAMP_MINFILTER]!=1;const auto mip=p[SAMP_MIPFILTER];
        GlCache::Sampler want{};
        want.min=mip==0?(linear?GL_LINEAR:GL_NEAREST):mip==1?(linear?GL_LINEAR_MIPMAP_NEAREST:GL_NEAREST_MIPMAP_NEAREST):(linear?GL_LINEAR_MIPMAP_LINEAR:GL_NEAREST_MIPMAP_LINEAR);
        want.mag=p[SAMP_MAGFILTER]==1?GL_NEAREST:GL_LINEAR;
        want.s=int(address(p[SAMP_ADDRESSU]));want.t=int(address(p[SAMP_ADDRESSV]));want.r=int(address(p[SAMP_ADDRESSW]));
        want.bias=f(p[SAMP_MIPMAPLODBIAS]);want.min_lod=float(std::min(p[SAMP_MAXMIPLEVEL],o->texture.levels-1));
        const auto c=p[SAMP_BORDERCOLOR];want.border={float((c>>16)&255)/255,float((c>>8)&255)/255,float(c&255)/255,float(c>>24)/255};
        auto& have=cache_.sampler_state[s];
        if((cache_.sampler_known&(1u<<s))&&std::memcmp(&have,&want,sizeof want)==0){++state_calls_skipped;continue;}
        have=want;cache_.sampler_known|=1u<<s;
        const auto sm=samplers_[s];
        glSamplerParameteri(sm,GL_TEXTURE_MIN_FILTER,want.min);glSamplerParameteri(sm,GL_TEXTURE_MAG_FILTER,want.mag);
        glSamplerParameteri(sm,GL_TEXTURE_WRAP_S,want.s);glSamplerParameteri(sm,GL_TEXTURE_WRAP_T,want.t);glSamplerParameteri(sm,GL_TEXTURE_WRAP_R,want.r);
#ifndef OR2_GLES   // GLES samplers have no LOD bias (D3DSAMP_MIPMAPLODBIAS is not applied there)
        glSamplerParameterf(sm,GL_TEXTURE_LOD_BIAS,want.bias);
#endif
        glSamplerParameterf(sm,GL_TEXTURE_MIN_LOD,want.min_lod);glSamplerParameterfv(sm,GL_TEXTURE_BORDER_COLOR,want.border.data());
    }
}
// The pixel program's GLSL: the uber shader with the recovered instruction sequence fixed
// (material, constants and textures stay dynamic). Cached per pixel shader.
// The pixel program's GLSL: the uber shader's header and main with only this program's blobs,
// called in order (material, constants and textures stay dynamic). The whole uber shader with its
// dispatch switch took the Mali about 1.2 s per program; a shader of a few blobs compiles quickly.
// Cached per pixel shader.
std::string GlD3D9Device::pixel_source(unsigned kind){
    auto cached=ps_sources_.find(pixel_shader);if(cached!=ps_sources_.end())return cached->second;
    return ps_sources_.emplace(pixel_shader,pixel_source_for(kind,object(pixel_shader)->program.blobs)).first->second;
}
// The fragment stage's uniforms (bindings 0..2): pixel constants, the program / fixed-function
// stage state, fog and alpha test.
void GlD3D9Device::fragment_uniforms(unsigned kind){
    auto* ps=object(pixel_shader);
    uniform(0,ps_constants.data(),8*4*sizeof(float));
    if(kind){struct {std::int32_t program[16],info[4],kinds[8];float bump[8][4],lum[2][4];} p{};
        std::fill(std::begin(p.program),std::end(p.program),-1);if(ps->program.blobs.size()>16)throw std::runtime_error("PS program exceeds 16 blobs");
        for(unsigned k=0;k<ps->program.blobs.size();++k)p.program[k]=int(ps->program.blobs[k]);p.info[0]=int(ps->program.blobs.size());
        for(unsigned s=0;s<8;++s){auto* t=object(textures[s]);p.kinds[s]=t&&t->kind==KTexture&&t->texture.cube?1:0;for(unsigned k=0;k<4;++k)p.bump[s][k]=f(stage[s][7+k]);}
        for(unsigned s=0;s<4;++s){p.lum[s>>1][(s&1)*2]=f(stage[s][22]);p.lum[s>>1][(s&1)*2+1]=f(stage[s][23]);}uniform(1,&p,sizeof p);
    }else{struct {std::int32_t op[4][4],arg[4][4],misc[4][4];float konst[4][4],tfactor[4];std::int32_t flags[4];} p{};
        for(unsigned s=0;s<4;++s){const auto& t=stage[s];p.op[s][0]=int(t[1]);p.op[s][1]=int(t[2]);p.op[s][2]=int(t[3]);p.op[s][3]=int(t[4]);
            p.arg[s][0]=int(t[5]);p.arg[s][1]=int(t[6]);p.arg[s][2]=int(t[26]);p.arg[s][3]=int(t[27]);auto* tx=object(textures[s]);
            p.misc[s][0]=int(t[28]);p.misc[s][1]=int(t[11]&3);p.misc[s][2]=tx&&tx->kind==KTexture&&!tx->texture.cube;p.misc[s][3]=tx&&tx->kind==KTexture&&tx->texture.cube;
            const auto c=t[32];p.konst[s][0]=float((c>>16)&255)/255;p.konst[s][1]=float((c>>8)&255)/255;p.konst[s][2]=float(c&255)/255;p.konst[s][3]=float(c>>24)/255;}
        const auto c=render[RS_TEXTUREFACTOR];p.tfactor[0]=float((c>>16)&255)/255;p.tfactor[1]=float((c>>8)&255)/255;p.tfactor[2]=float(c&255)/255;p.tfactor[3]=float(c>>24)/255;p.flags[0]=render[RS_SPECULARENABLE]!=0;uniform(1,&p,sizeof p);}
    float fixed[12]{};const auto c=render[RS_FOGCOLOR];fixed[0]=float((c>>16)&255)/255;fixed[1]=float((c>>8)&255)/255;fixed[2]=float(c&255)/255;fixed[3]=f(render[RS_FOGEND]);
    if(render[RS_FOGENABLE])fixed[4]=render[RS_FOGTABLEMODE]?float(render[RS_FOGTABLEMODE]):4.f;
    fixed[5]=f(render[RS_FOGSTART]);fixed[6]=f(render[RS_FOGDENSITY]);fixed[7]=1;fixed[8]=render[RS_ALPHATESTENABLE]?1.f:0.f;fixed[9]=float(render[RS_ALPHAREF]&255);fixed[10]=float(render[RS_ALPHAFUNC]);uniform(2,fixed,sizeof fixed);
}
void GlD3D9Device::flush(){
    if(batch_.empty()||count_only)return;bind_target();apply_state();bind_textures();
    auto* ps=object(pixel_shader);const unsigned kind=ps&&ps->kind==4?(ps->program.version==0xffff0101u?1:2):0;
    unsigned executable=programs_[0];
    if(kind){
        auto found=shader_programs_.find(pixel_shader);
        if(found==shader_programs_.end()){found=shader_programs_.emplace(pixel_shader,pooled_program(vertex(false),pixel_source(kind))).first;
            note_program(std::string("c|")+(kind==1?"p11:":"p14:")+blob_list(ps->program.blobs));}
        executable=found->second;
    }
    cached_use_program(executable);
    fragment_uniforms(kind);
    cached_vao(vao_);cached_buffer(GL_ARRAY_BUFFER,vbo_);glBufferData(GL_ARRAY_BUFFER,GLsizeiptr(batch_.size()*sizeof(Vertex)),batch_.data(),GL_STREAM_DRAW);
    for(unsigned a=0;a<12;++a){glEnableVertexAttribArray(a);glVertexAttribPointer(a,a==11?1:4,GL_FLOAT,GL_FALSE,sizeof(Vertex),reinterpret_cast<void*>(std::uintptr_t(a*4*sizeof(float))));}
    if(!batch_indices_.empty()){
        if(!ibo_)glGenBuffers(1,&ibo_);
        cached_buffer(GL_ELEMENT_ARRAY_BUFFER,ibo_);glBufferData(GL_ELEMENT_ARRAY_BUFFER,GLsizeiptr(batch_indices_.size()*2),batch_indices_.data(),GL_STREAM_DRAW);
        glDrawElements(GL_TRIANGLES,GLsizei(batch_indices_.size()),GL_UNSIGNED_SHORT,nullptr);batch_indices_.clear();
    }else glDrawArrays(GL_TRIANGLES,0,GLsizei(batch_.size()));
    ++submitted_draws;gl_require("D3D9 draw");batch_.clear();batch_rhw_=false;
}
}
// ---- GPU vertex programs (native draws) ----
namespace outrun::ps5_runtime {
namespace {
// The vertex uber shader (switch/shaders/pc_vs_uber_vsh.glsl) cut into its header (uniforms,
// inputs, outputs, registers, D3D helpers), one function per recovered blob (fN, id N), and main.
const UberVs& uber_vs(){
    static const UberVs u=[]{
        UberVs r;const std::string text=gl_shaders::vs_uber;
        const auto first=text.find("\nvoid f0(){");const auto run=text.find("\nvoid run(int id)");const auto main=text.find("\nvoid main(){");
        if(first==std::string::npos||run==std::string::npos||main==std::string::npos)throw std::runtime_error("vertex uber shader layout");
        r.header=text.substr(0,first+1);r.main=text.substr(main+1);
        for(std::size_t at=first;at<run;){
            const auto next=text.find("\nvoid f",at+1);const auto end=next<run?next:run;
            const auto body=text.substr(at+1,end-at);
            const int id=std::atoi(body.c_str()+6);   // "void fN(){"
            if(id!=int(r.blobs.size()))throw std::runtime_error("vertex uber shader blob order");
            r.blobs.push_back(body);at=end;
        }
        // Its uniform blocks move off the fragment stage's bindings (0..2): constants 3, fix-up 4,
        // which also carries the D3DCOLOR inputs (B,G,R,A bytes) to swizzle.
        auto swap=[&](const std::string& a,const std::string& b){const auto p=r.header.find(a);if(p==std::string::npos)throw std::runtime_error("vertex uber shader uniforms");r.header.replace(p,a.size(),b);};
        swap("layout(std140,binding=0) uniform VsConstants","layout(std140,binding=3) uniform VsConstants");
        swap("layout(std140,binding=2) uniform VsFix{vec4 clip_fix;};","layout(std140,binding=4) uniform VsFix{vec4 clip_fix;ivec4 bgra;};");
        return r;}();
    return u;
}
void replace_once(std::string& s,const std::string& a,const std::string& b){const auto p=s.find(a);if(p==std::string::npos)throw std::runtime_error("vertex shader rewrite: "+a.substr(0,40));s.replace(p,a.size(),b);}
// The vertex shader of one PC vertex program: its blobs called in order. ffp: outputs laid out for
// the fixed-function fragment shader (4 texture coordinates, fog at location 6).
std::string native_vertex(const std::vector<std::uint32_t>& blobs,bool ffp){
    const auto& u=uber_vs();
    std::string s=u.header,calls;std::vector<bool> used(u.blobs.size());
    for(auto b:blobs){if(b>=u.blobs.size())throw std::runtime_error("vertex program blob "+std::to_string(b)+" not in the uber shader");
        if(!used[b]){s+=u.blobs[b];used[b]=true;}calls+="f"+std::to_string(b)+"();";}
    std::string main=u.main;
    const auto dispatch=main.find("    if(P[0].x>=0.0)run(");if(dispatch==std::string::npos)throw std::runtime_error("vertex uber shader dispatch");
    main.replace(dispatch,main.find('\n',dispatch)-dispatch,"    "+calls);
    for(unsigned k=0;k<16;++k){const auto n=std::to_string(k);
        replace_once(main,"V["+n+"]=in_v"+n+";","V["+n+"]=((bgra.x>>"+n+")&1)!=0?in_v"+n+".zyxw:in_v"+n+";");}
#ifdef OR2_GLES   // as vertex(): D3D's top-left origin by negating y, its 0..1 depth by z' = 2z - w
    replace_once(main,"gl_Position=vec4(oPos.x+clip_fix.x*oPos.w,oPos.y-clip_fix.y*oPos.w,oPos.z,oPos.w);",
        "{vec4 q=vec4(oPos.x+clip_fix.x*oPos.w,oPos.y-clip_fix.y*oPos.w,oPos.z,oPos.w);gl_Position=vec4(q.x,-q.y,2.0*q.z-q.w,q.w);}");
#endif
    if(ffp){
        for(unsigned k=4;k<8;++k)replace_once(s,"layout(location="+std::to_string(2+k)+") out vec4 out_t"+std::to_string(k)+";\n","");
        replace_once(s,"layout(location=10) out float out_fog;","layout(location=6) out float out_fog;");
        replace_once(main,"out_t4=oT[4];out_t5=oT[5];out_t6=oT[6];out_t7=oT[7];","");
    }
    return s+main;
}
}
std::uint8_t* GlD3D9Device::lock(std::uint32_t h,std::uint32_t offset,std::uint32_t size,std::uint32_t flags){
    auto* p=PcSoftD3D9Device::lock(h,offset,size,flags);
    if(p)if(auto it=buffers_gl_.find(h);it!=buffers_gl_.end())it->second.dirty=true;   // uploaded again at its next draw
    if(p)index_ranges_.erase(h);
    return p;
}
unsigned GlD3D9Device::gl_buffer(std::uint32_t handle,unsigned target){
    auto* o=object(handle);if(!o||o->bytes.empty())throw std::runtime_error("invalid GPU geometry buffer");
    auto& b=buffers_gl_[handle];if(!b.id)glGenBuffers(1,&b.id);
    cached_buffer(target,b.id);
    if(b.dirty||b.size!=o->bytes.size()){glBufferData(target,GLsizeiptr(o->bytes.size()),o->bytes.data(),GL_STATIC_DRAW);b.size=o->bytes.size();b.dirty=false;}
    return b.id;
}
unsigned GlD3D9Device::pooled_program(const std::string& v,const std::string& f){
    const auto fnv=[](const std::string& s){std::uint64_t h=1469598103934665603ull;for(const unsigned char c:s)h=(h^c)*1099511628211ull;return h^(std::uint64_t(s.size())<<40);};
    auto& program=program_pool_[{fnv(v),fnv(f)}];
    if(!program)program=gl_program(v,f);
    return program;
}
unsigned GlD3D9Device::native_program(unsigned kind){
    const std::uint64_t key=(std::uint64_t(vertex_shader)<<32)|(kind?pixel_shader:0u);
    if(auto it=native_programs_.find(key);it!=native_programs_.end())return it->second;
    auto* vs=object(vertex_shader);
    const auto program=pooled_program(native_vertex(vs->program.blobs,kind==0),kind?pixel_source(kind):std::string(gl_shaders::ffp));
    note_program("n:"+blob_list(vs->program.blobs)+"|"+(kind?std::string(kind==1?"p11:":"p14:")+blob_list(object(pixel_shader)->program.blobs):std::string("ffp")));
    return native_programs_.emplace(key,program).first->second;
}
bool GlD3D9Device::native_supported(std::uint32_t type,std::int32_t base,std::uint32_t start,std::size_t total){
#ifndef OR2_GLES   // GLES (Android) only for now: the PS5 OpenGL build keeps its CPU vertex path until tested there
    (void)type;(void)base;(void)start;(void)total;return false;
#endif
    static const bool cpu=std::getenv("OR2_GL_CPU_VERTEX")!=nullptr;
    if(cpu||type==6)return false;   // fans: the CPU path (as Metal)
    auto* ib=object(indices);auto* decl=object(declaration);auto* vs=object(vertex_shader);
    if(!ib||!decl||!vs||vs->kind!=3)return false;
    const auto& u=uber_vs();for(auto b:vs->program.blobs)if(b>=u.blobs.size())return false;
    for(const auto& e:decl->elements)if(e.stream!=platform::PcDeclEndStream&&e.type>5)return false;
    unsigned low=65535,high=0;
    auto& ranges=index_ranges_[indices];   // forgotten when the buffer is locked or released
    const auto known=std::find_if(ranges.begin(),ranges.end(),[&](const IndexRange& q){return q.start==start&&q.total==total;});
    if(known!=ranges.end()){low=known->low;high=known->high;}
    else{
        for(std::size_t k=start;k<std::size_t(start)+total;++k){std::uint16_t v;std::memcpy(&v,ib->bytes.data()+k*2,2);low=std::min(low,unsigned(v));high=std::max(high,unsigned(v));}
        if(ranges.size()<64)ranges.push_back({start,std::uint32_t(total),low,high});
    }
    if(std::int64_t(base)+low<0)return false;
    for(const auto& e:decl->elements){
        if(e.stream==platform::PcDeclEndStream)break;
        if(e.stream>=streams.size())return false;
        const auto& st=streams[e.stream];auto* b=object(st.buffer);if(!b||b->bytes.empty())return false;
        const auto need=e.type<=3?4u*(e.type+1u):4u;
        if(std::uint64_t(st.offset)+std::uint64_t(std::int64_t(base)+high)*st.stride+e.offset+need>b->bytes.size())return false;
    }
    return true;
}
void GlD3D9Device::native_draw(std::uint32_t type,std::int32_t base,std::uint32_t start,std::size_t total){
    bind_target();batch_rhw_=false;apply_state();bind_textures();
    auto* ps=object(pixel_shader);const unsigned kind=ps&&ps->kind==4?(ps->program.version==0xffff0101u?1:2):0;
    cached_use_program(native_program(kind));
    fragment_uniforms(kind);
    auto* vs=object(vertex_shader);auto* decl=object(declaration);
    // Vertex stage: the constants (and the unused program row of the uber block), the D3D9
    // half-pixel fix-up (x + 1/w, y - 1/h), and which input registers hold D3DCOLOR bytes.
    // Written straight into the stream, and only after a change (vs_dirty_lo/hi: the registers set
    // since the last upload) or in a new frame's ring region.
    if(!vs_uploaded_||vs_dirty_lo<vs_dirty_hi){
        constexpr std::size_t used=256*4*sizeof(float),size=260*4*sizeof(float);
        const auto fill=[&](std::uint8_t* to){std::memcpy(to,vs_constants.data(),used);const float none=-1.f;for(std::size_t k=used;k<size;k+=4)std::memcpy(to+k,&none,4);};
        if(auto* to=or2gl::uniform_block_reserve(3,size))fill(to);
        else{std::array<std::uint8_t,size> block;fill(block.data());or2gl::uniform_block(3,block.data(),size);}
        vs_uploaded_=true;vs_dirty_lo=~0u;vs_dirty_hi=0u;++uniform_uploads;
    }else ++uniform_reuses;
    cached_vao(native_vao_);
    gl_buffer(indices,GL_ELEMENT_ARRAY_BUFFER);
    struct {float clip[4];std::int32_t bgra[4];} fix{{1.f/soft_viewport_.w,1.f/soft_viewport_.h,0,0},{0,0,0,0}};
    for(unsigned r=0;r<16;++r){
        // The register's element: as the CPU path, the last declaration element whose usage matches.
        const platform::PcVertexElement* element=nullptr;
        for(const auto& in:vs->program.inputs)if(in.reg==r)
            for(const auto& e:decl->elements){if(e.stream==platform::PcDeclEndStream)break;if(e.usage==in.usage&&e.usage_index==in.usage_index)element=&e;}
        // Attribute state lives in native_vao_: set only what differs from the last native draw.
        const std::uint32_t bit=1u<<r;
        if(!element){
            if(cache_.attrib_enabled&bit||!(cache_.attrib_known&bit)){glDisableVertexAttribArray(r);cache_.attrib_enabled&=~bit;}
            if(!(cache_.attrib_constant&bit)){glVertexAttrib4f(r,0,0,0,1);cache_.attrib_constant|=bit;}
            cache_.attrib_known|=bit;continue;}
        const auto& st=streams[element->stream];const auto buffer=gl_buffer(st.buffer,GL_ARRAY_BUFFER);
        GlCache::Attrib want{};want.buffer=buffer;want.stride=int(st.stride);want.offset=std::uintptr_t(st.offset)+element->offset;
        if(element->type<=3){want.size=int(element->type)+1;want.type=GL_FLOAT;want.normalized=0;}
        else{want.size=4;want.type=GL_UNSIGNED_BYTE;want.normalized=element->type==4;if(element->type==4)fix.bgra[0]|=1<<r;}
        if(!(cache_.attrib_enabled&bit)){glEnableVertexAttribArray(r);cache_.attrib_enabled|=bit;}
        auto& have=cache_.attrib[r];
        if((cache_.attrib_known&bit)&&std::memcmp(&have,&want,sizeof want)==0){++state_calls_skipped;continue;}
        glVertexAttribPointer(r,want.size,want.type,GLboolean(want.normalized),GLsizei(want.stride),reinterpret_cast<void*>(want.offset));
        have=want;cache_.attrib_known|=bit;
    }
    uniform(4,&fix,sizeof fix);
    glDrawElementsBaseVertex(type==5?GL_TRIANGLE_STRIP:GL_TRIANGLES,GLsizei(total),GL_UNSIGNED_SHORT,reinterpret_cast<void*>(std::uintptr_t(start)*2u),base);
    ++submitted_draws;++native_draws;gl_require("D3D9 native draw");
}
}
// ---- precompile list ----
namespace outrun::ps5_runtime {
namespace {
std::vector<std::uint32_t> parse_blobs(const std::string& text){
    std::vector<std::uint32_t> out;std::size_t at=0;
    while(at<text.size()){auto end=text.find('.',at);if(end==std::string::npos)end=text.size();out.push_back(std::uint32_t(std::stoul(text.substr(at,end-at))));at=end+1;}
    return out;
}
}
void GlD3D9Device::set_program_list(const std::string& own,const std::string& shipped){
    list_path_=own;shipped_list_=shipped;
    std::ifstream in(own);std::string line;while(std::getline(in,line))if(!line.empty())listed_.insert(line);
    std::istringstream ship(shipped);while(std::getline(ship,line))if(!line.empty()&&line[0]!='#')listed_.insert(line);
}
void GlD3D9Device::note_program(const std::string& line){
    if(list_path_.empty()||!listed_.insert(line).second)return;
    std::ofstream out(list_path_,std::ios::app);out<<line<<"\n";
}
void GlD3D9Device::precompile_begin(){
    precompile_queue_.assign(listed_.begin(),listed_.end());precompile_at_=0;
    precompile_compiled_=precompile_failed_=0;precompile_ms_=0.0;
}
bool GlD3D9Device::precompile_step(double budget_ms){
    if(precompile_at_>=precompile_queue_.size())return true;
    const auto t0=std::chrono::steady_clock::now();
    auto elapsed=[&]{return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-t0).count();};
    while(precompile_at_<precompile_queue_.size()&&elapsed()<budget_ms){
        const auto& line=precompile_queue_[precompile_at_++];
        if(pooled_lines_.count(line))continue;   // ready since an earlier loading screen
        try{
            const auto bar=line.find('|');if(bar==std::string::npos)continue;
            const std::string v=line.substr(0,bar),f=line.substr(bar+1);
            const bool ffp=f=="ffp";
            std::string vertex_source;
            if(v.rfind("n:",0)==0)vertex_source=native_vertex(parse_blobs(v.substr(2)),ffp);
            else if(v=="c")vertex_source=vertex(ffp);
            else continue;
            std::string fragment_source;
            if(ffp)fragment_source=gl_shaders::ffp;
            else if(f.rfind("p11:",0)==0)fragment_source=pixel_source_for(1,parse_blobs(f.substr(4)));
            else if(f.rfind("p14:",0)==0)fragment_source=pixel_source_for(2,parse_blobs(f.substr(4)));
            else continue;
            if(!gl_program_cached(vertex_source,fragment_source))++precompile_compiled_;
            pooled_program(vertex_source,fragment_source);pooled_lines_.insert(line);
        }catch(const std::exception& e){++precompile_failed_;std::fprintf(stderr,"[gl] precompile %s: %s\n",line.c_str(),e.what());}
    }
    precompile_ms_+=elapsed();
    if(precompile_at_<precompile_queue_.size())return false;
    std::fprintf(stderr,"[gl] precompile: %zu listed, %u compiled, %u failed, %.0f ms\n",precompile_queue_.size(),
                 precompile_compiled_,precompile_failed_,precompile_ms_);
    precompile_queue_.clear();precompile_at_=0;
    return true;
}
}
