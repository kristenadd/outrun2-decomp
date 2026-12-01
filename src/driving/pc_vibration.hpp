#pragma once
// Controller vibration (port-only on PC). The PC EXE has no vibration code:
// it only shipped on the Xbox (C2C Xbox CalcVibrationValues 0x114C60 and its
// surface table 0x1149C0), which the Xbox runs on the player car at the start
// of GamePlCar_Ctrl. Transliterated from OutRun 2006 C2C Multi Input
// (hooks_forcefeedback.cpp, built on OutRun2006Tweaks), which runs the Xbox
// code as-is on the PC car: the Xbox car work has the PC layout.
//
// Outputs two motor strengths 0..1: left = the heavy (low-frequency) motor
// (impacts, walls, cars, kerbs, landing), right = the light one (road surface,
// speed). One difference from the Xbox: the car's +8 flags the routine
// rewrites (bit 8 from +4 bit 31, bits 6 / 8 cleared at a standstill) are
// rewritten on a copy, so vibration never changes the race.
#include "driving/pc_driving.hpp"
#include <cstdint>
#include <optional>
namespace outrun::driving {
// Strength 0..10 (Multi Input's VibrationStrength, default 7); options.ini vibration=.
inline int g_vibration_strength=7;
struct PcVibrationState {
    float left{},right{};          // VibrationLeftMotor / VibrationRightMotor
    std::int32_t frame_cnt0{};     // standstill counter (stops after 600 frames below 0.01)
    std::uint32_t frame_cnt1{};    // left motor hold (frames)
};
struct PcVibrationInputs {
    std::int32_t stage_unique{};             // GetStageUniqueNum(GetNowStageNum(8)): 44DC50(car +68)
    std::optional<float> hit_car_speed;      // +1C4 of the car event +DD4 names (nullopt: none)
};
// 0x114C60 on the player car event (0x10F0 bytes).
void calc_vibration_values_114c60(Bytes car,const PcVibrationInputs& in,int strength,PcVibrationState& s);
}
