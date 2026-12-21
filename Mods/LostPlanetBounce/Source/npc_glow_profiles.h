#pragma once
#include <cstdint>

// Stock Steam EFL 0x611 lamp, headlight and eye resources. Group masks
// select type-0 glow atlas sprites and type-5 EFM meshes, intersected across
// autoArc copies with the same path. The group count rejects other layouts.
struct NpcGlowProfile {
    const char* path;
    unsigned kind;
    unsigned groupCount;
    uint64_t sprites[2];
    uint64_t meshes[2];
};

constexpr NpcGlowProfile npcGlowProfiles[]={
    {R"(effect\efl_ak\act_ak21_and_lamp00)", 3, 15, {0x0000000000004924ull, 0x0000000000000000ull}, {0x0000000000000000ull, 0x0000000000000000ull}},
    {R"(effect\efl_ak\ak01\act_ak01_gak_taillight)", 3, 2, {0x0000000000000001ull, 0x0000000000000000ull}, {0x0000000000000000ull, 0x0000000000000000ull}},
    {R"(effect\efl_ak\ak02\act_ak02_gak_core_light)", 3, 24, {0x0000000000aaaaaaull, 0x0000000000000000ull}, {0x0000000000000000ull, 0x0000000000000000ull}},
    {R"(effect\efl_ak\ak09\act_ak68_gak_light)", 3, 4, {0x000000000000000cull, 0x0000000000000000ull}, {0x0000000000000000ull, 0x0000000000000000ull}},
    {R"(effect\efl_ak\ak0a\act_ak0a_gak_eye)", 3, 4, {0x000000000000000aull, 0x0000000000000000ull}, {0x0000000000000000ull, 0x0000000000000000ull}},
    {R"(effect\efl_ak\ak0a\act_ak0a_gak_eye_angry)", 3, 6, {0x0000000000000012ull, 0x0000000000000000ull}, {0x0000000000000000ull, 0x0000000000000000ull}},
    {R"(effect\efl_ak\ak0f\act_ak0f_tanelamp)", 3, 5, {0x0000000000000017ull, 0x0000000000000000ull}, {0x0000000000000000ull, 0x0000000000000000ull}},
    {R"(effect\efl_ak\ak11\act_ak11_gak_tail_light)", 3, 4, {0x0000000000000009ull, 0x0000000000000000ull}, {0x0000000000000000ull, 0x0000000000000000ull}},
    {R"(effect\efl_ak\ak12\act_ak12_and_lamp00)", 3, 10, {0x00000000000002aaull, 0x0000000000000000ull}, {0x0000000000000000ull, 0x0000000000000000ull}},
    {R"(effect\efl_ak\ak20\act_ak20_and_lamp)", 3, 15, {0x00000000000002baull, 0x0000000000000000ull}, {0x0000000000000000ull, 0x0000000000000000ull}},
    {R"(effect\efl_ak\ak60\act_ak60_gak_arm_light)", 3, 6, {0x000000000000003full, 0x0000000000000000ull}, {0x0000000000000000ull, 0x0000000000000000ull}},
    {R"(effect\efl_ak\ak62\act_ak62_gak_blue_eye)", 3, 8, {0x00000000000000ffull, 0x0000000000000000ull}, {0x0000000000000000ull, 0x0000000000000000ull}},
    {R"(effect\efl_ak\ak62\act_ak62_gak_red_eye)", 3, 12, {0x00000000000003ffull, 0x0000000000000000ull}, {0x0000000000000000ull, 0x0000000000000000ull}},
    {R"(effect\efl_ak\ak64\act_ak64_gak_monoeye_normal)", 3, 3, {0x0000000000000002ull, 0x0000000000000000ull}, {0x0000000000000000ull, 0x0000000000000000ull}},
    {R"(effect\efl_ak\ak70\act_ak70_gak_light)", 3, 29, {0x000000001ffc0000ull, 0x0000000000000000ull}, {0x0000000000000000ull, 0x0000000000000000ull}},
    {R"(effect\efl_ak\akc6\act_akc6_and_lamp)", 3, 57, {0x007ce0924925d554ull, 0x0000000000000000ull}, {0x0180000000000201ull, 0x0000000000000000ull}},
    {R"(effect\efl_ak\akd0\act_akd0_shellamp)", 3, 5, {0x000000000000000bull, 0x0000000000000000ull}, {0x0000000000000000ull, 0x0000000000000000ull}},
    {R"(effect\efl_hm\act_hm30_and_lamp00)", 1, 2, {0x0000000000000000ull, 0x0000000000000000ull}, {0x0000000000000002ull, 0x0000000000000000ull}},
    {R"(effect\efl_hm\act_hma0_and_lamp00)", 1, 7, {0x0000000000000000ull, 0x0000000000000000ull}, {0x000000000000001full, 0x0000000000000000ull}},
    {R"(effect\efl_hm\act_hmb4_and_lamp00)", 1, 3, {0x0000000000000000ull, 0x0000000000000000ull}, {0x0000000000000003ull, 0x0000000000000000ull}},
    {R"(effect\efl_hm\act_hmba_and_lamp00)", 1, 6, {0x0000000000000008ull, 0x0000000000000000ull}, {0x0000000000000000ull, 0x0000000000000000ull}},
    {R"(effect\efl_vs\act_vs___and_headlight)", 2, 23, {0x00000000000bdf5eull, 0x0000000000000000ull}, {0x0000000000000000ull, 0x0000000000000000ull}},
    {R"(effect\efl_vs\vs00\act_vs0000_and_lamp)", 2, 67, {0xde0000c3fff699f0ull, 0x0000000000000003ull}, {0x0000000000000000ull, 0x0000000000000000ull}},
    {R"(effect\efl_vs\vs00\act_vs0002_and_caverlamp)", 2, 42, {0x000003c000007f50ull, 0x0000000000000000ull}, {0x0000000000000000ull, 0x0000000000000000ull}},
    {R"(effect\efl_vs\vs00\act_vs0040_and_headlight)", 2, 28, {0x000000000bd7af5eull, 0x0000000000000000ull}, {0x0000000000000000ull, 0x0000000000000000ull}},
    {R"(effect\efl_vs\vs01\act_vs0100_and_lamp)", 2, 41, {0x000000b00c7f6d97ull, 0x0000000000000000ull}, {0x0000000000000000ull, 0x0000000000000000ull}},
    {R"(effect\efl_vs\vs03\act_vs0300_and_lamp)", 2, 98, {0x03ff00fc3300300cull, 0x000000000ffd8000ull}, {0x0000000000000000ull, 0x0000000300000000ull}},
    {R"(effect\efl_vs\vs04\act_vs0402_and_lamp)", 2, 30, {0x00000000316fdc07ull, 0x0000000000000000ull}, {0x0000000000000000ull, 0x0000000000000000ull}},
    {R"(effect\efl_vs\vs05\act_vs0500_and_lamp)", 2, 18, {0x000000000000360aull, 0x0000000000000000ull}, {0x0000000000000000ull, 0x0000000000000000ull}},
    {R"(effect\efl_vs\vs06\act_vs0603_and_lamp)", 2, 23, {0x0000000000002800ull, 0x0000000000000000ull}, {0x0000000000000000ull, 0x0000000000000000ull}},
    {R"(effect\efl_vs\vs06\act_vs0609_and_headlight)", 2, 5, {0x000000000000000aull, 0x0000000000000000ull}, {0x0000000000000000ull, 0x0000000000000000ull}},
    {R"(effect\efl_vs\vs32\act_vs3202_and_lamp)", 2, 58, {0x0000003f18000dd0ull, 0x0000000000000000ull}, {0x03c0000000000007ull, 0x0000000000000000ull}},
    {R"(effect\efl_vs\vs32\act_vs32_15lamp)", 2, 125, {0x9f9e045118de79ffull, 0x004514c6ff0003bfull}, {0x0000000000000000ull, 0x00000000000f8000ull}},
    {R"(effect\efl_vs\vs34\act_vs3400_and_lamp)", 2, 64, {0xee002200615832bbull, 0x0000000000000000ull}, {0x00ff000000000000ull, 0x0000000000000000ull}},
    {R"(effect\efl_vs\vsb9\act_vsb9_and_lamp00)", 2, 85, {0x0000000000000004ull, 0x0000000000000000ull}, {0x0000000000000000ull, 0x0000000000000000ull}},
    {R"(effect\efl_vs\vsba\act_vsba_and_lamp00)", 2, 21, {0x0000000000060009ull, 0x0000000000000000ull}, {0x0000000000000000ull, 0x0000000000000000ull}},
    {R"(effect\efl_vs\vsc2\act_vsc2_and_lamp00)", 2, 18, {0x0000000000028000ull, 0x0000000000000000ull}, {0x0000000000000000ull, 0x0000000000000000ull}},
    {R"(effect\efl_vs\vsc3\act_vsc3_and_lamp)", 2, 49, {0x0000463003201249ull, 0x0000000000000000ull}, {0x0000000000000000ull, 0x0000000000000000ull}},
    {R"(effect\efl_vs\vsc4\act_vsc4_and_lamp)", 2, 21, {0x0000000000054000ull, 0x0000000000000000ull}, {0x0000000000000000ull, 0x0000000000000000ull}},
    {R"(effect\efl_vs\vsc5\act_vsc5_and_lamp)", 2, 21, {0x0000000000054000ull, 0x0000000000000000ull}, {0x0000000000000000ull, 0x0000000000000000ull}},
    {R"(effect\efl_vs\vsc6\act_vsc600_and_lamp)", 2, 22, {0x0000000000001021ull, 0x0000000000000000ull}, {0x0000000000240000ull, 0x0000000000000000ull}},
    {R"(effect\efl_vs\vsc7\act_vsc7_and_lamp)", 2, 7, {0x0000000000000004ull, 0x0000000000000000ull}, {0x0000000000000000ull, 0x0000000000000000ull}},
    {R"(effect\efl_vs\vsc8\act_vsc8_and_lamp)", 2, 7, {0x0000000000000004ull, 0x0000000000000000ull}, {0x0000000000000000ull, 0x0000000000000000ull}},
    {R"(effect\efl_vs\vscb\act_vscb_and_headlamp)", 2, 3, {0x0000000000000004ull, 0x0000000000000000ull}, {0x0000000000000000ull, 0x0000000000000000ull}},
    {R"(effect\efl_vs\vscb\act_vscb_and_lamp)", 2, 68, {0x1fb1007bdddb99ccull, 0x0000000000000000ull}, {0x2000000000000000ull, 0x0000000000000000ull}},
    {R"(effect\efl_vs\vsce\act_vsce_and_lamp00)", 2, 100, {0x000f01d3a74ebffcull, 0x0000000000140001ull}, {0x0000000000000000ull, 0x0000000fffe1fffcull}},
    {R"(effect\efl_vs\vsd0\act_vsd0_gak_light)", 2, 14, {0x0000000000002bf0ull, 0x0000000000000000ull}, {0x0000000000000000ull, 0x0000000000000000ull}},
    {R"(effect\efl_vs\vsd4\act_vsd4_gak_headlight)", 2, 5, {0x0000000000000009ull, 0x0000000000000000ull}, {0x0000000000000000ull, 0x0000000000000000ull}},
    {R"(effect\efl_vs\vsd4\act_vsd4_gak_light)", 2, 17, {0x000000000001c280ull, 0x0000000000000000ull}, {0x0000000000000000ull, 0x0000000000000000ull}},
    {R"(effect\efl_vs\vsd7\act_vsd7_gak_headlight)", 2, 5, {0x0000000000000009ull, 0x0000000000000000ull}, {0x0000000000000000ull, 0x0000000000000000ull}},
    {R"(effect\efl_vs\vse0\act_vse0e0_and_lamp)", 2, 13, {0x0000000000000140ull, 0x0000000000000000ull}, {0x0000000000000000ull, 0x0000000000000000ull}},
};
