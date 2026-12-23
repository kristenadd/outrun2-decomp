// GL command stream and render thread (gl_stream.hpp). This file calls GL itself: the
// redirect of gl_stream_redirect.hpp is not included here (OR2GL_IMPL).
#define OR2GL_IMPL 1
#include "gl_api.hpp"
#include "gl_stream.hpp"
#include "system/load_trace.hpp"
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <exception>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <tuple>
#include <vector>
namespace outrun::ps5_runtime::or2gl {
namespace {
// ---------------------------------------------------------------- uniform ring (render thread)
// Persistently mapped (EXT_buffer_storage), three per-frame regions fenced against the GPU,
// bound by offset; without the extension, glBufferData per block.
struct Ring {
    unsigned id{},ubo[5]{};std::uint8_t* base{};std::size_t size{},region{},offset{},end{},align{256};unsigned current{};GLsync fences[3]{};
    bool tried{},on{};std::uint64_t overflows{};
    void init(){
        tried=true;glGenBuffers(5,ubo);
#ifdef OR2_GLES
        GLint n=0;glGetIntegerv(GL_NUM_EXTENSIONS,&n);bool storage=false;
        for(GLint i=0;i<n;++i){const auto* e=reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS,GLuint(i)));if(e&&std::strcmp(e,"GL_EXT_buffer_storage")==0)storage=true;}
        auto buffer_storage=reinterpret_cast<void(*)(GLenum,GLsizeiptr,const void*,GLbitfield)>(eglGetProcAddress("glBufferStorageEXT"));
        if(storage&&buffer_storage){
            GLint a=256;glGetIntegerv(GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT,&a);align=std::size_t(std::max(a,16));
            region=std::size_t(6)<<20;size=region*3;
            glGenBuffers(1,&id);glBindBuffer(GL_UNIFORM_BUFFER,id);
            const GLbitfield flags=GL_MAP_WRITE_BIT|0x0040/*PERSISTENT_EXT*/|0x0080/*COHERENT_EXT*/;
            buffer_storage(GL_UNIFORM_BUFFER,GLsizeiptr(size),nullptr,flags);
            base=static_cast<std::uint8_t*>(glMapBufferRange(GL_UNIFORM_BUFFER,0,GLsizeiptr(size),flags));
            on=base!=nullptr;glGetError();
        }
#endif
        std::fprintf(stderr,"[gl] uniform ring %s (%zu MB, offset alignment %zu)\n",on?"on":"off: glBufferData per block",size>>20,align);
    }
    void begin_frame(){
        if(!tried)init();
        if(!on)return;
        current=(current+1)%3;
        if(GLsync& f=fences[current]){glClientWaitSync(f,GL_SYNC_FLUSH_COMMANDS_BIT,GLuint64(1000000000));glDeleteSync(f);f=nullptr;}
        offset=region*current;end=offset+region;
    }
    void end_frame(){if(on)fences[current]=glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE,0);}
    void upload(unsigned binding,const void* data,std::size_t bytes){
        if(!tried)init();
        if(on){
            const std::size_t at=(offset+align-1)/align*align;
            if(at+bytes<=end){std::memcpy(base+at,data,bytes);offset=at+bytes;glBindBufferRange(GL_UNIFORM_BUFFER,binding,id,GLintptr(at),GLsizeiptr(bytes));return;}
            ++overflows;
        }
        glBindBuffer(GL_UNIFORM_BUFFER,ubo[binding]);glBufferData(GL_UNIFORM_BUFFER,GLsizeiptr(bytes),data,GL_STREAM_DRAW);glBindBufferBase(GL_UNIFORM_BUFFER,binding,ubo[binding]);
    }
};
Ring g_ring;

