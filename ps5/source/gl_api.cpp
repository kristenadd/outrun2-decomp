#include "gl_api.hpp"
#include <algorithm>
#include <fstream>
#include <filesystem>
#include <cstring>
#include <chrono>
#include <cstdio>
#include <stdexcept>
#include <vector>
namespace outrun::ps5_runtime {
void gl_require(const char* operation){const auto error=glGetError();if(error!=GL_NO_ERROR)
    throw std::runtime_error(std::string(operation)+": GL error "+std::to_string(error));}
std::string gl_source(const std::string& glsl){
#ifdef OR2_GLES
    // The sources use nothing GLSL ES 3.20 lacks (explicit locations / bindings, std140,
    // switch, integer ops); only the version line and default precisions differ.
    // The #version line may follow comments (the generated pixel shaders start with one).
    const auto at=glsl.rfind("#version",0)==0?0:glsl.find("\n#version");
    if(at==std::string::npos)throw std::runtime_error("GLSL source without a #version line");
    const auto begin=at==0?0:at+1,end=glsl.find('\n',begin);
    if(end==std::string::npos)throw std::runtime_error("GLSL source is only a #version line");
    return "#version 320 es\nprecision highp float;precision highp int;precision highp sampler2D;precision highp samplerCube;\n"+
        glsl.substr(0,begin)+glsl.substr(end+1);
#else
    return glsl;
#endif
}
namespace {
std::string g_program_cache;
std::uint64_t fnv1a(const std::string& a,const std::string& b){
    std::uint64_t h=1469598103934665603ull;
    for(const auto* t:{&a,&b}){for(unsigned char c:*t){h^=c;h*=1099511628211ull;}h^=0xffu;h*=1099511628211ull;}
    return h;}
std::string cache_file(const std::string& v,const std::string& f){
    char name[32];std::snprintf(name,sizeof name,"%016llx.bin",static_cast<unsigned long long>(fnv1a(v,f)));return g_program_cache+"/"+name;}
}
void gl_set_program_cache(const std::string& dir){
    g_program_cache=dir;if(dir.empty())return;
    std::error_code ec;std::filesystem::create_directories(dir,ec);
    if(ec){std::fprintf(stderr,"[gl] program cache %s: %s\n",dir.c_str(),ec.message().c_str());g_program_cache.clear();}
}
bool gl_program_cached(const std::string& vertex,const std::string& fragment){
    if(g_program_cache.empty())return true;
    std::error_code ec;return std::filesystem::exists(cache_file(gl_source(vertex),gl_source(fragment)),ec);
}
unsigned gl_program(const std::string& vertex_text,const std::string& fragment_text){
#ifdef OR2_GL_THREADED   // compiled and linked whole on the render thread, in one wait
    if(or2gl::threaded()&&!or2gl::on_render_thread()){unsigned program=0;or2gl::sync([&]{program=gl_program(vertex_text,fragment_text);});return program;}
#endif
    const auto vertex=gl_source(vertex_text),fragment=gl_source(fragment_text);
#ifdef OR2_GLES
    // A binary from an earlier run (the driver may refuse it after an update: then compile).
    if(!g_program_cache.empty()){
        std::ifstream in(cache_file(vertex,fragment),std::ios::binary|std::ios::ate);
        if(in&&in.tellg()>8){
            std::vector<char> bytes(std::size_t(in.tellg()));in.seekg(0);in.read(bytes.data(),std::streamsize(bytes.size()));
            GLenum format;std::memcpy(&format,bytes.data(),4);
            const unsigned program=::glCreateProgram();
            ::glProgramBinary(program,format,bytes.data()+4,GLsizei(bytes.size()-4));
            GLint ok=0;::glGetProgramiv(program,GL_LINK_STATUS,&ok);
            if(ok){static unsigned loaded=0;if((++loaded&63u)==1u)std::fprintf(stderr,"[gl] programs loaded from the cache: %u\n",loaded);return program;}
            ::glDeleteProgram(program);::glGetError();
        }
    }
#endif
    const auto t0=std::chrono::steady_clock::now();
    struct Timed {std::chrono::steady_clock::time_point t0;std::size_t v,f;~Timed(){   // [gl] compile times
        static unsigned n=0;++n;const double ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-t0).count();
        std::fprintf(stderr,"[gl] program %u compiled and linked in %.0f ms (vertex %zu, fragment %zu chars)\n",n,ms,v,f);}} timed{t0,vertex.size(),fragment.size()};
    auto compile=[](GLenum stage,const std::string& text){
        const auto shader=glCreateShader(stage);const char* data=text.c_str();glShaderSource(shader,1,&data,nullptr);glCompileShader(shader);
        GLint ok=0;glGetShaderiv(shader,GL_COMPILE_STATUS,&ok);
        if(!ok){GLint n=0;glGetShaderiv(shader,GL_INFO_LOG_LENGTH,&n);std::vector<char> log(std::max(1,n));glGetShaderInfoLog(shader,n,nullptr,log.data());
            glDeleteShader(shader);throw std::runtime_error(std::string("PS5 GLSL compile: ")+log.data());}
        return shader;
    };
    const auto vs=compile(GL_VERTEX_SHADER,vertex);unsigned fs=0,program=0;
    try{fs=compile(GL_FRAGMENT_SHADER,fragment);program=glCreateProgram();glAttachShader(program,vs);glAttachShader(program,fs);
#ifdef OR2_GLES
        if(!g_program_cache.empty())::glProgramParameteri(program,GL_PROGRAM_BINARY_RETRIEVABLE_HINT,GL_TRUE);
#endif
        glLinkProgram(program);
        GLint ok=0;glGetProgramiv(program,GL_LINK_STATUS,&ok);
        if(!ok){GLint n=0;glGetProgramiv(program,GL_INFO_LOG_LENGTH,&n);std::vector<char> log(std::max(1,n));glGetProgramInfoLog(program,n,nullptr,log.data());
            throw std::runtime_error(std::string("PS5 GLSL link: ")+log.data());}
        glDeleteShader(vs);glDeleteShader(fs);gl_require("program link");
#ifdef OR2_GLES
        if(!g_program_cache.empty()){   // keep it for the next run
            GLint size=0;::glGetProgramiv(program,GL_PROGRAM_BINARY_LENGTH,&size);
            if(size>0){std::vector<char> bytes(std::size_t(size)+4);GLenum format=0;GLsizei got=0;
                ::glGetProgramBinary(program,size,&got,&format,bytes.data()+4);
                if(got>0){std::memcpy(bytes.data(),&format,4);std::ofstream out(cache_file(vertex,fragment),std::ios::binary);out.write(bytes.data(),std::streamsize(got)+4);}
                ::glGetError();}
        }
#endif
        return program;
    }catch(...){glDeleteShader(vs);if(fs)glDeleteShader(fs);if(program)glDeleteProgram(program);throw;}
}
}
