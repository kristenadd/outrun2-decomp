#include "enhancements/frame_rate.hpp"
#include "platform/bulk_fallback.hpp"
#include "platform/race_traffic_runtime.hpp"
#include "platform/translated_crt.hpp"   // the request manager's heap
#include "system/exe_image.hpp"           // the request manager's .data 64F000
#include "platform/title_owner.hpp"          // 465160 sprite resources (request objects)
#include "platform/frontend_ui_resources.hpp"
#include "platform/native_runtime.hpp"
#include "platform/race_area_runtime.hpp"
#include "platform/race_manager_runtime.hpp"
#include "platform/native_race_effects.hpp"
#include "platform/race_player_car.hpp"
#include "platform/vehicle_constructor.hpp"
#include "platform/vehicle_body_init.hpp"
#include "platform/frontend_profiles.hpp"
#include "driving/pc_transmission.hpp"
#include "driving/pc_car_services.hpp"
#include "driving/pc_camera.hpp"
#include "platform/race_ghosts.hpp"
#include "platform/race_hud_navi.hpp"
#include "platform/race_hud_runtime.hpp"
#include "platform/race_end_runtime.hpp"   // 84BCF8 miles word (4F2B20)
#include "platform/pc_address_view.hpp"
#include "platform/retail_asset_store.hpp"
#include "driving/pc_common_control.hpp"
#include "driving/pc_x87.hpp"
#include "driving/pc_crash.hpp"
#include "driving/pc_wrecker.hpp"
#include "driving/pc_course_query.hpp"
#include "driving/pc_car_services_ghost.hpp"
#include "driving/pc_course_world.hpp"
#include "driving/pc_ground_collision.hpp"
#include "driving/pc_collision.hpp"
#include "driving/pc_wall_geometry.hpp"
#include "platform/pc_scene_renderer.hpp"
#include "platform/pc_render_flush.hpp"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <sstream>
#include <cstddef>
#include "system/perf.hpp"
#include "platform/race_translated.hpp"
#include "recomp/x86rt.hpp"
#include "platform/pc_network.hpp"
#include "platform/race_variant_owners.hpp"
#include <cstdlib>
#include <stdexcept>
#include "driving/service_hole.hpp"
namespace outrun::platform {
bool native_mission_type4_4962a0(const NativeRuntimeContext&);
extern const TranslatedFunction network_cars_functions[];
extern const TranslatedCodeData network_cars_code_data[];
namespace {
// Synthetic PC addresses of the racer setup tables ([80FB00] / [80FB1C] / [80FB20] / [80FB30]).
constexpr std::uint32_t RacersBase=0x5d000000u,Table1cBase=0x5d100000u,Table20Base=0x5d200000u,Table30Base=0x5d300000u;
std::string hex(std::uint32_t v){char t[16];std::snprintf(t,sizeof t,"%X",v);return t;}
struct TrafficUnported : std::runtime_error {
    std::uint32_t pc;
    TrafficUnported(std::uint32_t p,const std::string& why):std::runtime_error("PC "+hex(p)+": "+why),pc(p){}
};
void put32(std::uint8_t* p,std::uint32_t v){std::memcpy(p,&v,4);}
std::uint32_t get32(const std::uint8_t* p){std::uint32_t v;std::memcpy(&v,p,4);return v;}
// Event records 799B30 (+0x3C each) and flags 79FB48 as the PC lays them out.
void mirror_events(NativeRuntimeContext& c,NativeRaceTraffic& t){
    OR2_PERF_ZONE("traffic mirror_events");
    for(std::uint32_t id=0;id<410u;++id){
        const auto& s=c.event_state.slots[id];auto* b=t.events_799b30.data()+id*0x3cu;
        // descriptor_token..aux38: fifteen consecutive words in record order (+00..+38)
        static_assert(offsetof(driving::PcEventSlot,aux38)-offsetof(driving::PcEventSlot,descriptor_token)==0x38,"PcEventSlot record words");
        std::memcpy(b,&s.descriptor_token,0x3c);
        if(id<t.flags_79fb48.size())t.flags_79fb48[id]=s.flags;
    }
}
// The racer setup words 80FB00..80FB4F <-> RacerSetupState.
void racers_in(NativeRuntimeContext& c,NativeRaceTraffic& t){
    auto& r=c.mission.racers;auto* b=t.racers_80fb00.data();
    put32(b,r.racers_80fb00.empty()?0u:RacersBase);put32(b+4,r.count_80fb04);b[8]=r.flag_80fb08;b[9]=r.flag_80fb09;
    put32(b+0xc,r.config_80fb0c);put32(b+0x14,c.race.car_world.gate_80fb14);b[0x18]=r.v80fb18;
    put32(b+0x1c,r.table_80fb1c.empty()?0u:Table1cBase);put32(b+0x20,r.table_80fb20.empty()?0u:Table20Base);
    b[0x24]=r.v80fb24;put32(b+0x28,r.special_80fb28);put32(b+0x2c,r.v80fb2c);put32(b+0x30,r.table_80fb30.empty()?0u:Table30Base);
}
void racers_out(NativeRuntimeContext& c,NativeRaceTraffic& t){
    auto& r=c.mission.racers;const auto* b=t.racers_80fb00.data();
    auto same=[&](std::uint32_t off,std::uint32_t expect){if(get32(b+off)!=expect)throw TrafficUnported(0x80fb00u+off,"racer table pointer replaced");};
    same(0,r.racers_80fb00.empty()?0u:RacersBase);same(0x1c,r.table_80fb1c.empty()?0u:Table1cBase);
    same(0x20,r.table_80fb20.empty()?0u:Table20Base);same(0x30,r.table_80fb30.empty()?0u:Table30Base);
    r.count_80fb04=get32(b+4);r.flag_80fb08=b[8];r.flag_80fb09=b[9];r.config_80fb0c=get32(b+0xc);
    c.race.car_world.gate_80fb14=get32(b+0x14);r.v80fb18=b[0x18];r.v80fb24=b[0x24];
    r.special_80fb28=get32(b+0x28);r.v80fb2c=get32(b+0x2c);
    c.start_mode.scene_owner_special_driver_80fb28=std::int32_t(r.special_80fb28);
}
void map_memory(NativeRuntimeContext& c,NativeRaceTraffic& t){
    OR2_PERF_ZONE("traffic map_memory");
    t.map_shared=false;++t.map_serial;++t.maps_built;
    auto& m=t.memory;m.clear();
    native_race_requests_map(c,m);   // first: the area regions and the cells below shadow its words
    // The AREA owner's PC memory as its last callback built it: EXE ranges, the
    // area block 7D2D80.., the race manager block, the player car, the car works.
    for(const auto& r:native_race_area_memory(c,nullptr,false).regions()){
        if(r.writable)m.map(r.base,r.data,r.size);else m.map_const(r.base,r.data,r.size);}
    ghost_map_car_tables(m);                                   // model table 650500 and the car data tables
    if(!t.data_64de00.empty())m.map(0x64de00u,t.data_64de00.data(),t.data_64de00.size());
    if(!t.data_6a5df8.empty())m.map(0x6a5df8u,t.data_6a5df8.data(),t.data_6a5df8.size());
    {auto& r=c.mission.racers;   // racer setup words inside 64DE00..
        m.map(0x64deecu,reinterpret_cast<std::uint8_t*>(&r.names_64deec),4);m.map(0x64def0u,reinterpret_cast<std::uint8_t*>(&r.names_64def0),4);
        m.map(0x64df64u,reinterpret_cast<std::uint8_t*>(&r.profile_64df64),4);}
    t.state.map(m);
    // The request manager 7F9460 runs to 800AF8 (481250 / 4FAEB0 write up to +7688;
    // 46C3B0 reads [800AA0]); the traffic module's own words start at 800AF8. Its block
    // above begins at 800A00, so the manager's tail is mapped back over it: the manager
    // code and the native readers of its block (4FC390's +764C) see one copy.
    if(c.game_mode.game_variant==5u)
        m.map(0x800a00u,t.requests_7f9460.data()+(0x800a00u-NativeRaceTraffic::RequestsBase),0x800af8u-0x800a00u);
    auto& r=c.mission.racers;
    m.map(0x80fb00u,t.racers_80fb00.data(),t.racers_80fb00.size());
    if(!r.racers_80fb00.empty())m.map(RacersBase,r.racers_80fb00.data(),r.racers_80fb00.size());
    if(!r.table_80fb1c.empty())m.map(Table1cBase,r.table_80fb1c.data(),r.table_80fb1c.size());
    if(!r.table_80fb20.empty())m.map(Table20Base,r.table_80fb20.data(),r.table_80fb20.size());
    if(!r.table_80fb30.empty())m.map(Table30Base,r.table_80fb30.data(),r.table_80fb30.size());
    // [80FB0C]: the racer config of the selected Races record (Races.bin relocated at 30000000)
    if(!c.mission.races_relocated.empty())m.map_const(NativeRacesBlobBase,c.mission.races_relocated.data(),c.mission.races_relocated.size());
    native_race_attack_map(c,m);   // variant 9: 686254.. and RaceAttack.bin
    // words of other owners inside the module block 800A00..80FB00
    m.map(0x8037b8u,reinterpret_cast<std::uint8_t*>(&r.v8037b8),4);
    m.map(0x803710u,reinterpret_cast<std::uint8_t*>(&r.length_803710),4);
    m.map(0x804388u,reinterpret_cast<std::uint8_t*>(&r.per_lap_804388),2);
    m.map(0x8037bcu,reinterpret_cast<std::uint8_t*>(&c.race.manager.word_8037bc),2);
    put32(t.cell_680ad4.data(),r.v680ad4);put32(t.cell_680ad8.data(),r.v680ad8);
    static const bool trace_680ad4=std::getenv("OR2_680AD4_TRACE")!=nullptr;
    if(trace_680ad4){static std::uint32_t last=~0u;if(last!=r.v680ad4){last=r.v680ad4;std::fprintf(stderr,"[680ad4] traffic %u/%u\n",r.v680ad4,r.v680ad8);}}
    m.map(0x680ad4u,t.cell_680ad4.data(),4);m.map(0x680ad8u,t.cell_680ad8.data(),4);
    put32(t.seeds_6a4e2c.data(),r.seed_6a4e2c);m.map(0x6a4e2cu,t.seeds_6a4e2c.data(),t.seeds_6a4e2c.size());
    put32(t.cell_64e190.data(),std::uint32_t(r.v64e190));put32(t.cell_64e194.data(),std::uint32_t(r.v64e194));
    m.map(0x64e190u,t.cell_64e190.data(),4);m.map(0x64e194u,t.cell_64e194.data(),4);
    mirror_events(c,t);
    m.map(0x799b30u,t.events_799b30.data(),t.events_799b30.size());
    m.map(0x79fb48u,t.flags_79fb48.data(),t.flags_79fb48.size());
    put32(t.cell_799d18.data(),c.event_state.slots[8].work_token);m.map(0x799d18u,t.cell_799d18.data(),4);
    if(const auto car=c.event_state.slots[8].work_token)m.map(car,c.event_function36.car_select.car_799d18.data(),c.event_function36.car_select.car_799d18.size());
    m.map(0x82e7f0u,c.event_function36.car_select.body_82e7f0.data(),c.event_function36.car_select.body_82e7f0.size());   // the player's body work (a meteor hit 50B1xx scales its +5C)
    put32(t.cell_79f574.data(),c.event_state.slots[385].work_token);m.map(0x79f574u,t.cell_79f574.data(),4);
    if(const auto cam=c.event_state.slots[385].work_token)m.map(cam,c.event_function36.car_select.camera_79fe10.data(),0x3d0u);
    m.map(0x8367c0u,c.start_mode.scene_owner_models_8367c0.data(),c.start_mode.scene_owner_models_8367c0.size());
    // owners of words inside the module block 84BD00..84CE80: START's 4EFB50/4EFAF0 tables
    // (84BD08 appear table, 84BF60) and the AREA's 4EFD20 lane words 6A5DC4
    m.map(0x84bd08u,c.start_mode.scene_owner_table68.data(),c.start_mode.scene_owner_table68.size());
    m.map(0x84bf60u,c.start_mode.scene_owner_table6c.data(),c.start_mode.scene_owner_table6c.size());
    m.map(0x6a5dc4u,reinterpret_cast<std::uint8_t*>(native_race_area(c).light_words_6a5dc4.data()),24u);
    // 780228[type]: the course world's per-polygon length tables (u16), at synthetic bases;
    // every cell 0 once all four lanes are released (43DB00 clears each lane's root words).
    auto& world=c.start_mode.scene_owner_course_world;
    bool released=true;for(std::uint32_t k=0;k<4;++k)if(world.lane_loaded(k))released=false;
    if(released){t.cells_780228.fill(0);m.map(0x780228u,t.cells_780228.data(),t.cells_780228.size());}
    else{const auto tables=world.tables();
        for(std::uint32_t k=0;k<4;++k){
            const auto& L=tables.courses[k].runs.lengths;std::uint32_t at=0;
            if(tables.courses[k].runs.present&&L.size()){at=0x5d400000u+k*0x100000u;m.map_const(at,L.data(),L.size());}
            put32(t.cells_780228.data()+k*4u,at);
        }
        m.map(0x780228u,t.cells_780228.data(),t.cells_780228.size());}
    // 5E3140: the driving parameter arena (5051D0 stores 5E3140 + 4 * column in car +2B4)
    // (a copy: the native leaves take mutable views; nothing writes it)
    if(c.game_mode.driving_data&&c.game_mode.driving_data->parameter_arena.size()==DrivingParameterArenaBytes){
        if(t.parameters_5e3140.empty())t.parameters_5e3140=c.game_mode.driving_data->parameter_arena;
        m.map(0x5e3140u,t.parameters_5e3140.data(),t.parameters_5e3140.size());}
    // SCN_EFC (event 387): [79F5EC] and its work 780280 (4A25F0 night / tunnel bits), as native_race_effects maps them
    {auto& fx=c.race_effects;fx.scene.work_pointer_79f5ec=c.event_state.slots[387].work_token;fx.scene.map(m);}
    m.map(0x850ba0u,t.wall_850ba0.data(),t.wall_850ba0.size());   // 504E70 wall work (module .bss 850BA0..8514A0)
    // course objects: their works (440A60), the writable .data block 681200.. (ball shapes),
    // the renderer matrix slots 95D860.. as the last display left them (4AC440 / 411210(3))
    m.map(NativeRaceTraffic::ObjectWorkBase,t.object_works.data(),t.object_works.size());
    {auto& area=native_race_area(c);
        for(std::uint32_t l=0;l<3;++l){put32(t.cells_84d6c0.data()+l*4u,area.dynamics[l].payload);put32(t.cells_84d6c0.data()+0xcu+l*4u,area.placements[l].handle);}
        // Variant 5: START's 4F03A0(&table, 0) makes lane 0's handle 84D6CC the request
        // manager's copy of the placements (481650, in its heap) until a stage change's own
        // 46C380 / 4F03A0 replaces it; the request objects' spawner (521AE0: the beach balls)
        // takes its records from there (4F03E0(0)).
        if(c.game_mode.game_variant==5u&&!area.placements[0].handle&&c.start_mode.scene_owner_object_handle_84d6cc)
            put32(t.cells_84d6c0.data()+0xcu,c.start_mode.scene_owner_object_handle_84d6cc);
        m.map(0x84d6c0u,t.cells_84d6c0.data(),t.cells_84d6c0.size());
        // the race manager's 4F0DD0 block 84CEC8..84D8F4 around the lane cells: object records
        // (4F0BD0 / 4F0E40), the 84D8E0 frame and 84D8F0; the first record's head 84CEA0 here
        auto& vis=c.race.manager.visibility_84cec8;
        m.map(0x84cea0u,t.record_head_84cea0.data(),t.record_head_84cea0.size());
        m.map(0x84cec8u,vis.data(),0x84d6c0u-0x84cec8u);
        m.map(0x84d6d8u,vis.data()+(0x84d6d8u-0x84cec8u),vis.size()-(0x84d6d8u-0x84cec8u));}
    if(!t.data_681200.empty())m.map(0x681200u,t.data_681200.data(),t.data_681200.size());
    m.map_const(0x95d860u,c.race_effects.render_95d860.data(),c.race_effects.render_95d860.size());
    if(c.game_mode.game_variant==5u&&!m.mapped(0x842110u,4))   // the race clock (4AF500, the request manager)
        m.map_const(0x842110u,reinterpret_cast<const std::uint8_t*>(&c.race.clock.time_842110),4);
    // Heart Attack (2) and the request manager (5, 45BD30 / 45BCD0 inline on the voice queue):
    // NAVI words, voice, robots (45C450, 46D250..)
    if(c.game_mode.game_variant==2u||c.game_mode.game_variant==5u)native_race_hud_map_heart(c,m);
    if(c.game_mode.game_variant==5u)   // the race end's miles word (the request manager adds to it)
        m.map(0x84bcf8u,native_race_end(c).state.miles.data()+(0x84bcf8u-PcRaceEndState::MilesBase),4);
    if(c.game_mode.game_variant==5u&&!m.mapped(0x7c23e0u,4)){   // the active license 7C23E0 (500150: [7C274E + n*2])
        auto& license=c.event_function36.frontend_profiles.active;
        m.map(0x7c23e0u,license.data(),license.size());
    }
    // the AREA's course road tables (46FC40 streamer): 804480 (6 x 1030), 800DA8 (2 x 1030), 80A670 (12 x 70C)
    {auto& o=native_race_area(c);
        m.map(0x804480u,o.road_primary.data(),o.road_primary.size());
        m.map(0x800da8u,o.road_preload.data(),o.road_preload.size());
        m.map(0x80a670u,o.road_secondary.data(),o.road_secondary.size());}
    if(c.game_mode.game_variant==4u){   // LAN race (479130 traffic, the CommRace saves): the network blocks, CommRace, 7DD138, clock
        native_network_map_shared(m);
        auto& w=c.race.car_world;
        if(!m.mapped(0x7de418u,4))m.map(0x7de418u,w.commrace_7de418.data(),w.commrace_7de418.size());
        if(!m.mapped(0x7dd138u,1))m.map(0x7dd138u,&w.slot_7dd138,1);
        m.map(0x7f1938u,reinterpret_cast<std::uint8_t*>(&w.clock_7f1938),4);
    }
}
// The memory map of a car's or course object's control: the one the last such control left when only
// the event loop ran since (it writes the slots it passes: those are mirrored again), else built.
void share_map(NativeRuntimeContext& c,NativeRaceTraffic& t){
    if(!t.map_shared){map_memory(c,t);t.map_mark=t.memory.mark();t.map_event=t.event_now;return;}
    t.memory.release(t.map_mark);
    const auto from=std::min(t.map_event,t.event_now),to=std::min<std::uint32_t>(std::max(t.map_event,t.event_now),409u);
    for(std::uint32_t id=from;id<=to;++id){
        const auto& s=c.event_state.slots[id];
        std::memcpy(t.events_799b30.data()+id*0x3cu,&s.descriptor_token,0x3c);
        if(id<t.flags_79fb48.size())t.flags_79fb48[id]=s.flags;
    }
    t.map_event=t.event_now;++t.maps_shared;
    static const bool check=std::getenv("OR2_TRAFFIC_MAP_CHECK")!=nullptr;
    if(!check)return;
    // Proof (host runs): the full map must come out the same, and every word it mirrors too.
    const auto regions=t.memory.regions();
    std::vector<std::vector<std::uint8_t>> words;
    for(const auto& r:regions)words.emplace_back(r.data,r.data+std::min<std::size_t>(r.size,0x8000u));
    map_memory(c,t);t.map_mark=t.memory.mark();t.map_event=t.event_now;
    const auto& now=t.memory.regions();
    static unsigned bad=0;static std::uint64_t checked=0;++checked;
    bool same=now.size()==regions.size();std::uint32_t at=0;
    for(std::size_t k=0;same&&k<now.size();++k){
        same=now[k].base==regions[k].base&&now[k].data==regions[k].data&&now[k].size==regions[k].size&&now[k].writable==regions[k].writable
            &&std::memcmp(now[k].data,words[k].data(),words[k].size())==0;
        at=now[k].base;}
    if(!same&&++bad<=20)std::fprintf(stderr,"[map check] differs at region %x (%zu / %zu regions, event %u)\n",at,regions.size(),now.size(),t.event_now);
    if(checked%50000u==0u)std::fprintf(stderr,"[map check] %llu shared maps checked, %u differ\n",(unsigned long long)checked,bad);
}
void ints_out(NativeRuntimeContext& c,NativeRaceTraffic& t){
    auto& r=c.mission.racers;
    r.v680ad4=get32(t.cell_680ad4.data());r.v680ad8=get32(t.cell_680ad8.data());
    r.seed_6a4e2c=get32(t.seeds_6a4e2c.data());
    r.v64e190=std::int32_t(get32(t.cell_64e190.data()));r.v64e194=std::int32_t(get32(t.cell_64e194.data()));
    c.start_mode.manager_state_7f94c0=get32(t.requests_7f9460.data()+0x60u);   // 7F94C0 (481640)
}
}  // namespace
// 4A4010 GetRoadOfs on the native port (traffic cars and the player car): the service
// results it consumes are computed here (4A3F8A selector = +10D0 (measured), 43E3B0 road
// info when the cache is stale, 44DC50, 44DDC0's rolling word [[6A55C8]+7E], 479D90 /
// 46F7A0 for the lane classifier). `mem` maps the AREA block (7D2DA0, 7D33BC, 6A55C8).
// False when 47B890's route width failed on the lane path (the event is still updated).
bool native_get_road_ofs_4a4010(NativeRuntimeContext& c,PcRaceMemory& mem,driving::Bytes e,
                                driving::PcMatrixStack& matrices,bool gate_80fb14,std::string& error){
    driving::PcGetRoadOfsInputs in{};
    in.cache.selector_result=driving::pc_road_cache_selector_4a3f8a(e);
    const std::int32_t hint=e.i32(0x1c0);
    const bool same=in.cache.selector_result>=0&&e.u32(0x5c)==e.u32(0x10c0)&&e.i16(0x64)==e.i16(0x10c8)&&
        e.u32(0x68)==e.u32(0x10cc)&&hint==in.cache.selector_result;
    const auto tables=c.start_mode.scene_owner_course_world.tables_or_empty();
    if(!same){
        driving::PcRoadInfoContext road{tables,matrices,{c.game_mode.course_runtime.zero_7d3124[1],c.game_mode.course_runtime.zero_7d3178[1]}};
        in.cache.query_success=driving::pc_get_cs_road_info_by_cs_len(e.sub(0x105c,0x64),e.sub(0x5c,0x10),hint,road);
        for(std::size_t k=0;k<in.cache.query_output.size();++k)in.cache.query_output[k]=e.u8(0x105c+k);
    }
    in.use_lane_classifier=gate_80fb14;
    {   // 44DC50: 44C8D0(key) ? [[rec+14]] : [[7D2DF4]]
        std::uint32_t rec=0;const std::int32_t n=mem.i32(0x7d33c4u);const std::uint32_t base=mem.u32(0x7d33bcu);
        for(std::int32_t k=0;k<n;++k)if(mem.u32(base+std::uint32_t(k)*0x78u+4u)==e.u32(0x68)){rec=base+std::uint32_t(k)*0x78u;break;}
        in.lane.stage_unique=mem.i32(mem.u32(rec?rec+0x14u:0x7d2df4u));
    }
    in.lane.rolling_reference=mem.u16(mem.u32(0x6a55c8u)+0x7eu);
    in.lane.protected_gate_value=driving::PcRoadStageGateValue44f0f0;
    auto& area=native_race_area(c);
    const auto arena=area.road_arena();
    std::vector<driving::Bytes> prim,sec;
    for(unsigned k=0;k<6;++k)prim.push_back(arena.primary.sub(k*driving::PcRoadPrimaryBlock,driving::PcRoadPrimaryBlock));
    for(unsigned k=0;k<12;++k)sec.push_back(arena.secondary.sub(k*driving::PcRoadSecondaryBlock,driving::PcRoadSecondaryBlock));
    const driving::PcRoadSampleTables samples{prim.data(),prim.size(),sec.data(),sec.size()};
    // 47B890's 479D90 / 46F7A0 inputs (used only on its +4 bit 0 / +5C != 1 path)
    bool width_failed=false;
    const bool classifier_width=in.use_lane_classifier&&(e.u8(4)&1u)&&e.i32(0x5c)!=1;
    if(classifier_width){
        try{
            std::array<std::uint8_t,0x10> place{};for(unsigned k=0;k<0x10;++k)place[k]=e.u8(0x5c+k);place[0xa]=2;
            const auto r=driving::pc_route_width_479d90(driving::Bytes(place.data(),place.size()),0,3,arena,mem.bytes(0x7d2da0u,64),mem.bytes(0x7d3190u,64),matrices);
            in.lane.route_width=float(r.value);
            in.lane.route_flags=driving::pc_route_flags_46f7a0(e,arena);
        }catch(const std::exception& x){width_failed=true;error=x.what();}
    }
    driving::get_road_ofs_4a4010(e,in,mem.bytes(0x7d2da0u,64),samples);
    return !(width_failed&&e.i32(0x27c)==0);
}

namespace {
const TranslatedModule* requests_clock_module();   // below: the request manager's chained leaves
void map_course_world_pc(PcRaceMemory& m,const CourseWorldRuntime& world);   // below: the course roots 780100..
// 40A240: D3DXMatrixInverse(cur, NULL, cur) (row-major 4x4, float); a singular matrix stays as is.
void matrix_invert_current(driving::PcMatrixStack& matrices){
    std::array<std::uint8_t,0x40> b{};driving::pc_matrix_get(matrices,driving::Bytes(b.data(),b.size()));
    float m[16],inv[16];std::memcpy(m,b.data(),64);
    inv[0]=m[5]*m[10]*m[15]-m[5]*m[11]*m[14]-m[9]*m[6]*m[15]+m[9]*m[7]*m[14]+m[13]*m[6]*m[11]-m[13]*m[7]*m[10];
    inv[4]=-m[4]*m[10]*m[15]+m[4]*m[11]*m[14]+m[8]*m[6]*m[15]-m[8]*m[7]*m[14]-m[12]*m[6]*m[11]+m[12]*m[7]*m[10];
    inv[8]=m[4]*m[9]*m[15]-m[4]*m[11]*m[13]-m[8]*m[5]*m[15]+m[8]*m[7]*m[13]+m[12]*m[5]*m[11]-m[12]*m[7]*m[9];
    inv[12]=-m[4]*m[9]*m[14]+m[4]*m[10]*m[13]+m[8]*m[5]*m[14]-m[8]*m[6]*m[13]-m[12]*m[5]*m[10]+m[12]*m[6]*m[9];
    inv[1]=-m[1]*m[10]*m[15]+m[1]*m[11]*m[14]+m[9]*m[2]*m[15]-m[9]*m[3]*m[14]-m[13]*m[2]*m[11]+m[13]*m[3]*m[10];
    inv[5]=m[0]*m[10]*m[15]-m[0]*m[11]*m[14]-m[8]*m[2]*m[15]+m[8]*m[3]*m[14]+m[12]*m[2]*m[11]-m[12]*m[3]*m[10];
    inv[9]=-m[0]*m[9]*m[15]+m[0]*m[11]*m[13]+m[8]*m[1]*m[15]-m[8]*m[3]*m[13]-m[12]*m[1]*m[11]+m[12]*m[3]*m[9];
    inv[13]=m[0]*m[9]*m[14]-m[0]*m[10]*m[13]-m[8]*m[1]*m[14]+m[8]*m[2]*m[13]+m[12]*m[1]*m[10]-m[12]*m[2]*m[9];
    inv[2]=m[1]*m[6]*m[15]-m[1]*m[7]*m[14]-m[5]*m[2]*m[15]+m[5]*m[3]*m[14]+m[13]*m[2]*m[7]-m[13]*m[3]*m[6];
    inv[6]=-m[0]*m[6]*m[15]+m[0]*m[7]*m[14]+m[4]*m[2]*m[15]-m[4]*m[3]*m[14]-m[12]*m[2]*m[7]+m[12]*m[3]*m[6];
    inv[10]=m[0]*m[5]*m[15]-m[0]*m[7]*m[13]-m[4]*m[1]*m[15]+m[4]*m[3]*m[13]+m[12]*m[1]*m[7]-m[12]*m[3]*m[5];
    inv[14]=-m[0]*m[5]*m[14]+m[0]*m[6]*m[13]+m[4]*m[1]*m[14]-m[4]*m[2]*m[13]-m[12]*m[1]*m[6]+m[12]*m[2]*m[5];
    inv[3]=-m[1]*m[6]*m[11]+m[1]*m[7]*m[10]+m[5]*m[2]*m[11]-m[5]*m[3]*m[10]-m[9]*m[2]*m[7]+m[9]*m[3]*m[6];
    inv[7]=m[0]*m[6]*m[11]-m[0]*m[7]*m[10]-m[4]*m[2]*m[11]+m[4]*m[3]*m[10]+m[8]*m[2]*m[7]-m[8]*m[3]*m[6];
    inv[11]=-m[0]*m[5]*m[11]+m[0]*m[7]*m[9]+m[4]*m[1]*m[11]-m[4]*m[3]*m[9]-m[8]*m[1]*m[7]+m[8]*m[3]*m[5];
    inv[15]=m[0]*m[5]*m[10]-m[0]*m[6]*m[9]-m[4]*m[1]*m[10]+m[4]*m[2]*m[9]+m[8]*m[1]*m[6]-m[8]*m[2]*m[5];
    const float det=m[0]*inv[0]+m[1]*inv[4]+m[2]*inv[8]+m[3]*inv[12];
    if(det==0.0f)return;
    const float r=1.0f/det;for(float& v:inv)v*=r;
    std::memcpy(b.data(),inv,64);driving::pc_matrix_load(matrices,driving::Bytes(b.data(),b.size()));
}
// The request manager's display 46C210 reaches the D3D device [89BD60] itself in 5064E0 (the
// road strip of a request whose +C is 9: type 0x16 on the reverse courses): saved / set render
// and texture stage states, SetTexture(0, 0), SetFVF(XYZ), SetVertexShader(0), one
// DrawPrimitiveUP(strip) of the manager's +1A4 vertices, the states restored. The bulk display
// runs with this recorder as its device: reads answer the renderer's current state; every
// other call is queued (a RequestsDeviceCommand marker in the draw list, the vertices copied)
// and replayed on the renderer in draw-list order by native_race_requests_display. A device
// call outside that set throws (the display latches, reported).
constexpr std::uint32_t RequestsDeviceCommand=0x0000014cu;   // draw-list marker (not a PC)
struct RequestsDeviceCall {
    enum Kind:std::uint8_t {RenderState,StageState,Texture,Fvf,VertexShader,Transform,RenderGlobals,DrawUp} kind{};
    std::uint32_t a{},b{},c{},d{};
    std::vector<std::uint8_t> vertices;
    std::array<float,16> matrix{};
};
class RequestsRecordingDevice final:public PcD3D9Device {
public:
    RequestsRecordingDevice(PcD3D9Device& real,std::vector<RequestsDeviceCall>& calls,std::vector<PcVehicleDrawCall>& draws)
        :real_(real),calls_(calls),draws_(draws){}
    void queue(RequestsDeviceCall call){
        PcVehicleDrawCall d{};d.pc=RequestsDeviceCommand;d.argc=1;d.args[0]=std::uint32_t(calls_.size());
        calls_.push_back(std::move(call));draws_.push_back(d);}
    std::uint32_t get_render_state(std::uint32_t s)override{return real_.get_render_state(s);}
    std::uint32_t get_texture_stage_state(std::uint32_t st,std::uint32_t t)override{return real_.get_texture_stage_state(st,t);}
    void set_render_state(std::uint32_t s,std::uint32_t v)override{queue({RequestsDeviceCall::RenderState,s,v});}
    void set_texture_stage_state(std::uint32_t st,std::uint32_t t,std::uint32_t v)override{queue({RequestsDeviceCall::StageState,st,t,v});}
    void set_texture(std::uint32_t st,std::uint32_t tex)override{
        if(tex)unsupported("SetTexture with a texture");
        queue({RequestsDeviceCall::Texture,st,0u});}
    void set_fvf(std::uint32_t f)override{queue({RequestsDeviceCall::Fvf,f});}
    void set_vertex_shader(std::uint32_t v)override{
        if(v)unsupported("SetVertexShader with a shader");
        queue({RequestsDeviceCall::VertexShader,0u});}
    void set_transform(std::uint32_t state,const float m[16])override{
        RequestsDeviceCall c{RequestsDeviceCall::Transform,state};std::memcpy(c.matrix.data(),m,64);queue(std::move(c));}
    void draw_primitive_up(std::uint32_t type,std::uint32_t count,const void* data,std::uint32_t stride)override{
        std::uint32_t n=0;
        switch(type){case 4:n=count*3u;break;case 5:case 6:n=count?count+2u:0u;break;default:unsupported("DrawPrimitiveUP type");}
        RequestsDeviceCall c{RequestsDeviceCall::DrawUp,type,count,stride};
        const auto* p=static_cast<const std::uint8_t*>(data);c.vertices.assign(p,p+std::size_t(n)*stride);
        queue(std::move(c));}
    // Everything else the request display does not do.
    std::uint32_t create_vertex_buffer(std::uint32_t,std::uint32_t,std::uint32_t,std::uint32_t)override{unsupported("CreateVertexBuffer");}
    std::uint32_t create_index_buffer(std::uint32_t,std::uint32_t,std::uint32_t,std::uint32_t)override{unsupported("CreateIndexBuffer");}
    std::uint8_t* lock(std::uint32_t,std::uint32_t,std::uint32_t,std::uint32_t)override{unsupported("Lock");}
    void unlock(std::uint32_t)override{unsupported("Unlock");}
    std::uint32_t create_vertex_declaration(const PcVertexElement*)override{unsupported("CreateVertexDeclaration");}
    std::uint32_t create_vertex_shader(const std::uint32_t*)override{unsupported("CreateVertexShader");}
    void set_vertex_shader_constant_f(std::uint32_t,const float*,std::uint32_t)override{unsupported("SetVertexShaderConstantF");}
    std::uint32_t create_texture_from_file(const PcTextureFileRequest&)override{unsupported("D3DXCreateTextureFromFileInMemoryEx");}
    void release(std::uint32_t)override{unsupported("Release");}
    std::uint32_t get_texture(std::uint32_t)override{unsupported("GetTexture");}
    std::uint32_t get_sampler_state(std::uint32_t,std::uint32_t)override{unsupported("GetSamplerState");}
    void set_sampler_state(std::uint32_t,std::uint32_t,std::uint32_t)override{unsupported("SetSamplerState");}
    std::uint32_t draw_indexed_primitive(std::uint32_t,std::int32_t,std::uint32_t,std::uint32_t,std::uint32_t,std::uint32_t)override{unsupported("DrawIndexedPrimitive");}
    void set_vertex_declaration(std::uint32_t)override{unsupported("SetVertexDeclaration");}
    void set_stream_source(std::uint32_t,std::uint32_t,std::uint32_t,std::uint32_t)override{unsupported("SetStreamSource");}
    void set_indices(std::uint32_t)override{unsupported("SetIndices");}
    std::uint32_t create_pixel_shader(const std::uint32_t*)override{unsupported("CreatePixelShader");}
    void set_pixel_shader(std::uint32_t)override{unsupported("SetPixelShader");}
    void set_pixel_shader_constant_f(std::uint32_t,const float*,std::uint32_t)override{unsupported("SetPixelShaderConstantF");}
    std::uint32_t get_declaration(std::uint32_t,PcVertexElement*)override{unsupported("GetDeclaration");}
private:
    [[noreturn]] static void unsupported(const char* what){throw TrafficUnported(0x46c210u,std::string("request display device call not queued: ")+what);}
    PcD3D9Device& real_;
    std::vector<RequestsDeviceCall>& calls_;
    std::vector<PcVehicleDrawCall>& draws_;
};
struct Run {
    NativeRuntimeContext& c;
    NativeRaceTraffic& t;
    driving::PcMatrixStack& matrices;
    PcRaceContext* ctx{};
    NativeHeartBinding* heart{};
    PcSceneRenderer* renderer{};   // course object displays (4082B0 / 410740 / 4107A0)
    RequestsRecordingDevice* recorder{};   // the request display (46C210): 409E00 / 410670 queued in order
    void routed(std::uint32_t pc){++t.routed[pc];t.last_routed_pc=pc;}
    [[noreturn]] void missing(std::uint32_t pc,const std::string& why){++t.missing[pc];throw TrafficUnported(pc,why);}
    PcRaceMemory& m(){return t.memory;}
    driving::Bytes ev(std::uint32_t w){return m().bytes(w,0x10f0u);}
    driving::Bytes params(std::uint32_t w){return m().bytes(m().u32(w+0x2b4u),DrivingParameterViewBytes);}
    // The two feedback tables are read only (their default pointees are .rdata 5B3A30 / 5B3A3C):
    // copied into the views the crash leaves take.
    std::array<std::uint8_t,12> feedback_thresholds{};std::array<std::uint8_t,80> feedback_increments{};
    driving::PcImpactFeedback feedback(){
        const std::uint32_t a=m().u32(0x64deecu),b=m().u32(0x64def0u);
        for(std::uint32_t k=0;k<12;++k)feedback_thresholds[k]=m().u8(a+k);
        for(std::uint32_t k=0;k<80;++k)feedback_increments[k]=m().u8(b+k);
        return {driving::Bytes(feedback_thresholds.data(),12u),driving::Bytes(feedback_increments.data(),80u),m().u32(0x80fb14u)!=0u};}
    // 4A4010 GetRoadOfs: native_get_road_ofs_4a4010 (shared with the player car).
    void get_road_ofs(std::uint32_t w){
        std::string error;
        if(!native_get_road_ofs_4a4010(c,m(),ev(w),matrices,m().u32(0x80fb14u)!=0u,error))missing(0x479d90u,"47B890 route width: "+error);
    }
    // the selected Races record [83637C] (mission manager), -1 when none
    std::int32_t record(){
        const auto* races=c.start_mode.scene_owner_race_assets;const auto i=c.mission.manager.record_83637c;
        return (races&&i>=0&&std::uint32_t(i)<races->race_count)?i:-1;}
    std::uint32_t record_u32(std::uint32_t off){
        const auto* races=c.start_mode.scene_owner_race_assets;
        const std::size_t at=races->races_offset+std::size_t(record())*0x44u+off;
        if(at+4u>races->bytes.size())missing(0x4f1a90u,"Races record outside Races.bin");
        std::uint32_t v;std::memcpy(&v,races->bytes.data()+at,4);return v;}
    // events: the native event state, then the image refreshed for the module
    driving::PcEventServices car_services(){
        return driving::PcEventServices{this,[](void* u,std::uint32_t cb,std::uint32_t work,std::uint32_t){
            auto& self=*static_cast<Run*>(u);
            if(cb==0x4ad280u||cb==0x4704a0u||cb==0x4ad310u){traffic_car_init(*self.ctx,cb,work);++self.t.car_inits;return;}
            if(cb==0x470560u){self.m().put32(work+0x10d0u,0xffffffffu);++self.t.car_destroys;return;}
            throw TrafficUnported(cb,"traffic event callback outside the car function 0x55");},nullptr};
    }
    std::uint32_t operator()(const PcRaceCall& k){
        const auto pc=k.pc;const auto& a=k.args;
        switch(pc){
        // ---- event control ----
        case 0x440180u:routed(pc);driving::event_open_static_440180(c.event_state,a[0],a[1],c.event_descriptors,c.event_functions,car_services());mirror_events(c,t);return 0u;
        case 0x440200u:routed(pc);driving::event_close_immediate_440200(c.event_state,a[0],car_services());mirror_events(c,t);return 0u;
        case 0x440110u:routed(pc);driving::event_setup_440110(c.event_state,a[0],a[1],c.event_descriptors,c.event_functions);mirror_events(c,t);return 0u;
        case 0x4401d0u:routed(pc);driving::event_close_4401d0(c.event_state,a[0]);mirror_events(c,t);return 0u;
        case 0x440bb0u:routed(pc);driving::change_ctrl_func_440bb0(c.event_state,a[0],a[1]);mirror_events(c,t);return 0u;
        case 0x440bd0u:routed(pc);driving::change_disp_scene_440bd0(c.event_state,a[0],a[1]);mirror_events(c,t);return 0u;
        // ---- AREA block words (mapped) ----
        case 0x44be00u:routed(pc);return m().u32(0x7d33acu);
        case 0x44be10u:{routed(pc);const std::uint32_t p=m().u32(0x7d31dcu);return p?m().u32(p+4u):0xfu;}
        case 0x44be50u:routed(pc);return a[0]?(m().i32(0x7d2e88u)==0x14?1u:0u):(m().i32(0x7d2e80u)>9?1u:0u);
        case 0x44bed0u:routed(pc);return a[0]?0x7d3190u:0x7d2da0u;
        case 0x44bea0u:routed(pc);return 0x7d2da0u;   // mov eax,7D2DA0
        case 0x44bec0u:routed(pc);return 0x7d3190u;   // mov eax,7D3190
        case 0x44c520u:routed(pc);return m().u32(0x7d31d4u);
        case 0x44c990u:routed(pc);return (a[0]&0xffff0000u)|m().u16(m().u32(0x6a54e0u+a[0]*4u)+0x7eu);   // mov ax: EAX keeps the argument's upper bits

        case 0x44c940u:{routed(pc);   // 44C940: cache 635F2C/635F30, else the stage record +8 (as the race end binding)
            auto& rt=c.game_mode.course_runtime;
            if(std::int32_t(a[0])==rt.stage_key_635f2c)return std::uint32_t(rt.stage_value_635f30);
            const std::int32_t n=m().i32(0x7d33c4u);std::uint32_t v=0;
            if(n>0){const std::uint32_t base=m().u32(0x7d33bcu);
                for(std::int32_t i=0;i<n;++i)if(m().u32(base+std::uint32_t(i)*0x78u+4u)==a[0]){v=m().u32(base+std::uint32_t(i)*0x78u+8u);break;}}
            rt.stage_key_635f2c=std::int32_t(a[0]);rt.stage_value_635f30=std::int32_t(v);return v;}
        // ---- START / scene owner words ----
        case 0x456d60u:routed(pc);return c.race.car_world.commrace_7de418[0];
        case 0x499ba0u:routed(pc);return m().u8(0x8367c0u+std::uint32_t(std::int32_t(std::int8_t(a[0]))));
        case 0x4b00e0u:case 0x4b00d0u:   // [8421C0] == 5 / != 0 (as the race manager binding)
            if(!c.start_mode.scene_state_8421c0_known)missing(pc,"8421C0 unknown");
            routed(pc);return pc==0x4b00e0u?(c.start_mode.scene_state_8421c0==5u?1u:0u):(c.start_mode.scene_state_8421c0!=0u?1u:0u);
        case 0x4b01a0u:case 0x4b00f0u:   // variant 9 rival speed / last rank (race_variant_owners)
            routed(pc);return native_race_attack_value(c,pc,a.data(),k.argc);
        // ---- mission manager / START selection (as the race end binding) ----
        case 0x4962a0u:routed(pc);return native_mission_type4_4962a0(c)?1u:0u;
        case 0x4957f0u:routed(pc);return c.start_mode.selection_active_836374?1u:0u;   // mov al,[836374]
        case 0x495b00u:routed(pc);return c.game_mode.game_variant==4u?1u:0u;
        case 0x495800u:routed(pc);return c.mission.manager.timer_836388;
        case 0x495b20u:routed(pc);return record()>=0?record_u32(0x20u):0u;
        case 0x495880u:routed(pc);return record()>=0?record_u32(0x34u):0u;
        case 0x496390u:routed(pc);return (c.game_mode.game_variant!=4u&&record()>=0)?record_u32(8u):0u;
        case 0x4963b0u:routed(pc);return (c.game_mode.game_variant==4u&&record()>=0)?(record_u32(0xcu)?1u:0u):1u;
        case 0x49b2d0u:routed(pc);return std::uint16_t(c.game_mode.start_countdown);   // word 8367BC
        case 0x43f960u:routed(pc);return race_preset_43f960(c.start_mode.course_preset);
        case 0x55a930u:routed(pc);return c.start_mode.manager_state_7f94c0;            // [7F9460+60]
        case 0x43d470u:{routed(pc);if(a[0]>3u)missing(pc,"course type outside 0..3");
            const auto tables=c.start_mode.scene_owner_course_world.tables_or_empty();
            driving::PcCourseEndView v{std::nullopt,tables.courses[a[0]].runs.lengths};
            if(tables.courses[a[0]].runs.present)v.header=tables.courses[a[0]].runs.header;
            return driving::pc_course_end_position(v);}
        // ---- Heart Attack / NAVI globals: 45B510 = [7F8A50], 45D820 = [7F250C] (the request
        // cars' release, set by the heart setup), 45AFF0 = [7F24D0], 45B810 = byte [7F8A64].
        // Read from the NAVI blocks where they are mapped (variants 2 and 5), else 0. ----
        case 0x45b510u:case 0x45d820u:case 0x45aff0u:case 0x45b810u:{
            routed(pc);
            const std::uint32_t at=pc==0x45b510u?0x7f8a50u:pc==0x45d820u?0x7f250cu:pc==0x45aff0u?0x7f24d0u:0x7f8a64u;
            if(!m().mapped(at,4))return 0u;
            return pc==0x45b810u?m().u8(at):m().u32(at);}
        // ---- renderer: 414040 = mov eax,[8A89F4] (measured: the 128x128 texture of the loop
        // setup); 406630(token, texture) swaps that texture into a bank's texture slot
        // (PcSceneRenderer::texture_swap_406630; a swap it cannot apply is counted).
        case 0x414040u:{routed(pc);auto* r=c.race.robots.renderer;   // mov eax,[8A89F4]: the renderer's reflection cube
            if(r)native_car_reflection_init(*r);return r?r->globals().w(0x8a89f4):c.loop_setup_state.handle_8a89f4;}
        case 0x406630u:{routed(pc);auto* r=c.race.robots.renderer;
            if(!r||!r->texture_swap_406630(a[0],a[1]))++t.skipped_texture_swaps;return 0u;}
        // ---- course queries ----
        case 0x43eb60u:{   // GetYPositionProg(mode, point, &polygon, special, &kind): returns the last type
            routed(pc);
            const auto tables=c.start_mode.scene_owner_course_world.tables_or_empty();
            driving::CourseProbe p{m().f32(a[1]),m().f32(a[1]+4),m().f32(a[1]+8)};
            std::uint32_t polygon=a[2]?m().u32(a[2]):0xffffffffu,kind=a[4]?m().u32(a[4]):1u,special=a[3]?m().u32(a[3]):0u;
            driving::CourseWorldQuery q{tables,matrices,c.event_function36.car_select.race_prediction};
            const std::uint32_t r=driving::get_y_position_prog(q,a[0],p,a[2]?&polygon:nullptr,a[3]?&special:nullptr,a[4]?&kind:nullptr);
            m().putf(a[1],p.x);m().putf(a[1]+4,p.y);m().putf(a[1]+8,p.z);
            if(a[2])m().put32(a[2],polygon);if(a[3])m().put32(a[3],special);if(a[4])m().put32(a[4],kind);
            return r;}
        case 0x43f110u:{   // 43F110(-, mode, point, &polygon, special, &kind): the racer-branch course query
            routed(pc);
            auto svc=[&](std::uint32_t f,std::uint32_t arg){PcRaceCall q{};q.pc=f;q.argc=1;q.args[0]=arg;return (*this)(q);};
            const std::uint32_t branch=svc(0x451350u,svc(0x44c940u,svc(0x450380u,8u)));
            const auto tables=c.start_mode.scene_owner_course_world.tables_or_empty();
            driving::CourseProbe p{m().f32(a[2]),m().f32(a[2]+4),m().f32(a[2]+8)};
            std::uint32_t polygon=a[3]?m().u32(a[3]):0xffffffffu,kind=a[5]?m().u32(a[5]):1u,special=a[4]?m().u32(a[4]):0u;
            driving::CourseWorldQuery q{tables,matrices,c.event_function36.car_select.race_prediction};
            const std::uint32_t r=driving::get_y_position_branch_43f110(q,branch,a[1],p,a[3]?&polygon:nullptr,a[4]?&special:nullptr,a[5]?&kind:nullptr);
            m().putf(a[2],p.x);m().putf(a[2]+4,p.y);m().putf(a[2]+8,p.z);
            if(a[3])m().put32(a[3],polygon);if(a[4])m().put32(a[4],special);if(a[5])m().put32(a[5],kind);
            return r;}
        case 0x43ed20u:{   // 43ED20(type, mode, point, &polygon, &special, &kind): the place query of 43F730
            routed(pc);
            const auto tables=c.start_mode.scene_owner_course_world.tables_or_empty();
            driving::CourseProbe p{m().f32(a[2]),m().f32(a[2]+4),m().f32(a[2]+8)};
            std::uint32_t polygon=a[3]?m().u32(a[3]):0xffffffffu,kind=a[5]?m().u32(a[5]):1u,special=a[4]?m().u32(a[4]):0u;
            driving::CourseWorldQuery q{tables,matrices,c.event_function36.car_select.race_prediction};
            const std::uint32_t r=driving::get_y_position_43ed20(q,a[0],a[1],p,a[3]?&polygon:nullptr,a[4]?&special:nullptr,a[5]?&kind:nullptr,m().f32(0x599440u));
            m().putf(a[2]+4,p.y);
            if(a[3])m().put32(a[3],polygon);if(a[4])m().put32(a[4],special);if(a[5])m().put32(a[5],kind);
            return r;}
        case 0x43e3b0u:{   // GetCsRoadInfoByCsLen(out 0x64, place, polygon hint)
            routed(pc);
            const auto tables=c.start_mode.scene_owner_course_world.tables_or_empty();
            driving::PcRoadInfoContext road{tables,matrices,{c.game_mode.course_runtime.zero_7d3124[1],c.game_mode.course_runtime.zero_7d3178[1]}};
            return driving::pc_get_cs_road_info_by_cs_len(m().bytes(a[0],0x64u),m().bytes(a[1],0x10u),std::int32_t(a[2]),road)?1u:0u;}
        case 0x4a5830u:{   // the car constructor (queue 841AC0) over the car work a0
            routed(pc);
            if(!c.game_mode.driving_data)missing(pc,"driving data pack not loaded");
            VehicleParameterSelection sel{};
            sel.variant_83036d=c.start_mode.vehicle_variant_83036d;sel.loading_scene_7de418=c.race.car_world.commrace_7de418[0];
            sel.game_mode_780258=c.game_mode.game_variant;sel.flag_65a7ac=0;sel.flag_8514a0=c.event_function36.car_select.flag_8514a0;
            auto& g=c.race.car_world.ghost_83db30;
            if(!vehicle_construct_4a5830(ev(a[0]),c.vehicle_creation,*c.game_mode.driving_data,sel,driving::Bytes(g.data(),g.size())))
                missing(pc,"4A5830 rejected its queue / data");
            return 0u;}
        case 0x43e570u:{   // 43E570(out, place, polygon hint): run geometry of the place (out 0x58 bytes)
            routed(pc);const std::uint32_t kind=m().u32(a[1]);if(kind>3u)missing(pc,"course type outside 0..3");
            const auto tables=c.start_mode.scene_owner_course_world.tables_or_empty();
            return driving::course_run_geometry_43e570(tables.courses[kind],m().bytes(a[1],0xc),m().bytes(a[0],0x58),std::int32_t(a[2]))?1u:0u;}
        case 0x43e6c0u:{   // 43E6C0(out, place, polygon hint): 43E570 without the corner refresh
            routed(pc);const std::uint32_t kind=m().u32(a[1]);if(kind>3u)missing(pc,"course type outside 0..3");
            const auto tables=c.start_mode.scene_owner_course_world.tables_or_empty();
            return driving::course_run_length_43e6c0(tables.courses[kind],m().bytes(a[1],0xc),m().bytes(a[0],0x58),std::int32_t(a[2]))?1u:0u;}
        case 0x43d390u:{   // GetPolNormal(polygon, type, out)
            routed(pc);if(a[1]>3u)missing(pc,"course type outside 0..3");
            const auto tables=c.start_mode.scene_owner_course_world.tables_or_empty();
            const auto n=driving::course_collision_world_normal(tables.courses[a[1]],std::int32_t(a[0]),matrices,tables.transforms[a[1]!=0u?1:0]);
            m().putf(a[2],n.x);m().putf(a[2]+4,n.y);m().putf(a[2]+8,n.z);return 0u;}
        case 0x4a6cf0u:routed(pc);return traffic_progress_4a6cf0(*ctx,a[0]);
        case 0x4efb90u:routed(pc);return traffic_appear_rec_4efb90(*ctx,a[0]);
        case 0x4f0030u:routed(pc);return traffic_speed_rec_4f0030(*ctx,a[0],a[1]);
        case 0x44be30u:routed(pc);return m().i32(0x7d2e80u)>0x11?1u:0u;
        case 0x44b7b0u:{routed(pc);   // 44B7B0 (bridge 447F7A: al = [7D33D0]), as the race manager binding
            if(m().u8(0x7d33d0u)&&a[0]==0u)return 1u;
            const std::uint32_t sel=m().u32(0x7d3188u);
            if(m().i32(sel+0x2cu)==-1&&m().i32(sel+0x30u)==-1&&a[0]==0u){m().put8(0x7d33d0u,1u);return 1u;}
            return 0u;}
        case 0x45c440u:routed(pc);return c.race.car_world.heart_mode_7f2428;
        case 0x45c450u:case 0x45c460u:{routed(pc);   // mov eax,[7F2430]; mov ax,[eax(+2)]: the request record's words
            const std::uint32_t p=m().u32(0x7f2430u);return (p&0xffff0000u)|m().u16(p+(pc==0x45c460u?2u:0u));}
        case 0x44c8d0u:routed(pc);return race_area_record_44c8d0(m(),a[0]);
        case 0x4a3f80u:{
            // 4A3F80(car, polygon): the cached road quad of the car (+105C road info, +10C0 place,
            // +10D0 polygon). The protected 4A3F8A load is taken as EAX = [car+10D0]: the routine
            // stores the polygon there on success and the car inits / 470560 write -1 (inferred,
            // the at-mode harness reads 0 for every input).
            routed(pc);const std::uint32_t w=a[0];const std::int32_t hint=std::int32_t(a[1]);
            const std::int32_t cached=m().i32(w+0x10d0u);
            if(cached>=0){
                if(m().u32(w+0x5c)==m().u32(w+0x10c0)&&m().i16(w+0x64)==m().i16(w+0x10c8)&&m().u32(w+0x68)==m().u32(w+0x10cc)&&hint==cached)return 1u;
                m().put32(w+0x10d0u,0xffffffffu);
            }
            const auto tables=c.start_mode.scene_owner_course_world.tables_or_empty();
            driving::PcRoadInfoContext road{tables,matrices,{c.game_mode.course_runtime.zero_7d3124[1],c.game_mode.course_runtime.zero_7d3178[1]}};
            if(!driving::pc_get_cs_road_info_by_cs_len(m().bytes(w+0x105cu,0x64u),m().bytes(w+0x5cu,0x10u),hint,road))return 0u;
            m().put32(w+0x10d0u,std::uint32_t(hint));
            for(std::uint32_t q=0;q<0x10;q+=4)m().put32(w+0x10c0u+q,m().u32(w+0x5cu+q));
            return 1u;}
        // ---- traffic car set-up (SetOthcarWork 46E830 / racer cars) ----
        case 0x4874f0u:routed(pc);if(!vehicle_clear_4874f0(ev(a[0]),a[1]!=0u))missing(pc,"4874F0 car work view");return 0u;
        case 0x455c10u:routed(pc);   // movsx [7DF10B] + 1 (CommRace block 7DE418)
            return std::uint32_t(std::int32_t(std::int8_t(c.race.car_world.commrace_7de418[0x7df10bu-0x7de418u]))+1);
        case 0x5051d0u:{routed(pc);  // 2B4 = 5E3140 + 4 * column of the model's selection map
            if(!c.game_mode.driving_data)missing(pc,"driving data pack not loaded");
            VehicleParameterSelection sel{};
            sel.variant_83036d=c.start_mode.vehicle_variant_83036d;sel.loading_scene_7de418=c.race.car_world.commrace_7de418[0];
            sel.game_mode_780258=c.game_mode.game_variant;sel.flag_65a7ac=0;sel.flag_8514a0=c.event_function36.car_select.flag_8514a0;
            VehicleParameterChoice choice{};
            if(!vehicle_parameter_choice_5051d0(*c.game_mode.driving_data,a[1]&0xffu,sel,choice))missing(pc,"model outside the parameter maps");
            m().put32(a[0]+0x2b4u,choice.pc_address);return 0u;}
        case 0x487570u:routed(pc);if(!vehicle_gear_thresholds_487570(ev(a[0]),params(a[0])))missing(pc,"487570 gear count above 6");return 0u;
        case 0x4f6e40u:{routed(pc);   // 520950(model) = 5E8A88 + movsx(model)*0x3C (the traffic models' descriptors are EXE data)
            const std::uint32_t d=0x5e8a88u+std::uint32_t(std::int32_t(std::int8_t(m().u8(a[0]+0x11u))))*0x3cu;
            const auto* p=m().at(d,0x3c);std::array<std::uint8_t,0x3c> desc{};std::memcpy(desc.data(),p,desc.size());
            vehicle_collision_init_4f6e40(ev(a[0]),driving::Bytes(desc.data(),desc.size()));return 0u;}
        case 0x43d440u:{routed(pc);   // polygon +3C flags of type a0 (AX; EAX keeps the loaded upper bits)
            if(a[0]>3u)missing(pc,"course type outside 0..3");
            const auto tables=c.start_mode.scene_owner_course_world.tables_or_empty();
            const auto& t0=tables.courses[a[0]];
            if(!t0.polygons_present)return a[0]&0xffff0000u;
            if(a[1]==0xffffffffu)return 0xffff0000u;
            return ((a[1]<<6)&0xffff0000u)|std::uint16_t(t0.polygons.i16(std::size_t(a[1])*0x40u+0x3cu));}
        case 0x4960a0u:{routed(pc);   // 4960A0(car): speed above the record's limit (bridge 447C1F: EAX = Races record or 0)
            const std::uint32_t w=a[0];
            const float speed=m().f32(w+0x1c4)*m().f32(0x5a460cu);
            float limit=(m().f32(m().u32(w+0x2b4)+0x134cu)-m().f32(0x5b4454u))*m().f32(0x5b4450u)+m().f32(0x5b444cu);
            const bool type3=record()>=0&&record_u32(0x20u)==3u;
            if(!type3)limit=limit*m().f32(0x5b43c8u);
            return speed>limit?1u:0u;}
        // ---- per-car control children (47E780) on the native CommonCar ports ----
        case 0x502420u:routed(pc);driving::auto_transmission(ev(a[0]),params(a[0]));return 0u;
        case 0x4a2ee0u:routed(pc);driving::set_old_param_buffer_4a2ee0(ev(a[0]));return 0u;
        case 0x4a45f0u:{routed(pc);   // CalcOfsLeftLane of a crashed car (as race_player_car binds it)
            const driving::Bytes e=ev(a[0]);
            driving::PcOfsLeftLaneInputs in{};
            in.selector=driving::pc_ofs_left_lane_selector_4a45f9(e);
            if(in.selector!=-1){
                const std::uint32_t type=e.u32(0x5c);
                auto& world=c.start_mode.scene_owner_course_world;
                const auto tables=world.tables_or_empty();
                if(type>=tables.courses.size())missing(pc,"course type outside the tables");
                driving::Bytes rates(nullptr,0);
                if(world.lane_loaded(type)){   // 43D130: the lane rates, section +30 of the COLI0200 header (4 bytes per polygon)
                    const auto& pack=world.lane(type);
                    rates=pc_coli0200_section(pack,0x30,4);
                }
                in.rates=driving::pc_lane_rates_43d130(in.selector,rates.size()?&rates:nullptr);
                const auto& poly=tables.courses[type].polygons;
                const driving::Bytes transform=tables.transforms[type?1u:0u];
                const std::size_t at=std::size_t(std::uint32_t(in.selector))*0x40u;
                if(poly.size()<at+0x30u||transform.size()<64u)missing(0x43d1d0u,"polygon corners outside the course");
                driving::pc_matrix_push_load(matrices,transform);
                for(unsigned k=0;k<4;++k)in.points[k]=driving::pc_matrix_point(matrices,{poly.f32(at+k*12u),poly.f32(at+k*12u+4u),poly.f32(at+k*12u+8u)});
                driving::pc_matrix_pop(matrices);
            }
            driving::calc_ofs_left_lane_4a45f0(e,in);return 0u;}
        case 0x4a2400u:routed(pc);driving::pc_advance_crash_state(ev(a[0]),race_crash_tables());return 0u;
        case 0x4a25f0u:{routed(pc);   // night 4AFB60 / tunnel 4AFB90 bits of *[79F5EC], course flags 44BDB0
            const std::uint8_t fx=m().u8(m().u32(0x79f5ecu));
            const std::uint32_t sel=m().u32(0x7d3188u);
            const std::uint32_t flags=sel?m().u32(m().u32(sel+0x14u)+0x3cu):0u;
            driving::check_night_and_tunnel_4a25f0(ev(a[0]),{((fx>>3)&1u)!=0u,((fx>>4)&1u)!=0u,std::uint8_t(flags)});return 0u;}
        case 0x4a2130u:{routed(pc);
            const auto tables=c.start_mode.scene_owner_course_world.tables_or_empty();
            auto end=[&](unsigned k){driving::PcCourseEndView v{std::nullopt,tables.courses[k].runs.lengths};
                if(tables.courses[k].runs.present)v.header=tables.courses[k].runs.header;return driving::pc_course_end_position(v);};
            driving::PcStageProgressInputs in{end(0),end(1),m().u32(0x80fb14u)!=0u,c.start_mode.selection_active_836374!=0u};
            driving::car_calc_current_stage_progress_4a2130(ev(a[0]),in,c.race.car_world.progress_680bd0);return 0u;}
        // 4A20F0(word position): the offset word of the history entry before the first entry whose
        // position is above it, -1 when none is; 4A2120: the offset word before entry [680BD0]
        // (841B4E + i*4 = offset of entry i-1; entry 0 never matches: its position is 0).
        case 0x4a20f0u:case 0x4a2120u:{routed(pc);
            const auto& h=c.race.car_world.progress_680bd0;
            if(h.count>h.position.size())missing(pc,"stage progress history count past 30");
            std::uint32_t i=h.count;
            if(pc==0x4a20f0u){
                const std::uint16_t at=std::uint16_t(a[0]);
                for(i=0;i<h.count&&!(at<h.position[i]);++i){}
                if(i==h.count)return 0xffffffffu;
            }
            if(i==0u)missing(pc,"stage progress word 841B4E (before the history)");
            return h.offset[i-1u];}
        case 0x4a2650u:{routed(pc);   // CalcDispMatrix as the ghost cars / player car bind it
            const std::uint8_t autoscene=std::uint8_t(c.event_state.slots[6].flags);
            if((autoscene&3u)==2u)missing(0x4b5fd0u,"4B5FD0 needs the active AUTOSCENE work 799CA0");
            driving::PcCameraBlend blend{c.race.camera_override.override_82e7d8,autoscene,0,enhancements::display_blend()};
            driving::PcDispMatrixContext display{matrices,driving::camera_blend_4493e0(blend),c.race.camera_override.scene_82e7d4};
            driving::pc_calc_disp_matrix(ev(a[0]),display);
            enhancements::display_note_car(ev(a[0]),[&c=c]{const std::uint8_t autoscene=std::uint8_t(c.event_state.slots[6].flags);   // port: replay between ticks
            if((autoscene&3u)==2u)return 1.f;
            return driving::camera_blend_4493e0({c.race.camera_override.override_82e7d8,autoscene,0,enhancements::display_blend()});},c.race.camera_override.scene_82e7d4);
            return 0u;}
        case 0x4a2910u:{routed(pc);   // CheckReverseCar: 4866C0(model) words +20..+2C, 580F40 when +1F4 > 100
            const std::uint32_t w=a[0];const std::uint32_t md=0x650500u+std::uint32_t(std::int32_t(std::int8_t(m().u8(w+0x11))))*0x44u;
            driving::PcReverseCarInputs in{m().f32(md+0x20u),m().f32(md+0x24u),m().f32(md+0x28u),m().f32(md+0x2cu),0,std::int32_t(c.mode_state.current)};
            if(m().u32(w+0x1f4u)>100u)in.random_value=frontend_crt_random_580f40(c.event_function36.pc_crt_random_state);
            driving::check_reverse_car_4a2910(ev(w),in,matrices);return 0u;}
        case 0x4a4010u:{routed(pc);get_road_ofs(a[0]);return 0u;}
        case 0x424940u:{routed(pc);   // race SE queue 9563E8 gated by event 383 (as the race end binding)
            auto& w=c.race.car_world;
            driving::PcSoundQueue q{driving::Bytes(w.sound_entries_9563e8.data(),w.sound_entries_9563e8.size()),
                driving::Bytes(w.sound_state.data(),w.sound_state.size()),std::uint8_t(c.event_state.slots[383].flags)};
            driving::pc_enqueue_sound(q,a[0]);return 0u;}
        case 0x46c780u:{routed(pc);   // impact feedback on +BD0 from the 64DEEC / 64DEF0 tables
            float scale;std::memcpy(&scale,&a[2],4);
            driving::pc_add_impact_feedback(ev(a[0]),a[1],scale,feedback());return 0u;}
        case 0x4a6ea0u:case 0x4a2270u:{routed(pc);
            float rate=1.0f;if(pc==0x4a2270u)std::memcpy(&rate,&a[4],4);
            std::string err;
            if(!race_car_crash_entry(c,matrices,ev(a[0]),pc,a[1],a[2],a[3]!=0u,rate,feedback(),err))missing(pc,err);
            return 0u;}
        case 0x5041b0u:{routed(pc);   // CbwColiWall(car, wall work 850BA0, four contact records)
            // An OthCar has no parameter record (+2B4 = 0, only 5051D0 sets one): 5041B0 itself
            // never reads +2B4, so its view is empty and any use of it faults (a PC null read).
            std::string err;
            const driving::Bytes P=m().u32(a[0]+0x2b4u)?params(a[0]):driving::Bytes(nullptr,0);
            if(!race_car_cbw_coli_wall_5041b0(c,matrices,ev(a[0]),m().bytes(a[1],0x900u),P,m().bytes(a[2],0x40u),err))missing(pc,"5041B0: "+err);
            return 0u;}
        case 0x44f0f0u:{routed(pc);   // 1 when 44DDC0(stage, cs) != -1 (measured tail, pc_car_services)
            const std::uint16_t rolling=m().u16(m().u32(0x6a55c8u)+0x7eu);
            return driving::pc_road_stage_gate_44f0f0(std::int32_t(a[0]),std::uint16_t(a[1]),rolling);}
        // ---- course objects (OSO): the current event, its work, its control ----
        case 0x440b80u:routed(pc);return c.event_state.current_slot;
        case 0x440a60u:{   // MallocNowEventWork(size, heap): the current event's slot of the object works
            const std::uint32_t ev=c.event_state.current_slot;
            if(ev>=410u||a[0]+8u>NativeRaceTraffic::ObjectWorkSlot)missing(pc,"440A60 work of event "+std::to_string(ev)+" size "+std::to_string(a[0]));
            routed(pc);
            const std::uint32_t base=NativeRaceTraffic::ObjectWorkBase+ev*NativeRaceTraffic::ObjectWorkSlot;
            auto& sl=c.event_state.slots[ev];sl.work_token=base;sl.aux24=base+a[0];
            mirror_events(c,t);return base;}
        case 0x440b20u:{routed(pc);   // free the current event's work (handle [7A01D0]+24)
            const std::uint32_t ev=c.event_state.current_slot;if(ev<410u)c.event_state.slots[ev].aux24=0;
            mirror_events(c,t);return 0u;}
        case 0x440b90u:routed(pc);driving::change_ctrl_func_440bb0(c.event_state,c.event_state.current_slot,a[0]);mirror_events(c,t);return 0u;
        case 0x43d1d0u:{routed(pc);if(a[1]>3u)missing(pc,"course type outside 0..3");
            const auto tables=c.start_mode.scene_owner_course_world.tables_or_empty();
            driving::cop_coli_point(tables,a[0],a[1],matrices,{m().bytes(a[2],12),m().bytes(a[3],12),m().bytes(a[4],12),m().bytes(a[5],12)});
            return 0u;}
        case 0x502e20u:{routed(pc);float x,z;std::memcpy(&x,&a[0],4);std::memcpy(&z,&a[1],4);
            driving::calc_coli_wall_face(x,z,{m().bytes(a[2],12),m().bytes(a[3],12),m().bytes(a[4],12),m().bytes(a[5],12)});return 0u;}
        case 0x4493e0u:{routed(pc);   // camera blend rate (as 4A2650 binds it)
            const std::uint8_t autoscene=std::uint8_t(c.event_state.slots[6].flags);
            if((autoscene&3u)==2u)missing(0x4b5fd0u,"4B5FD0 needs the active AUTOSCENE work 799CA0");
            // 634B34: 1.0 in the ticks (as on the PC); between ticks above 60 frames per second,
            // the frame's time, so the animated course objects' display 4A9DF0 blends too.
            driving::PcCameraBlend blend{c.race.camera_override.override_82e7d8,autoscene,0,enhancements::display_blend()};
            const float f=driving::camera_blend_4493e0(blend);std::uint32_t u;std::memcpy(&u,&f,4);return u;}
        case 0x44bdd0u:{routed(pc);   // bridge 4CC25F: [7D3188] (as the race manager binds it)
            const std::uint32_t sel=m().u32(0x7d3188u);
            if(sel){if(m().i32(0x7d2e80u)>8)return m().u32(sel+4u);if(const std::uint32_t alt=m().u32(0x7d31dcu))return m().u32(alt+4u);}
            return m().u32(0x7d30acu);}
        case 0x4082b0u:{   // GetLightWorkAddress(a, b, c) (bridge 447B4A, as the robots bind it)
            if(!renderer)missing(pc,"4082B0 outside a display");
            routed(pc);
            if(a[1]==0u)return 0x899b98u+(a[0]+a[2])*0xa0u;
            if(a[1]==1u)return 0x89a138u+(a[2]+a[0]*2u)*0xa0u;
            return 0x899d78u+(a[2]+a[0]*2u)*0xa0u;}
        case 0x410740u:if(!renderer)missing(pc,"410740 outside a display");routed(pc);render_lights_reset_410740(renderer->flush_context());return 0u;
        case 0x4107a0u:if(!renderer)missing(pc,"4107A0 outside a display");routed(pc);render_light_add_4107a0(renderer->flush_context(),m().bytes(a[0],0x94));return 0u;
        case 0x580f33u:routed(pc);c.event_function36.pc_crt_random_state=a[0];return 0u;   // srand
        // 417F70 = [8A8CE0] (protected 4D4A66, measured). Its only writer is the game init 417740
        // (0): no other plain store, and the protected [A]-[B] address stubs only read it.
        case 0x417f70u:routed(pc);return 0u;
        // ---- Heart Attack display (462CD0) ----
        case 0x4294c0u:{routed(pc);   // 4294C0(token, &w, &h): half the root component size; -1 without a scene
            FrontendSpriteTiming s{};
            if(!c.event_function36.frontend_sprites.bank_scene(a[0],s))return 0xffffffffu;
            m().putf(a[1],float(std::int16_t(s.width))*0.5f);m().putf(a[2],float(std::int16_t(s.height))*0.5f);return 0u;}
        // 50ECC0 (ECX = a request display object, its +14 2D draw): with o = [obj+4] (the manager),
        // e = [o+80], r = [e+58], [o+7660] set and [r] == [obj+8]: by [r+4] (jump table 50ED4C)
        // 0 -> 50E460(e), 1..4 -> 50E4E0(e), 5 / 6 -> 50E9A0(e) (thiscall on obj). 49A650 first.
        case 0x50ecc0u:{
            if(!ctx)break;
            routed(pc);
            const std::uint32_t obj=k.ecx,o=m().u32(obj+4u);
            if(!o)return 0u;
            const std::uint32_t e=m().u32(o+0x80u);if(!e)return 0u;
            const std::uint32_t r=m().u32(e+0x58u);if(!r||!m().u32(o+0x7660u))return 0u;
            if(m().u32(r)!=m().u32(obj+8u))return 0u;
            const std::uint32_t kind=m().u32(m().u32(e+0x58u)+4u);
            if(kind>6u)return 0u;
            PcRaceCall q{};q.pc=kind==0u?0x50e460u:kind<=4u?0x50e4e0u:0x50e9a0u;q.ecx=obj;q.argc=1;q.args[0]=e;
            (void)bulk_call(m(),ctx->service,q,&matrices,&c.event_function36.pc_crt_random_state,requests_clock_module());
            return 0u;}
        case 0x4bb9e0u:{   // 4BB9E0(row, value): a request row, replayed by the NAVI display in order
            if(!heart||!heart->display||!heart->draws)missing(pc,"request row outside a display");
            routed(pc);RaceHudDraw d;d.pc=pc;d.args[0]=a[0];d.args[1]=a[1];heart->draws->push_back(d);return 0u;}
        case 0x4295d0u:case 0x4bc990u:{   // 3D sprite / NAVI digits: replayed by the NAVI display in order
            if(!heart||!heart->display||!heart->draws)missing(pc,"Heart Attack 2D submission outside its display");
            routed(pc);RaceHudDraw d;d.pc=pc;
            if(pc==0x4295d0u){
                d.args={a[0],a[2],a[3],a[4],a[5],a[6],a[7]};
                for(unsigned q=0;q<3;++q)d.matrix[q]=m().f32(a[1]+q*4u);
                std::memcpy(&d.matrix[3],&a[8],4);
            }else{
                d.args[0]=a[0];d.args[1]=a[1];d.args[2]=a[2];
                char text[16]{};for(unsigned q=0;q<15;++q){text[q]=char(m().u8(a[3]+q));if(!text[q])break;}
                if(m().u8(a[3]+15u)&&text[14])missing(pc,"4BC990 text longer than 15 characters");
                std::memcpy(&d.args[3],text,16);
            }
            heart->draws->push_back(d);return 0u;}
        case 0x43fa00u:routed(pc);return c.frame_state.updates_95af48;      // [780278]
        case 0x450250u:{routed(pc);   // 450250(stage, result): the stage key a result leads to
            const std::uint16_t preset=std::uint16_t(m().u32(0x78024cu));
            if(preset==2u||preset==3u)return a[0]+1u;
            PcRaceCall q{};q.pc=0x44c940u;q.argc=1;q.args[0]=a[0];
            const std::uint32_t lvl=(*this)(q);
            if(lvl>3u)return 0xffffffffu;
            std::uint32_t r=lvl==0u?1u:a[0]+1u+lvl;
            if(lvl!=0u&&r==0xffffffffu)return r;
            return a[1]==1u?r+1u:r;}
        case 0x429530u:case 0x4289e0u:case 0x428ac0u:{   // object sprites submitted by a control: drawn by the HUD display
            routed(pc);RaceHudDraw d;d.pc=pc;for(unsigned q=0;q<6;++q)d.args[q]=a[q];
            const std::uint32_t mp=pc==0x428ac0u?a[1]:pc==0x4289e0u?a[2]:0u;
            if(mp)for(unsigned q=0;q<16;++q)d.matrix[q]=m().f32(mp+q*4u);
            if(heart&&heart->draws&&(pc==0x4289e0u||(heart->display&&pc==0x429530u)))heart->draws->push_back(d);   // a Heart Attack display (45CA70, 462CD0)
            else if(t.object_draws.size()<4096u)t.object_draws.push_back(d);
            return 0u;}
        // ---- Heart Attack (464D20 and its display callbacks) ----
        case 0x440370u:routed(pc);return m().u8(0x79fb48u+a[0])&4u;            // CheckEventDestructing
        case 0x44ddc0u:routed(pc);
            return std::uint32_t(driving::road_stage_window_44ddc0(std::int32_t(a[0]),std::uint16_t(a[1]),m().u16(m().u32(0x6a55c8u)+0x7eu)));
        case 0x580f40u:routed(pc);return frontend_crt_random_580f40(c.event_function36.pc_crt_random_state);
        // SPRANI pool (95E028 + handle * 0x7C), the race end binding's semantics
        case 0x428320u:routed(pc);return c.event_function36.frontend_sprites.create(a[0],a[1],a[2],-1,-1,false,c.event_function36.title_pause_flag_95b214);
        case 0x428460u:routed(pc);return c.event_function36.frontend_sprites.create(a[0],a[1],a[2],std::int32_t(a[3]),std::int32_t(a[4]),true,c.event_function36.title_pause_flag_95b214);
        case 0x4285a0u:routed(pc);if(a[0]<FrontendSprites::Count)c.event_function36.frontend_sprites.release(a[0]);return 0u;
        case 0x428770u:routed(pc);if(auto* s=c.event_function36.frontend_sprites.get_mutable(a[0]))s->mode=a[1];return 0u;
        case 0x428800u:{routed(pc);float f;std::memcpy(&f,&a[1],4);if(a[0]<FrontendSprites::Count)c.event_function36.frontend_sprites.set_speed(a[0],f);return 0u;}
        case 0x428880u:routed(pc);return std::int32_t(a[0])<0?0u:c.event_function36.frontend_sprites.status(a[0]);
        case 0x4287b0u:{routed(pc);if(a[0]>=FrontendSprites::Count)return 0u;
            std::array<float,16> mat{};for(std::uint32_t w=0;w<16;++w)mat[w]=m().f32(a[1]+w*4);
            c.event_function36.frontend_sprites.set_matrix(a[0],mat);return 0u;}
        case 0x428940u:routed(pc);   // instance +2C (the 7551B4 id 428170 copies) = a1 when the handle is >= 0
            if(std::int32_t(a[0])>=0)if(auto* s=c.event_function36.frontend_sprites.get_mutable(a[0]))s->id_2c=std::int32_t(a[1]);
            return 0u;
        case 0x429780u:{routed(pc);   // 429780(token, &a, &b): the scene's root component (48BD20): a = ftol(+4), b = ftol(+8) - 1
            FrontendSpriteTiming t{};
            if(!c.event_function36.frontend_sprites.bank_scene(a[0],t))return 0u;
            auto ftol=[](float v){return (v>-2147483649.0f&&v<2147483648.0f)?std::uint32_t(std::int32_t(v)):0x80000000u;};
            if(a[1])m().put32(a[1],ftol(t.root4));
            if(a[2])m().put32(a[2],ftol(t.frames)-1u);
            return 0u;}
        // 440D10 / 440D30 / 440D50 / 440D70: the heap selection stacks 7B11A8 / 7B1194 of the
        // CRT allocations around them (the request manager's heap is a single block here).
        case 0x440d10u:case 0x440d50u:case 0x440d30u:case 0x440d70u:routed(pc);return 0u;
        // The request manager's 4FAEB0 (the car's screen point for its markers, 482140):
        // 409F90(car+B0), 40A7D0(&p, &p), 40A170(camera+140), 449940(cam+B0, cam+B4, &p, &p),
        // 40A010, on the frame's stack (the translated code's matrices).
        case 0x409f90u:routed(pc);driving::pc_matrix_push_load(matrices,m().bytes(a[0],0x40));return 0u;
        // The request manager's display (481810 and its objects): the matrix stack, vector leaves
        // (x87 single results, as in the PC: fld / fadd / fstp), the D3D transform and 410670.
        case 0x409ef0u:routed(pc);driving::pc_matrix_push(matrices);return 0u;
        case 0x40a020u:routed(pc);driving::pc_matrix_identity(matrices);return 0u;
        case 0x40a0d0u:routed(pc);driving::pc_matrix_get(matrices,m().bytes(a[0],0x40));return 0u;
        case 0x40a220u:routed(pc);driving::pc_matrix_multiply_current(matrices,m().bytes(a[0],0x40));return 0u;   // cur = left * cur
        case 0x40a250u:{routed(pc);const auto t=driving::pc_matrix_translation(matrices);
            m().putf(a[0],t.x);m().putf(a[0]+4u,t.y);m().putf(a[0]+8u,t.z);return 0u;}
        case 0x40a290u:{routed(pc);float x,y,z;std::memcpy(&x,&a[0],4);std::memcpy(&y,&a[1],4);std::memcpy(&z,&a[2],4);
            driving::pc_matrix_translate_vector(matrices,{x,y,z});return 0u;}
        case 0x40a2d0u:routed(pc);driving::pc_matrix_translate_vector(matrices,{m().f32(a[0]),m().f32(a[0]+4u),m().f32(a[0]+8u)});return 0u;
        case 0x4f6bd0u:{routed(pc);   // 4F6BD0(seg, box): does the segment (x [+0], z [+8]) -> (x [+C], z [+14]) cross the box (x [+C]..[+0], z [+14]..[+8])? (the beach ball)
            float eps;std::memcpy(&eps,exe_image_bytes(0x5e0ab8u,4),4);
            auto f=[&](std::uint32_t p){return m().f32(p);};
            const std::uint32_t s0=a[0],b=a[1];
            auto cross=[&](float d,float from,float to,float lo,float hi,float o0,float o1,float blo,float bhi)->bool{
                // t = (to - from) / d in [0, 1]; the other coordinate (1 - t) * o0 + t * o1 within [blo, bhi]
                (void)lo;(void)hi;
                const float t=(to-from)/d;if(t<0.0f||1.0f<t)return false;
                const float v=(1.0f-t)*o0+o1*t;return !(blo>v)&&!(v>bhi);};
            const float dx=f(s0+0xcu)-f(s0),dz=f(s0+0x14u)-f(s0+8u);
            const float adx=dx<0.0f?-dx:dx,adz=dz<0.0f?-dz:dz;
            if(dx<eps&&!(eps>adx)&&cross(dx,f(s0),f(b),0,0,f(s0+8u),f(s0+0x14u),f(b+0x14u),f(b+8u)))return 1u;
            if(!(-eps>=dx)&&!(eps>adx)&&cross(dx,f(s0),f(b+0xcu),0,0,f(s0+8u),f(s0+0x14u),f(b+0x14u),f(b+8u)))return 1u;
            if(dz<eps&&!(eps>adz)&&cross(dz,f(s0+8u),f(b+8u),0,0,f(s0),f(s0+0xcu),f(b+0xcu),f(b)))return 1u;
            if(!(-eps>=dz)&&!(eps>adz)&&cross(dz,f(s0+8u),f(b+0x14u),0,0,f(s0),f(s0+0xcu),f(b+0xcu),f(b)))return 1u;
            return 0u;}
        case 0x40a240u:routed(pc);matrix_invert_current(matrices);return 0u;
        // 4536C0 / 4536F0(mask): the race pad's held / pressed buttons (47F110 = player 0:
        // [7D6770] / [7D6778] & mask), as the race end answers 4536F0.
        case 0x4536c0u:routed(pc);return c.race.car_world.switch_7d6770.held&a[0];
        case 0x4536f0u:routed(pc);return c.race.car_world.switch_7d6770.pressed&a[0];
        // 4AA370(obj) (the request objects 0x15 / 0x16, 50976C): does a car touch the object?
        // Cars 0..17 (one for the kinds 570021 + n whose 4AA544 byte is 0): each live car
        // (79FB50 + i & 3 == 2, work [799D18 + i * 3C]) takes the object point +40 into its frame
        // (identity, translate +D28, x car +70, inverse); a hit is |z| <= [+90] + half length
        // (+340 - +34C) and |x| <= [+90] + half width (+338 - +344): sound [+78] in a race
        // (mode 16, car +4 bit 0 without bit 1), [+80] = i + 8; returns whether any car hit.
        case 0x4aa370u:{routed(pc);
            const std::uint32_t o=a[0];
            const std::uint32_t idx=m().u32(o+0x64u)-0x570021u;
            const std::uint32_t count=(idx<=0x18u&&*exe_image_bytes(0x4aa544u+idx,1)==0u)?1u:0x18u;
            auto f=[&](std::uint32_t p){return m().f32(p);};
            std::uint32_t hit=0u;
            driving::pc_matrix_push(matrices);
            for(std::uint32_t i=0;i<count;++i){
                if((m().u8(0x79fb50u+i)&3u)!=2u)continue;
                const std::uint32_t car=m().u32(0x799d18u+i*0x3cu);
                const float hw=(f(car+0x338u)-f(car+0x344u))*0.5f,hl=(f(car+0x340u)-f(car+0x34cu))*0.5f;
                driving::pc_matrix_identity(matrices);
                driving::pc_matrix_translate_vector(matrices,{f(car+0xd28u),f(car+0xd2cu),f(car+0xd30u)});
                driving::pc_matrix_multiply_current(matrices,m().bytes(car+0x70u,0x40));
                matrix_invert_current(matrices);
                const auto p=driving::pc_matrix_point(matrices,{f(o+0x40u),f(o+0x44u),f(o+0x48u)});
                const float rz=f(o+0x90u)+hl;if(0.0f-rz>p.z||p.z>rz)continue;
                const float rx=f(o+0x90u)+hw;if(p.x>rx||0.0f-rx>p.x)continue;
                const std::uint32_t flags=m().u32(car+4u);
                if(m().mapped(0x78026cu,4)&&m().u32(0x78026cu)==0x10u&&(flags&1u)&&!(flags&2u)&&m().u32(o+0x78u)){
                    PcRaceCall s{};s.pc=0x424940u;s.argc=1;s.args[0]=m().u32(o+0x78u);(void)(*this)(s);}
                hit=1u;m().put32(o+0x80u,i+8u);
            }
            driving::pc_matrix_pop(matrices);
            return hit;}
        case 0x40a310u:routed(pc);driving::pc_matrix_translate_vector(matrices,{-m().f32(a[0]),-m().f32(a[0]+4u),-m().f32(a[0]+8u)});return 0u;   // 40A310(v): translate by -v
        case 0x40a3e0u:case 0x40a410u:case 0x40a440u:{routed(pc);float r;std::memcpy(&r,&a[0],4);
            if(pc==0x40a3e0u)driving::pc_matrix_rotate_x(matrices,r);else if(pc==0x40a410u)driving::pc_matrix_rotate_y(matrices,r);else driving::pc_matrix_rotate_z(matrices,r);
            return 0u;}
        case 0x40a360u:{routed(pc);   // 40A360(sx, sy, sz): D3DXMatrixScaling(&s), cur = s * cur (the beach balls, 50ADA0)
            std::array<std::uint8_t,0x40> s{};
            for(unsigned q=0;q<4u;++q){float v=1.0f;if(q<3u)std::memcpy(&v,&a[q],4);std::memcpy(s.data()+q*0x14u,&v,4);}
            driving::pc_matrix_multiply_current(matrices,driving::Bytes(s.data(),s.size()));return 0u;}
        case 0x40a8a0u:{routed(pc);   // 40A8A0(out, in): the inverse-rotated vector
            const auto v=driving::pc_matrix_inverse_vector(matrices,{m().f32(a[1]),m().f32(a[1]+4u),m().f32(a[1]+8u)});
            m().putf(a[0],v.x);m().putf(a[0]+4u,v.y);m().putf(a[0]+8u,v.z);return 0u;}
        case 0x409f30u:routed(pc);driving::pc_matrix_push_unit(matrices);return 0u;
        case 0x40a820u:case 0x40a840u:{routed(pc);   // (out, in), as D3DX
            const driving::CourseProbe v{m().f32(a[1]),m().f32(a[1]+4u),m().f32(a[1]+8u)};
            const auto p=pc==0x40a820u?driving::pc_matrix_vector(matrices,v):driving::pc_matrix_inverse_point(matrices,v);
            m().putf(a[0],p.x);m().putf(a[0]+4u,p.y);m().putf(a[0]+8u,p.z);return 0u;}
        case 0x40ef00u:{routed(pc);   // 40EF00(v): D3DXVec3Normalize(v, v); returns v
            const auto n=driving::pc_normalize_vector_40ef00({m().f32(a[0]),m().f32(a[0]+4u),m().f32(a[0]+8u)});
            m().putf(a[0],n.x);m().putf(a[0]+4u,n.y);m().putf(a[0]+8u,n.z);return a[0];}
        case 0x43f370u:{   // 43F370(p): the course length word under the point (43EB60 mode 0x100), 0 off the course (as race_ghosts_runtime)
            routed(pc);
            auto& world=c.start_mode.scene_owner_course_world;
            if(!world.query_ready())missing(pc,"course world not ready");
            const auto tables=world.tables();
            driving::CourseProbe point{m().f32(a[0]),m().f32(a[0]+4u),m().f32(a[0]+8u)};
            std::uint32_t polygon=a[0];
            driving::CourseWorldQuery q{tables,matrices,c.event_function36.car_select.race_prediction};
            const std::uint32_t type=driving::get_y_position_prog(q,0x100u,point,&polygon,nullptr,nullptr);
            if(polygon==0xffffffffu)return 0u;
            if(type>3u||!tables.courses[type].runs.present)missing(pc,"course type without a length table");
            const auto& lengths=tables.courses[type].runs.lengths;
            if(std::size_t(polygon)*2u+2u>lengths.size())missing(pc,"polygon outside the length table");
            return std::uint32_t(std::uint16_t(lengths.i16(std::size_t(polygon)*2u)));}
        case 0x449640u:{routed(pc);   // 449640(out, matrix): its angles (rows normalised in place); NULL: the current matrix
            std::array<std::uint8_t,0x40> cur{};
            driving::Bytes mat=a[1]?m().bytes(a[1],0x30):driving::Bytes(cur.data(),cur.size());
            if(!a[1])driving::pc_matrix_get(matrices,driving::Bytes(cur.data(),cur.size()));
            const auto r=driving::pc_matrix_angles_449640(mat);
            m().putf(a[0],r[0]);m().putf(a[0]+4u,r[1]);m().putf(a[0]+8u,r[2]);return a[0];}
        case 0x40eff0u:{routed(pc);   // 40EFF0(out, a, b): out = a x b (each component rounded to float)
            using driving::X87;using driving::x87_float;
            const X87 ax(m().f32(a[1])),ay(m().f32(a[1]+4u)),az(m().f32(a[1]+8u)),bx(m().f32(a[2])),by(m().f32(a[2]+4u)),bz(m().f32(a[2]+8u));
            const float x=x87_float(bz*ay-az*by),y=x87_float(az*bx-bz*ax),z=x87_float(ax*by-bx*ay);
            m().putf(a[0],x);m().putf(a[0]+4u,y);m().putf(a[0]+8u,z);return a[0];}
        case 0x40ef10u:{routed(pc);   // 40EF10(a, b): a += b
            for(std::uint32_t i=0;i<12u;i+=4u)m().putf(a[0]+i,driving::x87_float(driving::X87(m().f32(a[0]+i))+driving::X87(m().f32(a[1]+i))));
            return 0u;}
        case 0x40ef40u:case 0x40efa0u:{routed(pc);   // 40EF40(o, a, b): o = a + b; 40EFA0: o = a - b
            float r[3];
            for(std::uint32_t i=0;i<3u;++i){const driving::X87 x(m().f32(a[1]+i*4u)),y(m().f32(a[2]+i*4u));r[i]=driving::x87_float(pc==0x40ef40u?x+y:x-y);}
            for(std::uint32_t i=0;i<3u;++i)m().putf(a[0]+i*4u,r[i]);
            return 0u;}
        case 0x40f050u:{routed(pc);   // 40F050(o, a, s): o = a * s
            float s0;std::memcpy(&s0,&a[2],4);float r[3];
            for(std::uint32_t i=0;i<3u;++i)r[i]=driving::x87_float(driving::X87(s0)*driving::X87(m().f32(a[1]+i*4u)));
            for(std::uint32_t i=0;i<3u;++i)m().putf(a[0]+i*4u,r[i]);
            return 0u;}
        case 0x40f180u:{routed(pc);   // 40F180(o, a, s, b, t): o = a*s + b*t. x: both products on the
            // stack; y: b*t through a float local; z: both through float locals (40F19F / 40F1B0 / 40F1BF).
            float s0,t0;std::memcpy(&s0,&a[2],4);std::memcpy(&t0,&a[4],4);
            using driving::X87;using driving::x87_float;
            const X87 ax=X87(s0)*X87(m().f32(a[1])),ay=X87(s0)*X87(m().f32(a[1]+4u));
            const float az=x87_float(X87(s0)*X87(m().f32(a[1]+8u)));
            const X87 bx=X87(t0)*X87(m().f32(a[3]));
            const float by=x87_float(X87(t0)*X87(m().f32(a[3]+4u)));
            const float bz=x87_float(X87(t0)*X87(m().f32(a[3]+8u)));
            m().putf(a[0],x87_float(bx+ax));
            m().putf(a[0]+4u,x87_float(X87(by)+ay));
            m().putf(a[0]+8u,x87_float(X87(bz)+X87(az)));
            return 0u;}
        // Render leaves of a translated display (the request manager's objects): queued with the
        // current matrix for the AREA's draw-list executor, as the course objects' draw_leaf does.
        case 0x4044a0u:case 0x4044c0u:case 0x4044e0u:case 0x4044f0u:case 0x404540u:case 0x4052b0u:
        case 0x4052c0u:case 0x405350u:case 0x405360u:case 0x4056d0u:case 0x409df0u:{
            if(!ctx||!ctx->draws)break;
            routed(pc);
            PcVehicleDrawCall d{};d.pc=pc;d.argc=6;for(unsigned i=0;i<6u;++i)d.args[i]=a[i];
            const auto cur=matrices.current();for(unsigned q=0;q<64u;++q)d.matrix[q]=cur.u8(q);
            ctx->draws->push_back(d);return 0u;}
        case 0x4493c0u:routed(pc);return native_race_end(c).language_7d2698;   // mov eax,[7D2698]: the language index
        case 0x409e00u:case 0x410670u:{
            if(!renderer)missing(pc,"render state outside a display");
            routed(pc);
            if(recorder){   // after the queued draws before it (the request display's device calls)
                if(pc==0x410670u){recorder->queue({RequestsDeviceCall::RenderGlobals});return 0u;}
                static constexpr std::uint32_t States[10]={2,3,0x10,0x11,0x12,0x13,0x100,0x101,0x102,0x103};
                float mtx[16];const auto cur=matrices.current();for(unsigned q=0;q<16;++q)mtx[q]=cur.f32(q*4);
                recorder->set_transform(a[0]<10u?States[a[0]]:2u,mtx);return 0u;}
            auto& fl=renderer->flush_context();
            if(pc==0x410670u){fl.g.w(0x89ede0)=0;fl.g.w(0x89ede8)=0;return 0u;}
            static constexpr std::uint32_t States[10]={2,3,0x10,0x11,0x12,0x13,0x100,0x101,0x102,0x103};   // 409E74
            float mtx[16];const auto cur=matrices.current();for(unsigned q=0;q<16;++q)mtx[q]=cur.f32(q*4);
            renderer->device().set_transform(a[0]<10u?States[a[0]]:2u,mtx);return 0u;}
        case 0x40a170u:routed(pc);driving::pc_matrix_load(matrices,m().bytes(a[0],0x40));return 0u;
        case 0x40a010u:routed(pc);driving::pc_matrix_pop(matrices);return 0u;
        case 0x40a7d0u:{routed(pc);   // 40A7D0(out, in): D3DXVec3TransformCoord(out, in, current)
            const auto p=driving::pc_matrix_point(matrices,{m().f32(a[1]),m().f32(a[1]+4u),m().f32(a[1]+8u)});
            m().putf(a[0],p.x);m().putf(a[0]+4u,p.y);m().putf(a[0]+8u,p.z);return 0u;}
        case 0x449940u:{routed(pc);   // as mission_project_495d90; its ST0 result is discarded (4FAF44 fstp st(0))
            float a0,a1;std::memcpy(&a0,&a[0],4);std::memcpy(&a1,&a[1],4);
            const auto t=driving::pc_matrix_point(matrices,{m().f32(a[2]),m().f32(a[2]+4u),m().f32(a[2]+8u)});
            driving::CourseProbe v{0.0f,0.0f,0.0f};
            if(!(1.1920928955078125e-07f>std::fabs(t.z))){const float w=1.0f/(0.0f-t.z);const float wx=w*a0;const float wy=w*a1;v={wx*t.x,t.y*wy,t.z};}
            m().putf(a[3],v.x);m().putf(a[3]+4u,v.y);m().putf(a[3]+8u,v.z);return 0u;}
        case 0x43f940u:routed(pc);c.game_mode.game_variant=a[0];return 0u;   // 43F940: [780258] = variant (46C2D0: 5)
        case 0x45bcd0u:if(c.game_mode.game_variant!=5u)break;routed(pc);native_race_hud_voice_pump_45bcd0(c);return 0u;   // the NAVI voice queue
        // Robot commands (race_traffic_heart.inc's rob_*): the robot's work is [79F010 + id*3C]
        // (events 362..); 487D60 / 487D90 skip the girl (1) while 46C530 is set.
        case 0x487d60u:case 0x487d90u:case 0x487dd0u:{
            if(c.game_mode.game_variant!=5u)break;
            routed(pc);
            const std::uint32_t w=m().u32(0x79f010u+a[0]*0x3cu);
            if(pc==0x487dd0u){m().put32(w+0x7cu,0u);return 0u;}
            std::uint32_t busy=0u;std::memcpy(&busy,t.requests_7f9460.data()+0x164u,4);
            if(c.start_mode.manager_state_7f94c0&&busy&&a[0]==1u)return 0u;
            if(pc==0x487d60u){m().put32(w+0x68u,a[1]);m().put32(w+0x78u,2u);}
            else{m().put32(w+0x70u,a[1]);m().put32(w+0x78u,0u);m().put32(w+0x7cu,1u);}
            return 0u;}
        case 0x5217c0u:if(c.game_mode.game_variant!=5u)break;routed(pc);return native_race_hud_voice_45bd30(c,0xe8,0x3c,9);   // 5217C0: 45BD30(E8, 3C, 9)
        case 0x45bd30u:if(c.game_mode.game_variant!=5u)break;routed(pc);return native_race_hud_voice_45bd30(c,std::int32_t(a[0]),std::int16_t(a[1]),std::int16_t(a[2]));
        // 4EFD20(rows, lane): as the AREA's (race_objects_copy_4efd20): lane 0 into 84BD08 (START's
        // table68), other lanes into 6A5DC4; both and the request manager's rows are mapped here.
        case 0x4efd20u:routed(pc);race_objects_copy_4efd20(m(),a[0],a[1]);if(a[1]!=0u)native_race_area(c).light_words_written=true;return 0u;
        case 0x505ca0u:{   // 505CA0(segment, object, lift, sx, sy): the road marker, drawn on the renderer
            if(!renderer)missing(pc,"road marker outside a display");
            routed(pc);float lift,sx,sy;std::memcpy(&lift,&a[2],4);std::memcpy(&sx,&a[3],4);std::memcpy(&sy,&a[4],4);
            native_road_marker_505ca0(c,*renderer,std::int32_t(a[0]),a[1],lift,sx,sy);return 0u;}
        case 0x470240u:if(!ctx)break;routed(pc);return traffic_place_pose_470240(*ctx,a[0],std::int32_t(a[1]),a[2],a[3],a[4]);
        // 4FDF20 (ECX = the request manager): [+760C] = [6280C0] (4.0), 428460(2C00B2, 6, 3, 0, F0),
        // 424940(4D), 424940(16C).
        case 0x4fdf20u:{
            routed(pc);{float f;std::memcpy(&f,exe_image_bytes(0x6280c0u,4),4);m().putf(k.ecx+0x760cu,f);}
            auto sub=[&](std::uint32_t p,std::initializer_list<std::uint32_t> args){
                PcRaceCall q{};q.pc=p;q.argc=std::uint32_t(args.size());unsigned n=0;for(auto v:args)q.args[n++]=v;return (*this)(q);};
            (void)sub(0x428460u,{0x2c00b2u,6u,3u,0u,0xf0u});
            (void)sub(0x424940u,{0x4du});(void)sub(0x424940u,{0x16cu});
            return 0u;}
        case 0x4fbbb0u:if(!ctx)break;routed(pc);return traffic_request_car_4fbbb0(*ctx,k.ecx,a[0],a[1]);   // the request manager's cars
        // 43E7E0(EAX = list word offset; mode, x, &y, z, &polygon, &flags, type): GetRoadCond on the
        // type's course: y in (the reference) and out, polygon dword, flags word; all written
        // even on a miss ({FLT_MAX, -1, 0}). Reached from the translated 43ED20 / 43EEE0.
        case 0x43e7e0u:{
            routed(pc);
            auto& world=c.start_mode.scene_owner_course_world;
            if(!world.query_ready()||a[6]>=4u)missing(pc,"course world not ready / type outside 0..3");
            const auto tables=world.tables();
            float x,z;std::memcpy(&x,&a[1],4);std::memcpy(&z,&a[3],4);
            const auto r=driving::get_road_cond(tables.courses[a[6]],std::uint16_t(k.eax),a[0],x,m().f32(a[2]),z,tables.tuning);
            m().putf(a[2],r.y);m().put32(a[4],std::uint32_t(r.polygon));m().put16(a[5],r.flags);
            return 0u;}
        case 0x43cb40u:{routed(pc);float x,z;std::memcpy(&x,&a[0],4);std::memcpy(&z,&a[1],4);return driving::calc_collision_area(x,z);}   // 43CB40(x, z): CalcCollisionArea
        case 0x43d920u:{   // 43D920(&first, &last, selector, hint): the course run at the selector (primary / secondary)
            routed(pc);
            auto& world=c.start_mode.scene_owner_course_world;
            if(!world.query_ready())missing(pc,"course world not ready");
            std::int32_t first=m().i32(a[0]),last=m().i32(a[1]);
            const auto r=driving::find_selected_course_run(world.tables(),m().bytes(a[2],0x10),std::int32_t(a[3]),first,last);
            m().put32(a[0],std::uint32_t(first));m().put32(a[1],std::uint32_t(last));return std::uint32_t(r);}
        case 0x43f8c0u:   // 43F8C0(mode): request the next mode (4FED0D: the request manager's goal, 0x18 ending / 0x22)
            routed(pc);if(!native_runtime_request_mode(c,a[0]))missing(pc,"mode "+std::to_string(a[0])+" outside the mode table");return 0u;
        case 0x4278c0u:routed(pc);c.race.sound_commands.push_back(a[0]);c.pc_sound.unload_4278c0(a[0]);return 0u;   // 4278C0(request): unload a sound bank
        case 0x448990u:{routed(pc);   // 448990(id): release a resource (as the AREA's: its requested / released sets)
            auto& o=native_race_area(c);if(a[0]<0x223u){o.released.insert(a[0]);o.requested.erase(a[0]);}return 0u;}
        case 0x44bf10u:routed(pc);   // 44BF10: [7D33BC] = [7D33C4] = [7D3188] = 0 (the course table, at the manager's destroy)
            for(std::uint32_t at:{0x7d33bcu,0x7d33c4u,0x7d3188u})if(m().mapped(at,4))m().put32(at,0u);
            return 0u;
        case 0x4ef870u:routed(pc);m().put32(0x84cc18u,a[0]);return 0u;   // 4EF870(v): [84CC18] = v (the appear override 4F... reads)
        case 0x48b140u:routed(pc);return c.start_mode.course_choice_655b59&0xffu;   // 48B140: movzx [655B59] (as START)
        case 0x49a650u:case 0x41bd40u:routed(pc);return 0u;   // ret (the empty callback / virtual; 41BD40: the request objects' +10)
        // 4F12A0(path, loader, async, required) / 4F1A90(category, loader) / 4F1BA0(category, loader)
        // on the request manager's guest loaders (+A0: the stage's Req_*.bin; loader +0 category
        // index, +4 relocated blob, +8 phase 1 -> 3, +C handle): the file read at once from the
        // retail tree into its heap, relocated (4F13F0); the category lookup of 4F1AB1.
        case 0x4f12a0u:{routed(pc);
            const std::uint32_t loader=a[1];
            if(!loader||m().u32(loader+8u)!=1u)return 0u;   // phase 2 does not exist here; 3: done (0)
            std::string relative=guest_string(m(),a[0]);
            while(!relative.empty()&&(relative[0]=='\\'||relative[0]=='/'))relative.erase(0,1);
            for(auto& ch:relative)if(ch=='\\')ch='/';
            if(const auto old=m().u32(loader+4u)){t.requests_heap->free(old);m().put32(loader+4u,0u);}
            std::vector<std::uint8_t> bytes;
            auto* store=c.event_function36.retail_assets;
            if(!store||!retail_asset_read_relative(*store,relative,bytes,8u<<20)||bytes.size()<8u){
                if(a[2])return 0u;                               // 4F12F8: the async open failed
                m().put32(loader,0u);m().put32(loader+4u,0u);m().put32(loader+8u,3u);return 1u;}
            const std::uint32_t base=t.requests_heap->alloc(std::uint32_t(bytes.size()));
            if(!base)missing(pc,"request manager heap full ("+relative+")");
            for(std::size_t k=0;k<bytes.size();++k)m().put8(base+std::uint32_t(k),bytes[k]);
            const std::uint32_t relocs=m().u32(base+4u);
            for(std::uint32_t k=0;k<relocs;++k){
                const std::uint32_t patch=m().u32(base+8u+k*8u),target=m().u32(base+12u+k*8u);
                if(patch+4u>bytes.size()||target>bytes.size())missing(pc,relative+": relocation outside the file");
                m().put32(base+patch,base+target);}
            m().put32(loader+4u,base);m().put32(loader,base+8u+relocs*8u);m().put32(loader+8u,3u);
            return 1u;}
        case 0x4f1a90u:case 0x4f1ba0u:{
            const std::uint32_t loader=a[1];
            if(!loader||!m().u32(loader)||!m().u32(loader+4u))break;   // the global tables 84D91C..: not here
            routed(pc);
            const std::uint32_t hash=driving::runtime_category_hash_4f1260(guest_string(m(),a[0]).c_str());
            const std::uint32_t index=m().u32(loader),base=m().u32(loader+4u);
            std::int32_t hi=std::int32_t(m().u32(base)),lo=-1;
            while(hi-lo>1){const std::int32_t mid=(hi+lo)>>1;if(hash<=m().u32(index+std::uint32_t(mid)*12u))hi=mid;else lo=mid;}
            const std::uint32_t entry=index+std::uint32_t(hi)*12u;
            if(m().u32(entry)!=hash)return 0u;
            return pc==0x4f1a90u?m().u32(entry+8u)+base:m().u32(entry+4u);}
        case 0x44c830u:{routed(pc);   // [7D3188] (the selected course record 7D30A8 while active) +4, else 0xF
            const auto& rt=c.game_mode.course_runtime;
            if(!rt.selected_copy_active)return 0xfu;
            std::uint32_t v;std::memcpy(&v,rt.selected_7d30a8.data()+4u,4);return v;}
        // CRT `eh vector constructor / destructor iterator`(array, size, count, ctor[, dtor]): the
        // request manager's sprite resource arrays (465160 / 465250)
        case 0x5816bdu:case 0x58165du:{routed(pc);
            const std::uint32_t array=a[0],size=a[1],count=a[2],fn=a[3];
            for(std::uint32_t i=0;i<count;++i){
                const std::uint32_t at=pc==0x5816bdu?array+i*size:array+(count-1u-i)*size;   // destruction from the last
                PcRaceCall q{};q.pc=fn;q.ecx=at;(*this)(q);}
            return 0u;}
        // ---- 44B750: the LCG seeds 6A4E2C ----
        case 0x46c500u:if(c.start_mode.manager_state_7f94c0==0u){routed(pc);return 0u;}break;   // 55A930() == 0: no 7F94C8 read
        case 0x455670u:{routed(pc);std::uint32_t v;   // mov eax,[7DF1A4] (CommRace block)
            std::memcpy(&v,c.race.car_world.commrace_7de418.data()+(0x7df1a4u-0x7de418u),4);return v;}
        case 0x44b750u:{routed(pc);const std::uint32_t at=0x6a4e2cu+a[0]*4u;
            const std::uint32_t v=std::uint16_t(std::uint16_t(m().u16(at)*0x5e5u)+0x29u);m().put32(at,v);return v;}
        // ---- 483E90: the camera eye (camera +F8) ----
        case 0x483e90u:{routed(pc);const std::uint32_t cam=m().u32(0x79f574u)+0xf8u;
            for(std::uint32_t q=0;q<0xc;q+=4)m().put32(a[0]+q,m().u32(cam+q));return 0u;}
        default:break;
        }
        std::uint32_t eax=0;
        if(native_race_manager_call(c,pc,k.args.data(),k.argc,eax,true)){routed(pc);return eax;}
        if(c.game_mode.game_variant==4u&&ctx){   // LAN race: the native traffic parts (46F990...), then the translated LAN set (matrix leaves 409EF0.., 4F53B0...)
            try{const std::uint32_t r=traffic_control_part(*ctx,pc,a[0],a[1],a[2]);routed(pc);return r;}
            catch(const std::logic_error& e){if(std::string(e.what())!="race traffic: unknown control part")throw;}
            {std::uint32_t r=0;if(traffic_network_call(*ctx,pc,k.ecx,k.args.data(),std::min<std::size_t>(k.argc,k.args.size()),r)){routed(pc);return r;}}
            const TranslatedModule nm{network_cars_functions,nullptr,{},nullptr,&matrices,&c.event_function36.pc_crt_random_state,network_cars_code_data};
            if(translated_has(nm,pc)){routed(pc);
                const std::vector<std::uint32_t> args(k.args.begin(),k.args.begin()+std::min<std::size_t>(k.argc,k.args.size()));
                return translated_call_list(m(),ctx->service,nm,pc,TranslatedRegisters{k.eax,k.ecx,0,0,0,0},args);}
        }
        if(t.requests_heap&&translated_crt_call(m(),*t.requests_heap,k,eax)){routed(pc);return eax;}   // the request manager's new / delete
        // 465160..4659F0: sprite resources (0xA0) inside the request manager's objects, on the
        // frontend sprite pool (as the network screens' resources)
        if(pc>=0x465160u&&pc<=0x4659f0u){
            auto& st=c.event_function36;
            auto bytes=m().bytes(k.ecx,0xa0u);
            if(pc==0x465160u){routed(pc);if(!title_ui_resource_construct_465160(bytes.data(),0xa0u))missing(pc,"465160 resource construct");return k.ecx;}
            FrontendUiResources ui{st.frontend_sprites};ui.motion_step=st.frontend_ui_motion_step;
            ui.effect_user=st.frontend_effect_user;ui.effect_4249f0=st.frontend_effect;
            ui.read_follow=[&](std::uint32_t at,std::uint8_t* out){
                if(!m().mapped(at,12))return false;for(unsigned q=0;q<12u;++q)out[q]=m().u8(at+q);return true;};
            std::uint32_t value{};
            // A translated caller hands every argument slot: the methods' own counts
            // (465860: 11 stack words, RET 2C; 465310 / 4653C0: 4, RET 10; the others take none).
            const std::size_t n=pc==0x465860u?11u:(pc==0x465310u||pc==0x4653c0u)?4u:0u;
            if(!ui.call(pc,bytes,k.args.data(),n,value)||ui.missing_pc)
                missing(ui.missing_pc?ui.missing_pc:pc,"sprite resource service");
            routed(pc);return value;}
        if(bulk_translated(pc)&&ctx){routed(pc);return bulk_call(m(),ctx->service,k,&matrices,&c.event_function36.pc_crt_random_state,requests_clock_module());}
        // A scalar deleting destructor (the request manager's objects, through their vtables):
        // the translated body on ECX, then free when [esp+4] & 1; returns ECX.
        if(std::uint32_t body;ctx&&translated_scalar_deleting_dtor(pc,body)&&bulk_translated(body)){
            routed(pc);
            PcRaceCall q{};q.pc=body;q.ecx=k.ecx;
            (void)bulk_call(m(),ctx->service,q,&matrices,&c.event_function36.pc_crt_random_state,requests_clock_module());
            if((a[0]&1u)&&t.requests_heap)t.requests_heap->free(k.ecx);
            return k.ecx;}
        missing(pc,"traffic service not ported");
    }
};
template<class F> bool run_traffic(NativeRuntimeContext& c,driving::PcMatrixStack& matrices,F&& body,bool share=false){
    auto& t=native_race_traffic(c);
    if(t.latched){++t.skipped;return true;}
    const auto depth=matrices.depth;
    Run run{c,t,matrices};
    try{
        if(share)share_map(c,t);else map_memory(c,t);
        const auto serial=t.map_serial;t.map_shared=false;
        racers_in(c,t);
        PcRaceContext ctx{t.memory,matrices,[&](const PcRaceCall& k){return run(k);},nullptr};
        run.ctx=&ctx;
        body(ctx);
        racers_out(c,t);ints_out(c,t);
        t.map_shared=share&&t.map_serial==serial;
        return true;
    }catch(const TrafficUnported& e){t.fault=e.pc;t.error=e.what();}
    catch(const PcRaceUnmapped& e){t.fault=e.address;t.error=std::string("unmapped PC address: ")+e.what();}
    catch(const std::exception& e){t.fault=0x47ec00u;t.error=e.what();}
    while(matrices.depth>depth)driving::pc_matrix_pop(matrices);
    t.latched=true;
    std::fprintf(stderr,"race traffic latched: %s\n",t.error.c_str());
    return false;
}
}
NativeRaceTraffic::NativeRaceTraffic(){
    for(std::uint32_t k=0;k<3;++k)put32(seeds_6a4e2c.data()+k*4u,0xa5deu);   // .data 6A4E2C..6A4E37 (44B750 LCG seeds)
    for(std::size_t i=0;i<EmbeddedExeRangeCount;++i)
        if(EmbeddedExeRanges[i].base==0x64de00u)data_64de00.assign(EmbeddedExeRanges[i].data,EmbeddedExeRanges[i].data+EmbeddedExeRanges[i].size);
        else if(EmbeddedExeRanges[i].base==0x6a5df8u)data_6a5df8.assign(EmbeddedExeRanges[i].data,EmbeddedExeRanges[i].data+EmbeddedExeRanges[i].size);
        else if(EmbeddedExeRanges[i].base==0x681200u)data_681200.assign(EmbeddedExeRanges[i].data,EmbeddedExeRanges[i].data+EmbeddedExeRanges[i].size);
}
NativeRaceTraffic::~NativeRaceTraffic()=default;
NativeRaceTraffic& native_race_traffic(NativeRuntimeContext& c){
    if(!c.race_traffic)c.race_traffic=std::make_shared<NativeRaceTraffic>();
    return *c.race_traffic;
}
void native_race_requests_map(NativeRuntimeContext& c,PcRaceMemory& m){
    auto& t=native_race_traffic(c);
    put32(t.requests_7f9460.data()+0x60u,c.start_mode.manager_state_7f94c0);   // +60 = 7F94C0 (55A930)
    // +64..+74 = 7F94C4..7F94D4: the course config 4EEB50 / 46C280 set (the frontend keeps it as
    // event_config_7f94c4; 46C500 reads 7F94C8, 46C520 7F94D4, 46C2F0 all five).
    for(std::uint32_t k=0;k<5u;++k)put32(t.requests_7f9460.data()+0x64u+k*4u,c.start_mode.frontend_prepare.event_config_7f94c4[k]);
    m.map(NativeRaceTraffic::RequestsBase,t.requests_7f9460.data(),t.requests_7f9460.size());
    if(!t.requests_heap)t.requests_heap=std::make_unique<GuestHeap>(NativeRaceTraffic::RequestsHeapBase,NativeRaceTraffic::RequestsHeapSize);
    t.requests_heap->map(m);
    if(t.requests_cells.empty()){
        static constexpr std::pair<std::uint32_t,std::uint32_t> Cells[]{{0x84d900u,0x80u},{0x850b80u,0x20u},{0x854d00u,0x40u},
            {0x856940u,0x10u},{0x8572a0u,0x28u},{0x85b324u,0x2b68u}};   // 85B324..85B334: 521350's statics; 85B338 / 85B33C: 5217E0's (85B340 guard bits);
            // 85B350: the request objects' list (521A20 / 5219B0 / 521AE0): count, then 250 (0xFA) entries of 2C at 85B354..85DE4C
        std::vector<std::uint8_t> data(0x100u);
        std::memcpy(data.data(),exe_image_bytes(0x64f000u,0x100u),0x100u);
        t.requests_cells.emplace_back(0x64f000u,std::move(data));
        for(const auto& [base,size]:Cells)t.requests_cells.emplace_back(base,std::vector<std::uint8_t>(size));
    }
    for(auto& [base,bytes]:t.requests_cells)m.map(base,bytes.data(),bytes.size());
}
namespace {
// LAN race cars (440380: events 9.., function 0x67 in variant 4, 0x54 in variant 3):
// init 4A5F10 / 4A5B90, control 4A60D0 / 4A5C70, display 4AE5F0 / 4ADAC0, destroy RET.
bool network_car_callback(std::uint32_t cb){return cb==0x4a5f10u||cb==0x4a60d0u||cb==0x4a5b90u||cb==0x4a5c70u;}
// The course collision roots 780100.. in PC layout for translated course queries
// (43ED20 / 43E7E0 / 43D4D0...): the selected course world's tables (views of the
// loaded COLI data) at synthetic bases 0x60000000 + table * 0x1000000 + type * 0x400000.
void map_course_world_pc(PcRaceMemory& m,const CourseWorldRuntime& world){
    const auto w=world.tables();
    static std::array<std::uint8_t,0x140> roots{};roots.fill(0);
    auto cell=[&](std::uint32_t root,std::uint32_t type,std::uint32_t table,const driving::Bytes& b){
        if(!b.size())return;
        const std::uint32_t at=0x60000000u+table*0x1000000u+type*0x400000u;
        if(b.size()>0x400000u)throw std::length_error("course table larger than its synthetic window");
        m.map(at,b.data(),b.size());put32(roots.data()+(root-0x780100u)+type*4u,at);};
    for(std::uint32_t k=0;k<4;++k){
        const auto& c=w.courses[k];
        cell(0x780100u,k,0,c.kinds);cell(0x780110u,k,1,c.polygons);cell(0x780120u,k,2,c.normals);
        cell(0x780140u,k,3,c.runs.header);cell(0x780218u,k,4,c.runs.ranges);cell(0x7801f8u,k,5,c.area_lists);
        if(w.grids_present[k])cell(0x7801e8u,k,6,w.grids[k]);
    }
    roots[0x780190u-0x780100u]=w.courses[0].runs.force_ranges?1u:0u;
    put32(roots.data()+(0x780238u-0x780100u),std::uint32_t(w.courses[0].runs.total_length));
    for(std::uint32_t k=0;k<4;++k)put32(roots.data()+(0x780208u-0x780100u)+k*4u,std::uint32_t(world.length_offset(k)));
    for(const std::uint32_t a:{0x780100u,0x780110u,0x780120u,0x780140u,0x7801e8u,0x7801f8u,0x780208u,0x780218u})
        m.map(a,roots.data()+(a-0x780100u),16);
    m.map(0x780190u,roots.data()+(0x780190u-0x780100u),1);m.map(0x780238u,roots.data()+(0x780238u-0x780100u),4);
}
bool network_car_slot(const driving::PcEventSlot& s){
    return ((s.init_callback==0x4a5f10u&&s.ctrl_callback==0x4a60d0u)||(s.init_callback==0x4a5b90u&&s.ctrl_callback==0x4a5c70u))&&s.dest_callback==0x49a650u;
}
}
bool native_traffic_car_slot(const driving::PcEventSlot& s){
    if(network_car_slot(s))return true;
    // a LAN car whose control the race switched to the traffic driver (47E780, after a leave)
    if((s.init_callback==0x4a5f10u||s.init_callback==0x4a5b90u)&&s.ctrl_callback==0x47e780u&&s.dest_callback==0x49a650u)return true;
    return (s.init_callback==0x4ad280u||s.init_callback==0x4ad310u||s.init_callback==0x4704a0u)&&s.ctrl_callback==0x47e780u&&s.dest_callback==0x470560u;
}
bool native_race_traffic_hook(NativeRuntimeContext& c,std::uint32_t pc,driving::PcMatrixStack& matrices){
    auto& t=native_race_traffic(c);
    switch(pc){
    case 0x47dac0u:++t.inits;t.latched=false;t.fault=0;t.error.clear();
        t.heart_latched=false;t.heart_fault=0;t.heart_error.clear();
        t.score_latched=false;t.score_fault=0;t.score_error.clear();
        t.objects_latched=false;t.object_fault=0;t.object_error.clear();t.object_draws.clear();
        t.state=PcTrafficState{};
        return run_traffic(c,matrices,[](PcRaceContext& ctx){traffic_init_47dac0(ctx);}),true;
    case 0x47ec00u:++t.controls;return run_traffic(c,matrices,[](PcRaceContext& ctx){traffic_control_47ec00(ctx);}),true;
    case 0x47dc00u:++t.destroys;return true;   // 47DC00 destroy: 47D970 [80FB28] = 0 (the race manager binding does it)
    // variant 9 (race_variant_owners): 47D8B0 the racers set up by 47CF40 put on the course, 4B0330
    case 0x47d8b0u:return run_traffic(c,matrices,[](PcRaceContext& ctx){traffic_spawn_47d8b0(ctx);});
    case 0x4b0330u:return run_traffic(c,matrices,[](PcRaceContext& ctx){traffic_mark_4b0330(ctx);});
    default:return false;
    }
}
bool native_race_score(NativeRuntimeContext& c,driving::PcMatrixStack& matrices,std::uint32_t pc,std::uint32_t arg){
    auto& t=native_race_traffic(c);
    if(t.score_latched){++t.score_skipped;return false;}
    ++t.score_runs;
    const auto depth=matrices.depth;
    Run run{c,t,matrices};
    try{
        map_memory(c,t);racers_in(c,t);
        native_race_hud_map_heart(c,t.memory);
        t.memory.map(0x84bcf8u,native_race_end(c).state.miles.data()+(0x84bcf8u-PcRaceEndState::MilesBase),4);   // 4EF460 / 4EF440 miles score
        PcRaceContext ctx{t.memory,matrices,[&](const PcRaceCall& k){return run(k);},nullptr};
        run.ctx=&ctx;
        traffic_control_part(ctx,pc,arg,0);
        racers_out(c,t);ints_out(c,t);
        return true;
    }catch(const TrafficUnported& e){t.score_fault=e.pc;t.score_error=e.what();}
    catch(const PcRaceUnmapped& e){t.score_fault=e.address;t.score_error=std::string("unmapped PC address: ")+e.what();}
    catch(const std::exception& e){t.score_fault=pc;t.score_error=e.what();}
    while(matrices.depth>depth)driving::pc_matrix_pop(matrices);
    t.score_latched=true;
    std::fprintf(stderr,"race score latched: %s (pc %x arg %x, mode %u variant %u, last service %x)\n",t.score_error.c_str(),
        unsigned(pc),unsigned(arg),unsigned(c.mode_state.current),unsigned(c.game_mode.game_variant),unsigned(t.last_routed_pc));
    return false;
}
namespace {
// 481A40 (ECX = 7F9460, 46C220): the request manager's 2D display. The objects of the list
// [+78] (their +14), the grade row of every course driven (4BB9E0, rows 0..4), the score
// banner (by [+74]: 460064 / 2C006D / 460063, frame [+5800] / 37 up to 99), the score digits
// ("%4d", 4BC990 at 206, 1B2), then 4FDC10 / 4FDF90 and, with [+154], 4FE440; 4FC800.
// While [+7604] or [+7628]: 4FE0D0 / 4FE360 / 4FC800 only; mode 14: 4FC800 only.
void requests_2d_481a40(NativeRuntimeContext& c,PcRaceContext& ctx,driving::PcMatrixStack& matrices){
    auto& m=ctx.m;constexpr std::uint32_t B=NativeRaceTraffic::RequestsBase;
    auto call=[&](std::uint32_t pc,std::initializer_list<std::uint32_t> args,std::uint32_t ecx)->std::uint32_t{
        PcRaceCall k{};k.pc=pc;k.ecx=ecx;for(auto v:args)k.args[k.argc++]=v;
        if(bulk_translated(pc))return bulk_call(m,ctx.service,k,&matrices,&c.event_function36.pc_crt_random_state,requests_clock_module());
        return ctx.service(k);};
    if(m.u32(B+0x7604u)||m.u32(B+0x7628u)){call(0x4fe0d0u,{},B);call(0x4fe360u,{},B);call(0x4fc800u,{},B);return;}
    if(m.u32(0x78026cu)==0x14u){call(0x4fc800u,{},B);return;}
    static const bool trace=std::getenv("OR2_TRACE")!=nullptr;
    if(trace){   // port: [req] the score and each stage's request words (+3A18 records, +3A20 hearts, +3A24 shown) when they change
        static std::string last;std::string o;char b[64];
        const std::uint32_t rec=m.u32(B+0x80u),def=rec?m.u32(rec+0x58u):0u;   // the current record (50E9F0: active while +7660)
        if(m.u32(B+0x7660u)&&def)std::snprintf(b,sizeof b,"[req] active %x/%x cs %u..%u",m.u32(def),m.u32(def+4u),m.u16(rec),m.u16(rec+2u));
        else std::snprintf(b,sizeof b,"[req] none");
        o+=b;std::snprintf(b,sizeof b," score=%d",m.i32(B+0x5800u));o+=b;
        for(std::int32_t i=0;i<=m.i32(B+0x16cu)&&i<5;++i){const std::uint32_t cr=m.u32(B+0x100u+std::uint32_t(i)*4u);
            std::snprintf(b,sizeof b," stage%d(course %u)=%u/%u/%u",i+1,cr,m.u32(cr*0x74u+B+0x3a18u),m.u32(cr*0x74u+B+0x3a20u),m.u32(cr*0x74u+B+0x3a24u));o+=b;}
        if(o!=last){last=o;std::fprintf(stderr,"%s\n",o.c_str());}
    }
    if(const std::uint32_t list=m.u32(B+0x78u)){                       // 481A6F
        std::uint32_t node=m.u32(list+0xcu);m.put32(list+0x14u,node);
        std::uint32_t obj=node?m.u32(node):0u;
        while(obj){
            call(m.u32(m.u32(obj)+0x14u),{},obj);
            const std::uint32_t l=m.u32(B+0x78u);node=m.u32(l+0x14u);if(!node)break;
            node=m.u32(node+4u);m.put32(l+0x14u,node);if(!node)break;
            obj=m.u32(node);
        }
    }
    if(m.i32(B+0x16cu)>=0)                                              // 481AA5
        for(std::int32_t i=0;i<=m.i32(B+0x16cu);++i)
            if(i<5){const std::uint32_t course=m.u32(B+0x100u+std::uint32_t(i)*4u);
                call(0x4bb9e0u,{std::uint32_t(i),m.u32(course*0x74u+B+0x3a24u)},0u);}
    const std::int32_t score=m.i32(B+0x5800u);                          // 481AEA: / 37 (magic DD67C8A7)
    std::int32_t q=std::int32_t((std::int64_t(score)*std::int64_t(std::int32_t(0xdd67c8a7u)))>>32)+score;
    q>>=5;q+=std::int32_t(std::uint32_t(q)>>31);if(q>0x63)q=0x63;
    switch(m.u32(B+0x74u)){
    case 0u:call(0x429530u,{0x460064u,0u,0u,0u,std::uint32_t(q)},0u);break;
    case 1u:call(0x429530u,{0x2c006du,0u,0u,0u,std::uint32_t(q)},0u);break;
    case 2u:call(0x429530u,{0x460063u,0u,0u,0u,std::uint32_t(q)},0u);break;
    default:break;
    }
    char text[16];std::snprintf(text,sizeof text,"%4d",score);           // 5802DD(buf, "%4d" 5B4A28, score)
    constexpr std::uint32_t Scratch=NativeRaceTraffic::RequestsHeapBase+NativeRaceTraffic::RequestsHeapSize-0x100u;
    for(unsigned i=0;i<16u;++i){m.put8(Scratch+i,std::uint8_t(text[i]));if(!text[i])break;}
    call(0x4bc990u,{0xau,0x206u,0x1b2u,Scratch},0u);
    call(0x4fdc10u,{},B);call(0x4fdf90u,{},B);
    if(m.u32(B+0x154u)){call(0x4fe440u,{},B);call(0x4fc800u,{},B);}
}
}
bool native_race_traffic_heart(NativeRuntimeContext& c,driving::PcMatrixStack& matrices,std::uint32_t pc,NativeHeartBinding& heart){
    auto& t=native_race_traffic(c);
    if(t.heart_latched){++t.heart_skipped;return false;}
    ++t.heart_runs;
    const auto depth=matrices.depth;
    Run run{c,t,matrices};run.heart=&heart;run.renderer=heart.renderer;
    try{
        map_memory(c,t);racers_in(c,t);
        if(heart.map)heart.map(heart.user,t.memory);else outrun::driving::service_hole("native_race_traffic_heart","heart.map");
        if(c.start_mode.scene_owner_course_world.query_ready())map_course_world_pc(t.memory,c.start_mode.scene_owner_course_world);   // the request code's course queries (780100.. roots)
        if(heart.renderer)t.memory.map(0x899b98u,heart.renderer->environment().lights_899b98.data(),heart.renderer->environment().lights_899b98.size());
        PcRaceContext ctx{t.memory,matrices,[&](const PcRaceCall& k){return run(k);},heart.display?heart.models:nullptr};
        run.ctx=&ctx;
        if(pc==0x46c220u)requests_2d_481a40(c,ctx,matrices);   // 46C220 = mov ecx,7F9460; jmp 481A40
        else traffic_control_part(ctx,pc,0,0);
        racers_out(c,t);ints_out(c,t);
        return true;
    }catch(const TrafficUnported& e){t.heart_fault=e.pc;t.heart_error=e.what();}
    catch(const PcRaceUnmapped& e){t.heart_fault=e.address;t.heart_error=std::string("unmapped PC address: ")+e.what();}
    catch(const std::exception& e){t.heart_fault=pc;t.heart_error=e.what();}
    while(matrices.depth>depth)driving::pc_matrix_pop(matrices);
    t.heart_latched=true;
    std::fprintf(stderr,"heart attack latched: %s\n",t.heart_error.c_str());
    if(std::getenv("OR2_HEART_DEBUG"))for(std::uint32_t id=0x10;id<410u;++id){const auto& q=c.event_state.slots[id];
        if(q.flags&3u)std::fprintf(stderr,"  event %x flags %x work %x init %x ctrl %x fn %x\n",unsigned(id),unsigned(q.flags),unsigned(q.work_token),unsigned(q.init_callback),unsigned(q.ctrl_callback),unsigned(q.function_id));}
    return false;
}
// ---- course objects (OSO) ----
namespace {
bool object_control_callback(std::uint32_t cb){
    switch(cb){
    case 0x4a8a60u:case 0x4a8a70u:case 0x4aada0u:case 0x4a9010u:case 0x4a9c50u:case 0x4ab2b0u:case 0x4abcd0u:case 0x4ab160u:
    case 0x4ab760u:case 0x4aadc0u:case 0x4ab9b0u:case 0x4aa560u:case 0x4aa7d0u:case 0x4a8c20u:case 0x4a9c70u:case 0x4a9f40u:
    case 0x4a9f80u:case 0x4a8b50u:case 0x4a8ba0u:case 0x4a8c60u:case 0x4a9c80u:case 0x4aa070u:case 0x4abe40u:case 0x4acd50u:
    case 0x4acbc0u:case 0x4ac790u:case 0x4ab1f0u:case 0x4acb00u:case 0x4ab960u:case 0x4acde0u:case 0x4abf20u:case 0x4aa620u:
    case 0x4aafc0u:case 0x4ac200u:case 0x4ac8c0u:case 0x4aa920u:case 0x4ab2e0u:case 0x4ac440u:case 0x4aef50u:return true;   // membership list, not an answer
    default:return false;
    }
}
bool object_display_callback(std::uint32_t cb){return cb==0x4a8a90u||cb==0x4a9030u||cb==0x4a9df0u||cb==0x4a8d80u;}
template<class F> bool run_objects(NativeRuntimeContext& c,driving::PcMatrixStack& matrices,PcSceneRenderer* renderer,std::vector<PcVehicleDrawCall>* draws,F&& body){
    auto& t=native_race_traffic(c);
    if(t.objects_latched){++t.object_skipped;return false;}
    const auto depth=matrices.depth;
    Run run{c,t,matrices};run.renderer=renderer;
    try{
        share_map(c,t);   // (the lights below are mapped after its mark)
        const auto serial=t.map_serial;t.map_shared=false;
        racers_in(c,t);
        if(renderer)t.memory.map(0x899b98u,renderer->environment().lights_899b98.data(),renderer->environment().lights_899b98.size());
        PcRaceContext ctx{t.memory,matrices,[&](const PcRaceCall& k){return run(k);},draws};
        run.ctx=&ctx;
        body(ctx);
        racers_out(c,t);ints_out(c,t);
        t.map_shared=t.map_serial==serial;
        return true;
    }catch(const TrafficUnported& e){t.object_fault=e.pc;t.object_error=e.what();}
    catch(const PcRaceUnmapped& e){t.object_fault=e.address;t.object_error=std::string("unmapped PC address: ")+e.what();}
    catch(const std::exception& e){t.object_fault=0x4a8a90u;t.object_error=e.what();}
    while(matrices.depth>depth)driving::pc_matrix_pop(matrices);
    t.objects_latched=true;
    std::fprintf(stderr,"course objects latched: %s (mode %u variant %u, last service %x)\n",t.object_error.c_str(),
        unsigned(c.mode_state.current),unsigned(c.game_mode.game_variant),unsigned(t.last_routed_pc));
    return false;
}
}
void native_race_traffic_event(NativeRuntimeContext& c,std::uint32_t callback,std::uint32_t event_id){
    if(!c.race_traffic)return;
    auto& t=*c.race_traffic;t.event_now=event_id;
    if(callback!=0x47e780u&&!object_control_callback(callback)&&!object_display_callback(callback))t.map_shared=false;
}
bool native_race_traffic_object_invoke(NativeRuntimeContext& c,std::uint32_t callback,driving::PcMatrixStack& matrices){
    if(!object_control_callback(callback)||std::getenv("OR2_NO_OBJECTS"))return false;
    auto& t=native_race_traffic(c);
    const std::uint32_t ev=c.event_state.current_slot;
    const std::uint32_t work=ev<410u?c.event_state.slots[ev].work_token:0u;
    if(std::getenv("OR2_OBJECTS_TRACE"))std::fprintf(stderr,"[objects] frame %u event %x callback %x work %x flags %x\n",c.completed_frames,ev,callback,work,ev<410u?unsigned(c.event_state.slots[ev].flags):0u);
    if(callback==0x4aef50u)++t.object_dests;
    else if(ev<410u&&callback==c.event_state.slots[ev].init_callback)++t.object_inits;
    else ++t.object_controls;
    run_objects(c,matrices,nullptr,nullptr,[&](PcRaceContext& ctx){
        if(!traffic_object_callback(ctx,callback,work))throw TrafficUnported(callback,"course object callback");});
    return true;
}
bool native_race_objects_display(NativeRuntimeContext& c,PcSceneRenderer& r,std::uint32_t callback,std::uint32_t work){
    if(!object_display_callback(callback))return false;
    auto& t=native_race_traffic(c);
    if(std::getenv("OR2_OBJECTS_TRACE"))std::fprintf(stderr,"[objects] frame %u display %x work %x\n",c.completed_frames,callback,work);
    std::vector<PcVehicleDrawCall> draws;
    if(!run_objects(c,r.matrices(),&r,&draws,[&](PcRaceContext& ctx){
        if(!traffic_object_callback(ctx,callback,work))throw TrafficUnported(callback,"course object display");}))return true;
    ++t.object_displays;
    try{(void)native_race_draw_list_execute(c,r,draws);}
    catch(const std::exception& e){++t.object_draw_faults;if(t.object_error.empty())t.object_error=std::string("object draw list: ")+e.what();}
    return true;
}
namespace {
// The request display's draw list: the queued render leaves through the AREA's executor, the
// queued device calls on the renderer's device between them, in the order they were made.
void requests_draw_list_replay(NativeRuntimeContext& c,PcSceneRenderer& r,const std::vector<PcVehicleDrawCall>& draws,
                               const std::vector<RequestsDeviceCall>& calls){
    std::vector<PcVehicleDrawCall> leaves;
    auto& d=r.device();
    for(const auto& call:draws){
        if(call.pc!=RequestsDeviceCommand){leaves.push_back(call);continue;}
        if(!leaves.empty()){(void)native_race_draw_list_execute(c,r,leaves);leaves.clear();}
        const auto& q=calls.at(call.args[0]);
        switch(q.kind){
        case RequestsDeviceCall::RenderState:d.set_render_state(q.a,q.b);break;
        case RequestsDeviceCall::StageState:d.set_texture_stage_state(q.a,q.b,q.c);break;
        case RequestsDeviceCall::Texture:d.set_texture(q.a,0u);break;
        case RequestsDeviceCall::Fvf:d.set_fvf(q.a);break;
        case RequestsDeviceCall::VertexShader:d.set_vertex_shader(0u);break;
        case RequestsDeviceCall::Transform:d.set_transform(q.a,q.matrix.data());break;
        case RequestsDeviceCall::RenderGlobals:{auto& fl=r.flush_context();fl.g.w(0x89ede0)=0;fl.g.w(0x89ede8)=0;break;}   // 410670
        case RequestsDeviceCall::DrawUp:if(q.b)d.draw_primitive_up(q.a,q.b,q.vertices.data(),q.c);break;
        }
    }
    if(!leaves.empty())(void)native_race_draw_list_execute(c,r,leaves);
}
}
bool native_race_requests_display(NativeRuntimeContext& c,PcSceneRenderer& r,std::uint32_t callback,std::uint32_t work){
    if(callback!=0x46c210u)return false;
    auto& t=native_race_traffic(c);
    if(t.requests_display_latched)return true;
    auto& matrices=r.matrices();
    const auto depth=matrices.depth;
    std::vector<PcVehicleDrawCall> draws;
    std::vector<RequestsDeviceCall> device_calls;
    RequestsRecordingDevice recorder{r.device(),device_calls,draws};
    Run run{c,t,matrices};run.renderer=&r;run.recorder=&recorder;
    try{
        map_memory(c,t);racers_in(c,t);
        t.memory.map(0x899b98u,r.environment().lights_899b98.data(),r.environment().lights_899b98.size());
        if(c.start_mode.scene_owner_course_world.query_ready())map_course_world_pc(t.memory,c.start_mode.scene_owner_course_world);
        PcRaceContext ctx{t.memory,matrices,[&](const PcRaceCall& k){return run(k);},&draws};
        run.ctx=&ctx;
        PcRaceCall k{};k.pc=0x46c210u;k.argc=1;k.args[0]=work;
        (void)bulk_call(ctx.m,ctx.service,k,&matrices,&c.event_function36.pc_crt_random_state,requests_clock_module(),&recorder);
        racers_out(c,t);ints_out(c,t);
        ++t.requests_displays;
        try{requests_draw_list_replay(c,r,draws,device_calls);}
        catch(const std::exception& e){if(t.requests_display_error.empty())t.requests_display_error=std::string("draw list: ")+e.what();}
        return true;
    }catch(const TrafficUnported& e){t.requests_display_fault=e.pc;t.requests_display_error=e.what();}
    catch(const PcRaceUnmapped& e){t.requests_display_fault=e.address;t.requests_display_error=std::string("unmapped PC address: ")+e.what();}
    catch(const std::exception& e){t.requests_display_fault=0x46c210u;t.requests_display_error=e.what();}
    while(matrices.depth>depth)driving::pc_matrix_pop(matrices);
    t.requests_display_latched=true;
    std::fprintf(stderr,"request manager display latched: %s (last service %x)\n",t.requests_display_error.c_str(),unsigned(t.last_routed_pc));
    return true;
}
bool native_race_traffic_cs_diff(NativeRuntimeContext& c,driving::PcMatrixStack& matrices,std::uint32_t a,std::uint32_t b,std::int32_t& out){
    auto& t=native_race_traffic(c);
    const auto depth=matrices.depth;
    Run run{c,t,matrices};
    try{
        map_memory(c,t);racers_in(c,t);
        PcRaceContext ctx{t.memory,matrices,[&](const PcRaceCall& k){return run(k);},nullptr};
        run.ctx=&ctx;
        out=std::int32_t(traffic_control_part(ctx,0x46f990u,a,b));
        racers_out(c,t);ints_out(c,t);
        return true;
    }catch(const std::exception&){}
    while(matrices.depth>depth)driving::pc_matrix_pop(matrices);
    return false;
}
// Car services the player car's CommonPlCar (4A8100) shares with the traffic module:
// 479670 othcarGetR. The player car work is mapped at its event-8 token.
bool native_race_traffic_car_service(NativeRuntimeContext& c,std::uint32_t pc,std::uint32_t car,driving::PcMatrixStack& matrices){
    if(pc!=0x479670u||car==0u)return false;
    auto& t=native_race_traffic(c);
    if(t.latched)return false;
    return run_traffic(c,matrices,[&](PcRaceContext& ctx){traffic_control_part(ctx,pc,car,0,0);});
}
// One traffic-module routine on a car outside the race (504E70 / 46E4B0 / 46E740 for the
// OUTRUN2SP car-select car, 475670): a failure is reported, the module is not latched.
bool native_race_traffic_car_call(NativeRuntimeContext& c,std::uint32_t pc,std::uint32_t car,driving::PcMatrixStack& matrices,std::uint32_t& result,std::string& error){
    if(pc!=0x504e70u&&pc!=0x46e4b0u&&pc!=0x46e740u)return false;
    auto& t=native_race_traffic(c);
    const auto depth=matrices.depth;
    Run run{c,t,matrices};
    try{
        map_memory(c,t);racers_in(c,t);
        PcRaceContext ctx{t.memory,matrices,[&](const PcRaceCall& k){return run(k);},nullptr};
        run.ctx=&ctx;
        result=traffic_control_part(ctx,pc,car,0,0);
        racers_out(c,t);ints_out(c,t);
        return true;
    }catch(const std::exception& e){error=e.what();}
    while(matrices.depth>depth)driving::pc_matrix_pop(matrices);
    return false;
}
bool native_race_traffic_ranking(NativeRuntimeContext& c,std::uint32_t car,driving::PcMatrixStack& matrices){
    auto& t=native_race_traffic(c);
    if(t.latched)return false;
    ++t.rankings;
    return run_traffic(c,matrices,[&](PcRaceContext& ctx){traffic_control_part(ctx,0x476760u,car,0,0);});
}
namespace {
// The translated LAN car code (race_network_cars_tr.cpp) over the traffic module's memory,
// with the network module's blocks (remote players' states) and the course roots mapped.
template<class F> void network_cars_call(NativeRuntimeContext& c,driving::PcMatrixStack& matrices,PcRaceContext& ctx,F&& body){
    native_network_map_shared(ctx.m);
    auto& w=c.race.car_world;   // CommRace 7DE418.. (7DF334 history indices) and the car request list 841AC0 (4A5830)
    if(!ctx.m.mapped(0x7de418u,4))ctx.m.map(0x7de418u,w.commrace_7de418.data(),w.commrace_7de418.size());
    if(!ctx.m.mapped(0x7dd138u,1))ctx.m.map(0x7dd138u,&w.slot_7dd138,1);
    ctx.m.map(0x7f1938u,reinterpret_cast<std::uint8_t*>(&w.clock_7f1938),4);   // over the NAVI block copy
    map_course_world_pc(ctx.m,c.start_mode.scene_owner_course_world);
    if(!ctx.m.mapped(0x83db30u,4))ctx.m.map(0x83db30u,w.ghost_83db30.data(),w.ghost_83db30.size());
    if(!ctx.m.mapped(0x83036du,1))ctx.m.map(0x83036du,&c.start_mode.vehicle_variant_83036d,1);
    if(!ctx.m.mapped(0x841bc8u,4))ctx.m.map(0x841ac0u,c.vehicle_creation.object.data(),0x110u);   // records + 841BC8 count (841BD0.. is car_world.vibrate)
    const PcRaceService service=[&](const PcRaceCall& k)->std::uint32_t{
        switch(k.pc){
        case 0x504e70u:case 0x46e4b0u:return traffic_control_part(ctx,k.pc,k.args[0],k.args[1],k.args[2]);
        case 0x580f92u:return 0u;                     // printf (debug output)
        case 0x44c2c0u:return ctx.m.u32(0x7d30acu);   // mov eax,[7D30AC]
        default:return ctx.service(k);
        }};
    const TranslatedModule module{network_cars_functions,nullptr,{},nullptr,&matrices,
        &c.event_function36.pc_crt_random_state,network_cars_code_data};
    body(service,module);
}
}
bool native_race_network_call(NativeRuntimeContext& c,driving::PcMatrixStack& matrices,std::uint32_t pc,
                              std::initializer_list<std::uint32_t> args,std::uint32_t& eax,
                              std::uint32_t ecx,std::uint32_t* scratch){
    auto& t=native_race_traffic(c);
    if(t.latched)return false;
    return run_traffic(c,matrices,[&](PcRaceContext& ctx){
        network_cars_call(c,matrices,ctx,[&](const PcRaceService& service,const TranslatedModule& module){
            if(scratch)ctx.m.map(NetworkCallScratch,reinterpret_cast<std::uint8_t*>(scratch),4);
            const std::vector<std::uint32_t> a(args);
            if(traffic_network_call(ctx,pc,ecx,a.data(),a.size(),eax))return;
            eax=translated_call(ctx.m,service,module,pc,ecx,args);});});
}
namespace {
// 4829D0 (46C240, ECX = 7F9460): the request script of the current stage. +A8 >= 3: already
// loaded. +168 == -1: the stage key +13C = 44C830 (the selected record 7D30A8 +4; 0xF without a
// selection: the record 7D2DE0) and its course id +140 = [descriptor +14] +0; else +13C = +168
// and +16C = 44C940(+168) - 1. Then 4F12A0("\Scripts\bin\" 64EF38[+140] ".bin", +A0, 1, 1); once
// read: +170 += 1, +168 = -1, +100[+170] = +140, +5810 = +70 when +68, 482820, +170 -= 1 when +148.
// The records' descriptor words are the native course tables' tokens (course_descriptor_tables_r078).
// A model resource (448AD0 id, 7): the AREA module's resident set, the file 633558[id] read from
// the retail tree; 448960: resident.
bool requests_model_request(NativeRuntimeContext& c,std::uint32_t id){
    if(id>=0x223u)return false;
    std::string path;const std::uint32_t token=exe_image_u32(0x633558u+id*4u);
    for(std::uint32_t i=0;token&&i<200u;++i){const char ch=char(*exe_image_bytes(token+i,1));if(!ch)break;path.push_back(ch);}
    auto* retail=c.event_function36.retail_assets;std::string error;
    auto& area=native_race_area(c);
    if(auto* r=c.race.robots.renderer;r&&r->background_loads&&!path.empty()){   // port: loaded by a worker
        r->prepare_bank(id,path);area.requested.insert(id);area.released.erase(id);return true;}
    if(!retail||path.empty()||!retail_asset_guest_path(*retail,path,true,&error))return false;
    area.requested.insert(id);area.released.erase(id);return true;
}
// 481590 (46C4D0, ECX = 7F9460): +E8 > 1 -> 1; state 0 requests (448AD0 mode 7) the 64F090
// resources whose +B0 flag is 1, state 1, 0; state 1 -> 2 and 1 once they are all resident.
std::uint32_t requests_resources_481590(NativeRuntimeContext& c,PcRaceMemory& m){
    constexpr std::uint32_t B=NativeRaceTraffic::RequestsBase;
    const std::int32_t st=m.i32(B+0xe8u);
    if(st>1)return 1u;
    if(st==0){
        for(std::uint32_t k=0;k<14u;++k)if(m.u32(B+0xb0u+k*4u)==1u&&!requests_model_request(c,m.u32(0x64f090u+k*4u)))
            throw TrafficUnported(0x448ad0u,"request object model unavailable");
        m.put32(B+0xe8u,1u);return 0u;
    }
    if(st==1){
        auto& area=native_race_area(c);bool ready=true;
        for(std::uint32_t k=0;k<14u;++k)if(m.u32(B+0xb0u+k*4u)==1u&&!area.requested.count(m.u32(0x64f090u+k*4u)))ready=false;
        if(ready){m.put32(B+0xe8u,2u);return 1u;}
    }
    return 0u;
}
std::uint32_t requests_stage_script_4829d0(NativeRuntimeContext& c,PcRaceContext& ctx,driving::PcMatrixStack& matrices){
    auto& m=ctx.m;constexpr std::uint32_t B=NativeRaceTraffic::RequestsBase;
    auto service=[&](std::uint32_t pc,std::initializer_list<std::uint32_t> args){
        PcRaceCall k{};k.pc=pc;for(auto v:args)k.args[k.argc++]=v;return ctx.service(k);};
    if(m.i32(B+0xa8u)>=3)return 1u;
    const auto& rt=c.game_mode.course_runtime;
    auto course_id_of=[&](std::uint32_t token)->std::uint32_t{
        if(!c.game_mode.course_assets)throw TrafficUnported(0x4829d0u,"no course descriptors");
        const auto tables=driving::course_descriptor_tables_r078(c.game_mode.course_assets->descriptors);
        for(std::size_t i=0;i<tables.primary_count;++i)if(tables.primary[i].token==token&&tables.primary[i].size>=4u){
            std::uint32_t id;std::memcpy(&id,tables.primary[i].data,4);return id;}
        throw TrafficUnported(0x4829d0u,"stage descriptor token not in the course tables");};
    auto course_id=[&](const std::array<std::uint8_t,driving::PcCourseRecord44d720Size>& record){
        std::uint32_t token;std::memcpy(&token,record.data()+0x14u,4);return course_id_of(token);};
    if(m.u32(B+0x168u)==0xffffffffu){
        // 44C830: the current course record [7D3188] (7D30A8 at START, a course table record
        // after a stage change): its +4 key, 0xF without one; 482A19: [140] = the first word of
        // its primary descriptor ([rec+14]).
        const std::uint32_t cur=m.mapped(0x7d3188u,4)?m.u32(0x7d3188u):0u;
        const std::uint32_t key=cur?m.u32(cur+4u):0xfu;
        m.put32(B+0x13cu,key);
        if(key==0xfu){std::uint32_t k2;std::memcpy(&k2,rt.selected_7d2de0.data()+4u,4);m.put32(B+0x13cu,k2);m.put32(B+0x140u,course_id(rt.selected_7d2de0));}
        else m.put32(B+0x140u,course_id_of(m.u32(cur+0x14u)));
    }else{
        const std::uint32_t v=m.u32(B+0x168u);
        m.put32(B+0x13cu,v);m.put32(B+0x16cu,service(0x44c940u,{v})-1u);
    }
    // Testing only, OR2_DEBUG_REQUEST=course,set,record (tools/request_catalogue.py lists them):
    // the first stage script of the process loads that course's Req_*.bin instead, and its
    // first record of every set runs the def of that record (set 0..3 = REQUEST_NORMAL,
    // SPECIAL1..3) in its own window; the other records never start.
    static bool debug_request_used=false;
    unsigned debug_course=0,debug_set=0,debug_record=0;
    const char* debug_request=std::getenv("OR2_DEBUG_REQUEST");
    const bool debug_force=debug_request&&!debug_request_used&&
        std::sscanf(debug_request,"%u,%u,%u",&debug_course,&debug_set,&debug_record)==3&&debug_set<4u;
    if(debug_force)m.put32(B+0x140u,debug_course);
    const std::uint32_t id=m.u32(B+0x140u);
    if(id>=0x42u)throw TrafficUnported(0x4829d0u,"course id outside the 64EF38 script names");
    const std::uint32_t name=m.u32(0x64ef38u+id*4u);
    std::string path="\\Scripts\\bin\\"+guest_string(m,name)+".bin";                  // 5802DD(buf, 5A4310, name)
    constexpr std::uint32_t Scratch=NativeRaceTraffic::RequestsHeapBase+NativeRaceTraffic::RequestsHeapSize-0x100u;
    guest_put_string(m,Scratch,path);
    if(!service(0x4f12a0u,{Scratch,B+0xa0u,1u,1u}))return 0u;
    const std::uint32_t n=m.u32(B+0x170u)+1u;
    m.put32(B+0x168u,0xffffffffu);m.put32(B+0x170u,n);m.put32(B+0x100u+n*4u,m.u32(B+0x140u));
    if(m.u32(B+0x68u))m.put32(B+0x5810u,m.u32(B+0x70u));
    if(debug_force){
        debug_request_used=true;
        auto records=[&](std::uint32_t set,std::uint32_t& count){   // 4F1A90 / 4F1BA0 (as 482820) of the set's name 64F080
            const std::uint32_t nm=m.u32(0x64f080u+set*4u);
            const std::uint32_t r=service(0x4f1a90u,{nm,B+0xa0u});count=r?service(0x4f1ba0u,{nm,B+0xa0u}):0u;return r;};
        std::uint32_t count=0;const std::uint32_t chosen=records(debug_set,count);
        if(!chosen||debug_record>=count)throw TrafficUnported(0x4829d0u,"OR2_DEBUG_REQUEST: no such record");
        const std::uint32_t r0=chosen+debug_record*0x74u,def=m.u32(r0+0x58u),from=m.u16(r0),to=m.u16(r0+2u);
        std::fprintf(stderr,"[dbg] request: course %u set %u record %u, type %x/%x, cs %u..%u\n",debug_course,debug_set,debug_record,m.u32(def),m.u32(def+4u),from,to);
        for(std::uint32_t set=0;set<4u;++set){std::uint32_t k=0;const std::uint32_t r=records(set,k);
            for(std::uint32_t i=0;i<k;++i){const std::uint32_t q=r+i*0x74u;m.put32(q+0x58u,def);
                m.put16(q,std::uint16_t(i?0x7ff0u:from));m.put16(q+2u,std::uint16_t(i?0x7ff8u:to));}}
    }
    {PcRaceCall k{};k.pc=0x482820u;k.ecx=B;(void)bulk_call(m,ctx.service,k,&matrices,&c.event_function36.pc_crt_random_state);}
    if(m.u32(B+0x148u))m.put32(B+0x170u,m.u32(B+0x170u)-1u);
    return 1u;
}
}
// The C2C request manager 7F9460 (variant 5): one of its entries (46C2xx..46C5xx, the manager
// methods 481xxx / 482xxx / 4Fxxxx / 50xxxx with ECX = 7F9460) over the traffic module's memory
// (its block and heap mapped there). The translated originals until the native port.
extern const TranslatedFunction network_functions[];
extern const TranslatedCodeData network_code_data[];
namespace {
float exe_f32(std::uint32_t a){float f;std::memcpy(&f,exe_image_bytes(a,4),4);return f;}
// Leaves that return on the x87 stack (a service can only answer EAX): native, on the
// translated code's own CPU. cdecl: [esp] = return address, [esp+4].. the arguments.
// 449470(a): a wrapped into [-pi, pi] (SSE: while a > [6280C8] a -= [5A29DC]; while
// [5A29D8] > a a += [5A29DC]), returned in ST0 (race_traffic.cpp's wrap_449470).
void leaf_449470(or2x86::Cpu& c){
    const std::uint32_t bits=or2x86::ld32(c,c.esp+4u);float a;std::memcpy(&a,&bits,4);
    const float hi=exe_f32(0x6280c8u),step=exe_f32(0x5a29dcu),lo=exe_f32(0x5a29d8u);
    if(a>hi){do a=a-step;while(a>hi);}
    if(lo>a){do a=a+step;while(lo>a);}
    c.fpu.push(or2x86::xv(a));
    c.esp+=4u;
}
// 449330 atan2([esp+4], [esp+8]) / 449350 atan([esp+4]) (fld1; fpatan) / 449360 fsin /
// 449370 fcos / 449380 fsqrt / 449390 fabs of [esp+4]; 4493A0 fild ECX.
or2x86::xv leaf_arg(or2x86::Cpu& c,std::uint32_t k){return or2x86::x87_from_f32(or2x86::ld32(c,c.esp+4u+k*4u));}
void leaf_ret(or2x86::Cpu& c,or2x86::xv v){c.fpu.push(v);c.esp+=4u;}
void leaf_449330(or2x86::Cpu& c){leaf_ret(c,or2x86::fpu_atan2(leaf_arg(c,0),leaf_arg(c,1)));}
void leaf_449350(or2x86::Cpu& c){leaf_ret(c,or2x86::fpu_atan2(leaf_arg(c,0),or2x86::xv(1)));}
void leaf_449360(or2x86::Cpu& c){leaf_ret(c,or2x86::fpu_sin(leaf_arg(c,0)));}
void leaf_449370(or2x86::Cpu& c){leaf_ret(c,or2x86::fpu_cos(leaf_arg(c,0)));}
void leaf_449380(or2x86::Cpu& c){leaf_ret(c,or2x86::x87_sqrt_op(leaf_arg(c,0)));}
void leaf_449390(or2x86::Cpu& c){const auto v=leaf_arg(c,0);leaf_ret(c,v<0?-v:v);}
void leaf_4493a0(or2x86::Cpu& c){leaf_ret(c,or2x86::xv(std::int32_t(c.ecx)));}
// 40EEB0(v): L = sqrt(x*x + y*y + z*z) on the x87 stack; when L > [6282A8] (a double) v is
// scaled by 1 / L in place; returns L in ST0.
void leaf_40eeb0(or2x86::Cpu& c){
    using driving::X87;
    const std::uint32_t v=or2x86::ld32(c,c.esp+4u);
    auto fl=[&](std::uint32_t a){std::uint32_t b=or2x86::ld32(c,a);float f;std::memcpy(&f,&b,4);return X87(f);};
    auto st=[&](std::uint32_t a,X87 x){const float f=driving::x87_float(x);std::uint32_t b;std::memcpy(&b,&f,4);or2x86::st32(c,a,b);};
    const X87 x=fl(v),y=fl(v+4u),z=fl(v+8u);
    const X87 len=driving::x87_sqrt(x*x+y*y+z*z);
    double eps;std::memcpy(&eps,exe_image_bytes(0x6282a8u,8),8);
    if(len.v>X87(eps).v){
        const X87 inv=X87(exe_f32(0x62806cu))/len;
        st(v,inv*fl(v));st(v+4u,inv*fl(v+4u));st(v+8u,inv*fl(v+8u));
    }
    c.fpu.push(len.v);c.esp+=4u;
}
// 449800(out, v): out = {-atan2(y, sqrt(z*z + x*x)), atan2(x, z), 0} (the beach balls, 50ADA0):
// 449330 / 449380 on the x87 stack, the sum of squares in SSE singles.
void leaf_449800(or2x86::Cpu& c){
    const std::uint32_t o=or2x86::ld32(c,c.esp+4u),v=or2x86::ld32(c,c.esp+8u);
    auto f32=[&](std::uint32_t a){const std::uint32_t b=or2x86::ld32(c,a);float f;std::memcpy(&f,&b,4);return f;};
    auto put=[&](std::uint32_t a,float f){std::uint32_t b;std::memcpy(&b,&f,4);or2x86::st32(c,a,b);};
    const float x=f32(v),y=f32(v+4u),z=f32(v+8u);
    put(o+4u,float(or2x86::fpu_atan2(or2x86::x87_from_f32(or2x86::ld32(c,v)),or2x86::x87_from_f32(or2x86::ld32(c,v+8u)))));
    const float sq=z*z+x*x;std::uint32_t sb;std::memcpy(&sb,&sq,4);
    const float r=float(or2x86::x87_sqrt_op(or2x86::x87_from_f32(sb)));std::uint32_t rb;std::memcpy(&rb,&r,4);
    std::uint32_t yb;std::memcpy(&yb,&y,4);
    put(o,float(-or2x86::fpu_atan2(or2x86::x87_from_f32(yb),or2x86::x87_from_f32(rb))));
    put(o+8u,0.0f);
    c.esp+=4u;
}
// 40F140(a, b): the distance |a - b| = sqrt((dz*dz + dx*dx) + dy*dy) on the x87 stack, in ST0
// (the beach balls' control).
void leaf_40f140(or2x86::Cpu& c){
    using driving::X87;
    const std::uint32_t a=or2x86::ld32(c,c.esp+4u),b=or2x86::ld32(c,c.esp+8u);
    auto fl=[&](std::uint32_t p){std::uint32_t u=or2x86::ld32(c,p);float f;std::memcpy(&f,&u,4);return X87(f);};
    const X87 dx=fl(a)-fl(b),dy=fl(a+4u)-fl(b+4u),dz=fl(a+8u)-fl(b+8u);
    c.fpu.push(driving::x87_sqrt((dz*dz+dx*dx)+dy*dy).v);c.esp+=4u;
}
// The beach balls' leaves (the request object 0x14, 50A140 / 509D80), cdecl, register-only:
// 46D110(f): a band 6..0 in AL, the first of [6280C0] [5B4338] [5B4334] [5B4330] [5B432C]
// [5B018C] that is >= f (SSE comiss); 46D180(obj, v): s = sin(|wrap([obj+160] * [628254] -
// [v+4])|) stored as a float, then the same banding ([5B4348] on the x87 stack first, then
// [5B4344] [5B4340] [628064] [5B433C] [6282C8]); 46D220(obj): (b[+36] + b[+35] + b[+34]) *
// [628194] in ST0.
std::uint32_t band_al(std::uint32_t eax,std::uint32_t k){return (eax&0xffffff00u)|k;}
void leaf_46d110(or2x86::Cpu& c){
    const std::uint32_t xb=or2x86::ld32(c,c.esp+4u);float x;std::memcpy(&x,&xb,4);
    static constexpr std::uint32_t T[6]{0x6280c0u,0x5b4338u,0x5b4334u,0x5b4330u,0x5b432cu,0x5b018cu};
    std::uint32_t k=0u;for(std::uint32_t i=0;i<6u;++i)if(exe_f32(T[i])>=x){k=6u-i;break;}
    c.eax=band_al(c.eax,k);c.esp+=4u;
}
void leaf_46d180(or2x86::Cpu& c){
    using driving::X87;
    const std::uint32_t o=or2x86::ld32(c,c.esp+4u),v=or2x86::ld32(c,c.esp+8u);
    auto fl=[&](std::uint32_t p){std::uint32_t u=or2x86::ld32(c,p);float f;std::memcpy(&f,&u,4);return f;};
    const std::int32_t n=std::int16_t(or2x86::ld32(c,o+0x160u)&0xffffu);
    float a=driving::x87_float(X87(n)*X87(exe_f32(0x628254u))-X87(fl(v+4u)));
    const float hi=exe_f32(0x6280c8u),step=exe_f32(0x5a29dcu),lo=exe_f32(0x5a29d8u);   // 449470
    if(a>hi){do a=a-step;while(a>hi);}
    if(lo>a){do a=a+step;while(lo>a);}
    const float ab=a<0.0f?-a:a;
    const X87 sv=driving::x87_sin(X87(ab));const float sf=driving::x87_float(sv);
    std::uint32_t k=0u;
    if(!(X87(exe_f32(0x5b4348u)).v<sv.v))k=6u;
    else{static constexpr std::uint32_t T[5]{0x5b4344u,0x5b4340u,0x628064u,0x5b433cu,0x6282c8u};
        for(std::uint32_t i=0;i<5u;++i)if(exe_f32(T[i])>=sf){k=5u-i;break;}}
    {std::uint32_t b;std::memcpy(&b,&sf,4);or2x86::st32(c,c.esp+4u,b);}   // 46D1B0 fst [esp+8] (the first argument's slot)
    c.eax=band_al(c.eax,k);c.esp+=4u;
}
void leaf_46d220(or2x86::Cpu& c){
    using driving::X87;
    const std::uint32_t o=or2x86::ld32(c,c.esp+4u);
    auto sb=[&](std::uint32_t p){return std::int32_t(std::int8_t(or2x86::ld8(c,p)));};
    const std::int32_t n=sb(o+0x36u)+sb(o+0x35u)+sb(o+0x34u);
    or2x86::st32(c,c.esp+4u,std::uint32_t(n));
    c.fpu.push((X87(n)*X87(exe_f32(0x628194u))).v);c.esp+=4u;
}
// 40EFD0(a, b): the dot product (z*z + y*y) + x*x on the x87 stack, returned in ST0.
void leaf_40efd0(or2x86::Cpu& c){
    using driving::X87;
    const std::uint32_t a=or2x86::ld32(c,c.esp+4u),b=or2x86::ld32(c,c.esp+8u);
    auto fl=[&](std::uint32_t p){std::uint32_t u=or2x86::ld32(c,p);float f;std::memcpy(&f,&u,4);return X87(f);};
    const X87 d=(fl(a+8u)*fl(b+8u)+fl(a+4u)*fl(b+4u))+fl(a)*fl(b);
    c.fpu.push(d.v);c.esp+=4u;
}
// 50E140(record), thiscall (ECX = the request's handler, from 50E9F0 at 50EA4D), RET 4: the
// placements of the record's def D = [record+58] (D+7C, 0x2C each, until +26 == -1) become the
// handler's two lists: kind [+20] 0 -> entries at +2C (count D+70), kind 1 -> entries at +8C4
// (count D+72), each {kind, b[+24], pos, pos, 1}; a placement with a count b[+2A] > 1 and
// +28 > +26 spreads that many over +26..+28 (SSE singles, truncated). pos is offset by the
// record's i16 [+0] when D+80 is set. Then [+113C + 4i] = the kind-1 entries' pos (a do-while,
// so D+74 = max(D+72, 1); the loops around it read only), and 50D600(this, this + 8A4 + 2C*i, 1)
// for each of them.
void leaf_50e140(or2x86::Cpu& c){
    using namespace or2x86;
    const u32 record=ld32(c,c.esp+4u),o=c.ecx,d=ld32(c,record+0x58u);
    auto s16=[&](u32 a){return std::int32_t(std::int16_t(ld16(c,a)));};
    if(d!=0u){
        const std::int32_t offset=ld32(c,d+0x80u)?s16(record):0;
        st16(c,d+0x70u,0);st16(c,d+0x72u,0);st16(c,d+0x76u,0);st16(c,d+0x74u,0);
        auto add=[&](u32 e,std::int32_t pos){
            const u32 kind=ld32(c,e+0x20u);
            if(kind>1u)return;
            const u32 count=kind?d+0x72u:d+0x70u;const std::int32_t i=s16(count);
            const u32 at=o+(kind?0x8c4u:0x2cu)+u32(i)*0x2cu;
            st32(c,at,kind);st8(c,at+4u,ld8(c,e+0x24u));st16(c,at+6u,u32(pos));st16(c,at+8u,u32(pos));st8(c,at+0xau,1);
            st16(c,count,u32(i+1));
        };
        if(ld32(c,d+0x7cu))for(u32 k=0;;k+=0x2cu){
            const u32 e=ld32(c,d+0x7cu)+k;
            if(s16(e+0x26u)==-1)break;
            const std::int32_t n=ld8(c,e+0x2au),from=s16(e+0x26u),to=s16(e+0x28u);
            if(n>1&&to>from){
                const float step=float(to-from)/float(n-1);
                for(std::int32_t j=0;j<std::int32_t(ld8(c,e+0x2au));++j)add(e,from+(std::int32_t(float(j)*step)+offset));
            }else add(e,from+offset);
            if(!ld32(c,d+0x7cu))break;
        }
        std::int32_t j=0;
        do{const std::int32_t n=s16(d+0x74u);st32(c,o+0x113cu+u32(n)*4u,u32(s16(o+0x8cau+u32(j)*0x2cu)));st16(c,d+0x74u,u32(n+1));++j;}
        while(j<s16(d+0x72u));
        for(std::int32_t i=0;i<s16(d+0x74u);++i){   // 50D600 (translated, RET 8)
            c.esp-=4u;st32(c,c.esp,1u);c.esp-=4u;st32(c,c.esp,o+0x8a4u+u32(i)*0x2cu);
            c.esp-=4u;st32(c,c.esp,0x50e44au);c.ecx=o;c.external(c,0x50d600u);
        }
    }
    c.esp+=8u;
}
// 4AF500 (fld [842110]: the race clock in ST0, read by the manager's 482140 / 4812D5) is in
// the network translation set: chained on the same CPU (its x87 result stays on the stack).
const TranslatedModule* requests_clock_module(){
    static const std::vector<TranslatedFunction> functions=[]{
        std::vector<TranslatedFunction> v;
        for(const auto* f=network_functions;f->pc;++f)if(f->pc==0x4af500u)v.push_back(*f);
        v.push_back(TranslatedFunction{0x449470u,leaf_449470});
        for(const auto& f:{TranslatedFunction{0x449330u,leaf_449330},TranslatedFunction{0x449350u,leaf_449350},
                           TranslatedFunction{0x449360u,leaf_449360},TranslatedFunction{0x449370u,leaf_449370},
                           TranslatedFunction{0x449380u,leaf_449380},TranslatedFunction{0x449390u,leaf_449390},
                           TranslatedFunction{0x4493a0u,leaf_4493a0},TranslatedFunction{0x40eeb0u,leaf_40eeb0},
                           TranslatedFunction{0x40efd0u,leaf_40efd0},TranslatedFunction{0x449800u,leaf_449800},TranslatedFunction{0x40f140u,leaf_40f140},TranslatedFunction{0x46d110u,leaf_46d110},TranslatedFunction{0x46d180u,leaf_46d180},TranslatedFunction{0x46d220u,leaf_46d220},TranslatedFunction{0x50e140u,leaf_50e140}})v.push_back(f);
        v.push_back(TranslatedFunction{0,nullptr});return v;}();
    static const TranslatedModule module=[]{TranslatedModule m{functions.data(),nullptr,{}};m.code_data=network_code_data;return m;}();
    return &module;
}
}
bool native_race_requests_call(NativeRuntimeContext& c,driving::PcMatrixStack& matrices,std::uint32_t pc,
                               std::initializer_list<std::uint32_t> args,std::uint32_t& eax,std::uint32_t ecx){
    auto& t=native_race_traffic(c);
    if(pc==0x46c2d0u){   // 46C2D0 builds a new request manager (START): a latch of the last race's teardown no longer applies
        t.latched=false;t.fault=0;t.error.clear();t.heart_latched=false;t.heart_fault=0;t.heart_error.clear();
        t.requests_display_latched=false;t.requests_display_fault=0;t.requests_display_error.clear();
    }
    // The AREA's stage change (44E590 states 6 / 7) waits on the manager: once it is latched
    // (a fault, reported), those entries answer as a finished manager so the race goes on to
    // the next stage instead of holding the area (a frozen stage change) for good.
    auto latched_answer=[&]()->bool{
        switch(pc){
        case 0x46c240u:case 0x46c4d0u:eax=1u;return true;   // the stage script / resources: done
        case 0x46c4c0u:case 0x46c260u:case 0x46c2c0u:eax=0u;return true;   // the stage reset
        default:return false;}};
    if(t.latched)return latched_answer();
    bool done=false;
    const bool ok=run_traffic(c,matrices,[&](PcRaceContext& ctx){
        if(c.start_mode.scene_owner_course_world.query_ready())map_course_world_pc(ctx.m,c.start_mode.scene_owner_course_world);   // the manager's course queries (780100.. roots)
        if(pc==0x46c240u){eax=requests_stage_script_4829d0(c,ctx,matrices);done=true;return;}
        if(pc==0x46c4d0u){eax=requests_resources_481590(c,ctx.m);done=true;return;}
        PcRaceCall k{};k.pc=pc;k.ecx=ecx;k.argc=std::uint32_t(args.size());
        unsigned i=0;for(auto a:args)k.args.at(i++)=a;
        // 46C2xx..46C4xx wrappers outside the bulk translation: their method (ECX = 7F9460)
        static constexpr std::pair<std::uint32_t,std::uint32_t> Methods[]{
            {0x46c200u,0x482140u},{0x46c210u,0x481810u},{0x46c220u,0x481a40u},{0x46c230u,0x482cf0u},
            {0x46c240u,0x4829d0u},{0x46c250u,0x481bc0u},{0x46c260u,0x481490u},{0x46c270u,0x481500u},
            {0x46c2b0u,0x481640u},{0x46c2c0u,0x482af0u},{0x46c380u,0x481650u},{0x46c4c0u,0x481540u},
            {0x46c4d0u,0x481590u},{0x46c440u,0x481760u}};
        if(!bulk_translated(k.pc))for(const auto& [w,method]:Methods)if(w==k.pc){k.pc=method;k.ecx=NativeRaceTraffic::RequestsBase;break;}
        if(k.pc==0x46c1f0u&&!bulk_translated(k.pc)){k.pc=0x481250u;k.ecx=NativeRaceTraffic::RequestsBase;k.argc=1;k.args[0]=0u;}
        if(!bulk_translated(k.pc))throw TrafficUnported(pc,"request manager entry neither native nor translated");
        eax=bulk_call(ctx.m,ctx.service,k,&matrices,&c.event_function36.pc_crt_random_state,requests_clock_module());done=true;});
    if(!ok&&t.latched)return latched_answer();
    return ok&&done;
}
// 481650 (ECX = 7F9460, [esp+4] = &table), from 46C380:
//   [+174] = 0; ebp = 4F03E0(0); [+178] = 250 (0xFA);
//   while [+174] < [+178] and [628180] <= [ebp+4+i*28]: ++[+174];
//   p = 580253([+178]*28+30); handle = p+([+178]+1)*28: [handle] = p, [handle+4] = 0;
//   [table] = handle; every record's +4 = [5B4A24]; the first [+174] records copied
//   from ebp (10 dwords each); then record [+174]'s +4 = [5B0060]; return 0.
// (440D10 / 440D50 / 440D30 / 440D70 around the allocation: the heap selection, a single
// block here.)
bool native_race_requests_placements_481650(NativeRuntimeContext& c,driving::PcMatrixStack& matrices,
                                            const std::uint8_t* lane0,std::size_t lane0_bytes,
                                            std::uint32_t& handle){
    auto& t=native_race_traffic(c);
    if(t.latched)return false;
    bool done=false;
    const bool ok=run_traffic(c,matrices,[&](PcRaceContext& ctx){
        auto& m=ctx.m;constexpr std::uint32_t B=NativeRaceTraffic::RequestsBase,Record=0x28u;
        auto exe_f32=[](std::uint32_t a){float f;std::memcpy(&f,exe_image_bytes(a,4),4);return f;};
        std::uint32_t count=0u;const std::uint32_t capacity=0xfau;
        m.put32(B+0x174u,0u);m.put32(B+0x178u,capacity);
        if(lane0){
            const float threshold=exe_f32(0x628180u);
            for(;count<capacity;++count){
                if(std::size_t(count+1u)*Record>lane0_bytes)throw TrafficUnported(0x481684u,"lane 0 placements end before a record below the 481650 threshold");
                float v;std::memcpy(&v,lane0+count*Record+4u,4);
                if(threshold>v)break;
            }
            m.put32(B+0x174u,count);
        }
        const std::uint32_t p=t.requests_heap->alloc(capacity*Record+0x30u);
        if(!p)throw TrafficUnported(0x580253u,"request manager heap full (481650 placements table)");
        const std::uint32_t h=p+(capacity+1u)*Record;
        m.put32(h,p);m.put32(h+4u,0u);
        const float fill=exe_f32(0x5b4a24u);
        for(std::uint32_t i=0;i<capacity;++i)m.putf(p+i*Record+4u,fill);
        for(std::uint32_t i=0;i<count;++i)for(std::uint32_t k=0;k<Record;++k)m.put8(p+i*Record+k,lane0[i*Record+k]);
        m.putf(p+count*Record+4u,exe_f32(0x5b0060u));
        handle=h;done=true;});
    return ok&&done;
}
// 4FC390(road, surface) (road unused): k = [ECX+764C];
//   surface 1 -> 0; 4 / 8 / 10 / 8000 -> k > [5B43C8] ? [5C403C] : [5B005C];
//   2 / 100 / 400 / 100000 / 200000 / 400000 / 800000 -> k; others -> [62806C].
float native_race_requests_road_mu_4fc390(void* context,std::uint32_t,std::uint32_t surface){
    auto& c=*static_cast<NativeRuntimeContext*>(context);
    auto exe_f32=[](std::uint32_t a){float f;std::memcpy(&f,exe_image_bytes(a,4),4);return f;};
    float k;std::memcpy(&k,native_race_traffic(c).requests_7f9460.data()+0x764cu,4);
    switch(surface){
    case 1u:return 0.0f;
    case 4u:case 8u:case 0x10u:case 0x8000u:return k>exe_f32(0x5b43c8u)?exe_f32(0x5c403cu):exe_f32(0x5b005cu);   // comiss; jbe
    case 2u:case 0x100u:case 0x400u:case 0x100000u:case 0x200000u:case 0x400000u:case 0x800000u:return k;
    default:return exe_f32(0x62806cu);
    }
}
bool native_race_requests_event(NativeRuntimeContext& c,std::uint32_t callback,std::uint32_t work,driving::PcMatrixStack& matrices){
    if(callback!=0x46c1f0u&&callback!=0x46c200u&&callback!=0x46c210u&&callback!=0x46c230u)return false;
    std::uint32_t eax{};
    (void)native_race_requests_call(c,matrices,callback,{work},eax,0u);   // a fault latches the traffic module (reported)
    return true;
}
bool native_race_network_grid_4a6ed0(NativeRuntimeContext& c,driving::PcMatrixStack& matrices,std::uint32_t car){
    // 4A6F50..4A6FCB (GamePlCar init, variant 4): the grid slot 5C2500[456E00(+1054)] when
    // 4963B0, else slot 0; X mirrored on presets 0 / 2; then 43F730(+14, +5C, [+5C]).
    return run_traffic(c,matrices,[&](PcRaceContext& ctx){
        network_cars_call(c,matrices,ctx,[&](const PcRaceService& service,const TranslatedModule& module){
            auto& m=ctx.m;
            std::uint32_t slot=0;
            if(service(PcRaceCall{0x4963b0u}))slot=m.u32(0x7de478u+m.u32(car+0x1054u)*0x6cu);   // 456E00
            for(std::uint32_t k=0;k<12u;k+=4)m.put32(car+0x14u+k,m.u32(0x5c2500u+slot*12u+k));
            const auto preset=c.start_mode.course_preset;
            if(preset==0u||preset==2u)m.putf(car+0x14u,0.0f-m.f32(car+0x14u));
            const std::uint32_t arg[3]{car+0x14u,car+0x5cu,m.u32(car+0x5cu)};std::uint32_t r=0;
            (void)traffic_network_call(ctx,0x43f730u,0,arg,3,r);});});
}
bool native_race_traffic_car_invoke(NativeRuntimeContext& c,std::uint32_t callback,driving::PcMatrixStack& matrices){
    if(network_car_callback(callback)){
        // The LAN cars through the translated original (race_network_cars_tr.cpp) over the
        // traffic module's memory; the remote players' states are the network module's.
        const std::uint32_t event=c.event_state.current_slot;
        if(event>=c.event_state.slots.size()||!network_car_slot(c.event_state.slots[event]))return false;
        const std::uint32_t work=c.event_state.slots[event].work_token;
        auto& t=native_race_traffic(c);
        if(callback==0x4a5f10u||callback==0x4a5b90u)++t.car_inits;else ++t.car_controls;
        run_traffic(c,matrices,[&](PcRaceContext& ctx){
            network_cars_call(c,matrices,ctx,[&](const PcRaceService& service,const TranslatedModule& module){
                const std::uint32_t arg[1]{work};std::uint32_t r=0;
                if(std::getenv("OR2_NET_DIFF")){   // debug: the translated original against the native port
                    const std::pair<std::uint32_t,std::uint32_t> spans[]{{work,0x10f0u},{0x7dd140u,0x7de418u-0x7dd140u},{0x7df334u,0x20u},{0x7de480u,0x6cu*8u},{0x841ac0u,0x110u}};
                    auto snap=[&]{std::vector<std::uint8_t> v;for(auto [a,n]:spans){const auto* p=ctx.m.at(a,n);v.insert(v.end(),p,p+n);}return v;};
                    auto load=[&](const std::vector<std::uint8_t>& v){std::size_t o=0;for(auto [a,n]:spans){std::memcpy(ctx.m.at(a,n,true),v.data()+o,n);o+=n;}};
                    const auto s0=snap();
                    (void)translated_call(ctx.m,service,module,callback,0,{work});
                    const auto s1=snap();load(s0);
                    (void)traffic_network_call(ctx,callback,0,arg,1,r);
                    const auto s2=snap();
                    std::size_t o=0;unsigned shown=0;
                    for(auto [a,n]:spans){for(std::uint32_t k=0;k<n;++k)if(s1[o+k]!=s2[o+k]&&shown<12){
                        if(!shown)std::fprintf(stderr,"[netdiff] %06X frame %u:",callback,ctx.m.u32(0x7f1938u));
                        std::fprintf(stderr," %08X:%02X/%02X",a+k,s1[o+k],s2[o+k]);++shown;}o+=n;}
                    if(shown)std::fprintf(stderr,"\n");
                }else if(!traffic_network_call(ctx,callback,0,arg,1,r))(void)translated_call(ctx.m,service,module,callback,0,{work});
                if(std::getenv("OR2_NET_DEBUG")&&(t.car_controls%60u)==1u){
                    const std::uint32_t sl=ctx.m.u32(work+0x1054u);
                    std::fprintf(stderr,"[netcar] clock %u index %u hist",ctx.m.u32(0x7f1938u),ctx.m.u32(0x7df334u+sl*4u));
                    for(std::uint32_t k=0;k<6;++k)std::fprintf(stderr," %d",ctx.m.i32(0x7ee2acu+sl*0x900u+k*0x90u));
                    std::fprintf(stderr," | 7DD140 %08X\n",ctx.m.u32(0x7dd140u+sl*0x30cu));}
                if(std::getenv("OR2_NET_DEBUG")&&(t.car_controls%60u)==1u)
                    std::fprintf(stderr,"[netcar] %06X work %08X slot %u pos %.2f %.2f %.2f speed %.3f\n",callback,work,ctx.m.u32(work+0x1054u),
                        double(ctx.m.f32(work+0x14u)),double(ctx.m.f32(work+0x18u)),double(ctx.m.f32(work+0x1cu)),double(ctx.m.f32(work+0x1c4u)));});});
        return true;
    }
    if(callback!=0x4ad280u&&callback!=0x4ad310u&&callback!=0x4704a0u&&callback!=0x47e780u&&callback!=0x470560u)return false;
    const std::uint32_t event=c.event_state.current_slot;
    if(event>=c.event_state.slots.size()||!native_traffic_car_slot(c.event_state.slots[event]))return false;
    const std::uint32_t work=c.event_state.slots[event].work_token;
    auto& t=native_race_traffic(c);
    if(callback==0x470560u){   // 470560 destroy: [car+10D0] = -1 (as the module's own event services)
        ++t.car_destroys;run_traffic(c,matrices,[&](PcRaceContext& ctx){ctx.m.put32(work+0x10d0u,0xffffffffu);});return true;}
    if(callback!=0x47e780u){++t.car_inits;run_traffic(c,matrices,[&](PcRaceContext& ctx){traffic_car_init(ctx,callback,work);});}
    else{++t.car_controls;run_traffic(c,matrices,[&](PcRaceContext& ctx){traffic_car_control_47e780(ctx,work);},true);}
    return true;
}
std::string native_race_traffic_status(const NativeRuntimeContext& c){
    std::ostringstream o;
    if(!c.race_traffic){o<<"race traffic: not started";return o.str();}
    const auto& t=*c.race_traffic;
    o<<"race traffic inits="<<t.inits<<" controls="<<t.controls<<" destroys="<<t.destroys<<" cars: init="<<t.car_inits
     <<" ctrl="<<t.car_controls<<" dest="<<t.car_destroys<<" rankings="<<t.rankings<<" skipped="<<t.skipped<<" texture_swaps_not_applied="<<t.skipped_texture_swaps<<" latched="<<t.latched;
    if(t.latched)o<<" fault="<<hex(t.fault)<<" ("<<t.error<<")";
    if(t.object_inits||t.object_controls||t.object_displays||t.objects_latched){
        o<<" objects init="<<t.object_inits<<" ctrl="<<t.object_controls<<" disp="<<t.object_displays<<" dest="<<t.object_dests<<" skipped="<<t.object_skipped
         <<" draw_faults="<<t.object_draw_faults<<" sprites_pending="<<t.object_draws.size();
        if(t.objects_latched)o<<" OBJECTS LATCHED fault="<<hex(t.object_fault)<<" ("<<t.object_error<<")";}
    if(t.heart_runs||t.heart_latched){o<<" heart runs="<<t.heart_runs<<" skipped="<<t.heart_skipped<<" mode7f2428="<<c.race.car_world.heart_mode_7f2428;
        if(t.heart_latched)o<<" HEART LATCHED fault="<<hex(t.heart_fault)<<" ("<<t.heart_error<<")";}
    if(t.score_runs||t.score_latched){o<<" score runs="<<t.score_runs<<" skipped="<<t.score_skipped;
        if(t.score_latched)o<<" SCORE LATCHED fault="<<hex(t.score_fault)<<" ("<<t.score_error<<")";}
    o<<" routed:";for(const auto& [pc,n]:t.routed)o<<' '<<hex(pc)<<'x'<<n;
    o<<" missing:";for(const auto& [pc,n]:t.missing)o<<' '<<hex(pc)<<'x'<<n;
    return o.str();
}
}
