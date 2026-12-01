// C2C Xbox CalcVibrationValues 0x114C60 (see pc_vibration.hpp). Labels in the
// comments are the Xbox addresses of Multi Input's transcription.
#include "driving/pc_vibration.hpp"
#include <algorithm>
#include <cmath>
namespace outrun::driving {
namespace {
// Xbox 0x1149C0: a wheel's surface code -> roughness. a2 is the car's +5C;
// some surfaces depend on the stage (and set flag bit 0: a bumpy stage).
float surface_1149c0(std::uint32_t a1,std::uint32_t a2,std::int32_t stage,std::uint32_t& flags){
    if(a1>0x400u){
        if(a1>0x100000u){
            switch(a1){
            case 0x200000u:return 0.8f;
            case 0x400000u:
                if(a2)return 0.25f;
                return stage==0x12||stage==0x30?0.25f:0.9f;
            case 0x800000u:return 0.5f;
            }
        }else{
            if(a1==0x100000u)return 0.71f;
            if(a1>0x2000u){if(a1==0x8000u)return 0.4f;}
            else if(a1==0x2000u||a1==0x800u||a1==0x1000u)return 0.35f;
        }
        return 0.31f;
    }
    if(a1==0x400u)return 0.3f;
    if(a1>0x10u){
        if(a1==0x80u)return 0.85f;
        if(a1==0x100u)return 0.45f;
        return a1==0x200u?0.35f:0.31f;
    }
    if(a1==0x10u)return 0.9f;
    switch(a1){
    case 1u:return 0.0f;
    case 2u:
        if(a2)return 0.25f;
        switch(stage){
        case 0xb:case 0x29:flags|=1u;return 0.73f;
        case 0xd:case 0x2b:flags|=1u;return 0.79f;
        case 0xe:case 0x2c:flags|=1u;return 0.76f;
        default:return 0.25f;
        }
    case 4u:return 0.7f;
    case 8u:return 0.85f;
    default:return 0.31f;
    }
}
}
void calc_vibration_values_114c60(Bytes car,const PcVibrationInputs& in,int strength,PcVibrationState& s){
    if(strength>10||strength<0)strength=0;
    const float mult=float(strength)*0.1f;
    const float raw=car.f32(0x1d0),mag=std::fabs(raw);
    const float spd=car.f32(0x1c4);
    const std::uint32_t f4=car.u32(4);
    std::uint32_t f8=car.u32(8);                         // the Xbox rewrites the car's +8; a copy here
    if(f8&0x100u)f8=(f8&~0x100u)|((f4>>23)&0x100u);
    float L=0.0f,R=0.0f;                                 // left (heavy) / right (light) accumulators
    std::uint32_t frames=0;                              // left motor hold
    if(!(spd>0.0f))f8&=~0x140u;                          // 115015
    else if(f8&0x40u){L=car.f32(0x178)*0.5f;frames=0x14u;}
    else{                                                // 114D14: the wheels' surfaces
        const std::int16_t bump=std::int16_t(std::abs(int(car.i16(0xd34)))-0x7d0);
        const std::uint32_t a2=car.u32(0x5c);
        std::uint32_t flags=0;
        float surf=surface_1149c0(car.u32(0x24c),a2,in.stage_unique,flags);
        for(std::size_t o:{0x250u,0x254u,0x258u}){const float v=surface_1149c0(car.u32(o),a2,in.stage_unique,flags);if(v>surf)surf=v;}
        const float base=surf*spd,r0=base*0.1f;          // 114DE8
        R=r0;
        float x=0.0f;bool rough=false;
        if(0.1f>car.f32(0x268)&&surf>0.3f){x=(0.0f-car.f32(0x268))-(-0.1f);rough=true;}
        else if(car.f32(0x264)>-0.1f&&surf>0.3f){x=car.f32(0x264)-(-0.1f);rough=true;}
        if(rough){                                       // 114E54
            if(x>2.0f)x=2.0f;
            R=x*spd*0.01f+r0;L=R*3.0f;frames=10;
        }else{
            bool tail=true;                              // 114F25
            if(surf>0.7f){
                if(flags){
                    if(spd>0.95f){L=(surf-0.7f)*spd*0.75f;frames=2;}
                    R=(surf-0.7f)*r0*5.0f;
                }else{L=base*0.3f;R=r0*0.75f;frames=10;tail=false;}
            }
            if(tail){
                if(bump>0){const float b=float(bump)*0.00001f;R=b*2.0f+R;L=b*1.5f+L;frames=2;}
                else if(f4&0x8000000u){const float b=spd*0.1f;if(b>0.1f){R=b+R;L=b+L;frames=2;}}
                else if(f8&0x100u)R=(spd*10.0f+1.0f)*R;
                else R=0.0f;
            }
        }
    }
    // 114F6B
    const bool b6=((f8>>6)&1u)!=0,b7=(f8&0x80u)!=0;
    if(b6&&!b7){L=car.f32(0x178)*0.5f+L;frames+=0x14u;}
    else{
        bool landing=!b6&&b7;                            // 115061
        if(!landing&&car.f32(0x1dc)!=0.0f&&car.f32(0x2dc)==0.0f)landing=true;
        if(!landing&&0.0f>car.f32(0x1e4)&&car.f32(0x1e0)>=0.0f)landing=true;
        if(landing){L+=0.75f;frames+=15;s.frame_cnt1=0;}
        else if(f4&0x20000u){                            // 115080: wall
            if(f8&0x800u)R+=spd;
            else{
                L+=0.75f;frames+=std::uint32_t(std::int32_t(double(mag)*10.0));
                if(frames>20u)frames=20u;
                s.frame_cnt1=0;
            }
        }else if(f4&0x10000u){                           // 115144: another car
            if(f8&0x1000u)R=spd*0.5f+R;
            else if(in.hit_car_speed){
                const float d=std::fabs((*in.hit_car_speed-spd)*25.0f);
                frames+=std::uint32_t(std::int32_t(d));
                if(frames>20u)frames=20u;
                if(frames){L+=0.75f;s.frame_cnt1=0;}
            }
        }else if(f8&0x2000u){L=spd*0.5f+L;frames=2;}     // 1151E6
        else if(frames==0){                              // 115211
            if(car.u32(0x208)!=car.u32(0x1d8)){L+=0.2f;frames=1;}
            else{
                const float f1d4=car.f32(0x1d4);
                const bool opposite=mag>0.0018f&&((raw>=0.0f&&0.0f>f1d4)||(0.0f>raw&&f1d4>=0.0f));
                if(opposite){L=spd*0.25f+L;frames=2;}    // 11527A
                else if(raw>0.0f){if(0.33f>spd&&raw>0.001f){L+=0.3f;frames=10;}}
                else if(-0.002f>raw){
                    if(-0.004f>raw&&car.i32(0x38)>0)L=spd*0.2f+L;
                    else L+=0.2f;
                    frames=2;
                }
            }
        }
    }
    // 1150E1: standing still (or crawling for 600 frames) stops both motors.
    if(0.01f>spd){
        bool stop=0.001f>spd;
        if(!stop&&++s.frame_cnt0>600)stop=true;
        if(stop){s.left=s.right=0.0f;return;}
    }else s.frame_cnt0=0;
    if(R>0.5f)R=0.5f;
    s.right=mult*std::min(R,0.75f);
    const float l=std::min(L,0.75f);
    if(s.frame_cnt1>0){--s.frame_cnt1;if(!(l>s.left))return;}   // a stronger hit replaces a held one
    s.left=mult*l;
    s.frame_cnt1=std::min(frames,25u);
}
}
