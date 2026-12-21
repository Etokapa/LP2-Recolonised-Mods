#include "plugin.cpp"
#include <cstdio>
#include <vector>
#include <fstream>
#include <limits>
#include <string>

static unsigned checks=0;
static void Check(bool pass,const char* why){++checks;if(!pass){std::fprintf(stderr,"FAIL: %s\n",why);std::exit(1);}}
static bool Near(float a,float b,float tolerance=.001f){return std::fabs(a-b)<tolerance;}
static bool NearVec(freecam::Vec a,freecam::Vec b){return Near(a.x,b.x)&&Near(a.y,b.y)&&Near(a.z,b.z);}
static void __cdecl NoLog(int,const char*,...){}
static bool testKeys[256]={};
static bool TestKey(int key){return key>0&&key<256&&testKeys[key];}
static bool TestFocus(){return true;}
static bool NoFocus(){return false;}
static LP2ModHost mockHost={};
static void SettingsTests() {
    wchar_t temp[MAX_PATH],path[MAX_PATH];
    Check(GetTempPathW(MAX_PATH,temp)&&GetTempFileNameW(temp,L"FCM",0,path),"temporary settings fixture created");
    WritePrivateProfileStringW(L"Freecam",L"ToggleKey",L"0x75",path);
    Check(KeySetting(L"ToggleKey",VK_F9,path)==VK_F6,"hexadecimal custom hotkey parsed");
    WritePrivateProfileStringW(L"Freecam",L"ToggleKey",L"118",path);
    Check(KeySetting(L"ToggleKey",VK_F9,path)==118,"decimal custom hotkey parsed");
    WritePrivateProfileStringW(L"Freecam",L"ToggleKey",L"0x100",path);
    Check(KeySetting(L"ToggleKey",VK_F9,path)==VK_F9,"invalid key range falls back");
    WritePrivateProfileStringW(L"Freecam",L"Speed",L"nan",path);
    Check(Number(L"Speed",1000,1,100000,path)==1000,"nonfinite setting rejected");
    WritePrivateProfileStringW(L"Freecam",L"Speed",L"1234.5",path);
    Check(Number(L"Speed",1000,1,100000,path)==1234.5f,"fractional speed parsed");
    WritePrivateProfileStringW(L"Freecam",L"Speed",L"1e20",path);
    Check(Number(L"Speed",1000,1,100000,path)==100000,"extreme speed bounded");
    DeleteFileW(path);
}
static void MathTests() {
    using namespace freecam;
    for(int y=-170;y<=170;y+=17)for(int pitch=-80;pitch<=80;pitch+=16)for(int roll=-170;roll<=170;roll+=34) {
        Pose p={{100,200,-300},y*radians,pitch*radians,roll*radians,55};auto a=Axes(p);
        Check(Near(Dot(a.forward,a.right),0)&&Near(Dot(a.up,a.right),0)&&Near(Dot(a.up,a.forward),0),"camera basis remains orthogonal including roll");
        Check(Near(Dot(a.forward,a.forward),1)&&Near(Dot(a.up,a.up),1)&&Near(Dot(a.right,a.right),1),"camera basis remains unit length");
        Pose roundtrip;
        Check(Capture(roundtrip,p.position,p.position+a.forward*100,a.up,p.fov),"native pose capture succeeds");
        auto b=Axes(roundtrip);
        Check(NearVec(a.forward,b.forward)&&NearVec(a.up,b.up)&&NearVec(a.right,b.right),"native pose roundtrip preserves aim and roll");
        float m[16];View(p,m);
        auto transform=[&](Vec v){return Vec{v.x*m[0]+v.y*m[4]+v.z*m[8]+m[12],v.x*m[1]+v.y*m[5]+v.z*m[9]+m[13],v.x*m[2]+v.y*m[6]+v.z*m[10]+m[14]};};
        Check(NearVec(transform(p.position),{0,0,0})&&NearVec(transform(p.position+a.forward*100),{0,0,-100}),"view layout matches native right-handed look-at");
    }
    Pose p;Check(!Capture(p,{0,0,0},{0,0,0},{0,1,0},55),"zero native look direction rejected");
    Check(!Capture(p,{0,0,0},{0,1,0},{0,1,0},55),"collinear native up vector rejected");
    Check(!Capture(p,{0,0,0},{0,0,-1},{0,1,0},std::numeric_limits<float>::quiet_NaN()),"nonfinite FOV rejected");
    Turn(p,10000,10000,10000);Check(std::fabs(p.pitch)<pi/2&&std::fabs(p.yaw)<=pi&&std::fabs(p.roll)<=pi,"rotation stays bounded without pole flips");
    p={};Move(p,1,1,1,100);Check(Near(std::sqrt(Dot(p.position,p.position)),100),"diagonal movement normalized");
    p={};Move(p,0,0,0,100);Check(NearVec(p.position,{0,0,0}),"idle camera stays still");
    keyDown=TestKey;pose={};speed=1000;testKeys['W']=true;Step(10);
    Check(Near(pose.position.z,-100),"long frame delta clamped to prevent large movement jumps");
    testKeys[VK_SHIFT]=true;Step(.1f);Check(Near(pose.position.z,-600),"fast movement multiplier");
    testKeys[VK_CONTROL]=true;Step(.1f);Check(Near(pose.position.z,-615),"precision movement overrides fast modifier");
    std::memset(testKeys,0,sizeof(testKeys));mouseX=10;mouseY=10;pose={};Step(0);
    Check(pose.yaw>0&&pose.pitch<0&&mouseX==0&&mouseY==0,"mouse counts consumed once with conventional aim direction");
    pose.roll=1;pose.fov=120;initialFov=55;testKeys[VK_BACK]=true;Step(0);
    Check(pose.roll==0&&pose.fov==55,"level lens reset");std::memset(testKeys,0,sizeof(testKeys));
}
static unsigned cameraCalls=0,mouseCalls=0,keyCalls=0,padCalls=0,flashCalls=0,effectCalls=0,radarCalls=0,cursorCalls=0,cursorSets=0;
static HCURSOR selectedCursor=nullptr;
static HCURSOR WINAPI CursorSetMock(HCURSOR cursor) {
    ++cursorSets;HCURSOR previous=selectedCursor;selectedCursor=cursor;return previous;
}
static void __fastcall CursorMock(uint8_t* cursor,void*) {
    ++cursorCalls;
    CursorSetMock(reinterpret_cast<HCURSOR>(0x11223344));
    cursor[0x20]=0;
}
static uint8_t* nativeCamera=nullptr;
static freecam::Vec observedPosition={},observedUp={},observedTarget={};
static float observedFov=0;
static void __fastcall CameraMock(uint8_t* manager,void*) {
    ++cameraCalls;Check(*reinterpret_cast<void**>(manager+0x34)==nativeCamera,"camera manager argument preserved");
    observedPosition=*reinterpret_cast<freecam::Vec*>(nativeCamera+0x40);
    observedUp=*reinterpret_cast<freecam::Vec*>(nativeCamera+0x50);
    observedTarget=*reinterpret_cast<freecam::Vec*>(nativeCamera+0x60);
    observedFov=*reinterpret_cast<float*>(nativeCamera+0x30);
    *reinterpret_cast<float*>(nativeCamera+0x2c)=1.777f;
}
static void __fastcall MouseMock(uint8_t* mouse,void*) {
    ++mouseCalls;std::memset(mouse+0x2c,0x11,0x24);
    *reinterpret_cast<LONG*>(mouse+0x2c)=13;*reinterpret_cast<LONG*>(mouse+0x30)=-7;
}
static void __fastcall KeyMock(uint8_t* keyboard,void*){++keyCalls;std::memset(keyboard+0x120,0x55,0xc0);}
static uint8_t* fakeMain=nullptr;
static uint8_t observedInhibit=0;
static void __fastcall PadMock(uint8_t* pad,void*) {
    ++padCalls;observedInhibit=fakeMain[0x14839];pad[0]=observedInhibit?0:0xff;
}
static uint8_t* expectedUnit=nullptr;static uint8_t* expectedContext=nullptr;
static void __fastcall FlashMock(uint8_t* unit,void*,uint8_t* context) {
    ++flashCalls;Check(unit==expectedUnit&&context==expectedContext,"Flash thiscall arguments preserved");
}
static void __fastcall EffectMock(uint8_t* unit,void*,uint8_t* context) {
    ++effectCalls;Check(unit==expectedUnit&&context==expectedContext,"2D effect thiscall arguments preserved");
}
static void __fastcall RadarMock(uint8_t* unit,void*,uint8_t* context) {
    ++radarCalls;Check(unit==expectedUnit&&context==expectedContext,"minimap thiscall arguments preserved");
}
static void BehaviorTests() {
    mockHost.log=NoLog;host=&mockHost;focused=TestFocus;keyDown=TestKey;
    QueryPerformanceFrequency(&frequency);
    image=static_cast<uint8_t*>(VirtualAlloc(nullptr,4096,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));imageSize=4096;
    auto** vt=reinterpret_cast<uint8_t**>(image+0x100);vt[4]=image+0x200;
    uint8_t* dti=image+0x300;vt[4][0]=0xb8;std::memcpy(vt[4]+1,&dti,4);vt[4][5]=0xc3;
    *reinterpret_cast<char**>(dti+4)=reinterpret_cast<char*>(image+0x400);std::memcpy(image+0x400,"uCamera",8);
    alignas(16) uint8_t camera[0x80]={},manager[0x50]={};nativeCamera=camera;
    *reinterpret_cast<void**>(camera)=vt;*reinterpret_cast<void**>(manager+0x34)=camera;manager[0x40]=1;
    const freecam::Vec position={10,20,30},target={10,20,-70},up={0,1,0};
    std::memcpy(camera+0x40,&position,12);std::memcpy(camera+0x50,&up,12);std::memcpy(camera+0x60,&target,12);
    *reinterpret_cast<float*>(camera+0x30)=55;
    Check(IsCamera(camera),"bounded camera DTI accepted");
    vt[4][0]=0x90;Check(!IsCamera(camera),"unverified DTI getter rejected");vt[4][0]=0xb8;
    std::memcpy(image+0x400,"notCam!",8);*reinterpret_cast<uint8_t**>(dti+0x10)=dti;
    Check(!IsCamera(camera),"cyclic non-camera DTI terminates");*reinterpret_cast<uint8_t**>(dti+0x10)=nullptr;std::memcpy(image+0x400,"uCamera",8);
    cameraOriginal=reinterpret_cast<UpdateFn>(CameraMock);
    uint8_t baseline[48];std::memcpy(baseline,camera+0x40,48);
    requested=1;active=0;recenter=0;lastFrame={};
    reinterpret_cast<UpdateFn>(CameraHook)(manager);
    Check(Active()&&activeIdentity==camera&&NearVec(pose.position,position),"toggle captures primary native camera");
    Check(!std::memcmp(camera+0x40,baseline,48)&&*reinterpret_cast<float*>(camera+0x30)==55,"native pose restored after camera generation");
    pose.position={100,200,300};pose.roll=.5f;pose.fov=80;
    reinterpret_cast<UpdateFn>(CameraHook)(manager);
    Check(NearVec(observedPosition,pose.position)&&NearVec(observedUp,freecam::Axes(pose).up)&&Near(observedFov,80),"native generator sees freecam pose roll and lens");
    Check(!std::memcmp(camera+0x40,baseline,48)&&Near(*reinterpret_cast<float*>(camera+0x2c),1.777f),"restoration leaves native aspect updates intact");
    recenter=1;reinterpret_cast<UpdateFn>(CameraHook)(manager);
    Check(NearVec(pose.position,position)&&pose.fov==55,"recenter returns to current native camera pose");
    Stop("test");reinterpret_cast<UpdateFn>(CameraHook)(manager);
    Check(!Active()&&NearVec(observedPosition,position),"toggle off restores ordinary native generation");
    requested=1;reinterpret_cast<UpdateFn>(CameraHook)(manager);focused=NoFocus;reinterpret_cast<UpdateFn>(CameraHook)(manager);
    Check(!Active()&&!requested&&NearVec(observedPosition,position),"focus loss exits freecam and restores view");focused=TestFocus;
    requested=1;manager[0x40]=0;reinterpret_cast<UpdateFn>(CameraHook)(manager);
    Check(!Active()&&!requested,"missing primary viewport cancels activation");manager[0x40]=1;
    mouseOriginal=reinterpret_cast<UpdateFn>(MouseMock);keyboardOriginal=reinterpret_cast<UpdateFn>(KeyMock);
    uint8_t mouse[0x100]={},keyboard[0x200]={};requested=Fly;active=1;mouseX=mouseY=0;
    reinterpret_cast<UpdateFn>(MouseHook)(mouse);reinterpret_cast<UpdateFn>(KeyboardHook)(keyboard);
    Check(mouseX==13&&mouseY==-7,"native mouse motion captured before suppression");
    bool zero=true;for(unsigned i=0x2c;i<0x50;++i)zero&=mouse[i]==0;for(unsigned i=0x120;i<0x1e0;++i)zero&=keyboard[i]==0;
    Check(zero&&mouse[0x50]==0&&keyboard[0x1e0]==0,"native input bitmaps cleared within verified bounds");
    active=0;reinterpret_cast<UpdateFn>(MouseHook)(mouse);reinterpret_cast<UpdateFn>(KeyboardHook)(keyboard);
    Check(*reinterpret_cast<LONG*>(mouse+0x2c)==13&&keyboard[0x120]==0x55,"inactive input passes through");
    Profile testProfile=profiles[0];testProfile.mainPointer=0x80;profile=&testProfile;
    std::vector<uint8_t> mainBytes(0x14840,0);fakeMain=mainBytes.data();*reinterpret_cast<void**>(image+0x80)=fakeMain;
    padOriginal=reinterpret_cast<UpdateFn>(PadMock);uint8_t pad[16]={};
    for(uint8_t original: {uint8_t(0),uint8_t(1)}) {
        fakeMain[0x14839]=original;active=1;
        reinterpret_cast<UpdateFn>(PadHook)(pad);
        Check(observedInhibit==1&&pad[0]==0&&fakeMain[0x14839]==original,"native command inhibition used and original flag restored");
    }
    active=0;fakeMain[0x14839]=0;reinterpret_cast<UpdateFn>(PadHook)(pad);
    Check(observedInhibit==0&&pad[0]==0xff,"inactive game command input retained");
    flashOriginal=reinterpret_cast<DrawFn>(FlashMock);effectOriginal=reinterpret_cast<DrawFn>(EffectMock);
    expectedUnit=mouse;expectedContext=keyboard;active=1;hideHUD=1;hide2DEffects=true;
    reinterpret_cast<DrawFn>(FlashHook)(mouse,keyboard);reinterpret_cast<DrawFn>(EffectHook)(mouse,keyboard);
    Check(flashCalls==0&&effectCalls==0,"hidden HUD skips native 2D render submissions");
    hide2DEffects=false;reinterpret_cast<DrawFn>(EffectHook)(mouse,keyboard);Check(effectCalls==1,"2D effects opt-out retains effects with HUD hidden");
    hideHUD=0;reinterpret_cast<DrawFn>(FlashHook)(mouse,keyboard);reinterpret_cast<DrawFn>(EffectHook)(mouse,keyboard);
    Check(flashCalls==1&&effectCalls==2,"HUD toggle restores 2D graphics while camera active");
    active=0;hideHUD=1;reinterpret_cast<DrawFn>(FlashHook)(mouse,keyboard);
    Check(flashCalls==2,"inactive Freecam never hides interface");
    radarOriginal=reinterpret_cast<DrawFn>(RadarMock);cursorOriginal=reinterpret_cast<UpdateFn>(CursorMock);
    setCursor=CursorSetMock;active=1;hideHUD=1;hide2DEffects=false;mouse[0x20]=2;
    reinterpret_cast<DrawFn>(RadarHook)(mouse,keyboard);reinterpret_cast<UpdateFn>(CursorHook)(mouse);
    Check(radarCalls==0,"native minimap sprites hidden even with optional scene 2D effects retained");
    Check(cursorCalls==1&&cursorSets==2&&!selectedCursor&&mouse[0x20]==0,"cursor image hidden after native selection and bookkeeping");
    hideHUD=0;
    reinterpret_cast<DrawFn>(RadarHook)(mouse,keyboard);reinterpret_cast<UpdateFn>(CursorHook)(mouse);
    Check(radarCalls==1&&cursorCalls==2&&cursorSets==3&&selectedCursor==reinterpret_cast<HCURSOR>(0x11223344),"HUD toggle restores minimap and native cursor image");
    hideHUD=1;requested=1;active=1;Stop("test exit");
    reinterpret_cast<DrawFn>(RadarHook)(mouse,keyboard);reinterpret_cast<UpdateFn>(CursorHook)(mouse);
    Check(radarCalls==2&&cursorCalls==3&&cursorSets==4&&selectedCursor==reinterpret_cast<HCURSOR>(0x11223344),"Freecam exit restores both residual UI layers without cursor counter changes");

    const ControlKeys hudPress={false,true,false,false},stationaryPress={false,false,false,true};
    UpdateControls(hudPress,{},true,false);
    UpdateControls(hudPress,hudPress,true,false);
    Check(Hidden()&&Requested()==Native,"F10 hides HUD with native camera and debounces a held key");
    reinterpret_cast<UpdateFn>(CameraHook)(manager);
    reinterpret_cast<UpdateFn>(PadHook)(pad);
    reinterpret_cast<DrawFn>(FlashHook)(mouse,keyboard);
    reinterpret_cast<DrawFn>(RadarHook)(mouse,keyboard);
    reinterpret_cast<UpdateFn>(CursorHook)(mouse);
    Check(NearVec(observedPosition,position)&&pad[0]==0xff,"HUDless play retains native camera and input");
    Check(flashCalls==2&&radarCalls==2&&!selectedCursor,"HUDless play hides Flash, radar and cursor");
    UpdateControls({},hudPress,true,true);
    Check(!Hidden(),"Escape restores native HUD");

    UpdateControls(stationaryPress,{},true,false);
    reinterpret_cast<UpdateFn>(CameraHook)(manager);
    Check(Requested()==Stationary&&Active()&&NearVec(pose.position,position),"F4 can lock the native view directly");
    UpdateControls({true,false,false,false},{},true,false);
    Check(Flying(),"F9 resumes flight from stationary");
    pose.position={100,200,300};pose.roll=.5f;pose.fov=80;
    UpdateControls(stationaryPress,{},true,false);
    reinterpret_cast<UpdateFn>(MouseHook)(mouse);
    reinterpret_cast<UpdateFn>(KeyboardHook)(keyboard);
    reinterpret_cast<UpdateFn>(PadHook)(pad);
    Check(*reinterpret_cast<LONG*>(mouse+0x2c)==13&&keyboard[0x120]==0x55&&pad[0]==0xff,
          "stationary mode passes through mouse, keyboard and controller input");
    const freecam::Vec movedNative={15,25,35};
    std::memcpy(camera+0x40,&movedNative,12);
    UpdateControls({false,false,true,false},{},true,false);
    reinterpret_cast<UpdateFn>(CameraHook)(manager);
    Check(NearVec(observedPosition,pose.position)&&Near(observedFov,80)&&Near(pose.roll,.5f),
          "stationary camera retains framed position, orientation and FOV as native camera moves");
    UpdateControls(stationaryPress,{},true,false);
    reinterpret_cast<UpdateFn>(CameraHook)(manager);
    Check(Requested()==Native&&!Active()&&NearVec(observedPosition,movedNative),
          "F4 releases the fixed shot back to the current native view");
    setCursor=SetCursor;
    VirtualFree(image,0,MEM_RELEASE);profile=nullptr;
}
static void BridgeTests() {
    // Synthetic test functions only; no game code is executed.
    const uint8_t flash[]={0x55,0x8b,0xec,0x83,0xe4,0xf0,0x8b,0x45,0x08,0x03,0xc1,0x8b,0xe5,0x5d,0xc2,0x04,0x00};
    const uint8_t effect[]={0x57,0x8b,0xf9,0x8b,0x07,0x03,0x44,0x24,0x08,0x5f,0xc2,0x04,0x00};
    for(unsigned i=0;i<2;++i) {
        image=static_cast<uint8_t*>(VirtualAlloc(nullptr,4096,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));
        std::memcpy(image,i?effect:flash,i?sizeof(effect):sizeof(flash));DWORD old=0;
        VirtualProtect(image,4096,PAGE_EXECUTE_READ,&old);FlushInstructionCache(GetCurrentProcess(),image,4096);
        Spec spec={0,0,0,i?5u:6u};Patch patch={};Check(MakeBridge(patch,spec),"synthetic bridge created");
        using TestFn=uintptr_t(__thiscall*)(uint32_t*,uintptr_t);
        uint32_t value=17;auto original=reinterpret_cast<TestFn>(image),bridge=reinterpret_cast<TestFn>(patch.bridge);
        for(unsigned j=0;j<32;++j)Check(original(&value,j)==bridge(&value,j),"bridge executes full prologue with original thiscall stack/result");
        MEMORY_BASIC_INFORMATION info={};VirtualQuery(patch.bridge,&info,sizeof(info));Check(info.Protect==PAGE_EXECUTE_READ,"bridge memory sealed RX");
        VirtualFree(patch.bridge,0,MEM_RELEASE);VirtualFree(image,0,MEM_RELEASE);
    }
}
static unsigned writes=0,failOn=0;
static bool started=false;
static int __cdecl WriteMock(void* at,const void* data,size_t n){++writes;if(writes==failOn)return 0;std::memcpy(at,data,n);return 1;}
static int __cdecl StartedMock(){return started;}
static void Fixture(const char* filename,int exe,LP2ModLoadFn load,LP2ModPollFn poll,HMODULE owner,
                    LP2ModLoadFn otherLoad=nullptr,LP2ModPollFn otherPoll=nullptr) {
    std::ifstream in(filename,std::ios::binary);std::vector<char> bytes((std::istreambuf_iterator<char>(in)),{});
    Check(bytes.size()>1024,"static fixture opens");
    const auto* dos=reinterpret_cast<IMAGE_DOS_HEADER*>(bytes.data());
    const auto* nt=reinterpret_cast<IMAGE_NT_HEADERS32*>(bytes.data()+dos->e_lfanew);const auto* sections=IMAGE_FIRST_SECTION(nt);
    const Profile& p=profiles[exe==11?0:1];
    for(unsigned mode=0;mode<1+2*HookCount;++mode) {
        auto* mapped=static_cast<uint8_t*>(VirtualAlloc(nullptr,nt->OptionalHeader.SizeOfImage,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));
        Check(mapped!=nullptr,"fixture mapped as data");std::memcpy(mapped,bytes.data(),nt->OptionalHeader.SizeOfHeaders);
        for(unsigned s=0;s<nt->FileHeader.NumberOfSections;++s)std::memcpy(mapped+sections[s].VirtualAddress,bytes.data()+sections[s].PointerToRawData,sections[s].SizeOfRawData);
        // This is not a PE loader: rebase the four checked data pointers explicitly.
        for(const auto& h:p.hooks)if(h.slot)*reinterpret_cast<void**>(mapped+h.slot)=mapped+h.function;
        LP2ModHost fake={};fake.size=sizeof(fake);fake.version=2;fake.game_base=mapped;fake.game_exe=exe;fake.mod_dir=L".\\";
        fake.log=NoLog;fake.write_code=WriteMock;fake.title_started=StartedMock;
        writes=0;failOn=0;started=false;
        Check(load(&fake)==0,"plugin accepts verified executable and host v2");
        fake.size=offsetof(LP2ModHost,game_version);fake.version=1;Check(load(&fake)==0,"host v1 ABI supported");
        Check(poll()==0&&writes==0,"no writes before decryption signal");started=true;
        if(mode>=1&&mode<=HookCount)mapped[p.hooks[mode-1].function]^=1;
        if(mode>=1+HookCount)failOn=mode-HookCount;
        Check(poll()==1,"installation attempt completes");
        if(mode==0) {
            Check(writes==HookCount,"all camera input minimap cursor and 2D hooks installed");
            for(const auto& h:p.hooks) {
                uint8_t* destination=nullptr;
                if(h.slot)destination=*reinterpret_cast<uint8_t**>(mapped+h.slot);
                else {Check(mapped[h.function]==0xe9,"2D draw entry detoured");int32_t rel;std::memcpy(&rel,mapped+h.function+1,4);destination=mapped+h.function+5+rel;}
                MEMORY_BASIC_INFORMATION info={};VirtualQuery(destination,&info,sizeof(info));
                Check(info.AllocationBase==owner,"loaded plugin owns each hook target");
            }
            const unsigned before=writes;Check(poll()==1&&writes==before,"completed installation is not repeated");
            if(otherLoad) {
                // Rebase the four native pointers;
                // this mapping is data-only and Windows has not relocated it.
                const uint32_t bounce11[]={0x115e774,0x1247760,0x12e3aac,0x12e8058};
                const uint32_t bounce9[]={0x114e63c,0x123762c,0x12d39f4,0x12d7878};
                for(uint32_t slot:exe==11?bounce11:bounce9) {
                    const uintptr_t original=*reinterpret_cast<uintptr_t*>(mapped+slot);
                    Check(original>=nt->OptionalHeader.ImageBase&&original-nt->OptionalHeader.ImageBase<nt->OptionalHeader.SizeOfImage,"VibeBounce fixture pointer rebased from verified image");
                    *reinterpret_cast<uint8_t**>(mapped+slot)=mapped+(original-nt->OptionalHeader.ImageBase);
                }
                fake.size=sizeof(fake);fake.version=2;
                Check(otherLoad(&fake)==0&&otherPoll()==1,"installed VibeBounce plugin accepts same static fixture");
                Check(writes==before+31,"Freecam and VibeBounce hooks install together without conflicts");
                for(const auto& h:p.hooks) {
                    if(h.slot)Check(*reinterpret_cast<uint8_t**>(mapped+h.slot)!=mapped+h.function,"VibeBounce retains Freecam vtable hooks");
                    else Check(mapped[h.function]==0xe9,"VibeBounce retains Freecam 2D entry hooks");
                }
            }
            if(owner==GetModuleHandleW(nullptr))for(auto& patch:patches)if(patch.bridge)VirtualFree(patch.bridge,0,MEM_RELEASE);
        } else if(mode<=HookCount)Check(writes==0,"every mismatched native function fails closed before mutation");
        else {
            const unsigned failed=mode-HookCount;Check(writes==failed+(failed-1),"partial installation rolls back all preceding writes");
            for(const auto& h:p.hooks) {
                if(h.slot)Check(*reinterpret_cast<uint8_t**>(mapped+h.slot)==mapped+h.function,"vtable original restored after failed install");
                else {
                    size_t off=0;for(unsigned s=0;s<nt->FileHeader.NumberOfSections;++s)if(h.function>=sections[s].VirtualAddress&&h.function<sections[s].VirtualAddress+sections[s].SizeOfRawData)off=sections[s].PointerToRawData+h.function-sections[s].VirtualAddress;
                    Check(off&&!std::memcmp(mapped+h.function,bytes.data()+off,h.stolen),"draw entry restored after failed install");
                }
            }
        }
        VirtualFree(mapped,0,MEM_RELEASE);
    }
}
int main(int argc,char** argv) {
    SettingsTests();MathTests();BehaviorTests();BridgeTests();
    if(argc>=3){Fixture(argv[1],11,lp2mod_load,lp2mod_poll,GetModuleHandleW(nullptr));Fixture(argv[2],9,lp2mod_load,lp2mod_poll,GetModuleHandleW(nullptr));}
    if(argc>=4) {
        HMODULE dll=LoadLibraryA(argv[3]);Check(dll!=nullptr,"actual Freecam DLL loads");
        auto load=reinterpret_cast<LP2ModLoadFn>(GetProcAddress(dll,"lp2mod_load"));auto poll=reinterpret_cast<LP2ModPollFn>(GetProcAddress(dll,"lp2mod_poll"));
        Check(load&&poll,"undecorated loader exports resolve");
        HMODULE other=nullptr;LP2ModLoadFn otherLoad=nullptr;LP2ModPollFn otherPoll=nullptr;
        if(argc>=5) {
            other=LoadLibraryA(argv[4]);Check(other!=nullptr,"installed VibeBounce DLL loads for coexistence fixture");
            otherLoad=reinterpret_cast<LP2ModLoadFn>(GetProcAddress(other,"lp2mod_load"));otherPoll=reinterpret_cast<LP2ModPollFn>(GetProcAddress(other,"lp2mod_poll"));
            Check(otherLoad&&otherPoll,"VibeBounce fixture exports resolve");
        }
        Fixture(argv[1],11,load,poll,dll,otherLoad,otherPoll);Fixture(argv[2],9,load,poll,dll,otherLoad,otherPoll);
        if(other)FreeLibrary(other);FreeLibrary(dll);
    }
    std::printf("PASS: %u checks; camera math, restoration, input, HUD, synthetic x86 bridges%s. No game launched.\n",checks,argc>=3?", DX11/DX9 static fixtures":"");return 0;
}
