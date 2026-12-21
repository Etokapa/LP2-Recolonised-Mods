#include "plugin.cpp"
#include <array>
#include <fstream>
#include <iterator>
#include <vector>

void Check(bool valid,const char* message) {
    if(!valid) {
        std::fprintf(stderr,"%s\n",message);
        std::exit(1);
    }
}
void __cdecl SilentLog(int,const char*,...) {}
unsigned writes=0,failAt=0;
int __cdecl WriteMock(void* at,const void* bytes,size_t size) {
    if(++writes==failAt) return 0;
    std::memcpy(at,bytes,size);
    return 1;
}
int __cdecl Started(){return 1;}
uint32_t requestedCode=0;
uintptr_t requestLoader=0;
unsigned archiveRequests=0;
__declspec(naked) void MockInfoRequest() {
    __asm {
        inc archiveRequests
        mov requestLoader,ecx
        mov eax,[esp+12]
        mov requestedCode,eax
        ret 12
    }
}
unsigned spawnAttempts=0;
uint32_t firstSpawnHead=0;
uint32_t lastSpawnHead=0;
bool failSelectedOutfit=true;
uint8_t __fastcall MockSpawn(uint8_t*,void*,uint32_t head,uint32_t,uint32_t,uint32_t,uint32_t) {
    if(!spawnAttempts) firstSpawnHead=head;
    ++spawnAttempts;
    lastSpawnHead=head;
    return !failSelectedOutfit||head==0x26;
}
void __fastcall MockPath(uint8_t*,void*,char* path,unsigned,unsigned) {
    strcpy_s(path,64,"native path");
}
__declspec(naked) void RunInfoRequest(uint32_t*,uint32_t) {
    __asm {
        push ebx
        push esi
        push edi
        mov edi,[esp+16]
        mov ebx,[esp+20]
        xor esi,esi
        mov ecx,1234h
        push 26h
        push 0
        push 5
        call InfoRequest
        pop edi
        pop esi
        pop ebx
        ret
    }
}
void Fixture(const char* path,const Build& expected) {
    std::ifstream file(path,std::ios::binary);
    std::vector<uint8_t> raw((std::istreambuf_iterator<char>(file)),{});
    Check(raw.size()>sizeof(IMAGE_DOS_HEADER),"open unpacked fixture");
    const auto* dos=reinterpret_cast<const IMAGE_DOS_HEADER*>(raw.data());
    const auto* pe=reinterpret_cast<const IMAGE_NT_HEADERS32*>(raw.data()+dos->e_lfanew);
    auto* module=static_cast<uint8_t*>(VirtualAlloc(nullptr,pe->OptionalHeader.SizeOfImage,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
    Check(module!=nullptr,"allocate data-only fixture");
    std::memcpy(module,raw.data(),pe->OptionalHeader.SizeOfHeaders);
    const auto* sections=IMAGE_FIRST_SECTION(pe);
    for(unsigned i=0;i<pe->FileHeader.NumberOfSections;++i)
        std::memcpy(module+sections[i].VirtualAddress,raw.data()+sections[i].PointerToRawData,sections[i].SizeOfRawData);
    LP2ModHost api={sizeof(api),1,module,expected.renderer,L".\\","test",SilentLog,WriteMock,Started};
    Check(lp2mod_load(&api)==0,"native build recognized");
    for(unsigned failure:{2u,3u,4u,5u,6u}) {
        writes=0;failAt=failure;
        Check(lp2mod_poll()==1&&writes==failure*2-1&&Verify(expected.outfit)&&
              Verify(expected.preload)&&Verify(expected.infoRequest)&&Verify(expected.spawn)&&
              Verify(expected.lookup)&&Verify(expected.path)&&!ready,"partial hook install is rolled back");
    }
    // Recolonised already detours the PartRequest entry, which the hook forwards through.
    *At(expected.infoRequest.target)=0xe9;
    *At(expected.path.target)=0xe9;
    writes=0;failAt=0;
    Check(lp2mod_poll()==1&&writes==6&&ready,"hooks coexist with the loader's archive and path detours");

    std::array<uint8_t,0x8178> game={};
    std::array<uint8_t,0x148+0x7c*4> roster={};
    auto* gamePointer=game.data();
    auto* rosterPointer=roster.data();
    std::memcpy(At(expected.game),&gamePointer,4);
    std::memcpy(At(expected.roster),&rosterPointer,4);
    roster[0x70]=16;
    roster[0x78]=9;
    roster[0x1b1+0x7c]=1;
    uint32_t code=0;
    Check(ParsePart(L"hd290103",0,code)&&code==0x00010329,"archive stem and color produce an exact native part code");
    Check(!ParsePart(L"bd290103",0,code)&&!ParsePart(L"hd290104",0,code)&&!ParsePart(L"hd2e2700",0,code),"reject category mismatch, unsupported color and carrier aliases");
    looks[1][0]={code,true};
    Check(Choose(9,1,0,0x26)==code&&Choose(1,1,0,0x26)==code,"AI override applies in opening and normal campaign scene categories");
    Check(Choose(1,1,1,0x26)==0x26&&Choose(1,0,0,0x26)==0x26,"other slots and unspecified categories retain their stock code");
    Check(Choose(0,1,0,0x26)==0x26&&Choose(7,1,0,0x26)==0x26,"training and non-campaign scenes retain their stock code");
    alignas(4) std::array<uint8_t,0xc4> info={};
    auto* infoPointer=info.data();
    std::memcpy(game.data()+0x2c,&infoPointer,4);
    auto* head=reinterpret_cast<uint32_t*>(infoPointer+0xb4);
    *head=0x26;
    game[0x257]=9;
    nativeInfoRequest=reinterpret_cast<void*>(MockInfoRequest);
    archiveRequests=0;
    RunInfoRequest(head,1);
    Check(*head==code&&requestedCode==code&&requestLoader==0x1234&&archiveRequests==2&&
          stockParts[1][0]==0x26,"preload requests both stock and chosen parts and saves the chosen code");
    std::array<uint8_t,0xb1> spawner={};
    uint8_t unitStorage=0;
    auto* unit=&unitStorage;
    std::memcpy(spawner.data()+0x40,&unit,4);
    spawner[0xb0]=1;
    nativeSpawn=reinterpret_cast<SpawnFn>(MockSpawn);
    spawnAttempts=0;
    Check(GameplayOutfit(unit,spawner.data(),code,0x26,0x26,0x26,0)==1&&
          spawnAttempts==2&&lastSpawnHead==0x26&&spawningBot==-1,"failed gameplay outfit retries the preloaded stock part");
    spawnAttempts=0;
    Check(GameplayOutfit(unit,spawner.data(),0x26,0x26,0x26,0x26,0)==1&&
          spawnAttempts==2&&firstSpawnHead==code&&lastSpawnHead==0x26,
          "stock spawn inputs still try the saved outfit before falling back");
    spawnAttempts=0;failSelectedOutfit=false;
    Check(GameplayOutfit(unit,spawner.data(),0x26,0x26,0x26,0x26,0)==1&&
          spawnAttempts==1&&lastSpawnHead==code,"successful saved outfit replaces stock spawn inputs");
    failSelectedOutfit=true;
    alignas(4) uint8_t parts[0x54]={};
    char pathBuffer[64]={};
    nativePath=reinterpret_cast<PathFn>(MockPath);
    auto* backCode=reinterpret_cast<uint32_t*>(parts+0x4c);
    *backCode=0x0005002c;
    looks[3][2]={*backCode,true};
    spawningBot=3;
    ResolvePartPath(parts,nullptr,pathBuffer,0,2);
    Check(!strcmp(pathBuffer,R"(model\hm\hmf6\bkf605\bkf605)"),"2c05 uses the model supplied by its stock archive");
    ResolvePartPath(parts,nullptr,pathBuffer,1,2);
    Check(!strcmp(pathBuffer,R"(model\hm\hmf6\bkf605\bkf605_BM-00_A)"),"2c05 uses the color texture supplied by its stock archive");
    ResolvePartPath(parts,nullptr,pathBuffer,3,2);
    Check(!strcmp(pathBuffer,"native path"),"effect provider keeps its native path");
    spawningBot=-1;
    ResolvePartPath(parts,nullptr,pathBuffer,0,2);
    Check(!strcmp(pathBuffer,"native path"),"bot path fix stays within selected gameplay outfits");
    roster[0x1ac+0x7c]=1;
    *head=0x26;
    RunInfoRequest(head,1);
    Check(*head==0x26&&requestedCode==0x26&&Choose(9,1,0,0x26)==0x26,"human-occupied slot is unchanged");
    spawnAttempts=0;
    Check(GameplayOutfit(unit,spawner.data(),code,0x26,0x26,0x26,0)==0&&
          spawnAttempts==1&&lastSpawnHead==code,"human slot never retries with a bot outfit");
    roster[0x1ac+0x7c]=0;
    game[0x256]=1;
    Check(Choose(9,1,0,0x26)==0x26,"versus route is unchanged");
    VirtualFree(module,0,MEM_RELEASE);
}
int main(int argc,char** argv) {
    Check(argc==3,"DX11 and DX9 fixtures required");
    Fixture(argv[1],builds[0]);
    Fixture(argv[2],builds[1]);
    std::puts("CustomCampaignBots DX11 and DX9 checks passed.");
}
