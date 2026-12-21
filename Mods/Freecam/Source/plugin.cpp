#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <cwchar>
#include <cstdlib>
#include "sdk/lp2mod.h"
#include "camera_math.h"

static_assert(sizeof(void*)==4,"Build Win32");
namespace {
// Native system updates and independent Flash/effect/minimap render paths.
enum HookId { Camera,Mouse,Keyboard,Pad,Flash,Effect,Radar,Cursor,HookCount };
struct Spec { uint32_t slot,function,hash;unsigned stolen; };
struct Profile { int exe;uint32_t timestamp,mainPointer;Spec hooks[HookCount]; };
constexpr Profile profiles[]={
 {11,0x4c57ab89,0x14d08ac,{
  {0x12e3f9c,0x14cfc0,0xb771169f,0},
  {0x0f79db0,0x456b30,0x088336a1,0},
  {0x0f734bc,0x44be10,0x0a5b1d84,0},
  {0x0f7a2a0,0x461f20,0xe86c0fab,0},
  {0,0x37b770,0xf3e06670,6},
  {0,0x2819c0,0xae30f371,5},
  {0,0xadf130,0x5cc191dc,6},
  {0x0f6b294,0x3dcf30,0x401a370c,0}}},
 {9,0x4c57b0de,0x14c080c,{
  {0x12d3d00,0x14b420,0x0f2995b1,0},
  {0x0f69bdc,0x4476d0,0x812766bd,0},
  {0x0f632ec,0x43c9c0,0x333550ec,0},
  {0x0f6a0d0,0x452ac0,0xed3e1b08,0},
  {0,0x36c5b0,0xf3e06670,6},
  {0,0x2762b0,0x7f8acd21,5},
  {0,0xacf320,0x18e496f5,6},
  {0x0f5b254,0x3ce070,0x1ee97437,0}}}
};
const LP2ModHost* host=nullptr;
const Profile* profile=nullptr;
uint8_t* image=nullptr;size_t imageSize=0;
using UpdateFn=void(__thiscall*)(uint8_t*);
using DrawFn=void(__thiscall*)(uint8_t*,uint8_t*);
UpdateFn cameraOriginal=nullptr,mouseOriginal=nullptr,keyboardOriginal=nullptr,padOriginal=nullptr;
UpdateFn cursorOriginal=nullptr;
DrawFn flashOriginal=nullptr,effectOriginal=nullptr,radarOriginal=nullptr;
using CursorSetFn=HCURSOR(WINAPI*)(HCURSOR);
CursorSetFn setCursor=SetCursor;
enum CameraMode : LONG { Native, Fly, Stationary };
volatile LONG requested=Native,active=0,hideHUD=1,nativeHideHUD=0,recenter=0,mouseX=0,mouseY=0;
volatile LONG traces=0;
bool hide2DEffects=true,installed=false;
int toggleKey=VK_F9,hudKey=VK_F10,recenterKey=VK_F11,stationaryKey=VK_F4;
float speed=1000,fastMultiplier=5,slowMultiplier=.15f,sensitivity=.12f,rotationSpeed=60;
bool invertMouseY=false;
freecam::Pose pose;
uint8_t* activeIdentity=nullptr;
float initialFov=55;
LARGE_INTEGER frequency={},lastFrame={};
using KeyFn=bool(*)(int);
using FocusFn=bool(*)();
bool RealKey(int key){return (GetAsyncKeyState(key)&0x8000)!=0;}
bool RealFocus(){DWORD pid=0;GetWindowThreadProcessId(GetForegroundWindow(),&pid);return pid==GetCurrentProcessId();}
KeyFn keyDown=RealKey;FocusFn focused=RealFocus;

bool InImage(const void* p,size_t n) {
    uintptr_t a=reinterpret_cast<uintptr_t>(p),b=reinterpret_cast<uintptr_t>(image);
    return a>=b&&a-b<=imageSize&&n<=imageSize-(a-b);
}
bool Readable(const void* p,size_t n,bool writable=false) {
    if(!p||!n)return false;
    uintptr_t at=reinterpret_cast<uintptr_t>(p),end=at+n;
    if(end<at)return false;
    while(at<end) {
        MEMORY_BASIC_INFORMATION m={};
        if(!VirtualQuery(reinterpret_cast<void*>(at),&m,sizeof(m))||m.State!=MEM_COMMIT||
           (m.Protect&(PAGE_GUARD|PAGE_NOACCESS)))return false;
        DWORD access=m.Protect&255;
        if(writable&&access!=PAGE_READWRITE&&access!=PAGE_WRITECOPY&&
           access!=PAGE_EXECUTE_READWRITE&&access!=PAGE_EXECUTE_WRITECOPY)return false;
        uintptr_t next=reinterpret_cast<uintptr_t>(m.BaseAddress)+m.RegionSize;
        if(next<=at)return false;at=next;
    }
    return true;
}
bool IsCamera(uint8_t* camera) {
    if(!Readable(camera,0x70,true))return false;
    auto** vt=*reinterpret_cast<uint8_t***>(camera);
    if(!InImage(vt,64))return false;
    const uint8_t* getter=vt[4];
    if(!InImage(getter,6)||getter[0]!=0xb8||getter[5]!=0xc3)return false;
    uint8_t* dti=nullptr;std::memcpy(&dti,getter+1,4);
    for(unsigned i=0;i<24&&InImage(dti,0x20);++i) {
        const char* name=*reinterpret_cast<const char**>(dti+4);
        if(InImage(name,8)&&!std::memcmp(name,"uCamera",8))return true;
        dti=*reinterpret_cast<uint8_t**>(dti+0x10);
    }
    return false;
}
bool Active(){return InterlockedCompareExchange(&active,0,0)!=0;}
LONG Requested(){return InterlockedCompareExchange(&requested,0,0);}
bool Flying(){return Requested()==Fly&&Active();}
bool Hidden(){
    auto* setting=Requested()!=Native&&Active()?&hideHUD:&nativeHideHUD;
    return InterlockedCompareExchange(setting,0,0)!=0;
}
void Once(LONG bit,const char* text) {
    if(!(InterlockedCompareExchange(&traces,0,0)&bit)&&!(InterlockedOr(&traces,bit)&bit))host->log(LP2MOD_LOG_INFO,"%s",text);
}
void Stop(const char* reason) {
    const LONG had=InterlockedExchange(&requested,0)|InterlockedExchange(&active,0);
    InterlockedExchange(&mouseX,0);InterlockedExchange(&mouseY,0);
    InterlockedExchange(&recenter,0);
    if(had)host->log(LP2MOD_LOG_INFO,"Freecam off (%s); native camera restored.",reason);
}
float Axis(int plus,int minus){return float(keyDown(plus))-float(keyDown(minus));}
void Step(float dt) {
    dt=std::clamp(dt,0.0f,.1f);
    const float dx=float(InterlockedExchange(&mouseX,0));
    const float dy=float(InterlockedExchange(&mouseY,0));
    const float rate=rotationSpeed*freecam::radians*dt;
    freecam::Turn(pose,dx*sensitivity*freecam::radians+Axis(VK_RIGHT,VK_LEFT)*rate,
        dy*sensitivity*freecam::radians*(invertMouseY?1:-1)+Axis(VK_UP,VK_DOWN)*rate,
        Axis('E','Q')*rate);
    float multiplier=keyDown(VK_CONTROL)?slowMultiplier:keyDown(VK_SHIFT)?fastMultiplier:1.0f;
    const float vertical=float(keyDown('R')||keyDown(VK_SPACE))-float(keyDown('F')||keyDown('C'));
    freecam::Move(pose,Axis('W','S'),Axis('D','A'),vertical,speed*multiplier*dt);
    const float zoom=float(keyDown(VK_OEM_MINUS)||keyDown(VK_SUBTRACT))-
        float(keyDown(VK_OEM_PLUS)||keyDown(VK_ADD));
    pose.fov=std::clamp(pose.fov+zoom*30*dt,5.0f,140.0f);
    if(keyDown(VK_BACK)){pose.roll=0;pose.fov=initialFov;}
}
void __fastcall CameraHook(uint8_t* manager,void*) {
    LARGE_INTEGER now;QueryPerformanceCounter(&now);
    const float dt=frequency.QuadPart&&lastFrame.QuadPart?
        float(double(now.QuadPart-lastFrame.QuadPart)/double(frequency.QuadPart)):0;
    lastFrame=now;
    const LONG mode=Requested();
    if(mode==Native||!focused()) {
        if(Active())Stop("focus/request");
        activeIdentity=nullptr;cameraOriginal(manager);return;
    }
    // sCamera viewport zero: camera +34, visible +40, stride 1a0. Other viewports
    // (shadow/reflection/split-screen targets) continue using their native cameras.
    uint8_t* camera=Readable(manager,0x44)?*reinterpret_cast<uint8_t**>(manager+0x34):nullptr;
    if(!camera||!manager[0x40]||!IsCamera(camera)) {
        Stop("no active primary camera");cameraOriginal(manager);return;
    }
    if(Active()&&camera!=activeIdentity) {
        Stop("camera/scene changed");cameraOriginal(manager);return;
    }
    const LONG centerNow=InterlockedExchange(&recenter,0);
    if(!Active()||centerNow) {
        freecam::Pose candidate;
        if(!freecam::Capture(candidate,*reinterpret_cast<freecam::Vec*>(camera+0x40),
            *reinterpret_cast<freecam::Vec*>(camera+0x60),*reinterpret_cast<freecam::Vec*>(camera+0x50),
            *reinterpret_cast<float*>(camera+0x30))) {
            Stop("invalid native camera pose");cameraOriginal(manager);return;
        }
        pose=candidate;initialFov=pose.fov;activeIdentity=camera;
        InterlockedExchange(&mouseX,0);InterlockedExchange(&mouseY,0);
        InterlockedExchange(&active,1);
        host->log(LP2MOD_LOG_INFO,"Freecam active/recentered: %.1f %.1f %.1f; FOV %.1f.",pose.position.x,pose.position.y,pose.position.z,pose.fov);
    } else if(mode==Fly) {
        Step(dt);
    } else {
        InterlockedExchange(&mouseX,0);InterlockedExchange(&mouseY,0);
    }
    uint8_t nativeVectors[48];std::memcpy(nativeVectors,camera+0x40,48);
    const float nativeFov=*reinterpret_cast<float*>(camera+0x30);
    const auto axes=freecam::Axes(pose);const auto target=pose.position+axes.forward*100;
    std::memcpy(camera+0x40,&pose.position,12);
    std::memcpy(camera+0x50,&axes.up,12);
    std::memcpy(camera+0x60,&target,12);
    *reinterpret_cast<float*>(camera+0x30)=pose.fov;
    // Let native code generate current/previous view/projection, inverse and frustum
    // data together. Restore the unit's fields immediately afterward.
    cameraOriginal(manager);
    std::memcpy(camera+0x40,nativeVectors,48);
    *reinterpret_cast<float*>(camera+0x30)=nativeFov;
}
void __fastcall MouseHook(uint8_t* mouse,void*) {
    mouseOriginal(mouse);
    if(Flying()&&Readable(mouse,0x50,true)) {
        Once(1,"Freecam native mouse input captured.");
        InterlockedExchangeAdd(&mouseX,*reinterpret_cast<LONG*>(mouse+0x2c));
        InterlockedExchangeAdd(&mouseY,*reinterpret_cast<LONG*>(mouse+0x30));
        // Native relative counts, wheel and button current/previous/edge masks.
        std::memset(mouse+0x2c,0,0x24);
    }
}
void __fastcall KeyboardHook(uint8_t* keyboard,void*) {
    keyboardOriginal(keyboard);
    if(Flying()&&Readable(keyboard,0x1e0,true))std::memset(keyboard+0x120,0,0xc0);
}
void __fastcall PadHook(uint8_t* pad,void*) {
    if(!Flying()) {padOriginal(pad);return;}
    uint8_t* main=InImage(image+profile->mainPointer,4)?*reinterpret_cast<uint8_t**>(image+profile->mainPointer):nullptr;
    // Use the native inhibition branch; it clears consolidated player commands,
    // keyboard/controller axes, buttons, transitions and repeats, not just WASD.
    if(Readable(main,0x1483a,true)) {
        Once(2,"Freecam player command input inhibited.");
        const uint8_t saved=main[0x14839];main[0x14839]=1;
        padOriginal(pad);main[0x14839]=saved;
    } else {
        Stop("input manager unavailable");
        padOriginal(pad);
    }
}
void __fastcall FlashHook(uint8_t* unit,void*,uint8_t* context) {
    if(!Hidden())flashOriginal(unit,context);
    else Once(4,"Freecam Flash/HUD draw suppressed.");
}
void __fastcall EffectHook(uint8_t* unit,void*,uint8_t* context) {
    if(!Hidden()||!hide2DEffects)effectOriginal(unit,context);
    else Once(8,"Freecam 2D effect draw suppressed.");
}
void __fastcall RadarHook(uint8_t* unit,void*,uint8_t* context) {
    // Cockpit radar icons/markers are native sprites, separate from the SWF map.
    if(!Hidden())radarOriginal(unit,context);
    else Once(16,"Freecam minimap sprite draw suppressed.");
}
void __fastcall CursorHook(uint8_t* cursor,void*) {
    // Keep native cursor selection and per-frame request bookkeeping. Replace
    // only the final image; do not disturb Windows' ShowCursor display counter.
    cursorOriginal(cursor);
    if(Hidden()) {
        setCursor(nullptr);
        Once(32,"Freecam mouse cursor hidden.");
    }
}
struct ControlKeys { bool fly,hud,center,stationary; };
void UpdateControls(ControlKeys keys,ControlKeys previous,bool hasFocus,bool escape) {
    if(!hasFocus||escape) {
        Stop(hasFocus?"Escape":"focus lost");
        InterlockedExchange(&nativeHideHUD,0);
        return;
    }
    const LONG mode=Requested();
    if(keys.fly&&!previous.fly) {
        if(mode==Fly) Stop("toggle");
        else {
            InterlockedExchange(&requested,Fly);
            host->log(LP2MOD_LOG_INFO,"Freecam flight requested.");
        }
    } else if(keys.stationary&&!previous.stationary) {
        if(mode==Stationary) Stop("stationary toggle");
        else {
            InterlockedExchange(&recenter,0);
            InterlockedExchange(&mouseX,0);InterlockedExchange(&mouseY,0);
            InterlockedExchange(&requested,Stationary);
            host->log(LP2MOD_LOG_INFO,"Stationary camera requested; player controls enabled.");
        }
    }
    if(keys.hud&&!previous.hud) {
        auto* setting=Requested()==Native?&nativeHideHUD:&hideHUD;
        const LONG next=!InterlockedCompareExchange(setting,0,0);
        InterlockedExchange(setting,next);
        host->log(LP2MOD_LOG_INFO,"Freecam HUD %s.",next?"hidden":"visible");
    }
    if(keys.center&&!previous.center&&Flying()) InterlockedExchange(&recenter,1);
}
DWORD WINAPI ControlsWorker(LPVOID) {
    ControlKeys previous={};
    for(;;) {
        const ControlKeys keys={keyDown(toggleKey),keyDown(hudKey),keyDown(recenterKey),keyDown(stationaryKey)};
        UpdateControls(keys,previous,focused(),keyDown(VK_ESCAPE));
        previous=keys;
        Sleep(5);
    }
}
uint32_t Hash(const uint8_t* p,size_t n){uint32_t h=2166136261u;for(size_t i=0;i<n;++i)h=(h^p[i])*16777619u;return h;}
struct Patch { uint8_t* address;size_t size;uint8_t before[8],after[8];void* bridge; };
Patch patches[HookCount]={};
bool MakeBridge(Patch& patch,const Spec& spec) {
    const unsigned n=spec.stolen;
    auto* bridge=static_cast<uint8_t*>(VirtualAlloc(nullptr,n+5,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));
    if(!bridge)return false;
    std::memcpy(bridge,image+spec.function,n);bridge[n]=0xe9;
    const int32_t back=static_cast<int32_t>(reinterpret_cast<uintptr_t>(image+spec.function+n)-reinterpret_cast<uintptr_t>(bridge+n+5));
    std::memcpy(bridge+n+1,&back,4);
    DWORD old=0;
    if(!VirtualProtect(bridge,n+5,PAGE_EXECUTE_READ,&old)){VirtualFree(bridge,0,MEM_RELEASE);return false;}
    FlushInstructionCache(GetCurrentProcess(),bridge,n+5);patch.bridge=bridge;return true;
}
bool Install() {
    void* hooks[]={reinterpret_cast<void*>(CameraHook),reinterpret_cast<void*>(MouseHook),reinterpret_cast<void*>(KeyboardHook),
        reinterpret_cast<void*>(PadHook),reinterpret_cast<void*>(FlashHook),reinterpret_cast<void*>(EffectHook),
        reinterpret_cast<void*>(RadarHook),reinterpret_cast<void*>(CursorHook)};
    std::memset(patches,0,sizeof(patches));
    for(unsigned i=0;i<HookCount;++i) {
        const auto& spec=profile->hooks[i];
        if(!InImage(image+spec.function,64)||Hash(image+spec.function,64)!=spec.hash||
           (!spec.stolen&&(!InImage(image+spec.slot,4)||*reinterpret_cast<uint8_t**>(image+spec.slot)!=image+spec.function))) {
            host->log(LP2MOD_LOG_ERROR,"Freecam hook %u differs from verified Steam 1.000; no patches applied.",i);return false;
        }
        // Only these complete, non-relative instructions can enter our bridges.
        if(spec.stolen&&std::memcmp(image+spec.function,spec.stolen==6?"\x55\x8b\xec\x83\xe4\xf0":"\x57\x8b\xf9\x8b\x07",spec.stolen))return false;
    }
    for(unsigned i=0;i<HookCount;++i) {
        const auto& spec=profile->hooks[i];auto& p=patches[i];
        p.address=image+(spec.stolen?spec.function:spec.slot);p.size=spec.stolen?spec.stolen:4;
        std::memcpy(p.before,p.address,p.size);
        if(spec.stolen) {
            if(!MakeBridge(p,spec)) {
                for(auto& q:patches)if(q.bridge){VirtualFree(q.bridge,0,MEM_RELEASE);q.bridge=nullptr;}
                return false;
            }
            std::memset(p.after,0x90,p.size);p.after[0]=0xe9;
            const int32_t rel=static_cast<int32_t>(reinterpret_cast<uintptr_t>(hooks[i])-reinterpret_cast<uintptr_t>(p.address+5));
            std::memcpy(p.after+1,&rel,4);
        } else std::memcpy(p.after,&hooks[i],4);
    }
    cameraOriginal=reinterpret_cast<UpdateFn>(image+profile->hooks[Camera].function);
    mouseOriginal=reinterpret_cast<UpdateFn>(image+profile->hooks[Mouse].function);
    keyboardOriginal=reinterpret_cast<UpdateFn>(image+profile->hooks[Keyboard].function);
    padOriginal=reinterpret_cast<UpdateFn>(image+profile->hooks[Pad].function);
    flashOriginal=reinterpret_cast<DrawFn>(patches[Flash].bridge);
    effectOriginal=reinterpret_cast<DrawFn>(patches[Effect].bridge);
    radarOriginal=reinterpret_cast<DrawFn>(patches[Radar].bridge);
    cursorOriginal=reinterpret_cast<UpdateFn>(image+profile->hooks[Cursor].function);
    const unsigned order[]={Mouse,Keyboard,Pad,Flash,Effect,Radar,Cursor,Camera};
    for(unsigned step=0;step<HookCount;++step) {
        auto& p=patches[order[step]];
        if(!host->write_code(p.address,p.after,p.size)) {
            bool undone=true;
            for(unsigned back=step;back>0;--back){auto& q=patches[order[back-1]];if(!host->write_code(q.address,q.before,q.size))undone=false;}
            if(undone)for(auto& q:patches)if(q.bridge){VirtualFree(q.bridge,0,MEM_RELEASE);q.bridge=nullptr;}
            host->log(LP2MOD_LOG_ERROR,"Freecam installation failed; rollback %s.",undone?"succeeded":"FAILED; inactive native passthrough retained");return false;
        }
    }
    return true;
}
float Number(const wchar_t* key,float fallback,float lo,float hi,const wchar_t* path) {
    wchar_t text[64];GetPrivateProfileStringW(L"Freecam",key,L"",text,64,path);
    if(!text[0])return fallback;wchar_t* end=nullptr;double v=std::wcstod(text,&end);
    while(*end==L' '||*end==L'\t')++end;
    if(end==text||*end||!std::isfinite(v))return fallback;
    return static_cast<float>(std::clamp(v,double(lo),double(hi)));
}
int KeySetting(const wchar_t* key,int fallback,const wchar_t* path) {
    wchar_t text[64];GetPrivateProfileStringW(L"Freecam",key,L"",text,64,path);
    if(!text[0])return fallback;wchar_t* end=nullptr;unsigned long v=std::wcstoul(text,&end,0);
    while(*end==L' '||*end==L'\t')++end;
    return end!=text&&!*end&&v>=1&&v<=254?int(v):fallback;
}
}
extern "C" __declspec(dllexport) int lp2mod_load(const LP2ModHost* h) {
    if(!h||h->version<1||h->size<offsetof(LP2ModHost,game_version)||!h->game_base||!h->mod_dir||
       !h->log||!h->write_code||!h->title_started)return 1;
    host=h;image=h->game_base;profile=nullptr;installed=false;
    if(!Readable(image,sizeof(IMAGE_DOS_HEADER)))return 1;
    const auto* dos=reinterpret_cast<IMAGE_DOS_HEADER*>(image);
    if(dos->e_magic!=IMAGE_DOS_SIGNATURE||dos->e_lfanew<=0||dos->e_lfanew>0x100000||
       !Readable(image+dos->e_lfanew,sizeof(IMAGE_NT_HEADERS32)))return 1;
    const auto* nt=reinterpret_cast<IMAGE_NT_HEADERS32*>(image+dos->e_lfanew);
    if(nt->Signature!=IMAGE_NT_SIGNATURE||nt->FileHeader.Machine!=IMAGE_FILE_MACHINE_I386||nt->OptionalHeader.Magic!=IMAGE_NT_OPTIONAL_HDR32_MAGIC)return 1;
    imageSize=nt->OptionalHeader.SizeOfImage;
    for(const auto& p:profiles)if(p.exe==h->game_exe&&p.timestamp==nt->FileHeader.TimeDateStamp)profile=&p;
    if(!profile){host->log(LP2MOD_LOG_WARN,"Freecam: unsupported executable; no patches applied.");return 1;}
    wchar_t path[32768];if(wcslen(h->mod_dir)+20>=_countof(path))return 1;
    wcscpy_s(path,h->mod_dir);wcscat_s(path,L"Freecam.ini");
    toggleKey=KeySetting(L"ToggleKey",VK_F9,path);
    hudKey=KeySetting(L"HUDKey",VK_F10,path);
    recenterKey=KeySetting(L"RecenterKey",VK_F11,path);
    stationaryKey=KeySetting(L"StationaryKey",VK_F4,path);
    hideHUD=GetPrivateProfileIntW(L"Freecam",L"HideHUD",1,path)!=0;
    hide2DEffects=GetPrivateProfileIntW(L"Freecam",L"Hide2DEffects",1,path)!=0;
    speed=Number(L"Speed",1000,1,100000,path);fastMultiplier=Number(L"FastMultiplier",5,1,50,path);
    slowMultiplier=Number(L"SlowMultiplier",.15f,.001f,1,path);
    sensitivity=Number(L"MouseSensitivity",.12f,.001f,10,path);rotationSpeed=Number(L"RotationSpeed",60,1,360,path);
    invertMouseY=GetPrivateProfileIntW(L"Freecam",L"InvertMouseY",0,path)!=0;
    requested=active=nativeHideHUD=recenter=mouseX=mouseY=traces=0;activeIdentity=nullptr;lastFrame={};
    if(!QueryPerformanceFrequency(&frequency)||!frequency.QuadPart)return 1;
    host->log(LP2MOD_LOG_INFO,"Freecam 0.1.2; DX%d; flight VK %02x, HUD %02x, recenter %02x, stationary %02x. Waiting for decrypted code.",h->game_exe,toggleKey,hudKey,recenterKey,stationaryKey);
    return 0;
}
extern "C" __declspec(dllexport) int lp2mod_poll() {
    if(!host||!profile||installed)return 1;
    if(!host->title_started())return 0;
    if(!Install())return 1;
    installed=true;
    host->log(LP2MOD_LOG_INFO,"Freecam camera/input/2D/minimap/cursor hooks installed (DX%d); starts disabled.",host->game_exe);
    // Data-only offline fixtures do not create workers or poll real input.
    if(image==reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr))) {
        HANDLE worker=CreateThread(nullptr,0,ControlsWorker,nullptr,0,nullptr);
        if(worker)CloseHandle(worker);else host->log(LP2MOD_LOG_ERROR,"Freecam controls worker failed (%lu).",GetLastError());
    }
    return 1;
}
