#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <cstddef>
#include <cstdlib>
#include <cwchar>
#include <cmath>
#include "sdk/lp2mod.h"
#include "bounce_math.h"
#include "music_player.h"
#include "rgb_math.h"
#include "direct_efm_profile.h"
#include "npc_glow_profiles.h"
#include "part_glow_profiles.h"

static_assert(sizeof(void*) == 4, "Build for Win32");
namespace {
struct Profile {
    int exe;
    uint32_t timestamp, setup, hash, acquireCall, acquire, bindCall, bind, boneCount;
    uint32_t globSlot, globDraw, globHash;
    uint32_t materialSlot[2], materialBind[2], materialHash[2];
    uint32_t meshRender, meshHash;
    uint32_t effectSlot, effectSetup, effectSize, effectHash, effectOwner, renderFrame;
};
// RVAs from the Steam 1.000 executable copies. Full setup routine checked before patching.
constexpr Profile profiles[] = {
    {11,0x4c57ab89,0x0f0b40,0x37061a70,0x0f0c76,0x19b730,0x0f1155,0x19b7f0,0x250,0x115e774,0x5b1f00,0x0126adb8,{0x1247760,0x12e3aac},{0xbc1780,0x13f930},{0xd43d2798,0x29732af1},0x0eee20,0xd327b4dc,0x12e8058,0x13eb70,0x5cf,0xc546a194,0x240,0x14d0cc4},
    {9, 0x4c57b0de,0x0efab0,0x4e23283c,0x0efbe6,0x1991b0,0x0f00c5,0x199270,0x240,0x114e63c,0x5a2720,0x8c7bd1ef,{0x123762c,0x12d39f4},{0xbb16a0,0x13e9b0},{0x03004d0d,0x101e54e1},0x0edd90,0x15398415,0x12d7878,0x13dc70,0x57c,0xf18ee81c,0x230,0x14c0c24}
};
constexpr size_t setupSize = 0x623;
const LP2ModHost* host = nullptr;
const Profile* profile = nullptr;
uint8_t* image = nullptr;
size_t imageSize = 0;
uint8_t* textStart = nullptr;
size_t textSize = 0;
void* acquireOriginal = nullptr;
void* bindOriginal = nullptr;
struct Target { uint8_t* owner; const char* name; unsigned kind; bool part; unsigned anchorKind; };
struct Pending { uint8_t* model; float* palette; Target target; };
__declspec(thread) Pending pending = {};
double bpm = 120.0, amplitude = 0.25;
LARGE_INTEGER clockFrequency = {};
alignas(8) LARGE_INTEGER epoch = {};
LARGE_INTEGER rgbEpoch = {};
volatile LONG enabled = 1, inputTick = 0, reported = 0;
volatile LONG rgbReported = 0;
bool humans = true, suits = true, akrid = true, weapons = true;
bool rgbGlobs = true, rgbBeatSync = false;
bool rgbHumans = true, rgbSuits = true, rgbAkrid = true;
volatile LONG rigRGBReported = 0, rigDrawReported = 0;
__declspec(thread) unsigned drawingRig = 0;
using MeshRenderFn = void(__thiscall*)(uint8_t*,uint8_t*,uintptr_t,uintptr_t,float*,uintptr_t,uintptr_t);
MeshRenderFn meshRenderOriginal = nullptr;
using EffectSetupFn = void(__thiscall*)(uint8_t*,uint8_t*);
EffectSetupFn effectSetupOriginal = nullptr;
bool attachedEffectMeshes = true;
volatile LONG attachedReported = 0;
void* directMatrixOriginal = nullptr;
void* finalEffectOriginal = nullptr;
void* spriteDrawOriginal = nullptr;
void* spriteCopyOriginal = nullptr;
void* partQuadOriginal = nullptr;
volatile LONG partQuadReady = 0;
volatile LONG directReported = 0;
volatile LONG armorReported = 0;
volatile LONG hideArmorGlow = 0, armorGlowHiddenReported = 0, armorVisibilityReady = 0;
struct ArmorPose {
    uint8_t* model;
    uint32_t frame;
    float before[3], after[3];
};
SRWLOCK armorPoseLock=SRWLOCK_INIT;
ArmorPose armorPoses[16]={};
SRWLOCK effectReportLock=SRWLOCK_INIT;
struct EffectReportKey { const char* effect;const char* parent;unsigned relation; };
EffectReportKey effectReports[64]={};
unsigned effectReportCount=0;
bool FirstEffectReport(const char* effect,const char* parent,unsigned relation) {
    AcquireSRWLockExclusive(&effectReportLock);
    for(unsigned i=0;i<effectReportCount;++i) {
        const auto& key=effectReports[i];
        if(key.effect==effect&&key.parent==parent&&key.relation==relation) {
            ReleaseSRWLockExclusive(&effectReportLock);return false;
        }
    }
    const bool report=effectReportCount<_countof(effectReports);
    if(report)effectReports[effectReportCount++]={effect,parent,relation};
    ReleaseSRWLockExclusive(&effectReportLock);return report;
}
SRWLOCK frameLock = SRWLOCK_INIT;
bool frameValid = false;
uint32_t cachedFrame = 0;
bounce::Scale cachedScale = {1,1};
double rgbSeconds = 6.0, rgbBeats = 8.0;
using GlobDrawFn = void(__thiscall*)(uint8_t*,uint8_t*);
using MaterialBindFn = unsigned char(__thiscall*)(uint8_t*,uint8_t*);
GlobDrawFn globDrawOriginal = nullptr;
MaterialBindFn materialOriginal[2] = {};
__declspec(thread) bool drawingGlob = false;
bool lastToggle = false, lastSync = false, lastMusic = false, lastArmorVisibility = false;
lpbmusic::Player music;

bool InImage(const void* ptr, size_t size) {
    const uintptr_t at = reinterpret_cast<uintptr_t>(ptr), base = reinterpret_cast<uintptr_t>(image);
    return at >= base && at - base <= imageSize && size <= imageSize - (at - base);
}
bool Readable(const void* ptr, size_t size, bool writable = false) {
    if (!ptr || !size) return false;
    uintptr_t at = reinterpret_cast<uintptr_t>(ptr);
    if (at + size < at) return false;
    const uintptr_t end = at + size;
    while (at < end) {
        MEMORY_BASIC_INFORMATION m = {};
        if (!VirtualQuery(reinterpret_cast<void*>(at), &m, sizeof(m)) || m.State != MEM_COMMIT ||
            (m.Protect & (PAGE_GUARD | PAGE_NOACCESS))) return false;
        const DWORD access = m.Protect & 0xff;
        if (writable && access != PAGE_READWRITE && access != PAGE_WRITECOPY &&
            access != PAGE_EXECUTE_READWRITE && access != PAGE_EXECUTE_WRITECOPY) return false;
        const uintptr_t next = reinterpret_cast<uintptr_t>(m.BaseAddress) + m.RegionSize;
        if (next <= at) return false;
        at = next;
    }
    return true;
}
// MT DTI: vf4 is a six-byte "mov eax, DTI; ret" getter; name at +4, parent at +0x10.
// Only accept verified getters and in-image class records. No game virtual call is made here.
bool NameIs(const char* name, const char* expected) {
    const size_t n = std::strlen(expected) + 1;
    return InImage(name,n) && !std::memcmp(name,expected,n);
}
// DTI identity selects Human rigs: the player uHmCustom is category 8, not 1.
// Visible body parts have their own class and palette, with their owner at uCoord+0x24.
bool DirectTarget(uint8_t* model, Target& target, bool& customPart) {
    if (!Readable(model, 0x20)) return false;
    const unsigned kind = model[0x1f];
    auto* vtable = *reinterpret_cast<uint8_t***>(model);
    if (!InImage(vtable, 20)) return false;
    const uint8_t* getter = vtable[4];
    if (!InImage(getter, 6) || getter[0] != 0xb8 || getter[5] != 0xc3) return false;
    uint8_t* dti = nullptr;
    std::memcpy(&dti, getter + 1, 4);
    for (int depth = 0; depth < 24 && InImage(dti, 0x20); ++depth) {
        const char* name = *reinterpret_cast<const char**>(dti + 4);
        if (NameIs(name,"cCustomParts::uCustomModel") || NameIs(name,"cCustomPartsViewer::uCustomModel")) customPart = true;
        if (InImage(name, 6) && name[0] == 'u' && name[3] && name[4]) {
            unsigned group = 0;
            if (humans && ((!std::memcmp(name+1,"Hm",2)) || !std::memcmp(name+1,"Human",5))) group = 1;
            else if (suits && kind == 2 && !std::memcmp(name+1,"Vs",2)) group = 2;
            else if (akrid && kind == 3 && (name[1]=='A' || name[1]=='a') && (name[2]=='K' || name[2]=='k')) group = 3;
            else if (weapons && (!std::memcmp(name+1,"Wp",2) || NameIs(name,"uWeapon"))) group = 4;
            if (group) { target = {model,name,group,false,0};return true; }
        }
        dti = *reinterpret_cast<uint8_t**>(dti + 0x10);
    }
    return false;
}
bool ResolveTarget(uint8_t* model, Target& target) {
    bool customPart = false;
    if (DirectTarget(model,target,customPart)) {
        if (target.kind == 4 && Readable(model,0x28)) {
            uint8_t* parent = *reinterpret_cast<uint8_t**>(model+0x24);
            Target carrier = {};bool ignored = false;
            if (parent && parent != model && DirectTarget(parent,carrier,ignored) &&
                (carrier.kind == 1 || carrier.kind == 2)) {
                target.owner = parent;
                target.anchorKind = carrier.kind;
            }
        }
        return true;
    }
    if (!humans || !customPart || !Readable(model,0x28)) return false;
    uint8_t* parent = *reinterpret_cast<uint8_t**>(model+0x24);
    // Do not extend the effect to arbitrary attachments or follow arbitrary pointer chains.
    if (!parent || parent == model) return false;
    bool ignored = false;
    if (!DirectTarget(parent,target,ignored) || target.kind != 1) return false;
    target.part = true;
    return true;
}
bool ClassIs(uint8_t* object,const char* expected) {
    if (!Readable(object,0x20)) return false;
    auto** vt=*reinterpret_cast<uint8_t***>(object);
    if (!InImage(vt,20)) return false;
    const auto* getter=vt[4];
    if (!InImage(getter,6)||getter[0]!=0xb8||getter[5]!=0xc3) return false;
    uint8_t* dti=nullptr;std::memcpy(&dti,getter+1,4);
    for (unsigned i=0;i<24&&InImage(dti,0x20);++i) {
        if (NameIs(*reinterpret_cast<const char**>(dti+4),expected)) return true;
        dti=*reinterpret_cast<uint8_t**>(dti+0x10);
    }
    return false;
}
bool ResolveEffectOwner(uint8_t* current,Target& target,uint8_t** rig=nullptr,bool allowAkrid=false) {
    if (!ClassIs(current,"uBaseEffect")) return false;
    uint8_t* seen[8]={};
    for (unsigned depth=0;depth<8&&current;++depth) {
        for (unsigned i=0;i<depth;++i) if (seen[i]==current) return false;
        seen[depth]=current;
        if (ClassIs(current,"uShell")) return false;
        Target candidate={};
        if (ResolveTarget(current,candidate)) {
            if (candidate.kind!=1&&candidate.kind!=2&&candidate.kind!=4&&!(allowAkrid&&candidate.kind==3)) return false;
            if (rig) *rig=current;
            target=candidate;return true;
        }
        // A disabled weapon must not be bypassed by following its carrier.
        if (ClassIs(current,"uWeapon")) return false;
        if (ClassIs(current,"uEffectEmitter")) {
            if (!Readable(current,0x44)) return false;
            current=*reinterpret_cast<uint8_t**>(current+0x40);
        } else if (ClassIs(current,"uCoord")) {
            // RelationType 3 explicitly ignores the parent transform.
            if (ClassIs(current,"uBaseEffect")&&(!Readable(current,0x116)||current[0x115]==3)) return false;
            if (!Readable(current,0x28)) return false;
            current=*reinterpret_cast<uint8_t**>(current+0x24);
        } else return false;
    }
    return false;
}
bool ResolveEffectTarget(uint8_t* model,Target& target) {
    if (!Readable(model,profile->effectOwner+4)||!ClassIs(model,"uSynchroModel")) return false;
    return ResolveEffectOwner(*reinterpret_cast<uint8_t**>(model+profile->effectOwner),target);
}
bounce::Scale SampleBounceScale() {
    LARGE_INTEGER now;QueryPerformanceCounter(&now);
    const LONGLONG start=InterlockedCompareExchange64(&epoch.QuadPart,0,0);
    double phase=double(now.QuadPart-start)/double(clockFrequency.QuadPart)*bpm/60;
    music.Phase(phase);
    return bounce::AtPhase(phase,amplitude);
}
bounce::Scale FrameBounceScale() {
    // Native render-frame serial, also used by the material/resource lifetime code.
    // One phase sample covers skeletal palettes and EFM matrices across draw passes.
    if (!InImage(image+profile->renderFrame,4)) return SampleBounceScale();
    const uint32_t frame=*reinterpret_cast<volatile uint32_t*>(image+profile->renderFrame);
    AcquireSRWLockShared(&frameLock);
    if (frameValid&&cachedFrame==frame) {
        const auto result=cachedScale;ReleaseSRWLockShared(&frameLock);return result;
    }
    ReleaseSRWLockShared(&frameLock);AcquireSRWLockExclusive(&frameLock);
    if (!frameValid||cachedFrame!=frame) {
        cachedScale=SampleBounceScale();cachedFrame=frame;frameValid=true;
    }
    const auto result=cachedScale;ReleaseSRWLockExclusive(&frameLock);return result;
}
bool ApplyAttachedEffectWorld(uint8_t* model,uint8_t* context) {
    if (!attachedEffectMeshes||!InterlockedCompareExchange(&enabled,0,0)||amplitude==0) return false;
    Target target={};
    if (!ResolveEffectTarget(model,target)||!Readable(target.owner,0xdc)||!Readable(context,0x2044,true)) return false;
    const float* world=reinterpret_cast<float*>(model+0xa0);
    const float* pivot=reinterpret_cast<float*>(target.owner+0xd0);
    for (unsigned i=0;i<16;++i) if (!std::isfinite(world[i])) return false;
    for (unsigned i=0;i<3;++i) if (!std::isfinite(pivot[i])) return false;
    if (std::fabs(world[3])+std::fabs(world[7])+std::fabs(world[11])>1e-5f||std::fabs(world[15]-1)>1e-5f) return false;
    uint8_t* functions=*reinterpret_cast<uint8_t**>(context+0x10);
    if (!Readable(functions,0x1ea4)) return false;
    void* rigid=*reinterpret_cast<void**>(functions+0x1ea0);
    if (!Readable(rigid,4)) return false;
    uintptr_t& cursor=*reinterpret_cast<uintptr_t*>(context+0x14);
    const uintptr_t end=*reinterpret_cast<uintptr_t*>(context+0x18),at=(cursor+15)&~uintptr_t(15);
    if (!cursor||at<cursor||at>end||end-at<48||!Readable(reinterpret_cast<void*>(cursor),at-cursor+48,true)) return false;
    float* rows=reinterpret_cast<float*>(at);
    for (unsigned axis=0;axis<3;++axis) for (unsigned col=0;col<4;++col) rows[axis*4+col]=world[col*4+axis];
    bounce::Deform(rows,1,pivot,FrameBounceScale());
    cursor=at+48;
    *reinterpret_cast<float**>(context+0xc2c)=rows;
    *reinterpret_cast<uint32_t*>(context+0xc30)=0;
    // Select the same rigid world-matrix shader branch as native setup, including
    // native-identity models that otherwise skip CBWorld entirely.
    *reinterpret_cast<void**>(context+0x203c)=rigid;
    *reinterpret_cast<uint32_t*>(context+0x2040)=0xd3d373d4;
    *reinterpret_cast<uint32_t*>(context+0x124)|=3;
    const LONG bit=1<<target.kind;
    if (!(InterlockedOr(&attachedReported,bit)&bit))
        host->log(LP2MOD_LOG_INFO,"attached EFM mesh aligned with %s rig%s.",target.kind==1?"Human":target.kind==2?"VS":"Weapon",target.part?" (character part)":"");
    return true;
}
void __fastcall EffectSetupHook(uint8_t* model,void*,uint8_t* context) {
    effectSetupOriginal(model,context);
    if (!(InterlockedOr(&attachedReported,1)&1))
        host->log(LP2MOD_LOG_INFO,"attached EFM shader setup reached.");
    ApplyAttachedEffectWorld(model,context);
}
bool ApplyDirectEffect(uint8_t* effect,float* rows) {
    if (!attachedEffectMeshes||!InterlockedCompareExchange(&enabled,0,0)||amplitude==0) return false;
    Target target={};
    if (!ResolveEffectOwner(effect,target)||!Readable(target.owner,0xdc)||!Readable(rows,48,true)) return false;
    const float* pivot=reinterpret_cast<float*>(target.owner+0xd0);
    for (unsigned i=0;i<12;++i) if (!std::isfinite(rows[i])) return false;
    for (unsigned i=0;i<3;++i) if (!std::isfinite(pivot[i])) return false;
    // Renderers consume only the first three rows. Native helper pads with a
    // zero vector, not a homogeneous identity row. Do not validate or touch it.
    bounce::Deform(rows,1,pivot,FrameBounceScale());
    if (FirstEffectReport(target.name,nullptr,target.kind))
        host->log(LP2MOD_LOG_INFO,"direct EFM mesh aligned with %s rig (%s)%s.",target.kind==1?"Human":target.kind==2?"VS":"Weapon",target.name,target.anchorKind?"; carrier pivot":"");
    return true;
}
const char* EffectClassLabel(uint8_t* object) {
    if (!Readable(object,4)) return "<unreadable>";
    auto** vt=*reinterpret_cast<uint8_t***>(object);
    if (!InImage(vt,20)) return "<non-native vtable>";
    auto* getter=vt[4];
    if (!InImage(getter,6)||getter[0]!=0xb8||getter[5]!=0xc3) return "<unknown getter>";
    uint8_t* dti=nullptr;std::memcpy(&dti,getter+1,4);
    if (!InImage(dti,8)) return "<invalid DTI>";
    const char* name=*reinterpret_cast<const char**>(dti+4);
    for (unsigned n=0;n<128;++n) {
        if (!InImage(name+n,1)) break;
        if (!name[n]) return name;
    }
    return "<invalid name>";
}
void __cdecl DirectEffectCallback(uint8_t* effect,float* rows) {
    if (!(InterlockedOr(&directReported,1)&1)) host->log(LP2MOD_LOG_INFO,"direct EFM matrix hook reached.");
    if (ApplyDirectEffect(effect,rows)) return;
    if (!attachedEffectMeshes||!InterlockedCompareExchange(&enabled,0,0)||amplitude==0) return;
    // Distinct parent classes are reported once; a repeated weapon effect must
    // not consume every diagnostic slot before the test armor appears.
    Target target={};const bool owner=ResolveEffectOwner(effect,target);
    uint8_t* parent=Readable(effect,0x28)?*reinterpret_cast<uint8_t**>(effect+0x24):nullptr;
    const unsigned relation=Readable(effect,0x116)?effect[0x115]:255;
    const char* effectName=EffectClassLabel(effect);const char* parentName=EffectClassLabel(parent);
    if (FirstEffectReport(effectName,parentName,relation))
        host->log(LP2MOD_LOG_INFO,"direct EFM skipped: owner=%d effect=%s parent=%s relation=%u.",owner,effectName,parentName,relation);
}
// Custom native ABI: ESI=output, EDI=group, ECX/EAX=particle inputs,
// five stack arguments (first is uEffect), EAX=output on return, ret 20.
__declspec(naked) void DirectMatrixHook() {
    __asm {
        push dword ptr [esp+20]
        push dword ptr [esp+20]
        push dword ptr [esp+20]
        push dword ptr [esp+20]
        push dword ptr [esp+20]
        call dword ptr [directMatrixOriginal]
        pushfd
        pushad
        mov ebp,esp
        sub esp,528
        and esp,0fffffff0h
        fxsave [esp]
        sub esp,8
        mov ecx,[ebp+40]
        push eax
        push ecx
        call DirectEffectCallback
        add esp,16
        fxrstor [esp]
        mov esp,ebp
        popad
        popfd
        ret 20
    }
}

bool BattleArmorClass(const char* name) {
    return NameIs(name,"uWp1A")||NameIs(name,"uWp1a")||NameIs(name,"uWp1C")||
           NameIs(name,"uWp1c")||NameIs(name,"uWp1E")||NameIs(name,"uWp1e")||
           NameIs(name,"uWp20")||NameIs(name,"uWp22");
}
uint32_t RenderFrame() {
    return *reinterpret_cast<volatile uint32_t*>(image+profile->renderFrame);
}
ArmorPose& ArmorPoseSlot(uint8_t* model) {
    return armorPoses[(reinterpret_cast<uintptr_t>(model)>>4)%_countof(armorPoses)];
}
const char* EffectDrawModelPath(uint8_t* drawState) {
    if (!Readable(drawState,0x54)) return nullptr;
    const auto* resource=*reinterpret_cast<uint8_t**>(drawState+0x50);
    if (!Readable(resource,0x44)) return nullptr;
    const auto& native=directEFMProfiles[profile->exe==11?0:1];
    if (*reinterpret_cast<uint8_t* const*>(resource)!=image+native.modelVtable) return nullptr;
    const char* path=reinterpret_cast<const char*>(resource+4);
    return std::memchr(path,0,64)?path:nullptr;
}

struct EffectGroup { const char* path; unsigned count,index; };
bool ReadEffectGroup(uint8_t* effect,uint8_t* group,uint8_t primitive,EffectGroup& result) {
    if (!Readable(effect,0x1d0)||!group) return false;
    const auto* groups=*reinterpret_cast<uint8_t**>(effect+0x1cc);
    const auto offset=reinterpret_cast<uintptr_t>(group)-reinterpret_cast<uintptr_t>(groups);
    const unsigned count=*reinterpret_cast<uint16_t*>(effect+0x1c0);
    if (!groups||offset>=count*0x230||offset%0x230) return false;
    if (!Readable(group,0x1dd)||group[0x1dc]!=primitive) return false;
    const auto* list=*reinterpret_cast<uint8_t**>(effect+0xf0);
    if (!Readable(list,0x44)) return false;
    const char* path=reinterpret_cast<const char*>(list+4);
    if (!std::memchr(path,0,64)) return false;
    result={path,count,static_cast<unsigned>(offset/0x230)};
    return true;
}

const NpcGlowProfile* MatchNpcGlow(const EffectGroup& group,bool mesh) {
    if (profile->exe!=9||group.index>=128) return nullptr;
    const auto* begin=npcGlowProfiles;
    const auto* end=begin+_countof(npcGlowProfiles);
    while (begin<end) {
        const auto* mid=begin+(end-begin)/2;
        const int comparison=_stricmp(group.path,mid->path);
        if (comparison<0) end=mid;
        else if (comparison>0) begin=mid+1;
        else {
            const auto& groups=mesh?mid->meshes:mid->sprites;
            return group.count==mid->groupCount&&(groups[group.index/64]&(uint64_t(1)<<(group.index%64)))?mid:nullptr;
        }
    }
    return nullptr;
}

void ReportNpcGlow(const NpcGlowProfile* npc,const Target& target,bool mesh) {
    static volatile LONG reportedProfiles[_countof(npcGlowProfiles)]={};
    const LONG bit=mesh?2:1;
    if (!(InterlockedOr(&reportedProfiles[npc-npcGlowProfiles],bit)&bit))
        host->log(LP2MOD_LOG_INFO,"NPC %s glow aligned with %s: %s.",mesh?"mesh":"sprite",target.name,npc->path);
}

// Effect instances may contain a slice of the authored group table. Match
// the submitted mesh and its stock provider instead of the runtime group count.
const PartGlowMesh* FindPartGlowEffect(const char* effect) {
    const auto* first=partGlowMeshes;
    const auto* last=first+_countof(partGlowMeshes);
    const auto* end=last;
    while (first<last) {
        const auto* mid=first+(last-first)/2;
        if (_stricmp(mid->effect,effect)<0) first=mid+1;
        else last=mid;
    }
    return first!=end&&!_stricmp(first->effect,effect)?first:nullptr;
}

const char* CustomPartModelPath(const Target& target,uint8_t* rig) {
    if (!target.part||target.kind!=1||!Readable(rig,0xe4)) return nullptr;
    const auto* resource=*reinterpret_cast<uint8_t**>(rig+0xe0);
    if (!Readable(resource,0x44)) return nullptr;
    if (*reinterpret_cast<uint8_t* const*>(resource)!=image+directEFMProfiles[1].modelVtable) return nullptr;
    const char* path=reinterpret_cast<const char*>(resource+4);
    return std::memchr(path,0,64)?path:nullptr;
}

const PartGlowMesh* MatchPartGlowMesh(const PartGlowMesh* first,const char* part,const char* mesh) {
    if (!first||!part||!mesh) return nullptr;
    const auto* end=partGlowMeshes+_countof(partGlowMeshes);
    for (auto* entry=first;entry!=end&&!_stricmp(entry->effect,first->effect);++entry)
        if (!_stricmp(entry->part,part)&&!_stricmp(entry->mesh,mesh)) return entry;
    return nullptr;
}

void ReportPartGlowMesh(const PartGlowMesh* match) {
    static volatile LONG reportedMeshes[_countof(partGlowMeshes)]={};
    if (!InterlockedExchange(&reportedMeshes[match-partGlowMeshes],1))
        host->log(LP2MOD_LOG_INFO,"character part %s mesh glow aligned: %s.",std::strrchr(match->part,'\\')+1,match->mesh);
}

// The same stock lamp can be instantiated in several slices with their own
// local group numbers. Use the model and its authored lamp provider.
const PartGlowSprite* FindPartGlowSpriteEffect(const char* effect) {
    const auto* end=partGlowSprites+_countof(partGlowSprites);
    const auto* first=std::lower_bound(partGlowSprites,end,effect,
        [](const PartGlowSprite& entry,const char* path){return _stricmp(entry.effect,path)<0;});
    return first!=end&&!_stricmp(first->effect,effect)?first:nullptr;
}

const PartGlowSprite* MatchPartGlowSprite(const PartGlowSprite* first,const char* part) {
    if (!first||!part) return nullptr;
    const auto* end=partGlowSprites+_countof(partGlowSprites);
    for (auto* entry=first;entry!=end&&!_stricmp(entry->effect,first->effect);++entry)
        if (!_stricmp(entry->part,part)) return entry;
    return nullptr;
}

void ReportPartGlowSprite(const PartGlowSprite* match,bool oriented) {
    static volatile LONG reportedSprites[_countof(partGlowSprites)]={};
    const LONG bit=oriented?2:1;
    if (!(InterlockedOr(&reportedSprites[match-partGlowSprites],bit)&bit))
        host->log(LP2MOD_LOG_INFO,"character part %s %s glow aligned.",
                  std::strrchr(match->part,'\\')+1,oriented?"oriented quad":"sprite");
}

void __cdecl FinalEffectCallback(uint8_t* effect,uint8_t* drawState,float* world,uint8_t* group=nullptr) {
    if (!attachedEffectMeshes||!InterlockedCompareExchange(&enabled,0,0)||amplitude==0) return;
    const auto* meshPath=EffectDrawModelPath(drawState);
    const bool armor=meshPath&&(!_stricmp(meshPath,"effect\\efm_WP\\efm6003\\efm6003")||
                                   !_stricmp(meshPath,"effect\\efm_WP\\efm6003\\efm6003.mod"));
    EffectGroup native={};
    const bool recognizedGroup=!armor&&profile->exe==9&&ReadEffectGroup(effect,group,5,native);
    const auto* npc=recognizedGroup?MatchNpcGlow(native,true):nullptr;
    const auto* partEffect=recognizedGroup&&meshPath?FindPartGlowEffect(native.path):nullptr;
    if (!armor&&!npc&&!partEffect) return;
    Target target={};uint8_t* rig=nullptr;
    if (!ResolveEffectOwner(effect,target,&rig,npc!=nullptr)||!Readable(target.owner,0xdc)) {
        if (armor&&!(InterlockedOr(&armorReported,1)&1))
            host->log(LP2MOD_LOG_INFO,"efm6003 final draw found, but no enabled rig owner was resolved (effect %s).",EffectClassLabel(effect));
        return;
    }
    if (npc&&target.kind!=npc->kind) return;
    const auto* partMesh=partEffect?MatchPartGlowMesh(partEffect,CustomPartModelPath(target,rig),meshPath):nullptr;
    if (partEffect&&!partMesh) return;
    if (!Readable(world,64,true)) return;
    const float* pivot=reinterpret_cast<const float*>(target.owner+0xd0);
    for (unsigned i=0;i<16;++i) if (i%4!=3&&!std::isfinite(world[i])) return;
    for (unsigned i=0;i<3;++i) if (!std::isfinite(pivot[i])) return;
    const float before[3]={world[12],world[13],world[14]};
    const auto scale=FrameBounceScale();
    bounce::DeformWorld(world,pivot,scale);
    if (npc) { ReportNpcGlow(npc,target,true);return; }
    if (partMesh) { ReportPartGlowMesh(partMesh);return; }
    if (!(InterlockedOr(&armorReported,2)&2))
        host->log(LP2MOD_LOG_INFO,"efm6003 final draw: %s, carrier kind %u, scale %.3f/%.3f, pivot %.2f %.2f %.2f, position %.2f %.2f %.2f -> %.2f %.2f %.2f.",
            target.name,target.anchorKind,scale.horizontal,scale.vertical,pivot[0],pivot[1],pivot[2],
            before[0],before[1],before[2],world[12],world[13],world[14]);
    if (target.kind==4&&BattleArmorClass(target.name)&&!(InterlockedCompareExchange(&armorReported,0,0)&4)) {
        AcquireSRWLockShared(&armorPoseLock);
        const auto pose=ArmorPoseSlot(rig);
        ReleaseSRWLockShared(&armorPoseLock);
        if (pose.model==rig&&pose.frame==RenderFrame()&&!(InterlockedOr(&armorReported,4)&4))
            host->log(LP2MOD_LOG_INFO,"efm6003 / %s frame %u: ring delta %.2f %.2f %.2f, armor palette[0] delta %.2f %.2f %.2f.",
                target.name,pose.frame,world[12]-before[0],world[13]-before[1],world[14]-before[2],
                pose.after[0]-pose.before[0],pose.after[1]-pose.before[1],pose.after[2]-pose.before[2]);
    }
}
// Only the four fingerprinted case-5 callers use this thunk. EAX is the
// complete render matrix, EDI the draw state, and caller [EBP+8]/[EBP+16]
// are the effect and group pointers.
__declspec(naked) void FinalEffectHook() {
    __asm {
        pushfd
        pushad
        mov ebp,esp
        sub esp,528
        and esp,0fffffff0h
        fxsave [esp]
        mov ecx,[ebp+8]
        push dword ptr [ecx+16]
        push dword ptr [ebp+28]
        push dword ptr [ebp]
        push dword ptr [ecx+8]
        call FinalEffectCallback
        add esp,16
        fxrstor [esp]
        mov esp,ebp
        popad
        popfd
        jmp dword ptr [finalEffectOriginal]
    }
}

bool IsBattleArmorRing(uint8_t* effect,const EffectGroup& group) {
    if ((group.index!=3&&group.index!=4)||_stricmp(group.path,"effect\\efl_WP\\act_wp1a_and_start")||
        !ClassIs(effect,"uBaseEffect")) return false;
    auto* owner=*reinterpret_cast<uint8_t**>(effect+0x24);
    return BattleArmorClass(EffectClassLabel(owner));
}

int __cdecl HideArmorSprite(uint8_t* effect,uint8_t* group) {
    if (!InterlockedCompareExchange(&armorVisibilityReady,0,0)||
        !InterlockedCompareExchange(&hideArmorGlow,0,0)) return 0;
    EffectGroup native={};
    if (!ReadEffectGroup(effect,group,0,native)||!IsBattleArmorRing(effect,native)) return 0;
    const LONG bit=1L<<(native.index-3);
    if (!(InterlockedOr(&armorGlowHiddenReported,bit)&bit))
        host->log(LP2MOD_LOG_INFO,"visibility test: skipped Battle Armor sprite group %u.",native.index);
    return 1;
}

struct SpriteVertex { float center[3]; uint8_t native[20]; };
static_assert(sizeof(SpriteVertex)==32);

void __cdecl BounceAttachedSprite(uint8_t* effect,uint8_t* group,SpriteVertex* vertices) {
    if (!InterlockedCompareExchange(&armorVisibilityReady,0,0)||
        !InterlockedCompareExchange(&enabled,0,0)||amplitude==0) return;
    EffectGroup native={};
    if (!ReadEffectGroup(effect,group,0,native)) return;
    const auto* npc=MatchNpcGlow(native,false);
    const auto* partGlow=FindPartGlowSpriteEffect(native.path);
    if ((!npc&&!partGlow&&!IsBattleArmorRing(effect,native))||!Readable(vertices,4*sizeof(SpriteVertex),true)) return;
    Target target={};uint8_t* rig=nullptr;
    if (!ResolveEffectOwner(effect,target,&rig,npc!=nullptr)||!Readable(target.owner,0xdc)) return;
    if (npc&&target.kind!=npc->kind) return;
    const auto* partSprite=partGlow?MatchPartGlowSprite(partGlow,CustomPartModelPath(target,rig)):nullptr;
    if (partGlow&&!partSprite) return;
    const auto* pivot=reinterpret_cast<const float*>(target.owner+0xd0);
    for (unsigned axis=0;axis<3;++axis) {
        if (!std::isfinite(pivot[axis])||!std::isfinite(vertices[0].center[axis])) return;
        for (unsigned i=1;i<4;++i)
            if (vertices[i].center[axis]!=vertices[0].center[axis]) return;
    }
    const auto scale=FrameBounceScale();
    const float factors[]={scale.horizontal,scale.vertical,scale.horizontal};
    for (unsigned axis=0;axis<3;++axis) {
        const float position=pivot[axis]+(vertices[0].center[axis]-pivot[axis])*factors[axis];
        for (unsigned i=0;i<4;++i) vertices[i].center[axis]=position;
    }
    if (npc) { ReportNpcGlow(npc,target,false);return; }
    if (partSprite) { ReportPartGlowSprite(partSprite,false);return; }
    const LONG bit=1L<<native.index;
    if (!(InterlockedOr(&armorReported,bit)&bit))
        host->log(LP2MOD_LOG_INFO,"Battle Armor sprite group %u draw center deformed (%s).",native.index,target.name);
}

// Native type-0 dispatch supplies group in EAX, context in ECX and one
// callee-popped effect pointer. Skip the whole draw before it reserves a quad.
__declspec(naked) void ArmorSpriteDrawHook() {
    __asm {
        pushfd
        pushad
        mov ebp,esp
        sub esp,528
        and esp,0fffffff0h
        fxsave [esp]
        sub esp,8
        push eax
        push dword ptr [ebp+40]
        call HideArmorSprite
        add esp,16
        fxrstor [esp]
        mov esp,ebp
        test eax,eax
        jnz skipSprite
        popad
        popfd
        jmp dword ptr [spriteDrawOriginal]
    skipSprite:
        popad
        popfd
        ret 4
    }
}

// In the fingerprinted type-0 renderer, EBP+8 is the effect and the saved
// caller EDI (group) is at aligned EBP-0x240. The quad is memcpy argument 2.
__declspec(naked) void ArmorSpriteCopyHook() {
    __asm {
        pushfd
        pushad
        mov ebp,esp
        sub esp,528
        and esp,0fffffff0h
        fxsave [esp]
        sub esp,4
        mov ecx,[ebp+8]
        mov edx,ecx
        and edx,0fffffff0h
        push dword ptr [ebp+44]
        push dword ptr [edx-240h]
        push dword ptr [ecx+8]
        call BounceAttachedSprite
        add esp,16
        fxrstor [esp]
        mov esp,ebp
        popad
        popfd
        jmp dword ptr [spriteCopyOriginal]
    }
}

struct PartQuadVertex { float position[3]; uint8_t native[52]; };
static_assert(sizeof(PartQuadVertex)==64);

void __cdecl BouncePartQuad(uint8_t* effect,uint8_t* group,PartQuadVertex* vertices) {
    if (!InterlockedCompareExchange(&partQuadReady,0,0)||
        !InterlockedCompareExchange(&enabled,0,0)||amplitude==0) return;
    EffectGroup native={};
    if (!ReadEffectGroup(effect,group,2,native)) return;
    const auto* first=FindPartGlowSpriteEffect(native.path);
    if (!first) return;
    Target target={};uint8_t* rig=nullptr;
    if (!ResolveEffectOwner(effect,target,&rig)||!Readable(target.owner,0xdc)) return;
    const auto* match=MatchPartGlowSprite(first,CustomPartModelPath(target,rig));
    if (!match||!Readable(vertices,4*sizeof(PartQuadVertex),true)) return;
    const auto* pivot=reinterpret_cast<const float*>(target.owner+0xd0);
    for (unsigned axis=0;axis<3;++axis) {
        if (!std::isfinite(pivot[axis])) return;
        for (unsigned i=0;i<4;++i)
            if (!std::isfinite(vertices[i].position[axis])) return;
    }
    const auto scale=FrameBounceScale();
    const float factors[]={scale.horizontal,scale.vertical,scale.horizontal};
    for (unsigned i=0;i<4;++i)
        for (unsigned axis=0;axis<3;++axis)
            vertices[i].position[axis]=pivot[axis]+(vertices[i].position[axis]-pivot[axis])*factors[axis];
    ReportPartGlowSprite(match,true);
}

// Type 2 first constructs four world-space positions in argument 2. The
// native helper takes EAX and five callee-popped stack arguments. The caller
// still holds the group at EBP+16 when the completed quad is ready to pack.
__declspec(naked) void PartQuadHook() {
    __asm {
        push dword ptr [esp+20]
        push dword ptr [esp+20]
        push dword ptr [esp+20]
        push dword ptr [esp+20]
        push dword ptr [esp+20]
        call dword ptr [partQuadOriginal]
        pushfd
        pushad
        mov ebp,esp
        sub esp,528
        and esp,0fffffff0h
        fxsave [esp]
        sub esp,4
        mov ecx,[ebp+8]
        push dword ptr [ebp+44]
        push dword ptr [ecx+16]
        push dword ptr [ebp+40]
        call BouncePartQuad
        add esp,16
        fxrstor [esp]
        mov esp,ebp
        popad
        popfd
        ret 20
    }
}
// Read only the bounded MT class chain, independently of the bounce category settings.
unsigned GlowTarget(uint8_t* model) {
    if (!Readable(model,0x20)) return 0;
    auto* vt=*reinterpret_cast<uint8_t***>(model);
    if (!InImage(vt,20)) return 0;
    const uint8_t* getter=vt[4];
    if (!InImage(getter,6) || getter[0]!=0xb8 || getter[5]!=0xc3) return 0;
    uint8_t* dti=nullptr;std::memcpy(&dti,getter+1,4);
    for (unsigned depth=0;depth<24 && InImage(dti,0x20);++depth) {
        const char* name=*reinterpret_cast<const char**>(dti+4);
        if (rgbHumans && (NameIs(name,"cCustomParts::uCustomModel") || NameIs(name,"cCustomPartsViewer::uCustomModel"))) return 1;
        if (InImage(name,7)) {
            if (rgbHumans && (!std::memcmp(name,"uHm",3) || !std::memcmp(name,"uHuman",6))) return 1;
            if (rgbSuits && model[0x1f]==2 && !std::memcmp(name,"uVs",3)) return 2;
            if (rgbAkrid && model[0x1f]==3 && (!std::memcmp(name,"uAk",3) || !std::memcmp(name,"uAK",3))) return 3;
        }
        dti=*reinterpret_cast<uint8_t**>(dti+0x10);
    }
    return 0;
}
void __fastcall MeshRenderHook(uint8_t* model,void*,uint8_t* context,uintptr_t resource,
                               uintptr_t materials,float* position,uintptr_t mask,uintptr_t state) {
    const unsigned previous=drawingRig;
    drawingRig=GlowTarget(model);
    if (drawingRig) {
        const LONG bit=1<<drawingRig;
        if (!(InterlockedOr(&rigDrawReported,bit)&bit))
            host->log(LP2MOD_LOG_INFO,"RGB %s mesh reached.",drawingRig==1?"Human/parts":drawingRig==2?"VS":"Akrid");
    }
    meshRenderOriginal(model,context,resource,materials,position,mask,state);
    drawingRig=previous;
}
bool Focused() {
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId();
}
void PollKeys() {
    const LONG now = static_cast<LONG>(GetTickCount());
    const LONG old = InterlockedCompareExchange(&inputTick, 0, 0);
    if (static_cast<DWORD>(now - old) < 30 || InterlockedCompareExchange(&inputTick, now, old) != old) return;
    if (!Focused()) { lastToggle = lastSync = lastMusic = lastArmorVisibility = false; return; }
    const bool toggle = (GetAsyncKeyState(VK_F6) & 0x8000) != 0;
    const bool sync = (GetAsyncKeyState(VK_F7) & 0x8000) != 0;
    const bool play = (GetAsyncKeyState(VK_F8) & 0x8000) != 0;
    const bool visibility = profile->exe==9&&(GetAsyncKeyState(VK_F5)&0x8000)!=0;
    if (visibility&&!lastArmorVisibility&&InterlockedCompareExchange(&armorVisibilityReady,0,0)) {
        const LONG hide=!InterlockedCompareExchange(&hideArmorGlow,0,0);
        if (hide) InterlockedExchange(&armorGlowHiddenReported,0);
        InterlockedExchange(&hideArmorGlow,hide);
        host->log(LP2MOD_LOG_INFO,"visibility test: Battle Armor sprite groups 3 and 4 %s (F5).",hide?"hidden":"visible");
    }
    if (toggle && !lastToggle) {
        const LONG next = !InterlockedCompareExchange(&enabled, 0, 0);
        InterlockedExchange(&enabled, next);
        host->log(LP2MOD_LOG_INFO, "bounce %s (F6).", next ? "on" : "off");
    }
    if (sync && !lastSync) {
        LARGE_INTEGER nowCounter; QueryPerformanceCounter(&nowCounter);
        InterlockedExchange64(&epoch.QuadPart, nowCounter.QuadPart);
        if (!music.Restart()) host->log(LP2MOD_LOG_WARN,"music restart failed.");
        host->log(LP2MOD_LOG_INFO, "beat/track restarted (F7).");
    }
    if (play && !lastMusic) {
        if (music.Toggle()) host->log(LP2MOD_LOG_INFO,"music %s (F8).",music.Paused()?"paused":"playing");
        else host->log(LP2MOD_LOG_WARN,"cannot play music; import track.wav and beats.txt first, or check the output device.");
    }
    lastToggle = toggle; lastSync = sync; lastMusic = play; lastArmorVisibility = visibility;
}
extern "C" void __cdecl Capture(uint8_t* model, float* palette) {
    pending = {};
    Target target = {};
    if (!palette || !ResolveTarget(model,target)) return;
    pending = {model, palette, target};
}
extern "C" void __cdecl DeformPending(uint8_t* model) {
    const Pending work = pending;
    pending = {};
    if (work.model != model || !work.palette) return;
    if (!InterlockedCompareExchange(&enabled, 0, 0) || amplitude == 0.0) return;
    if (!Readable(model, profile->boneCount + 4)) return;
    const unsigned count = *reinterpret_cast<unsigned*>(model + profile->boneCount);
    if (!count || count > 256 || !Readable(work.palette, count * 48, true)) return;
    if (!Readable(work.target.owner,0xdc)) return;
    const float* pivot = reinterpret_cast<float*>(work.target.owner + 0xd0);
    for (int i = 0; i < 3; ++i) if (!std::isfinite(pivot[i])) return;
    // Validate the complete palette before changing any float.
    for (unsigned i = 0; i < count * 12; ++i) if (!std::isfinite(work.palette[i])) return;
    const auto scale = FrameBounceScale();
    const bool traceArmor=attachedEffectMeshes&&work.target.kind==4&&BattleArmorClass(work.target.name)&&
        !(InterlockedCompareExchange(&armorReported,0,0)&4);
    ArmorPose pose={};
    if (traceArmor) {
        pose={model,RenderFrame(),{work.palette[3],work.palette[7],work.palette[11]}, {}};
    }
    bounce::Deform(work.palette, count, pivot, scale);
    if (traceArmor) {
        pose.after[0]=work.palette[3];pose.after[1]=work.palette[7];pose.after[2]=work.palette[11];
        AcquireSRWLockExclusive(&armorPoseLock);
        ArmorPoseSlot(model)=pose;
        ReleaseSRWLockExclusive(&armorPoseLock);
    }
    if (work.target.kind==2&&FirstEffectReport(work.target.name,nullptr,0x102))
        host->log(LP2MOD_LOG_INFO,"VS rig palette deformed: %s, %u bones.",work.target.name,count);
    const LONG bit = work.target.part ? 32 : 1 << work.target.kind;
    if (!(InterlockedOr(&reported, bit) & bit)) {
        // Bounded logging: class names are untrusted engine strings.
        const char* name = work.target.name;
        char label[6] = {};
        if (name) std::memcpy(label, name, 5);
        host->log(LP2MOD_LOG_INFO, "first %s palette deformed: %s, %u bones%s.",
                  work.target.kind==1?"Human":work.target.kind==2?"VS":work.target.kind==4?"Weapon":"Akrid",
                  label, count,work.target.part?" (body part; Human owner pivot)":work.target.anchorKind?" (carrier pivot)":"");
    }
}
DWORD WINAPI MusicWorker(LPVOID) {
    if (music.Load(host->mod_dir)) host->log(LP2MOD_LOG_INFO,"track ready: measured %.2f BPM; F8 play/pause, F7 restart.",music.BPM());
    else host->log(LP2MOD_LOG_INFO,"no valid imported track; manual BPM active. F6 toggle, F7 sync.");
    for (;;) { PollKeys();music.Tick();Sleep(5); }
}

// The engine uses custom register conventions here: EDI=palette manager for acquire;
// EBX=model and ESI=render context at bind. Preserve all registers, flags and FP/SSE
// state across our C++ callbacks. Tail-jumping bind preserves the native return address.
__declspec(naked) void AcquireHook() {
    __asm {
        push dword ptr [esp+4]
        call dword ptr [acquireOriginal]
        pushfd
        pushad
        mov ebp, esp
        sub esp, 528
        and esp, -16
        fxsave [esp]
        sub esp, 8
        push eax
        push ebx
        call Capture
        add esp, 16
        fxrstor [esp]
        mov esp, ebp
        popad
        popfd
        ret 4
    }
}
__declspec(naked) void BindHook() {
    __asm {
        pushfd
        pushad
        mov ebp, esp
        sub esp, 528
        and esp, -16
        fxsave [esp]
        sub esp, 12
        push ebx
        call DeformPending
        add esp, 16
        fxrstor [esp]
        mov esp, ebp
        popad
        popfd
        jmp dword ptr [bindOriginal]
    }
}
double Number(const wchar_t* key, double fallback, double low, double high, const wchar_t* path) {
    wchar_t value[64];
    GetPrivateProfileStringW(L"Bounce", key, L"", value, 64, path);
    if (!value[0]) return fallback;
    wchar_t* end = nullptr;
    const double v = std::wcstod(value, &end);
    while (*end == L' ' || *end == L'\t') ++end;
    if (end == value || *end || !std::isfinite(v)) return fallback;
    return v < low ? low : v > high ? high : v;
}
uint32_t Hash(const uint8_t* bytes, size_t size) {
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < size; ++i) h = (h ^ bytes[i]) * 16777619u;
    return h;
}
bool CallIs(uint32_t at, uint32_t target) {
    if (!InImage(image + at, 5) || image[at] != 0xe8) return false;
    int32_t relative; std::memcpy(&relative, image + at + 1, 4);
    return image + at + 5 + relative == image + target;
}
bool WriteCall(uint32_t rva, void* to) {
    uint8_t call[5] = {0xe8};
    const int32_t relative = static_cast<int32_t>(reinterpret_cast<uintptr_t>(to) - reinterpret_cast<uintptr_t>(image + rva + 5));
    std::memcpy(call + 1, &relative, 4);
    return host->write_code(image + rva, call, sizeof(call)) != 0;
}
double RGBCycles() {
    LARGE_INTEGER now;QueryPerformanceCounter(&now);
    if (rgbBeatSync) {
        const LONGLONG start=InterlockedCompareExchange64(&epoch.QuadPart,0,0);
        double beats=double(now.QuadPart-start)/double(clockFrequency.QuadPart)*bpm/60;
        music.BeatPosition(beats);
        return beats/rgbBeats;
    }
    return double(now.QuadPart-rgbEpoch.QuadPart)/double(clockFrequency.QuadPart)/rgbSeconds;
}
// CBMaterial is a 64-byte constant block in both shader catalogs. Native material
// bind stores its address in render context +1094. Copy into the native frame arena:
// this keeps queued draws valid without changing a shared material or using TLS data.
void ApplyGlobRGB(uint8_t* context, double cycles) {
    if (!drawingGlob || !rgbGlobs || !InterlockedCompareExchange(&enabled,0,0) ||
        !std::isfinite(cycles) || !Readable(context,0x11ec,true)) return;
    auto& pointer=*reinterpret_cast<uintptr_t*>(context+0x1094);
    const void* source=reinterpret_cast<void*>(pointer & ~uintptr_t(15));
    uintptr_t& cursor=*reinterpret_cast<uintptr_t*>(context+0x14);
    const uintptr_t end=*reinterpret_cast<uintptr_t*>(context+0x18);
    const uintptr_t at=(cursor+15)&~uintptr_t(15);
    if (!cursor || at<cursor || at>end || end-at<64 ||
        !Readable(source,64) || !Readable(reinterpret_cast<void*>(cursor),at-cursor+64,true)) {
        if (!(InterlockedOr(&rgbReported,4)&4))
            host->log(LP2MOD_LOG_WARN,"RGB T-ENG draw reached, but constant copy unavailable; skipping recolor.");
        return;
    }
    float* copy=reinterpret_cast<float*>(at);
    std::memcpy(copy,source,64);
    const auto color=bounce::Rainbow(cycles);
    // AlbedoScale.rgb and LightMapScale.rgb. Preserve alpha, texture blend and
    // all specular/fresnel/normal settings; remove the native orange tint.
    copy[8]=color.r;copy[9]=color.g;copy[10]=color.b;
    const float intensity=std::fmax(1.0f,std::fmax(std::fabs(copy[12]),std::fmax(std::fabs(copy[13]),std::fabs(copy[14]))));
    copy[12]=color.r*intensity;copy[13]=color.g*intensity;copy[14]=color.b*intensity;
    cursor=at+64;
    pointer=at;
    *reinterpret_cast<uint32_t*>(context+0x1098)=0;
    *reinterpret_cast<uint32_t*>(context+0x124)|=3;
    if (!(InterlockedOr(&rgbReported,2)&2))
        host->log(LP2MOD_LOG_INFO,"RGB T-ENG material constants submitted (uOm7000); %s cycle.",rgbBeatSync?"beat":"time");
}
void ApplyRigRGB(uint8_t* material,uint8_t* context,double cycles) {
    if (!drawingRig || drawingRig>3 || !InterlockedCompareExchange(&enabled,0,0) ||
        !std::isfinite(cycles) || !Readable(material,0x128) || !Readable(context,0x109c,true)) return;
    // cMaterialStandard LightingFunc=3 selects FMaterialLegacyLightingEmission.
    // The shader reads emission-map GREEN as a mask and multiplies LightMapScale.
    // Never recolor albedo: a single material often contains both shell and T-ENG.
    if ((*reinterpret_cast<uint32_t*>(material+0xa0)&15)!=3 ||
        !*reinterpret_cast<void**>(material+0x124)) return;
    auto& pointer=*reinterpret_cast<uintptr_t*>(context+0x1094);
    const float* source=reinterpret_cast<float*>(pointer&~uintptr_t(15));
    if (!Readable(source,64)) return;
    for (unsigned i=0;i<16;++i) if (!std::isfinite(source[i])) return;
    const float intensity=std::fmax(std::fabs(source[12]),std::fmax(std::fabs(source[13]),std::fabs(source[14])));
    if (!(intensity>0)) return;
    uintptr_t& cursor=*reinterpret_cast<uintptr_t*>(context+0x14);
    const uintptr_t end=*reinterpret_cast<uintptr_t*>(context+0x18);
    const uintptr_t at=(cursor+15)&~uintptr_t(15);
    if (!cursor || at<cursor || at>end || end-at<64 ||
        !Readable(reinterpret_cast<void*>(cursor),at-cursor+64,true)) return;
    float* copy=reinterpret_cast<float*>(at);std::memcpy(copy,source,64);
    const auto c=bounce::Rainbow(cycles);
    copy[12]=c.r*intensity;copy[13]=c.g*intensity;copy[14]=c.b*intensity;
    cursor=at+64;pointer=at;
    *reinterpret_cast<uint32_t*>(context+0x1098)=0;
    *reinterpret_cast<uint32_t*>(context+0x124)|=3;
    const LONG bit=1<<drawingRig;
    if (!(InterlockedOr(&rigRGBReported,bit)&bit))
        host->log(LP2MOD_LOG_INFO,"RGB %s emission submitted; native glow %.3f %.3f %.3f, albedo %.3f %.3f %.3f.",
                  drawingRig==1?"Human/parts":drawingRig==2?"VS":"Akrid",source[12],source[13],source[14],source[8],source[9],source[10]);
}
void __fastcall GlobDrawHook(uint8_t* glob, void*, uint8_t* context) {
    const bool previous=drawingGlob;
    drawingGlob=true;
    if (!(InterlockedOr(&rgbReported,1)&1))
        host->log(LP2MOD_LOG_INFO,"RGB T-ENG draw reached (uOm7000).");
    globDrawOriginal(glob,context);
    drawingGlob=previous;
}
template<unsigned I> unsigned char __fastcall MaterialHook(uint8_t* material,void*,uint8_t* context) {
    const unsigned char result=materialOriginal[I](material,context);
    if (result) {
        if (drawingGlob) ApplyGlobRGB(context,RGBCycles());
        else if (drawingRig) ApplyRigRGB(material,context,RGBCycles());
    }
    return result;
}
bool InstallGlobHook() {
    if (!rgbGlobs && !rgbHumans && !rgbSuits && !rgbAkrid) return false;
    const uint32_t slots[]={profile->globSlot,profile->materialSlot[0],profile->materialSlot[1]};
    const uint32_t functions[]={profile->globDraw,profile->materialBind[0],profile->materialBind[1]};
    const uint32_t hashes[]={profile->globHash,profile->materialHash[0],profile->materialHash[1]};
    void* replacements[]={reinterpret_cast<void*>(GlobDrawHook),reinterpret_cast<void*>(MaterialHook<0>),reinterpret_cast<void*>(MaterialHook<1>)};
    for (unsigned i=0;i<3;++i) {
        if (!InImage(image+slots[i],4) || !InImage(image+functions[i],64) ||
            Hash(image+functions[i],64)!=hashes[i] ||
            *reinterpret_cast<uint8_t**>(image+slots[i])!=image+functions[i]) {
            host->log(LP2MOD_LOG_WARN,"T-ENG draw/material code differs from verified code; RGB globs disabled, bounce retained.");
            return false;
        }
    }
    globDrawOriginal=reinterpret_cast<GlobDrawFn>(image+profile->globDraw);
    for (unsigned i=0;i<2;++i) materialOriginal[i]=reinterpret_cast<MaterialBindFn>(image+profile->materialBind[i]);
    // Install material hooks first. The glob marker is enabled only after both succeed.
    const unsigned order[]={1,2,0};
    for (unsigned step=0;step<3;++step) {
        const unsigned i=order[step];
        if (!host->write_code(image+slots[i],&replacements[i],4)) {
            for (unsigned back=step;back>0;--back) {
                const unsigned j=order[back-1];void* original=image+functions[j];
                if (!host->write_code(image+slots[j],&original,4))
                    host->log(LP2MOD_LOG_ERROR,"RGB material hook rollback failed.");
            }
            host->log(LP2MOD_LOG_WARN,"could not install RGB draw/material hooks; bounce retained.");return false;
        }
    }
    host->log(LP2MOD_LOG_INFO,"RGB T-ENG draw/material hooks installed (DX%d); %s cycle, F6 controls activation.",host->game_exe,rgbBeatSync?"beat":"time");
    return true;
}
bool InstallRigHook() {
    if (!rgbHumans && !rgbSuits && !rgbAkrid) return false;
    constexpr size_t size=0x6dd,stolen=6;
    const uint8_t prologue[]={0x55,0x8b,0xec,0x83,0xe4,0xf0};
    auto* entry=image+profile->meshRender;
    if (!InImage(entry,size) || Hash(entry,size)!=profile->meshHash || std::memcmp(entry,prologue,stolen)) {
        host->log(LP2MOD_LOG_WARN,"mesh renderer differs from verified code; rig RGB disabled, glob RGB/bounce retained.");return false;
    }
    auto* bridge=static_cast<uint8_t*>(VirtualAlloc(nullptr,stolen+5,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));
    if (!bridge) return false;
    std::memcpy(bridge,entry,stolen);bridge[stolen]=0xe9;
    const int32_t back=static_cast<int32_t>(reinterpret_cast<uintptr_t>(entry+stolen)-reinterpret_cast<uintptr_t>(bridge+stolen+5));
    std::memcpy(bridge+stolen+1,&back,4);
    DWORD old=0;
    if (!VirtualProtect(bridge,stolen+5,PAGE_EXECUTE_READ,&old)) { VirtualFree(bridge,0,MEM_RELEASE);return false; }
    FlushInstructionCache(GetCurrentProcess(),bridge,stolen+5);
    meshRenderOriginal=reinterpret_cast<MeshRenderFn>(bridge);
    uint8_t patch[stolen]={0xe9,0,0,0,0,0x90};
    const int32_t to=static_cast<int32_t>(reinterpret_cast<uintptr_t>(MeshRenderHook)-reinterpret_cast<uintptr_t>(entry+5));
    std::memcpy(patch+1,&to,4);
    if (!host->write_code(entry,patch,sizeof(patch))) {
        meshRenderOriginal=nullptr;VirtualFree(bridge,0,MEM_RELEASE);
        host->log(LP2MOD_LOG_WARN,"could not install rig RGB hook; glob RGB/bounce retained.");return false;
    }
    host->log(LP2MOD_LOG_INFO,"RGB rig emission hook installed (DX%d); Human/parts %d, VS %d, Akrid %d. F6 controls activation.",host->game_exe,rgbHumans,rgbSuits,rgbAkrid);
    return true;
}

