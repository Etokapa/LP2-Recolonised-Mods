#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include "sdk/lp2mod.h"
#include "campaign_areas.h"

namespace {
constexpr uint32_t preferredBase=0x400000;
constexpr unsigned categoryCount=4;
constexpr unsigned slotCount=4;
constexpr const wchar_t* categories[]={L"Head",L"Body",L"Back",L"Legs"};
constexpr const wchar_t* prefixes[]={L"hd",L"bd",L"bk",L"lg"};
struct Site { uint32_t start,length,hash,call,target,targetHash; };
struct Build { int renderer; uint32_t stamp,game,roster; Site outfit,preload,infoRequest,spawn,lookup,path; };
constexpr Build builds[]={
    {11,0x4c57ab89,0x18520c0,0x1852850,
     {0x828dd0,24,0xa4f234ef,0x828dd6,0xf88a30,0x84f0b5ed},
     {0xf8c6c5,28,0xa55116e3,0xf8c6d5,0xf88a30,0x84f0b5ed},
     {0x7d430b,44,0x70081a38,0x7d4329,0x7d3fd0,0},
     {0x8fb23c,42,0xe4baf9e7,0x8fb25f,0xc3fee0,0x5be697ef},
     {0xf67100,13,0x66213d06,0xf67105,0xf66c30,0xdd95746b},
     {0xf66c51,19,0xce43c5df,0xf66c5a,0xf664b0,0}},
    {9,0x4c57b0de,0x1842020,0x18427b0,
     {0x819ff0,24,0x05862865,0x819ff6,0xf78a90,0x866e1feb},
     {0xf7c725,28,0xa55116e3,0xf7c735,0xf78a90,0x866e1feb},
     {0x7c545b,44,0x70081a38,0x7c5479,0x7c5120,0},
     {0x8eb8dc,42,0x9ada8820,0x8eb8ff,0xc302f0,0x5b530014},
     {0xf572a0,13,0x66213d06,0xf572a5,0xf56dd0,0x0bc4d762},
     {0xf56df1,19,0xce43c5df,0xf56dfa,0xf56650,0}}
};
struct Look { uint32_t code; bool overridePart; };
Look looks[slotCount][categoryCount]={};
volatile LONG stockParts[slotCount][categoryCount]={};
const LP2ModHost* host=nullptr;
const Build* build=nullptr;
uint32_t imageSize=0;
volatile LONG ready=0;
using OutfitFn=uint32_t(__cdecl*)(int,int,unsigned,unsigned,unsigned);
using RequestFn=void(__thiscall*)(void*,uint32_t,unsigned,uint32_t);
using SpawnFn=uint8_t(__thiscall*)(uint8_t*,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t);
using LookupFn=uint8_t(__thiscall*)(uint8_t*,void**,unsigned,unsigned);
using PathFn=void(__thiscall*)(uint8_t*,char*,unsigned,unsigned);
OutfitFn nativeOutfit=nullptr;
void* nativeInfoRequest=nullptr;
SpawnFn nativeSpawn=nullptr;
LookupFn nativeLookup=nullptr;
PathFn nativePath=nullptr;
__declspec(thread) int spawningBot=-1;

uint8_t* At(uint32_t va) { return host->game_base+(va-preferredBase); }
bool InImage(uint32_t va,uint32_t size) {
    return va>=preferredBase&&va-preferredBase<=imageSize&&size<=imageSize-(va-preferredBase);
}
bool Readable(const void* p,size_t bytes,bool writable=false) {
    MEMORY_BASIC_INFORMATION info={};
    if(!p||!VirtualQuery(p,&info,sizeof(info))||info.State!=MEM_COMMIT||
       (info.Protect&(PAGE_GUARD|PAGE_NOACCESS))) return false;
    const DWORD protection=info.Protect&0xff;
    if(writable&&protection!=PAGE_READWRITE&&protection!=PAGE_WRITECOPY&&
       protection!=PAGE_EXECUTE_READWRITE&&protection!=PAGE_EXECUTE_WRITECOPY) return false;
    return bytes<=info.RegionSize-(reinterpret_cast<uintptr_t>(p)-reinterpret_cast<uintptr_t>(info.BaseAddress));
}
uint32_t Hash(const uint8_t* p,unsigned count) {
    uint32_t hash=2166136261u;
    for(unsigned i=0;i<count;++i) hash=(hash^p[i])*16777619u;
    return hash;
}
bool Verify(const Site& s) {
    if(!InImage(s.start,s.length)||!InImage(s.target,32)||
       Hash(At(s.start),s.length)!=s.hash||(s.targetHash&&Hash(At(s.target),32)!=s.targetHash)) return false;
    int32_t displacement=0;
    std::memcpy(&displacement,At(s.call)+1,4);
    return *At(s.call)==0xe8&&s.call+5+displacement==s.target;
}
bool WriteCall(uint32_t site,uintptr_t target) {
    uint8_t bytes[5]={0xe8};
    const uint32_t displacement=static_cast<uint32_t>(target-reinterpret_cast<uintptr_t>(At(site)+5));
    std::memcpy(bytes+1,&displacement,4);
    return host->write_code(At(site),bytes,sizeof(bytes))!=0;
}
unsigned Hex(wchar_t c) {
    if(c>=L'0'&&c<=L'9') return c-L'0';
    if(c>=L'a'&&c<=L'f') return c-L'a'+10;
    if(c>=L'A'&&c<=L'F') return c-L'A'+10;
    return 16;
}
bool ParsePart(const wchar_t* value,unsigned category,uint32_t& code) {
    const size_t length=wcslen(value);
    if((length!=6&&length!=8)||_wcsnicmp(value,prefixes[category],2)!=0) return false;
    unsigned packed=0;
    for(size_t i=2;i<length;++i) {
        const unsigned digit=Hex(value[i]);
        if(digit>15) return false;
        packed=packed*16+digit;
    }
    if(length==6) packed<<=8;
    const unsigned set=packed>>16,variant=(packed>>8)&255,color=packed&255;
    if(set<0x20||set>0x2f||set==0x2e||color>3) return false;
    code=set|(color<<8)|(variant<<16);
    return true;
}
bool Exists(const wchar_t* path) {
    const DWORD attributes=GetFileAttributesW(path);
    return attributes!=INVALID_FILE_ATTRIBUTES&&!(attributes&FILE_ATTRIBUTE_DIRECTORY);
}
bool PartOnDisk(const wchar_t* root,unsigned category,uint32_t code) {
    wchar_t base[MAX_PATH],color[MAX_PATH];
    const unsigned set=code&255,variant=code>>16;
    return swprintf_s(base,L"%lsnativePC\\arcXmlTmpPC\\CustomParts\\%ls%02x%02x.arc",root,prefixes[category],set,variant)>0&&
           swprintf_s(color,L"%lsnativePC\\arcXmlTmpPC\\CustomParts\\%ls%02x%02x%02x.arc",root,prefixes[category],
                      set,variant,(code>>8)&255)>0&&Exists(base)&&Exists(color);
}
void ReadSettings() {
    wchar_t ini[MAX_PATH],root[MAX_PATH];
    if(swprintf_s(ini,L"%lsCustomCampaignBots.ini",host->mod_dir)<0) return;
    const DWORD length=GetModuleFileNameW(nullptr,root,_countof(root));
    if(!length||length>=_countof(root)) return;
    auto* slash=wcsrchr(root,L'\\');
    if(!slash) return;
    slash[1]=0;
    unsigned accepted=0;
    for(unsigned slot=0;slot<slotCount;++slot) {
        wchar_t section[16];
        swprintf_s(section,L"Slot%u",slot);
        for(unsigned category=0;category<categoryCount;++category) {
            wchar_t value[32];
            GetPrivateProfileStringW(section,categories[category],L"",value,_countof(value),ini);
            if(!value[0]) continue;
            auto& look=looks[slot][category];
            look.overridePart=ParsePart(value,category,look.code)&&PartOnDisk(root,category,look.code);
            accepted+=look.overridePart;
            if(!look.overridePart)
                host->log(LP2MOD_LOG_WARN,"Slot%u %ls ignored: %ls is not an available stock part/color.",slot,categories[category],value);
        }
    }
    host->log(LP2MOD_LOG_INFO,"Loaded %u bot part selections from CustomCampaignBots.ini.",accepted);
}
template<typename T> T Read(const uint8_t* p) {
    T value;
    std::memcpy(&value,p,sizeof(value));
    return value;
}
const char* AreaName(unsigned index,unsigned episode) {
    for(const auto& area:kCampaignAreas)
        if(area.index==index&&area.episode==episode) return area.name;
    return "area unavailable";
}
bool CampaignAreaCategory(unsigned category) {
    return (category>=1&&category<=6)||category==9||category==10;
}
bool CampaignBot(const uint8_t* game,const uint8_t* roster,unsigned slot,unsigned episode) {
    constexpr unsigned records=0x148,stride=0x7c,occupied=0x64,bot=0x69;
    if(slot>=slotCount||!CampaignAreaCategory(episode)||!Readable(game,0x258)||
       !Readable(roster,records+stride*slotCount)||game[0x256]) return false;
    const auto* record=roster+records+stride*slot;
    return record[bot]!=0&&record[occupied]==0;
}
uint32_t Choose(unsigned episode,unsigned slot,unsigned category,uint32_t native) {
    if(!InterlockedCompareExchange(&ready,0,0)) return native;
    const auto* game=Read<uint8_t*>(At(build->game));
    const auto* roster=Read<uint8_t*>(At(build->roster));
    if(category>=categoryCount||!CampaignBot(game,roster,slot,episode)) return native;
    const auto& look=looks[slot][category];
    return look.overridePart?look.code:native;
}
uint32_t __cdecl Outfit(int episode,int chapter,unsigned slot,unsigned category,unsigned extra) {
    return Choose(episode,slot,category,nativeOutfit(episode,chapter,slot,category,extra));
}
void __cdecl ApplyInfoPart(unsigned slot,unsigned category,uint32_t* field,uint32_t* argument,
                           void* loader,uint32_t character) {
    if(!InterlockedCompareExchange(&ready,0,0)||slot>=slotCount||category>=categoryCount) return;
    const auto* game=Read<uint8_t*>(At(build->game));
    if(!Readable(game,0x25b)) return;
    const unsigned episode=game[0x257];
    const auto* roster=Read<uint8_t*>(At(build->roster));
    if(!CampaignBot(game,roster,slot,episode)) return;
    const auto* info=Read<uint8_t*>(game+0x28+slot*4);
    if(!info||field!=reinterpret_cast<const uint32_t*>(info+0xb4+category*4)||!Readable(field,4,true)) return;
    const auto& look=looks[slot][category];
    if(!look.overridePart) return;
    const uint32_t previous=*argument;
    const uint32_t stock=previous&&previous!=look.code?previous:
        nativeOutfit(episode,game[0x25a],slot,category,0);
    InterlockedExchange(&stockParts[slot][category],static_cast<LONG>(stock));
    if(stock&&stock!=look.code)
        reinterpret_cast<RequestFn>(nativeInfoRequest)(loader,character,category,stock);
    *field=*argument=look.code;
    host->log(LP2MOD_LOG_INFO,"Campaign category %u (%s): AI slot %u %ls %08x -> %08x.",
              episode,AreaName(Read<uint32_t>(game+0xfc),episode),slot,categories[category],previous,look.code);
}

// Second native preload loop. EBX is the slot, ESI the category, EDI
// the exact mutable info field, and stack argument 3 the archive code.
// Tail-jump through the loader's existing PartRequest entry point.
__declspec(naked) void InfoRequest() {
    __asm {
        pushfd
        pushad
        lea eax,[esp+48]
        push dword ptr [esp+40]
        push ecx
        push eax
        push edi
        push esi
        push ebx
        call ApplyInfoPart
        add esp,24
        popad
        popfd
        jmp dword ptr [nativeInfoRequest]
    }
}

void __fastcall ResolvePartPath(uint8_t* parts,void*,char* path,unsigned kind,unsigned category) {
    // The native 2c model/texture table ends before variant 05. Its stock
    // archives contain the matching f605 resources for all four categories.
    constexpr uint32_t set2cVariant05ColorA=0x0005002c;
    constexpr const char* stems[]={"hdf605","bdf605","bkf605","lgf605"};
    if(spawningBot>=0&&spawningBot<static_cast<int>(slotCount)&&category<categoryCount&&kind<=1) {
        const auto& look=looks[spawningBot][category];
        if(look.overridePart&&look.code==set2cVariant05ColorA&&
           Read<uint32_t>(parts+0x44+category*4)==look.code) {
            const char* stem=stems[category];
            sprintf_s(path,64,"model\\hm\\hmf6\\%s\\%s%s",stem,stem,kind==1?"_BM-00_A":"");
            return;
        }
    }
    nativePath(parts,path,kind,category);
}

uint8_t __fastcall LookupPart(uint8_t* parts,void*,void** resource,unsigned kind,unsigned category) {
    const uint8_t found=nativeLookup(parts,resource,kind,category);
    if(!found&&spawningBot>=0) {
        char path[64]={};
        ResolvePartPath(parts,nullptr,path,kind,category);
        host->log(LP2MOD_LOG_WARN,"Gameplay AI slot %d: unavailable part resource %u/%u %.63s.",
                  spawningBot,category,kind,path);
    }
    return found;
}

uint8_t __fastcall GameplayOutfit(uint8_t* unit,uint8_t* spawner,uint32_t head,uint32_t body,
                                  uint32_t back,uint32_t legs,uint32_t accessory) {
    const auto* game=Read<uint8_t*>(At(build->game));
    const auto* roster=Read<uint8_t*>(At(build->roster));
    if(!InterlockedCompareExchange(&ready,0,0)||!Readable(spawner,0xb1)||
       Read<uint8_t*>(spawner+0x40)!=unit||!Readable(game,0x258))
        return nativeSpawn(unit,head,body,back,legs,accessory);
    const unsigned slot=spawner[0xb0];
    if(!CampaignBot(game,roster,slot,game[0x257]))
        return nativeSpawn(unit,head,body,back,legs,accessory);
    const uint32_t current[]={head,body,back,legs};
    uint32_t selected[categoryCount]={};
    uint32_t fallback[categoryCount]={};
    bool hasOverride=false;
    for(unsigned category=0;category<categoryCount;++category) {
        const auto& look=looks[slot][category];
        hasOverride|=look.overridePart;
        selected[category]=look.overridePart?look.code:current[category];
        const auto stock=static_cast<uint32_t>(InterlockedCompareExchange(&stockParts[slot][category],0,0));
        fallback[category]=look.overridePart&&selected[category]==current[category]&&stock?stock:current[category];
    }
    if(!hasOverride) return nativeSpawn(unit,head,body,back,legs,accessory);
    host->log(LP2MOD_LOG_INFO,
              "Gameplay AI slot %u: spawn parts %08x/%08x/%08x/%08x -> %08x/%08x/%08x/%08x.",
              slot,head,body,back,legs,selected[0],selected[1],selected[2],selected[3]);
    const int previousSlot=spawningBot;
    spawningBot=static_cast<int>(slot);
    uint8_t result=nativeSpawn(unit,selected[0],selected[1],selected[2],selected[3],accessory);
    if(!result&&std::memcmp(selected,fallback,sizeof(fallback))) {
        result=nativeSpawn(unit,fallback[0],fallback[1],fallback[2],fallback[3],accessory);
        host->log(result?LP2MOD_LOG_WARN:LP2MOD_LOG_ERROR,"Gameplay AI slot %u: stock outfit retry %s.",
                  slot,result?"loaded":"failed");
    } else {
        host->log(result?LP2MOD_LOG_INFO:LP2MOD_LOG_WARN,"Gameplay AI slot %u: selected outfit %s.",
                  slot,result?"loaded":"failed");
    }
    spawningBot=previousSlot;
    return result;
}

// The native spawner keeps its slot object in ESI across this five-argument call.
__declspec(naked) void SpawnOutfit() {
    __asm {
        mov edx,esi
        jmp GameplayOutfit
    }
}
}

