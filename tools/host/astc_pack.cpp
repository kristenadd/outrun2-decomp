// ASTC texture pack builder (port tool, not original code; texture_pack.hpp).
//
// Finds every DDS texture in the retail game files (PMT models and stages, XST
// sprite banks: the .sz archives inflated, other files read as they are),
// decodes each one exactly as the port's D3DX loader does for the PMT loader's
// request (4 mip levels, or the full chain with the cube maps' filter), encodes
// every level with ARM's astcenc and writes
//
//   <out>/<HASH>_<w>x<h>.ktx
//
// which the game uses instead of the DDS when <out> is under
// <game>/textures/load (a GPU that reads ASTC: Apple silicon, Mali). Files
// already in <out> are kept (a rerun only encodes what is new).
//
//   astc_pack --game <game folder> --out <folder> [--astcenc <path>]
//             [--block 4x4|5x5|6x6|8x8] [--opaque-block <same>] [--quality -fast|-medium|-thorough]
//             [--jobs N] [--limit N]
//
// --block is used for textures with transparency, --opaque-block for the rest
// (default 4x4 / 6x6: 8 and 3.56 bits per texel; DXT5 / DXT1 are 8 / 4).
#include "platform/button_prompts.hpp"
#include "platform/pc_dds.hpp"
#include "platform/retail_asset_store.hpp"
#include "platform/texture_pack.hpp"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <spawn.h>
#include <string>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <vector>
extern char** environ;
using namespace outrun::platform;
namespace fs=std::filesystem;
namespace {
std::uint32_t le32(const std::uint8_t* p){std::uint32_t v;std::memcpy(&v,p,4);return v;}
std::string lower(std::string s){for(auto& c:s)c=char(std::tolower(static_cast<unsigned char>(c)));return s;}
bool read_file(const fs::path& p,std::vector<std::uint8_t>& out){
    std::ifstream in(p,std::ios::binary|std::ios::ate);if(!in)return false;
    out.resize(std::size_t(in.tellg()));in.seekg(0);in.read(reinterpret_cast<char*>(out.data()),std::streamsize(out.size()));return bool(in);
}
// The bytes a DDS file takes, from its header (D3DX reads no more): 0 when not a texture the port reads.
std::size_t dds_size(const std::uint8_t* p,std::size_t avail){
    if(avail<0x80||std::memcmp(p,"DDS ",4)!=0||le32(p+4)!=124u)return 0;
    const std::uint8_t* h=p+4;
    const std::uint32_t height=le32(h+8),width=le32(h+12),levels=std::max(1u,le32(h+24));
    const std::uint32_t pf=le32(h+76),fourcc=le32(h+80),bits=le32(h+84),caps2=le32(h+108);
    if(!width||!height||width>8192||height>8192||levels>16)return 0;
    unsigned block=0;bool bc=false;
    if(pf&4u){bc=true;if(fourcc==0x31545844u)block=8;else if(fourcc==0x33545844u||fourcc==0x35545844u)block=16;else return 0;}
    else if(bits!=32)return 0;
    std::size_t n=0;
    for(unsigned f=0;f<(caps2?6u:1u);++f){
        std::uint32_t w=width,hh=height;
        for(std::uint32_t l=0;l<levels;++l){
            n+=bc?std::size_t((w+3)/4)*((hh+3)/4)*block:std::size_t(w)*hh*4;
            w=std::max(1u,w/2);hh=std::max(1u,hh/2);
        }
    }
    n+=0x80;
    return n<=avail?n:0;
}
struct Item { std::uint32_t hash{},width{},height{};std::vector<std::uint8_t> dds;std::string source; };
bool write_tga(const fs::path& p,const std::vector<std::uint8_t>& rgba,std::uint32_t w,std::uint32_t h){
    std::vector<std::uint8_t> v(18,0);
    v[2]=2;v[12]=std::uint8_t(w);v[13]=std::uint8_t(w>>8);v[14]=std::uint8_t(h);v[15]=std::uint8_t(h>>8);v[16]=32;v[17]=0x28;   // top-left origin, 8 alpha bits
    v.reserve(18+rgba.size());
    for(std::size_t k=0;k<rgba.size();k+=4){v.push_back(rgba[k+2]);v.push_back(rgba[k+1]);v.push_back(rgba[k]);v.push_back(rgba[k+3]);}
    std::ofstream out(p,std::ios::binary);out.write(reinterpret_cast<const char*>(v.data()),std::streamsize(v.size()));return bool(out);
}
bool run(const std::vector<std::string>& args){
    std::vector<char*> argv;for(const auto& a:args)argv.push_back(const_cast<char*>(a.c_str()));argv.push_back(nullptr);
    pid_t pid;if(posix_spawn(&pid,argv[0],nullptr,nullptr,argv.data(),environ)!=0)return false;
    int status=0;if(waitpid(pid,&status,0)<0)return false;
    return WIFEXITED(status)&&WEXITSTATUS(status)==0;
}
// One level through astcenc: the blocks of its .astc output (16-byte header first).
bool encode_level(const std::string& astcenc,const fs::path& work,const std::vector<std::uint8_t>& rgba,std::uint32_t w,std::uint32_t h,
                  unsigned block,const std::string& quality,std::vector<std::uint8_t>& out,std::string& error){
    const auto tga=work/"in.tga",astc=work/"out.astc";
    if(!write_tga(tga,rgba,w,h)){error="cannot write "+tga.string();return false;}
    const std::string b=std::to_string(block)+"x"+std::to_string(block);
    if(!run({astcenc,"-cl",tga.string(),astc.string(),b,quality,"-silent","-j","1"})){error="astcenc failed";return false;}
    std::vector<std::uint8_t> bytes;
    if(!read_file(astc,bytes)||bytes.size()<16||le32(bytes.data())!=0x5CA1AB13u||bytes[4]!=block||bytes[5]!=block){error="bad astcenc output";return false;}
    const std::uint32_t ow=bytes[7]|(bytes[8]<<8)|(bytes[9]<<16),oh=bytes[10]|(bytes[11]<<8)|(bytes[12]<<16);
    const auto n=astc_level_bytes(w,h,block,block);
    if(ow!=w||oh!=h||bytes.size()!=16+n){error="astcenc output size";return false;}
    out.assign(bytes.begin()+16,bytes.end());
    return true;
}
unsigned parse_block(const char* v){
    const unsigned b=unsigned(std::atoi(v));
    if(!astc_gl_format(b,b)){std::fprintf(stderr,"block must be 4x4, 5x5, 6x6 or 8x8\n");std::exit(2);}
    return b;
}
}
int main(int argc,char** argv){
    std::string game,out_dir,astcenc,quality="-medium";unsigned alpha_block=4,opaque_block=6,jobs=std::max(1u,std::thread::hardware_concurrency());std::size_t limit=0;
    for(int i=1;i<argc;++i){
        const std::string a=argv[i];auto next=[&]{if(i+1>=argc){std::fprintf(stderr,"%s needs a value\n",a.c_str());std::exit(2);}return argv[++i];};
        if(a=="--game")game=next();else if(a=="--out")out_dir=next();else if(a=="--astcenc")astcenc=next();
        else if(a=="--block")alpha_block=parse_block(next());else if(a=="--opaque-block")opaque_block=parse_block(next());
        else if(a=="--quality")quality=next();else if(a=="--jobs")jobs=unsigned(std::max(1,std::atoi(next())));
        else if(a=="--limit")limit=std::size_t(std::atoll(next()));
        else{std::fprintf(stderr,"usage: astc_pack --game <dir> --out <dir> [--astcenc <path>] [--block 4x4] [--opaque-block 6x6] [--quality -medium] [--jobs N]\n");return 2;}
    }
    if(game.empty()||out_dir.empty()){std::fprintf(stderr,"--game and --out are required\n");return 2;}
    if(astcenc.empty()){
        const fs::path beside=fs::path(argv[0]).parent_path()/"astcenc";
        astcenc=fs::exists(beside)?beside.string():"astcenc";
    }
    if(!fs::path(astcenc).is_absolute()){std::fprintf(stderr,"give --astcenc as an absolute path\n");return 2;}
    std::error_code ec;fs::create_directories(out_dir,ec);

    // 1. Every DDS in the game files, by hash.
    std::map<std::uint32_t,Item> items;std::size_t files=0,found=0;
    for(auto r=fs::recursive_directory_iterator(game,fs::directory_options::skip_permission_denied,ec);!ec&&r!=fs::recursive_directory_iterator();r.increment(ec)){
        const auto rel=fs::relative(r->path(),game,ec);
        if(!rel.empty()&&lower(rel.begin()->string())=="textures"){if(r->is_directory(ec))r.disable_recursion_pending();continue;}
        if(!r->is_regular_file(ec))continue;
        const auto ext=lower(r->path().extension().string());
        if(ext==".ogg"||ext==".exe"||ext==".dll"||ext==".cache"||ext==".log")continue;
        std::vector<std::uint8_t> raw,data;
        if(!read_file(r->path(),raw))continue;
        ++files;
        if(ext==".sz"){std::string e;if(!retail_asset_inflate_sz(raw,data,&e))continue;}else data=std::move(raw);
        for(std::size_t at=0;at+0x80<=data.size();++at){
            if(data[at]!='D'||std::memcmp(data.data()+at,"DDS |",5)!=0)continue;
            const auto n=dds_size(data.data()+at,data.size()-at);
            if(!n)continue;
            ++found;
            const auto hash=button_prompts_xxh32(data.data()+at,n);
            auto [it,fresh]=items.try_emplace(hash);
            if(fresh){it->second.hash=hash;it->second.height=le32(data.data()+at+12);it->second.width=le32(data.data()+at+16);
                it->second.dds.assign(data.begin()+std::ptrdiff_t(at),data.begin()+std::ptrdiff_t(at+n));it->second.source=rel.string();}
            at+=n-1;
        }
    }
    std::printf("%zu files read, %zu DDS textures found, %zu different\n",files,found,items.size());

    // 2. Encode what is not in <out> yet.
    std::vector<const Item*> todo;std::size_t present=0;
    for(const auto& [h,item]:items){
        char name[48];std::snprintf(name,sizeof name,"%X_%ux%u.ktx",item.hash,item.width,item.height);
        if(fs::exists(fs::path(out_dir)/name))++present;else todo.push_back(&item);
    }
    if(limit&&todo.size()>limit)todo.resize(limit);
    std::printf("%zu already encoded, %zu to encode (%u jobs, %s, blocks %ux%u with alpha / %ux%u opaque)\n",present,todo.size(),jobs,quality.c_str(),
                alpha_block,alpha_block,opaque_block,opaque_block);
    std::atomic<std::size_t> next{0},done{0},failed{0};std::atomic<std::uint64_t> dds_bytes{0},astc_bytes{0},rgba_bytes{0};
    std::mutex print;
    const fs::path work_root=fs::temp_directory_path()/("astc_pack."+std::to_string(getpid()));
    auto worker=[&](unsigned id){
        const auto work=work_root/std::to_string(id);std::error_code e2;fs::create_directories(work,e2);
        for(;;){
            const auto k=next.fetch_add(1);if(k>=todo.size())return;
            const Item& item=*todo[k];
            std::string error;
            // The PMT loader's request (pc_pmt_loader.cpp 42E8C0): 4 levels, linear mip filter; cube maps the full chain, no filter.
            const bool cube=le32(item.dds.data()+4+108)!=0u;
            PcTextureFileRequest q{};q.data=item.dds.data();q.size=std::uint32_t(item.dds.size());q.cube=cube;
            q.width=q.height=0xffffffffu;q.pool=1;q.filter=1;q.mip_levels=cube?0xffffffffu:4u;q.mip_filter=cube?1u:3u;
            PcDdsTexture t;AstcTexture a;
            bool ok=pc_d3dx_texture_from_file(q,t,error);
            if(ok){
                bool opaque=true;
                const auto top=pc_dds_rgba(t,0,0);for(std::size_t i=3;i<top.size()&&opaque;i+=4)opaque=top[i]==255;
                const unsigned b=opaque?opaque_block:alpha_block;
                a.width=t.width;a.height=t.height;a.block_w=a.block_h=b;a.faces=std::uint32_t(t.faces.size());a.levels=t.levels;a.data.resize(a.faces);
                for(std::uint32_t f=0;f<a.faces&&ok;++f)for(std::uint32_t l=0;l<a.levels&&ok;++l){
                    const auto& lv=t.faces[f][l];const auto rgba=pc_dds_rgba(t,f,l);
                    std::vector<std::uint8_t> blocks;
                    ok=encode_level(astcenc,work,rgba,lv.width,lv.height,b,quality,blocks,error);
                    if(ok){astc_bytes+=blocks.size();rgba_bytes+=rgba.size();a.data[f].push_back(std::move(blocks));}
                }
            }
            char name[48];std::snprintf(name,sizeof name,"%X_%ux%u.ktx",item.hash,item.width,item.height);
            if(ok)ok=astc_ktx_write(fs::path(out_dir)/name,a,error);
            if(ok)dds_bytes+=item.dds.size()-0x80;else ++failed;
            const auto n=++done;
            std::lock_guard<std::mutex> lock(print);
            if(!ok)std::printf("FAILED %s (%s): %s\n",name,item.source.c_str(),error.c_str());
            if(n%100==0||n==todo.size()){std::printf("%zu / %zu\n",n,todo.size());std::fflush(stdout);}
        }
    };
    std::vector<std::thread> threads;for(unsigned j=0;j<jobs;++j)threads.emplace_back(worker,j);
    for(auto& t:threads)t.join();
    fs::remove_all(work_root,ec);
    std::printf("encoded %zu, failed %zu: DDS %.1f MB, decoded RGBA %.1f MB, ASTC %.1f MB\n",done.load()-failed.load(),failed.load(),
                double(dds_bytes)/1048576.0,double(rgba_bytes)/1048576.0,double(astc_bytes)/1048576.0);
    return failed?1:0;
}