bool InstallEffectHook() {
    if (!attachedEffectMeshes) return false;
    if (!InImage(image+profile->effectSlot,4)||!InImage(image+profile->effectSetup,profile->effectSize)||
        Hash(image+profile->effectSetup,profile->effectSize)!=profile->effectHash||
        *reinterpret_cast<uint8_t**>(image+profile->effectSlot)!=image+profile->effectSetup) {
        host->log(LP2MOD_LOG_WARN,"effect-model shader setup differs from verified code; attachment alignment disabled, existing hooks retained.");return false;
    }
    effectSetupOriginal=reinterpret_cast<EffectSetupFn>(image+profile->effectSetup);
    void* replacement=reinterpret_cast<void*>(EffectSetupHook);
    if (!host->write_code(image+profile->effectSlot,&replacement,4)) {
        host->log(LP2MOD_LOG_WARN,"could not install effect-model alignment hook; existing hooks retained.");return false;
    }
    host->log(LP2MOD_LOG_INFO,"attached EFM world-matrix hook installed (DX%d); enabled Human/VS/Weapon parents, shared frame phase.",host->game_exe);return true;
}
constexpr uint32_t ringSpriteCalls[]={0x1a8bad,0x1eead0,0x1ef4dc};
constexpr uint32_t ringSpriteTargets[]={0x1ee0f0,0xe140f0,0xe140f0};