extern "C" int lp2mod_load(const LP2ModHost* api) {
    if(!api||api->size<offsetof(LP2ModHost,game_version)||!api->version||
       !api->game_base||!api->mod_dir||!api->log||!api->write_code||!api->title_started) return 1;
    const auto* dos=reinterpret_cast<const IMAGE_DOS_HEADER*>(api->game_base);
    if(dos->e_magic!=IMAGE_DOS_SIGNATURE||dos->e_lfanew<=0||dos->e_lfanew>0x100000) return 1;
    const auto* pe=reinterpret_cast<const IMAGE_NT_HEADERS32*>(api->game_base+dos->e_lfanew);
    if(pe->Signature!=IMAGE_NT_SIGNATURE||pe->FileHeader.Machine!=IMAGE_FILE_MACHINE_I386) return 1;
    host=api;
    build=nullptr;
    imageSize=pe->OptionalHeader.SizeOfImage;
    for(const auto& known:builds)
        if(api->game_exe==known.renderer&&pe->FileHeader.TimeDateStamp==known.stamp) build=&known;
    if(!build||!InImage(build->game,4)||!InImage(build->roster,4)) return 1;
    std::memset(looks,0,sizeof(looks));
    for(auto& slot:stockParts) for(auto& code:slot) InterlockedExchange(&code,0);
    InterlockedExchange(&ready,0);
    ReadSettings();
    return 0;
}
extern "C" int lp2mod_poll() {
    if(!host->title_started()) return 0;
    const Site* sites[]={&build->outfit,&build->preload,&build->infoRequest,&build->spawn,&build->lookup,&build->path};
    for(const auto* site:sites) if(!Verify(*site)) {
        host->log(LP2MOD_LOG_WARN,"CustomCampaignBots: unexpected outfit or preload code; overrides disabled.");
        return 1;
    }
    nativeOutfit=reinterpret_cast<OutfitFn>(At(build->outfit.target));
    nativeInfoRequest=At(build->infoRequest.target);
    nativeSpawn=reinterpret_cast<SpawnFn>(At(build->spawn.target));
    nativeLookup=reinterpret_cast<LookupFn>(At(build->lookup.target));
    nativePath=reinterpret_cast<PathFn>(At(build->path.target));
    const uintptr_t hooks[]={reinterpret_cast<uintptr_t>(Outfit),reinterpret_cast<uintptr_t>(Outfit),
                             reinterpret_cast<uintptr_t>(InfoRequest),reinterpret_cast<uintptr_t>(SpawnOutfit),
                             reinterpret_cast<uintptr_t>(LookupPart),reinterpret_cast<uintptr_t>(ResolvePartPath)};
    for(unsigned i=0;i<_countof(sites);++i) {
        if(WriteCall(sites[i]->call,hooks[i])) continue;
        bool restored=true;
        while(i) {
            const auto& site=*sites[--i];
            if(!WriteCall(site.call,reinterpret_cast<uintptr_t>(At(site.target)))) restored=false;
        }
        host->log(restored?LP2MOD_LOG_WARN:LP2MOD_LOG_ERROR,"CustomCampaignBots hook failed; rollback %s.",restored?"succeeded":"failed");
        return 1;
    }
    InterlockedExchange(&ready,1);
    host->log(LP2MOD_LOG_INFO,"CustomCampaignBots 0.1.4: DX%d gameplay outfit and preload hooks ready.",build->renderer);
    return 1;
}