// ---------------------------------------------------------------- the stream
template<class T> T get(const std::uint8_t*& p){T v;std::memcpy(&v,p,sizeof(T));p+=sizeof(T);return v;}
using Op=const std::uint8_t*(*)(const std::uint8_t*);
// A growing byte buffer that, unlike std::vector, does not zero what resize() adds (it is written
// right after; ~2-3 MB per race frame).
class RawBytes {
    std::unique_ptr<std::uint8_t[]> data_;std::size_t size_{},cap_{};
public:
    void reserve(std::size_t n){if(n<=cap_)return;std::unique_ptr<std::uint8_t[]> d(new std::uint8_t[n]);if(size_)std::memcpy(d.get(),data_.get(),size_);data_=std::move(d);cap_=n;}
    void resize(std::size_t n){if(n>cap_)reserve(std::max(n,cap_*2));size_=n;}
    std::size_t size()const{return size_;}
    std::uint8_t* data(){return data_.get();}
    const std::uint8_t* data()const{return data_.get();}
    void clear(){size_=0;if(cap_>(std::size_t(12)<<20)){data_.reset();cap_=0;reserve(std::size_t(8)<<20);}}   // a big upload's space goes back
};
struct Stream {
    RawBytes bytes;
    template<class T> void put(const T& v){const auto at=bytes.size();bytes.resize(at+sizeof(T));std::memcpy(bytes.data()+at,&v,sizeof(T));}
    void put_bytes(const void* p,std::size_t n){put(n);const auto at=bytes.size();bytes.resize(at+n);if(n)std::memcpy(bytes.data()+at,p,n);}
};
struct Job {const std::function<void()>* fn{};bool done{};std::exception_ptr error;};
struct Renderer {
    std::thread thread;std::mutex m;std::condition_variable wake,done;
    Stream frames[2];int recording{};bool pending{},stopping{};
    std::deque<Job*> jobs;std::atomic<int> waiting{0};
    std::string error;
#ifdef OR2_ANDROID
    SDL_Window* window{};SDL_GLContext context{};
#endif
};
Renderer* g{};
std::atomic<bool> g_threaded{false};
thread_local bool g_on_render=false;
bool immediate(){return !g_threaded.load(std::memory_order_relaxed)||g_on_render;}
Stream& rec(){return g->frames[g->recording];}

void run_jobs(){
    std::deque<Job*> now;
    {std::lock_guard<std::mutex> l(g->m);now.swap(g->jobs);g->waiting-=int(now.size());}
    for(auto* j:now){try{(*j->fn)();}catch(...){j->error=std::current_exception();}}
    {std::lock_guard<std::mutex> l(g->m);for(auto* j:now)j->done=true;}
    g->done.notify_all();
}
void execute(const Stream& s){
    const std::uint8_t* p=s.bytes.data();const auto* end=p+s.bytes.size();unsigned n=0;
    while(p<end){const Op op=get<Op>(p);p=op(p);if((++n&31u)==0u&&g->waiting.load(std::memory_order_relaxed))run_jobs();}
}
void loop(){
    g_on_render=true;
#ifdef OR2_ANDROID
    if(SDL_GL_MakeCurrent(g->window,g->context)!=0)std::fprintf(stderr,"[gl] render thread: SDL_GL_MakeCurrent: %s\n",SDL_GetError());
    SDL_GL_SetSwapInterval(1);
#endif
    for(;;){
        Stream* frame=nullptr;
        {std::unique_lock<std::mutex> l(g->m);
         g->wake.wait(l,[]{return g->stopping||!g->jobs.empty()||g->pending;});
         if(!g->jobs.empty()){l.unlock();run_jobs();continue;}
         if(g->pending)frame=&g->frames[1-g->recording];
         else if(g->stopping)break;}
        if(frame){
            try{execute(*frame);}catch(const std::exception& e){std::lock_guard<std::mutex> l(g->m);if(g->error.empty())g->error=e.what();}
            frame->bytes.clear();
            if(const auto e=glGetError();e!=GL_NO_ERROR){std::lock_guard<std::mutex> l(g->m);if(g->error.empty())g->error="GL error "+std::to_string(e)+" (render thread)";}
            {std::lock_guard<std::mutex> l(g->m);g->pending=false;}
            g->done.notify_all();
        }
    }
#ifdef OR2_ANDROID
    SDL_GL_MakeCurrent(g->window,nullptr);
#endif
}
// Plain calls: the function and its arguments.
template<auto Fn,class... A> const std::uint8_t* run_call(const std::uint8_t* p){std::tuple<A...> t{get<A>(p)...};std::apply(Fn,t);return p;}
template<auto Fn,class... A> void call(A... a){
    if(immediate()){Fn(a...);return;}
    auto& s=rec();s.put(Op(&run_call<Fn,A...>));(s.put(a),...);
}
template<class R,class F> R sync_answer(F f){R r{};sync([&]{r=f();});return r;}
// Names: pools the render thread fills, so creating an object never waits.
struct Pool {std::vector<GLuint> names;};
template<void(*Gen)(GLsizei,GLuint*)> void gen_from(Pool& pool,GLsizei n,GLuint* out){
    if(immediate()){Gen(n,out);return;}
    for(GLsizei k=0;k<n;++k){
        if(pool.names.empty()){pool.names.resize(64);sync([&]{Gen(64,pool.names.data());});std::reverse(pool.names.begin(),pool.names.end());}
        out[k]=pool.names.back();pool.names.pop_back();
    }
}
template<void(*Del)(GLsizei,const GLuint*)> const std::uint8_t* run_delete(const std::uint8_t* p){
    const auto n=get<GLsizei>(p);std::vector<GLuint> names(std::size_t(std::max(n,0)));if(n)std::memcpy(names.data(),p,sizeof(GLuint)*std::size_t(n));
    p+=sizeof(GLuint)*std::size_t(std::max(n,0));Del(n,names.data());return p;}