bool InstallArmorRingHooks() {
    if (profile->exe!=9||!attachedEffectMeshes) return false;
    if (!InImage(image+0x1ee0f0,0x1523)||Hash(image+0x1ee0f0,0x1523)!=0xf2bfa23e||
        !InImage(image+0x1a8ba8,15)||Hash(image+0x1a8ba8,15)!=0x408e1d6b||
        !InImage(image+0xe140f0,16)||Hash(image+0xe140f0,16)!=0x7e404ebe) {
        host->log(LP2MOD_LOG_WARN,"Battle Armor sprite renderer differs from verified DX9 code.");
        return false;
    }
    for (unsigned i=0;i<_countof(ringSpriteCalls);++i)
        if (!CallIs(ringSpriteCalls[i],ringSpriteTargets[i])) return false;
    spriteDrawOriginal=image+ringSpriteTargets[0];
    spriteCopyOriginal=image+ringSpriteTargets[1];
    for (unsigned i=0;i<_countof(ringSpriteCalls);++i) {
        const auto hook=i?ArmorSpriteCopyHook:ArmorSpriteDrawHook;
        if (WriteCall(ringSpriteCalls[i],reinterpret_cast<void*>(hook))) continue;
        while (i) {
            --i;
            if (!WriteCall(ringSpriteCalls[i],image+ringSpriteTargets[i]))
                host->log(LP2MOD_LOG_ERROR,"Battle Armor sprite hook rollback failed.");
        }
        return false;
    }
    InterlockedExchange(&armorVisibilityReady,1);
    host->log(LP2MOD_LOG_INFO,"Attached glow sprite hooks installed (DX9, %u NPC effect lists, F5 Battle Armor only).",static_cast<unsigned>(_countof(npcGlowProfiles)));
    return true;
}

