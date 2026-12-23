#pragma once
#include <unordered_map>
#include <vector>
#include "gl_api.hpp"
#include "platform/pc_soft_d3d9.hpp"
#include <array>
#include <map>
#include <set>
#include <string>
namespace outrun::ps5_runtime {
// Keep the recovered vertex programs and D3D9 resource/state ownership. Raster,
// pixel shaders, depth/stencil, blend, render targets and reflections use GL.
class GlD3D9Device final:public platform::PcSoftD3D9Device {
public:
#if defined(OR2_PS5_PAYLOAD)||defined(OR2_GLES)
    static constexpr bool DefaultFrameQueries=false;
#else
    static constexpr bool DefaultFrameQueries=true;
#endif
    GlD3D9Device(unsigned width,unsigned height,bool frame_queries=DefaultFrameQueries);
    ~GlD3D9Device()override;
    std::uint32_t draw_indexed_primitive(std::uint32_t,std::int32_t,std::uint32_t,std::uint32_t,std::uint32_t,std::uint32_t)override;
    void draw_primitive_up(std::uint32_t,std::uint32_t,const void*,std::uint32_t)override;
    void clear(std::uint32_t,std::uint32_t,float,std::uint32_t)override;
    void set_render_target(std::uint32_t,std::uint32_t)override;
    void set_depth_stencil_surface(std::uint32_t)override;
    void unlock_rect(std::uint32_t)override;
    std::uint8_t* lock(std::uint32_t,std::uint32_t,std::uint32_t,std::uint32_t)override;
    void release(std::uint32_t)override;
    void begin_frame();void end_frame();
    // ASTC pack textures (texture_pack.hpp) when the GPU reads ASTC LDR (GLES 3.2 / KHR_texture_compression_astc_ldr).
    bool supports_astc()const override;
    std::size_t warm(std::uint32_t handle)override;
    // Precompile list (port): every program built is recorded as a line in `own` (its blobs, not
    // the driver's binary, so a list can ship with the app); precompile_begin() / _step() compile the programs of
    // `shipped` and `own` (or loads them from the program cache, gl_api.hpp), e.g. behind START's
    // loading picture, so a race loads them instead of compiling mid-drive. precompile_begin()
    // queues them; each precompile_step() compiles for about `budget_ms` (one program at least)
    // and answers true once the queue is empty, so the picture keeps being presented meanwhile.
    void set_program_list(const std::string& own,const std::string& shipped);
    void precompile_begin();
    bool precompile_step(double budget_ms);
    unsigned back_texture()const{return back_texture_;}
    std::uint64_t gpu_nanoseconds()const{return gpu_ns_;}
    // Port enhancements (Options > Settings), as the macOS Metal device: the
    // back buffer at any pixel size (the logical PC screen is stretched to it),
    // the 2D layer kept in the centred 4:3 rectangle of a wider back buffer
    // (pretransformed draws), and the 3D scene's antialiasing: MSAA (drawn
    // multisampled, resolved when the 2D layer starts) or FXAA over it then
    // (finish_scene, PC 42D710; end_frame when no 2D layer came). The setters
    // apply between frames.
    void resize_back_buffer(unsigned width,unsigned height);
    void set_ui_rect(bool on){ui_rect_=on;}
    void set_fxaa(bool on){fxaa_=on;}
    void set_msaa(unsigned samples){msaa_=samples==2||samples==4?samples:1;}
    void finish_scene();
    unsigned presentation_width()const{return back_w_;}
    unsigned presentation_height()const{return back_h_;}
    std::uint32_t fxaa_passes{},msaa_resolves{};
    std::uint64_t submitted_draws{};
private:
    void raster(const Vertex*,unsigned)override;
#ifdef OR2_GLES   // GLES (Android) only for now: the PS5 OpenGL build keeps triangle-by-triangle until tested there
    bool indexed_batches()const override{return true;}
#endif
    void indexed_batch(const Vertex*,unsigned,const std::uint16_t*,unsigned)override;
    Vertex gpu_vertex(const Vertex&)const;   // raster()'s per-vertex adjustment (pretransformed / half-pixel)
    void flush();void bind_target();void apply_state();void bind_textures();
    // GPU vertex programs ("native" draws, as the Metal device's): the recovered PC vertex program
    // runs on the GPU (the Switch build's uber shader, specialised per program) straight from the
    // game's vertex / index buffers, mirrored as GL buffers. Fans and other formats: the CPU path.
    // OR2_GL_CPU_VERTEX=1 sends every draw through the CPU path (comparisons).
    bool native_supported(std::uint32_t type,std::int32_t base,std::uint32_t start,std::size_t total);
    void native_draw(std::uint32_t type,std::int32_t base,std::uint32_t start,std::size_t total);
    unsigned gl_buffer(std::uint32_t handle,unsigned target);
    unsigned native_program(unsigned kind);
    std::string pixel_source(unsigned kind);
    void fragment_uniforms(unsigned kind);
    struct GlBuffer {unsigned id{};std::size_t size{};bool dirty{true};};std::map<std::uint32_t,GlBuffer> buffers_gl_;
    std::map<std::uint64_t,unsigned> native_programs_;std::map<std::uint32_t,std::string> ps_sources_;
    unsigned native_vao_{};
    std::string list_path_,shipped_list_;std::set<std::string> listed_;
    std::vector<std::string> precompile_queue_;std::size_t precompile_at_{};unsigned precompile_compiled_{},precompile_failed_{};
    double precompile_ms_{};
    void note_program(const std::string& line);
    // Uniform blocks (GLES): a persistently mapped ring (EXT_buffer_storage) in three per-frame
    // regions fenced against the GPU, bound by offset; a block equal to the last one at its
    // binding is not uploaded again. Without the extension: glBufferData per block.
    std::vector<std::uint8_t> last_uniform_[5];
    // Programs by their sources, kept for the device's life and shared by every shader pair that
    // makes the same one (loading one, even from the disk cache, is a 2-3 ms wait).
    unsigned pooled_program(const std::string& vertex,const std::string& fragment);
    std::map<std::pair<std::uint64_t,std::uint64_t>,unsigned> program_pool_;std::set<std::string> pooled_lines_;
    bool vs_uploaded_{};   // binding 3 holds vs_constants as of the last upload (this frame's ring region)
    struct IndexRange {std::uint32_t start,total,low,high;};
    std::unordered_map<std::uint32_t,std::vector<IndexRange>> index_ranges_;   // per index buffer: a draw's lowest / highest index
    // GL state cache: a draw sends only what differs from the last. Anything else touching GL
    // (the display between frames, FXAA / MSAA passes, texture uploads) clears it (invalidate_cache).
    struct GlCache {
        std::uint64_t known{};   // bit per cached item (StateBit in gl_d3d9.cpp)
        std::array<int,4> viewport{},scissor{};std::array<float,2> depth_range{},offset{};
        std::array<unsigned,6> caps{};unsigned front{},cull{},depth_func{},depth_mask{},stencil_mask{},program{},vao{},array_buffer{},element_buffer{};
        std::array<unsigned,3> stencil_func{},stencil_op{};std::array<unsigned,4> colour_mask{},blend_func{};std::array<unsigned,2> blend_eq{};
        std::array<unsigned,5> target{};   // framebuffer, colour texture, its target, level, depth renderbuffer
        unsigned active_unit{};std::array<unsigned,12> texture{},sampler{};
        struct Sampler {int min{},mag{},s{},t{},r{};float min_lod{},bias{};std::array<float,4> border{};};
        std::array<Sampler,6> sampler_state{};std::uint32_t sampler_known{};
        struct Attrib {unsigned buffer{};int size{};unsigned type{};int normalized{};int stride{};std::uintptr_t offset{};};
        std::array<Attrib,16> attrib{};std::uint32_t attrib_enabled{},attrib_known{},attrib_constant{};
    };
    GlCache cache_;
    // What bind_textures last left on each stage: the D3D texture and sampler words, and the GL names.
    struct BoundStage {std::uint32_t handle{};unsigned gl2d{},cube{};std::array<std::uint32_t,14> words{};};std::array<BoundStage,6> bound_stage_{};
    void invalidate_cache(){cache_=GlCache{};}
    void cached_use_program(unsigned);void cached_vao(unsigned);void cached_buffer(unsigned target,unsigned id);
    void cached_texture(unsigned unit,unsigned target,unsigned id);void cached_active_unit(unsigned unit);
public:
    std::uint64_t state_calls_skipped{};
private:
    void ring_begin_frame();void ring_end_frame();
public:
    std::uint64_t uniform_uploads{},uniform_reuses{},ring_overflows{};
private:
public:
    std::uint64_t native_draws{},cpu_vertex_draws{};
private:
    unsigned texture(std::uint32_t);unsigned depth(std::uint32_t);
    void uniform(unsigned binding,const void*,std::size_t);
    std::vector<Vertex> batch_;
    struct Texture {unsigned id{},target{};};std::map<std::uint32_t,Texture> textures_gl_;
    std::map<std::uint32_t,unsigned> depth_gl_;
    unsigned ibo_{};
    unsigned framebuffer_{},back_texture_{},back_depth_{},vao_{},vbo_{},ubo_[5]{},query_{},dummy2d_{},dummycube_{};
    unsigned programs_[3]{};bool query_live_{},frame_queries_{};
    unsigned samplers_[6]{};
    std::map<std::uint32_t,unsigned> shader_programs_;
    unsigned timer_{};std::uint64_t gpu_ns_{};
    void allocate_back(unsigned width,unsigned height);
    unsigned back_w_{},back_h_{};
    unsigned msaa_{1},msaa_samples_{},msaa_fbo_{},msaa_colour_{},msaa_depth_{};
    unsigned fxaa_program_{},fxaa_vao_{},fxaa_copy_{},fxaa_copy_w_{},fxaa_copy_h_{};
    bool msaa_live_{},ui_rect_{},fxaa_{},scene_finished_{},batch_rhw_{};
};
}