template<void(*Del)(GLsizei,const GLuint*)> void delete_names(GLsizei n,const GLuint* names){
    if(immediate()){Del(n,names);return;}
    auto& s=rec();s.put(Op(&run_delete<Del>));s.put(n);
    const auto at=s.bytes.size();s.bytes.resize(at+sizeof(GLuint)*std::size_t(std::max(n,0)));if(n>0)std::memcpy(s.bytes.data()+at,names,sizeof(GLuint)*std::size_t(n));
}
std::size_t pixel_bytes(GLsizei w,GLsizei h,GLenum format,GLenum type){
    if(format==GL_RGBA&&type==GL_UNSIGNED_BYTE)return std::size_t(std::max(w,0))*std::size_t(std::max(h,0))*4u;
    throw std::runtime_error("GL stream: texture data other than RGBA8");
}
}
bool threaded(){return g_threaded.load();}
bool on_render_thread(){return g_on_render;}
void sync(const std::function<void()>& fn){
    if(immediate()){fn();return;}
    const outrun::system::LoadScope timed("gl sync");
    Job job;job.fn=&fn;
    std::unique_lock<std::mutex> l(g->m);
    g->jobs.push_back(&job);++g->waiting;g->wake.notify_all();
    g->done.wait(l,[&]{return job.done;});
    if(job.error)std::rethrow_exception(job.error);
}
#ifdef OR2_ANDROID
void start(SDL_Window* window,SDL_GLContext context){
    if(g)return;
    g=new Renderer;g->window=window;g->context=context;
    g->frames[0].bytes.reserve(std::size_t(8)<<20);g->frames[1].bytes.reserve(std::size_t(8)<<20);
    g_threaded=true;
    g->thread=std::thread(loop);
    std::fprintf(stderr,"[gl] render thread started\n");
}
namespace {
void swap_at(SDL_Window* w,std::int64_t show){
    if(show){
        using Set=unsigned(*)(EGLDisplay,EGLSurface,std::int64_t);
        static const auto set=reinterpret_cast<Set>(eglGetProcAddress("eglPresentationTimeANDROID"));
        if(set)set(eglGetCurrentDisplay(),eglGetCurrentSurface(EGL_DRAW),show);
    }
    SDL_GL_SwapWindow(w);
}
const std::uint8_t* run_swap(const std::uint8_t* p){auto* w=get<SDL_Window*>(p);const auto show=get<std::int64_t>(p);swap_at(w,show);return p;}
}
void swap_window(SDL_Window* window,std::int64_t show_ns){
    if(immediate()){swap_at(window,show_ns);return;}
    auto& s=rec();s.put(Op(&run_swap));s.put(window);s.put(show_ns);
}
#endif
#ifdef OR2_ANDROID
void set_swap_interval(int interval){sync([interval]{if(SDL_GL_SetSwapInterval(interval)!=0)std::fprintf(stderr,"[gl] swap interval %d: %s\n",interval,SDL_GetError());});}
#endif
void submit(){
    if(!g||!g_threaded)return;
    const outrun::system::LoadScope timed("gl wait");   // the render thread / GPU is behind
    std::unique_lock<std::mutex> l(g->m);
    g->done.wait(l,[]{return !g->pending;});   // the render thread has finished the frame before
    if(!g->error.empty()){const auto e=g->error;g->error.clear();throw std::runtime_error(e);}
    g->pending=true;g->recording=1-g->recording;g->frames[g->recording].bytes.clear();
    g->wake.notify_all();
}
void stop(){
    if(!g)return;
    try{submit();}catch(...){}
    {std::unique_lock<std::mutex> l(g->m);g->done.wait(l,[]{return !g->pending;});g->stopping=true;}
    g->wake.notify_all();
    if(g->thread.joinable())g->thread.join();
    g_threaded=false;
#ifdef OR2_ANDROID
    SDL_GL_MakeCurrent(g->window,g->context);   // the calling thread holds the context again
#endif
    delete g;g=nullptr;
}
namespace {
const std::uint8_t* run_uniform(const std::uint8_t* p){
    const auto binding=get<unsigned>(p);const auto n=get<std::size_t>(p);g_ring.upload(binding,p,n);return p+n;}
const std::uint8_t* run_frame_begin(const std::uint8_t* p){g_ring.begin_frame();return p;}
const std::uint8_t* run_frame_end(const std::uint8_t* p){g_ring.end_frame();return p;}
}
void uniform_block(unsigned binding,const void* data,std::size_t bytes){
    if(immediate()){g_ring.upload(binding,data,bytes);return;}
    auto& s=rec();s.put(Op(&run_uniform));s.put(binding);s.put_bytes(data,bytes);
}
std::uint8_t* uniform_block_reserve(unsigned binding,std::size_t bytes){
    if(immediate())return nullptr;
    auto& s=rec();s.put(Op(&run_uniform));s.put(binding);s.put(bytes);
    const auto at=s.bytes.size();s.bytes.resize(at+bytes);return s.bytes.data()+at;
}
void uniform_frame_begin(){if(immediate()){g_ring.begin_frame();return;}rec().put(Op(&run_frame_begin));}
void uniform_frame_end(){if(immediate()){g_ring.end_frame();return;}rec().put(Op(&run_frame_end));}