constexpr uint32_t partQuadCalls[]={0x1f1842,0x1f20a7,0x1f2f37,0x1f3c2d};
constexpr uint32_t partQuadTarget=0x218570;

bool InstallPartQuadHooks() {
    if (profile->exe!=9||!attachedEffectMeshes||!humans) return false;
    constexpr uint32_t renderer=0x1f1460,rendererSize=0x2ea9,quadSize=0x464;
    if (!InImage(image+renderer,rendererSize)||Hash(image+renderer,rendererSize)!=0x77d24c86||
        !InImage(image+partQuadTarget,quadSize)||Hash(image+partQuadTarget,quadSize)!=0xefcc34bf) {
        host->log(LP2MOD_LOG_WARN,"character part quad renderer differs from verified DX9 code.");
        return false;
    }
    for (uint32_t site:partQuadCalls)
        if (!CallIs(site,partQuadTarget)) return false;
    partQuadOriginal=image+partQuadTarget;
    for (unsigned i=0;i<_countof(partQuadCalls);++i) {
        if (WriteCall(partQuadCalls[i],reinterpret_cast<void*>(PartQuadHook))) continue;
        while (i) {
            --i;
            if (!WriteCall(partQuadCalls[i],partQuadOriginal))
                host->log(LP2MOD_LOG_ERROR,"character part quad hook rollback failed.");
        }
        return false;
    }
    InterlockedExchange(&partQuadReady,1);
    host->log(LP2MOD_LOG_INFO,"Character part oriented glow hooks installed (DX9, %u stock sprite provider matches).",
              static_cast<unsigned>(_countof(partGlowSprites)));
    return true;
}

bool InstallDirectEffectHook() {
    if (!attachedEffectMeshes) return false;
    const auto& p=directEFMProfiles[profile->exe==11?0:1];
    if (!InImage(image+p.helper,p.size)||Hash(image+p.helper,p.size)!=p.hash) {
        host->log(LP2MOD_LOG_WARN,"direct EFM matrix helper differs from verified code; direct attachment alignment disabled.");return false;
    }
    if (!InImage(image+p.renderer,0x19b4)||Hash(image+p.renderer,0x19b4)!=p.rendererHash||
        !InImage(image+p.submit,0xae)||Hash(image+p.submit,0xae)!=0x6f4e41ee) {
        host->log(LP2MOD_LOG_WARN,"EFM final-submit ABI differs from verified code; direct attachment alignment disabled.");return false;
    }
    for (unsigned i=0;i<_countof(p.sites);++i)
        if (!CallIs(p.sites[i],i<directMatrixSiteCount?p.helper:p.submit)) {
            host->log(LP2MOD_LOG_WARN,"direct EFM model call differs from verified code; direct attachment alignment disabled.");return false;
        }
    directMatrixOriginal=image+p.helper;
    finalEffectOriginal=image+p.submit;
    unsigned done=0;
    for (uint32_t site:p.sites) {
        uint8_t patch[5]={0xe8};
        const auto hook=done<directMatrixSiteCount?DirectMatrixHook:FinalEffectHook;
        const int32_t displacement=static_cast<int32_t>(reinterpret_cast<uintptr_t>(hook)-reinterpret_cast<uintptr_t>(image+site+5));
        std::memcpy(patch+1,&displacement,4);
        if (!host->write_code(image+site,patch,5)) {
            while (done) {
                const uint32_t back=p.sites[--done];
                const uint32_t original=done<directMatrixSiteCount?p.helper:p.submit;
                const int32_t relative=static_cast<int32_t>(original-back-5);
                std::memcpy(patch+1,&relative,4);
                if (!host->write_code(image+back,patch,5)) host->log(LP2MOD_LOG_ERROR,"direct EFM hook rollback failed.");
            }
            host->log(LP2MOD_LOG_WARN,"could not install direct EFM hooks; existing hooks retained.");return false;
        }
        ++done;
    }
    host->log(LP2MOD_LOG_INFO,"direct EFM hooks installed (DX%d); %u matrix and %u efm6003 final-submit sites.",profile->exe,directMatrixSiteCount,done-directMatrixSiteCount);
    return true;
}

}