#ifdef OR2_GL_THREADED
// ---------------------------------------------------------------- the wrappers (gl_stream_redirect.hpp)
namespace w {
namespace {
Pool pool_buffers,pool_framebuffers,pool_queries,pool_renderbuffers,pool_samplers,pool_textures,pool_vertex_arrays;
const std::uint8_t* run_buffer_data(const std::uint8_t* p){
    const auto target=get<GLenum>(p);const auto usage=get<GLenum>(p);const auto size=get<GLsizeiptr>(p);const auto has=get<bool>(p);
    const auto n=get<std::size_t>(p);glBufferData(target,size,has?p:nullptr,usage);return p+n;}
const std::uint8_t* run_tex_image(const std::uint8_t* p){
    const auto target=get<GLenum>(p);const auto level=get<GLint>(p);const auto internal=get<GLint>(p);const auto w=get<GLsizei>(p);const auto h=get<GLsizei>(p);
    const auto border=get<GLint>(p);const auto format=get<GLenum>(p);const auto type=get<GLenum>(p);const auto has=get<bool>(p);const auto n=get<std::size_t>(p);
    glTexImage2D(target,level,internal,w,h,border,format,type,has?p:nullptr);return p+n;}
const std::uint8_t* run_tex_sub_image(const std::uint8_t* p){
    const auto target=get<GLenum>(p);const auto level=get<GLint>(p);const auto x=get<GLint>(p);const auto y=get<GLint>(p);const auto w=get<GLsizei>(p);const auto h=get<GLsizei>(p);
    const auto format=get<GLenum>(p);const auto type=get<GLenum>(p);const auto n=get<std::size_t>(p);
    glTexSubImage2D(target,level,x,y,w,h,format,type,p);return p+n;}
const std::uint8_t* run_compressed(const std::uint8_t* p){
    const auto target=get<GLenum>(p);const auto level=get<GLint>(p);const auto format=get<GLenum>(p);const auto w=get<GLsizei>(p);const auto h=get<GLsizei>(p);
    const auto border=get<GLint>(p);const auto n=get<std::size_t>(p);glCompressedTexImage2D(target,level,format,w,h,border,GLsizei(n),p);return p+n;}
const std::uint8_t* run_sampler_fv(const std::uint8_t* p){
    const auto s=get<GLuint>(p);const auto pname=get<GLenum>(p);GLfloat v[4];std::memcpy(v,p,sizeof v);glSamplerParameterfv(s,pname,v);return p+sizeof v;}
}
#define PLAIN(name,decl,types,args) void name decl{call<&::gl##name,OR2GL_UNPAREN types>args;}
#define OR2GL_UNPAREN(...) __VA_ARGS__
PLAIN(ActiveTexture,(GLenum a),(GLenum),(a))
PLAIN(BindBuffer,(GLenum a,GLuint b),(GLenum,GLuint),(a,b))
PLAIN(BindBufferBase,(GLenum a,GLuint b,GLuint c),(GLenum,GLuint,GLuint),(a,b,c))
PLAIN(BindBufferRange,(GLenum a,GLuint b,GLuint c,GLintptr d,GLsizeiptr e),(GLenum,GLuint,GLuint,GLintptr,GLsizeiptr),(a,b,c,d,e))
PLAIN(BindFramebuffer,(GLenum a,GLuint b),(GLenum,GLuint),(a,b))
PLAIN(BindRenderbuffer,(GLenum a,GLuint b),(GLenum,GLuint),(a,b))
PLAIN(BindSampler,(GLuint a,GLuint b),(GLuint,GLuint),(a,b))
PLAIN(BindTexture,(GLenum a,GLuint b),(GLenum,GLuint),(a,b))
PLAIN(BindVertexArray,(GLuint a),(GLuint),(a))
PLAIN(BlendEquation,(GLenum a),(GLenum),(a))
PLAIN(BlendEquationSeparate,(GLenum a,GLenum b),(GLenum,GLenum),(a,b))
PLAIN(BlendFuncSeparate,(GLenum a,GLenum b,GLenum c,GLenum d),(GLenum,GLenum,GLenum,GLenum),(a,b,c,d))
PLAIN(BlitFramebuffer,(GLint a,GLint b,GLint c,GLint d,GLint e,GLint f,GLint g,GLint h,GLbitfield i,GLenum j),
    (GLint,GLint,GLint,GLint,GLint,GLint,GLint,GLint,GLbitfield,GLenum),(a,b,c,d,e,f,g,h,i,j))
PLAIN(Clear,(GLbitfield a),(GLbitfield),(a))
PLAIN(ClearColor,(GLfloat a,GLfloat b,GLfloat c,GLfloat d),(GLfloat,GLfloat,GLfloat,GLfloat),(a,b,c,d))
PLAIN(ClearDepthf,(GLfloat a),(GLfloat),(a))
PLAIN(ClearStencil,(GLint a),(GLint),(a))
PLAIN(ColorMask,(GLboolean a,GLboolean b,GLboolean c,GLboolean d),(GLboolean,GLboolean,GLboolean,GLboolean),(a,b,c,d))
PLAIN(CopyImageSubData,(GLuint a,GLenum b,GLint c,GLint d,GLint e,GLint f,GLuint g,GLenum h,GLint i,GLint j,GLint k,GLint l,GLsizei m,GLsizei n,GLsizei o),
    (GLuint,GLenum,GLint,GLint,GLint,GLint,GLuint,GLenum,GLint,GLint,GLint,GLint,GLsizei,GLsizei,GLsizei),(a,b,c,d,e,f,g,h,i,j,k,l,m,n,o))
PLAIN(CullFace,(GLenum a),(GLenum),(a))
PLAIN(DeleteProgram,(GLuint a),(GLuint),(a))
PLAIN(DepthFunc,(GLenum a),(GLenum),(a))
PLAIN(DepthMask,(GLboolean a),(GLboolean),(a))
PLAIN(DepthRangef,(GLfloat a,GLfloat b),(GLfloat,GLfloat),(a,b))
PLAIN(Disable,(GLenum a),(GLenum),(a))
PLAIN(DisableVertexAttribArray,(GLuint a),(GLuint),(a))
PLAIN(DrawArrays,(GLenum a,GLint b,GLsizei c),(GLenum,GLint,GLsizei),(a,b,c))
PLAIN(DrawElements,(GLenum a,GLsizei b,GLenum c,const void* d),(GLenum,GLsizei,GLenum,const void*),(a,b,c,d))   // d: an offset into the bound buffer
PLAIN(DrawElementsBaseVertex,(GLenum a,GLsizei b,GLenum c,const void* d,GLint e),(GLenum,GLsizei,GLenum,const void*,GLint),(a,b,c,d,e))
PLAIN(Enable,(GLenum a),(GLenum),(a))
PLAIN(EnableVertexAttribArray,(GLuint a),(GLuint),(a))
PLAIN(FramebufferRenderbuffer,(GLenum a,GLenum b,GLenum c,GLuint d),(GLenum,GLenum,GLenum,GLuint),(a,b,c,d))
PLAIN(FramebufferTexture2D,(GLenum a,GLenum b,GLenum c,GLuint d,GLint e),(GLenum,GLenum,GLenum,GLuint,GLint),(a,b,c,d,e))
PLAIN(FrontFace,(GLenum a),(GLenum),(a))
PLAIN(PixelStorei,(GLenum a,GLint b),(GLenum,GLint),(a,b))
PLAIN(PolygonOffset,(GLfloat a,GLfloat b),(GLfloat,GLfloat),(a,b))
PLAIN(RenderbufferStorage,(GLenum a,GLenum b,GLsizei c,GLsizei d),(GLenum,GLenum,GLsizei,GLsizei),(a,b,c,d))
PLAIN(RenderbufferStorageMultisample,(GLenum a,GLsizei b,GLenum c,GLsizei d,GLsizei e),(GLenum,GLsizei,GLenum,GLsizei,GLsizei),(a,b,c,d,e))
PLAIN(SamplerParameterf,(GLuint a,GLenum b,GLfloat c),(GLuint,GLenum,GLfloat),(a,b,c))
PLAIN(SamplerParameteri,(GLuint a,GLenum b,GLint c),(GLuint,GLenum,GLint),(a,b,c))
PLAIN(Scissor,(GLint a,GLint b,GLsizei c,GLsizei d),(GLint,GLint,GLsizei,GLsizei),(a,b,c,d))
PLAIN(StencilFunc,(GLenum a,GLint b,GLuint c),(GLenum,GLint,GLuint),(a,b,c))
PLAIN(StencilMask,(GLuint a),(GLuint),(a))
PLAIN(StencilOp,(GLenum a,GLenum b,GLenum c),(GLenum,GLenum,GLenum),(a,b,c))
PLAIN(TexParameteri,(GLenum a,GLenum b,GLint c),(GLenum,GLenum,GLint),(a,b,c))
PLAIN(UseProgram,(GLuint a),(GLuint),(a))
PLAIN(VertexAttrib4f,(GLuint a,GLfloat b,GLfloat c,GLfloat d,GLfloat e),(GLuint,GLfloat,GLfloat,GLfloat,GLfloat),(a,b,c,d,e))
PLAIN(VertexAttribPointer,(GLuint a,GLint b,GLenum c,GLboolean d,GLsizei e,const void* f),(GLuint,GLint,GLenum,GLboolean,GLsizei,const void*),(a,b,c,d,e,f))   // f: an offset
PLAIN(Viewport,(GLint a,GLint b,GLsizei c,GLsizei d),(GLint,GLint,GLsizei,GLsizei),(a,b,c,d))
#undef PLAIN
// Data copied into the stream.
void BufferData(GLenum target,GLsizeiptr size,const void* data,GLenum usage){
    if(immediate()){glBufferData(target,size,data,usage);return;}
    auto& s=rec();s.put(Op(&run_buffer_data));s.put(target);s.put(usage);s.put(size);s.put(data!=nullptr);s.put_bytes(data,data?std::size_t(size):0u);
}
void TexImage2D(GLenum target,GLint level,GLint internal,GLsizei w,GLsizei h,GLint border,GLenum format,GLenum type,const void* data){
    if(immediate()){glTexImage2D(target,level,internal,w,h,border,format,type,data);return;}
    auto& s=rec();s.put(Op(&run_tex_image));s.put(target);s.put(level);s.put(internal);s.put(w);s.put(h);s.put(border);s.put(format);s.put(type);
    s.put(data!=nullptr);s.put_bytes(data,data?pixel_bytes(w,h,format,type):0u);
}
void TexSubImage2D(GLenum target,GLint level,GLint x,GLint y,GLsizei w,GLsizei h,GLenum format,GLenum type,const void* data){
    if(immediate()){glTexSubImage2D(target,level,x,y,w,h,format,type,data);return;}
    auto& s=rec();s.put(Op(&run_tex_sub_image));s.put(target);s.put(level);s.put(x);s.put(y);s.put(w);s.put(h);s.put(format);s.put(type);
    s.put_bytes(data,pixel_bytes(w,h,format,type));
}
void CompressedTexImage2D(GLenum target,GLint level,GLenum format,GLsizei w,GLsizei h,GLint border,GLsizei size,const void* data){
    if(immediate()){glCompressedTexImage2D(target,level,format,w,h,border,size,data);return;}
    auto& s=rec();s.put(Op(&run_compressed));s.put(target);s.put(level);s.put(format);s.put(w);s.put(h);s.put(border);s.put_bytes(data,std::size_t(size));
}
void SamplerParameterfv(GLuint sampler,GLenum pname,const GLfloat* v){
    if(immediate()){glSamplerParameterfv(sampler,pname,v);return;}
    auto& s=rec();s.put(Op(&run_sampler_fv));s.put(sampler);s.put(pname);
    GLfloat four[4]{v[0],v[1],v[2],v[3]};s.put(four);   // GL_TEXTURE_BORDER_COLOR (the only use)
}
// Names.
void GenBuffers(GLsizei n,GLuint* out){gen_from<&::glGenBuffers>(pool_buffers,n,out);}
void GenFramebuffers(GLsizei n,GLuint* out){gen_from<&::glGenFramebuffers>(pool_framebuffers,n,out);}
void GenQueries(GLsizei n,GLuint* out){gen_from<&::glGenQueries>(pool_queries,n,out);}
void GenRenderbuffers(GLsizei n,GLuint* out){gen_from<&::glGenRenderbuffers>(pool_renderbuffers,n,out);}
void GenSamplers(GLsizei n,GLuint* out){gen_from<&::glGenSamplers>(pool_samplers,n,out);}
void GenTextures(GLsizei n,GLuint* out){gen_from<&::glGenTextures>(pool_textures,n,out);}
void GenVertexArrays(GLsizei n,GLuint* out){gen_from<&::glGenVertexArrays>(pool_vertex_arrays,n,out);}
void DeleteBuffers(GLsizei n,const GLuint* v){delete_names<&::glDeleteBuffers>(n,v);}
void DeleteFramebuffers(GLsizei n,const GLuint* v){delete_names<&::glDeleteFramebuffers>(n,v);}
void DeleteQueries(GLsizei n,const GLuint* v){delete_names<&::glDeleteQueries>(n,v);}
void DeleteRenderbuffers(GLsizei n,const GLuint* v){delete_names<&::glDeleteRenderbuffers>(n,v);}
void DeleteSamplers(GLsizei n,const GLuint* v){delete_names<&::glDeleteSamplers>(n,v);}
void DeleteTextures(GLsizei n,const GLuint* v){delete_names<&::glDeleteTextures>(n,v);}
void DeleteVertexArrays(GLsizei n,const GLuint* v){delete_names<&::glDeleteVertexArrays>(n,v);}
// Answers: on the render thread, synchronously (shader building runs there whole: gl_program).
GLenum CheckFramebufferStatus(GLenum target){return immediate()?glCheckFramebufferStatus(target):GLenum(GL_FRAMEBUFFER_COMPLETE);}
GLenum GetError(){return immediate()?glGetError():GLenum(GL_NO_ERROR);}
void GetIntegerv(GLenum p,GLint* v){if(immediate())glGetIntegerv(p,v);else sync([&]{glGetIntegerv(p,v);});}
void GetRenderbufferParameteriv(GLenum t,GLenum p,GLint* v){if(immediate())glGetRenderbufferParameteriv(t,p,v);else sync([&]{glGetRenderbufferParameteriv(t,p,v);});}
const GLubyte* GetString(GLenum n){return immediate()?glGetString(n):sync_answer<const GLubyte*>([&]{return glGetString(n);});}
const GLubyte* GetStringi(GLenum n,GLuint i){return immediate()?glGetStringi(n,i):sync_answer<const GLubyte*>([&]{return glGetStringi(n,i);});}
GLuint CreateProgram(){return immediate()?glCreateProgram():sync_answer<GLuint>([]{return glCreateProgram();});}
GLuint CreateShader(GLenum t){return immediate()?glCreateShader(t):sync_answer<GLuint>([&]{return glCreateShader(t);});}
void AttachShader(GLuint a,GLuint b){if(immediate())glAttachShader(a,b);else sync([&]{glAttachShader(a,b);});}
void CompileShader(GLuint s){if(immediate())glCompileShader(s);else sync([&]{glCompileShader(s);});}
void LinkProgram(GLuint p){if(immediate())glLinkProgram(p);else sync([&]{glLinkProgram(p);});}
void DeleteShader(GLuint s){if(immediate())glDeleteShader(s);else sync([&]{glDeleteShader(s);});}
void ShaderSource(GLuint s,GLsizei n,const GLchar* const* t,const GLint* l){if(immediate())glShaderSource(s,n,t,l);else sync([&]{glShaderSource(s,n,t,l);});}
void GetShaderiv(GLuint s,GLenum p,GLint* v){if(immediate())glGetShaderiv(s,p,v);else sync([&]{glGetShaderiv(s,p,v);});}
void GetProgramiv(GLuint s,GLenum p,GLint* v){if(immediate())glGetProgramiv(s,p,v);else sync([&]{glGetProgramiv(s,p,v);});}
void GetShaderInfoLog(GLuint s,GLsizei n,GLsizei* l,GLchar* t){if(immediate())glGetShaderInfoLog(s,n,l,t);else sync([&]{glGetShaderInfoLog(s,n,l,t);});}
void GetProgramInfoLog(GLuint s,GLsizei n,GLsizei* l,GLchar* t){if(immediate())glGetProgramInfoLog(s,n,l,t);else sync([&]{glGetProgramInfoLog(s,n,l,t);});}
}
#endif
}