extern "C" __declspec(dllexport) int lp2mod_load(const LP2ModHost* h) {
    if (!h || h->version < 1 || h->size < offsetof(LP2ModHost, game_version) ||
        !h->game_base || !h->mod_dir || !h->log || !h->write_code || !h->title_started) return 1;
    host = h; image = h->game_base; profile = nullptr;
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(image);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0 || dos->e_lfanew > 0x100000) return 1;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(image + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->FileHeader.Machine != IMAGE_FILE_MACHINE_I386 ||
        nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR32_MAGIC) return 1;
    imageSize = nt->OptionalHeader.SizeOfImage;
    for (const auto& candidate : profiles) {
        if (candidate.exe == h->game_exe && candidate.timestamp == nt->FileHeader.TimeDateStamp) profile = &candidate;
    }
    if (!profile) {
        host->log(LP2MOD_LOG_WARN, "unsupported executable: DX%d timestamp %08lx; no patches applied.", h->game_exe, nt->FileHeader.TimeDateStamp);
        return 1;
    }
    const auto* section = IMAGE_FIRST_SECTION(nt);
    for (unsigned i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        if (!std::memcmp(section[i].Name, ".text\0", 6)) {
            textStart = image + section[i].VirtualAddress;
            textSize = section[i].Misc.VirtualSize;
        }
    }
    if (!textStart || !InImage(textStart, textSize) || !InImage(image + profile->setup, setupSize)) return 1;
    wchar_t path[32768];
    if (wcslen(h->mod_dir) + 24 >= _countof(path)) return 1;
    wcscpy_s(path, h->mod_dir); wcscat_s(path, L"LostPlanetBounce.ini");
    bpm = Number(L"BPM", 120, 30, 300, path);
    amplitude = Number(L"Amplitude", 0.25, 0, 0.75, path);
    enabled = GetPrivateProfileIntW(L"Bounce", L"Enabled", 1, path) != 0;
    humans = GetPrivateProfileIntW(L"Bounce",L"Humans",1,path) != 0;
    suits = GetPrivateProfileIntW(L"Bounce",L"VS",1,path) != 0;
    akrid = GetPrivateProfileIntW(L"Bounce",L"Akrid",1,path) != 0;
    weapons = GetPrivateProfileIntW(L"Bounce",L"Weapons",1,path) != 0;
    attachedEffectMeshes = GetPrivateProfileIntW(L"Bounce",L"AttachedEffectMeshes",1,path) != 0;
    if (h->game_exe==11 && !GetPrivateProfileIntW(L"Bounce",L"AttachedEffectMeshesDX11",1,path)) {
        attachedEffectMeshes=false;
        host->log(LP2MOD_LOG_INFO,"experimental EFM attachment hooks disabled for DX11 startup isolation.");
    }
    frameValid=false;
    rgbGlobs = GetPrivateProfileIntW(L"Bounce",L"RGBGlobs",1,path) != 0;
    rgbHumans = GetPrivateProfileIntW(L"Bounce",L"RGBHumans",1,path) != 0;
    rgbSuits = GetPrivateProfileIntW(L"Bounce",L"RGBVS",1,path) != 0;
    rgbAkrid = GetPrivateProfileIntW(L"Bounce",L"RGBAkrid",1,path) != 0;
    rgbBeatSync = GetPrivateProfileIntW(L"Bounce",L"RGBBeatSync",0,path) != 0;
    rgbSeconds = Number(L"RGBSeconds",6,0.5,120,path);
    rgbBeats = Number(L"RGBBeats",8,1,128,path);
    if (!QueryPerformanceFrequency(&clockFrequency) || !clockFrequency.QuadPart) return 1;
    QueryPerformanceCounter(&epoch);
    rgbEpoch=epoch;
    host->log(LP2MOD_LOG_INFO, "0.5.3 rig/effect prototype; DX%d, %.1f BPM, amplitude %.3f; Human %d, VS %d, Akrid %d, Weapons %d, RGBGlobs %d. Waiting for decrypted code.", h->game_exe, bpm, amplitude, humans, suits, akrid, weapons,rgbGlobs);
    return 0;
}
extern "C" __declspec(dllexport) int lp2mod_poll() {
    if (!host || !profile) return 1;
    if (!host->title_started()) return 0;
    if (Hash(image + profile->setup, setupSize) != profile->hash ||
        !CallIs(profile->acquireCall, profile->acquire) || !CallIs(profile->bindCall, profile->bind)) {
        host->log(LP2MOD_LOG_ERROR, "palette code differs from verified Steam 1.000; no patches applied.");
        return 1;
    }
    acquireOriginal = image + profile->acquire;
    bindOriginal = image + profile->bind;
    uint8_t original[5]; std::memcpy(original, image + profile->acquireCall, 5);
    if (!WriteCall(profile->acquireCall, reinterpret_cast<void*>(AcquireHook))) {
        host->log(LP2MOD_LOG_ERROR, "could not install palette acquire hook."); return 1;
    }
    if (!WriteCall(profile->bindCall, reinterpret_cast<void*>(BindHook))) {
        const bool undone = host->write_code(image + profile->acquireCall, original, 5) != 0;
        host->log(LP2MOD_LOG_ERROR, "could not install bind hook; acquire rollback %s.", undone ? "succeeded" : "FAILED");
        return 1;
    }
    host->log(LP2MOD_LOG_INFO, "palette hooks installed (DX%d). Fresh enabled Human/VS/Akrid/Weapon palettes only.", host->game_exe);
    if (InstallGlobHook()) InstallRigHook();
    InstallEffectHook();
    InstallArmorRingHooks();
    InstallPartQuadHooks();
    InstallDirectEffectHook();
    // Data-mapped offline fixtures deliberately never start devices, workers or playback.
    if (image == reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr))) {
        HANDLE worker = CreateThread(nullptr,0,MusicWorker,nullptr,0,nullptr);
        if (worker) CloseHandle(worker);
        else host->log(LP2MOD_LOG_ERROR,"music/hotkey worker could not start (%lu).",GetLastError());
    }
    return 1;
}
