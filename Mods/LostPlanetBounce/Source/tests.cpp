#include "plugin.cpp"
#include <cstdio>
#include <vector>
#include <fstream>
#include <limits>
#include <sstream>

static int checks = 0;
static void Check(bool ok, const char* what) {
    ++checks;
    if (!ok) { std::fprintf(stderr,"FAIL: %s\n",what); std::exit(1); }
}
static bool Near(float a, float b) { return std::fabs(a-b) < 0.0001f; }
static void __cdecl NoLog(int, const char*, ...) {}
static uint8_t* testModel;
static float* testPalette;
static float testFloat = 3.125f, seenFloat, bindFloat;
static uint32_t savedSp, seenSp, seenEax, seenEbx, seenEsi, seenEdi, seenEcx, seenEdx, seenFlags;
static uint32_t bindEbx, bindEsi, bindEcx, bindEdx, bindFlags, binds;
__declspec(naked) static void NativeAcquire() {
    __asm { mov eax, testPalette
            stc
            ret 4 }
}
__declspec(naked) static void NativeBind() {
    __asm {
        mov bindEbx, ebx
        mov bindEsi, esi
        mov bindEcx, ecx
        mov bindEdx, edx
        pushfd
        pop bindFlags
        movss bindFloat, xmm0
        inc binds
        ret 8
    }
}
__declspec(naked) static void RunAcquire() {
    __asm {
        push ebp
        push ebx
        push esi
        push edi
        mov ebx, testModel
        mov esi, 11223344h
        mov edi, 55667788h
        mov ecx, 12345678h
        mov edx, 76543210h
        movss xmm0, testFloat
        mov savedSp, esp
        push 123
        call AcquireHook
        mov seenEax, eax
        mov seenEbx, ebx
        mov seenEsi, esi
        mov seenEdi, edi
        mov seenEcx, ecx
        mov seenEdx, edx
        pushfd
        pop seenFlags
        movss seenFloat, xmm0
        mov seenSp, esp
        pop edi
        pop esi
        pop ebx
        pop ebp
        ret
    }
}
__declspec(naked) static void RunBind() {
    __asm {
        push ebp
        push ebx
        push esi
        push edi
        mov ebx, testModel
        mov esi, 11223344h
        mov edi, 55667788h
        mov ecx, 12345678h
        mov edx, 76543210h
        movss xmm0, testFloat
        mov savedSp, esp
        push 123
        push 456
        stc
        call BindHook
        mov seenSp, esp
        pop edi
        pop esi
        pop ebx
        pop ebp
        ret
    }
}
static void MathTests() {
    auto s = bounce::At(0,120,.25);
    Check(Near(s.horizontal,.75f) && Near(s.vertical,1.25f),"beat start squash/stretch");
    s = bounce::At(.25,120,.25);
    Check(Near(s.horizontal,1.25f) && Near(s.vertical,.75f),"half beat reverses squash/stretch");
    for (int i=-1000;i<=1000;++i) {
        s = bounce::At(i*.003,137,.75);
        Check(s.horizontal>=.25 && s.horizontal<=1.75 && s.vertical>=.25 && s.vertical<=1.75,"positive bounded scale");
    }
    float p[3]={100,200,300};
    float m[24]={1,0,0,100,0,1,0,200,0,0,1,300, 1,0,0,110,0,1,0,220,0,0,1,330};
    bounce::Deform(m,2,p,{.75f,1.25f});
    Check(Near(m[3],100)&&Near(m[7],200)&&Near(m[11],300),"anchor remains fixed");
    Check(Near(m[15],107.5)&&Near(m[19],225)&&Near(m[23],322.5),"all bone translations deform around anchor");
    Check(Near(m[0],.75)&&Near(m[5],1.25)&&Near(m[10],.75),"palette row convention");
    Check(Near(bounce::AtPhase(.5,.25).horizontal,1.25f),"explicit beat phase");
    lpbmusic::BeatMap map;
    std::istringstream good("LPB_BEATS_1\n120 4 4\n0.25 0.75 1.3 1.8\n");
    Check(map.Read(good),"read measured beat map");
    Check(std::fabs(map.Phase(.5)-.5)<1e-6,"interpolate between detected beats");
    Check(std::fabs(map.Phase(1.025)-.5)<1e-6,"variable beat spacing");
    Check(std::fabs(map.BeatPosition(1.025)-1.5)<1e-6,"absolute detected beat position for RGB cycle");
    Check(std::fabs(map.Phase(0)+.5)<1e-6,"extrapolate intro before first beat");
    for(const char* bad : {"LPB_BEATS_1 120 4 2 0.5 0.5", "LPB_BEATS_1 120 4 2 1 0", "LPB_BEATS_1 120 4 2 0 4", "LPB_BEATS_1 120 4 100001", "WRONG 120 4 2 0 1"}) {
        std::istringstream input(bad);lpbmusic::BeatMap invalid;
        Check(!invalid.Read(input),"malformed beat map rejected");
    }
    std::istringstream brokenWave("RIFFinvalid");lpbmusic::PCM pcm;
    Check(!pcm.Read(brokenWave),"malformed WAV rejected");
}
static void HookTests() {
    imageSize=0x5000; image=static_cast<uint8_t*>(VirtualAlloc(nullptr,imageSize,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));
    Check(image!=nullptr,"fake image allocation");
    std::vector<uint8_t> model(0xb40);
    testModel=model.data();
    auto** vt=reinterpret_cast<uint8_t**>(image+0x100);
    *reinterpret_cast<uint8_t***>(testModel)=vt;
    vt[4]=image+0x200;
    vt[4][0]=0xb8; uint8_t* dti=image+0x300;
    std::memcpy(vt[4]+1,&dti,4);vt[4][5]=0xc3;
    *reinterpret_cast<char**>(dti+4)=reinterpret_cast<char*>(image+0x400);
    std::memcpy(image+0x400,"uAk00",6);
    testModel[0x1f]=3;
    *reinterpret_cast<unsigned*>(testModel+0x250)=1;
    float* p=reinterpret_cast<float*>(testModel+0xd0);p[0]=100;p[1]=200;p[2]=300;
    const float baseline[12]={1,0,0,110,0,1,0,220,0,0,1,330};
    float palette[12];std::memcpy(palette,baseline,sizeof(palette));testPalette=palette;
    LP2ModHost fake={}; fake.log=NoLog; host=&fake;profile=&profiles[0];
    QueryPerformanceFrequency(&clockFrequency);QueryPerformanceCounter(&epoch);
    bpm=0;amplitude=.25;enabled=1;reported=0;
    acquireOriginal=reinterpret_cast<void*>(NativeAcquire);bindOriginal=reinterpret_cast<void*>(NativeBind);
    RunAcquire();
    Check(seenEax==reinterpret_cast<uintptr_t>(palette),"acquire returns native palette pointer");
    Check(seenEbx==reinterpret_cast<uintptr_t>(testModel)&&seenEsi==0x11223344&&seenEdi==0x55667788,"acquire preserves nonvolatile registers");
    Check(seenEcx==0x12345678&&seenEdx==0x76543210,"acquire preserves volatile native result registers");
    Check(savedSp==seenSp,"acquire stack and ret 4");
    Check((seenFlags&1)&&seenFloat==testFloat,"acquire preserves flags and XMM0");
    Check(pending.model==testModel&&pending.palette==palette,"acquire captures only fresh palette");
    RunBind();
    Check(savedSp==seenSp&&binds==1,"bind tailcall and native ret 8");
    Check(bindEbx==reinterpret_cast<uintptr_t>(testModel)&&bindEsi==0x11223344&&bindEcx==0x12345678&&bindEdx==0x76543210,"bind preserves custom native convention");
    Check((bindFlags&1)&&bindFloat==testFloat,"bind preserves flags and XMM0");
    Check(Near(palette[3],107.5)&&Near(palette[7],225)&&Near(palette[11],322.5),"bind deforms palette before native bind");
    float deformed[12];std::memcpy(deformed,palette,sizeof(palette));
    testPalette=nullptr;RunAcquire();RunBind();
    Check(!std::memcmp(deformed,palette,sizeof(palette)),"cached palette is never deformed twice");
    testPalette=palette;std::memcpy(palette,baseline,sizeof(palette));
    testModel[0x1f]=1;RunAcquire();RunBind();
    Check(!std::memcmp(baseline,palette,sizeof(palette)),"humans excluded");
    testModel[0x1f]=3;std::memcpy(image+0x400,"uVs00",6);RunAcquire();RunBind();
    Check(!std::memcmp(baseline,palette,sizeof(palette)),"non-Akrid class excluded even with type 3");
    std::memcpy(image+0x400,"uHm00",6);testModel[0x1f]=1;
    RunAcquire();RunBind();
    Check(Near(palette[3],107.5)&&Near(palette[7],225),"Human rig palette deformed");
    humans=false;std::memcpy(palette,baseline,sizeof(palette));RunAcquire();RunBind();
    Check(!std::memcmp(baseline,palette,sizeof(palette)),"Humans setting excludes Human rig");humans=true;
    std::memcpy(image+0x400,"uHuman",7);RunAcquire();RunBind();
    Check(Near(palette[3],107.5),"uHuman class accepted");
    std::memcpy(image+0x400,"uVs00",6);testModel[0x1f]=2;std::memcpy(palette,baseline,sizeof(palette));
    RunAcquire();RunBind();Check(Near(palette[3],107.5)&&Near(palette[7],225),"VS rig palette deformed");
    suits=false;std::memcpy(palette,baseline,sizeof(palette));RunAcquire();RunBind();
    Check(!std::memcmp(baseline,palette,sizeof(palette)),"VS setting excludes VS rig");suits=true;
    testModel[0x1f]=3;
    std::memcpy(image+0x400,"uAk00",6);enabled=0;RunAcquire();RunBind();
    Check(!std::memcmp(baseline,palette,sizeof(palette)),"disabled effect leaves palette untouched");
    enabled=1;*reinterpret_cast<unsigned*>(testModel+0x250)=257;RunAcquire();RunBind();
    Check(!std::memcmp(baseline,palette,sizeof(palette)),"invalid bone count rejected");
    *reinterpret_cast<unsigned*>(testModel+0x250)=1;palette[11]=std::numeric_limits<float>::quiet_NaN();RunAcquire();RunBind();
    Check(palette[0]==1&&std::isnan(palette[11]),"nonfinite palette rejected without partial writes");
    Check(model[0x1f]==3&&Near(p[0],100)&&Near(p[1],200)&&Near(p[2],300),"unit origin untouched");
    std::memcpy(image+0x400,"uHmCustom",10);model[0x1f]=8;
    std::memcpy(palette,baseline,sizeof(palette));RunAcquire();RunBind();
    Check(Near(palette[3],107.5),"player Human category 8 accepted by DTI identity");
    std::vector<uint8_t> body(0xb40);
    auto** partVt=reinterpret_cast<uint8_t**>(image+0x500);
    *reinterpret_cast<uint8_t***>(body.data())=partVt;
    partVt[4]=image+0x600;partVt[4][0]=0xb8;partVt[4][5]=0xc3;
    auto* partDti=image+0x700;std::memcpy(partVt[4]+1,&partDti,4);
    *reinterpret_cast<char**>(partDti+4)=reinterpret_cast<char*>(image+0x800);
    strcpy_s(reinterpret_cast<char*>(image+0x800),256,"cCustomParts::uCustomModel");
    *reinterpret_cast<uint8_t**>(body.data()+0x24)=model.data();
    *reinterpret_cast<unsigned*>(body.data()+0x250)=1;
    *reinterpret_cast<unsigned*>(body.data()+0x240)=1;
    auto* bodyOrigin=reinterpret_cast<float*>(body.data()+0xd0);
    bodyOrigin[0]=700;bodyOrigin[1]=800;bodyOrigin[2]=900;
    testModel=body.data();
    for(unsigned build=0;build<2;++build) {
        profile=&profiles[build];std::memcpy(palette,baseline,sizeof(palette));
        RunAcquire();
        Check(pending.target.owner==model.data()&&pending.target.part&&pending.target.kind==1,"body palette resolves Human owner");
        RunBind();
        Check(Near(palette[3],107.5)&&Near(palette[7],225)&&Near(palette[11],322.5),"body part uses owner origin in DX9 and DX11");
        Check(Near(bodyOrigin[0],700)&&Near(bodyOrigin[1],800)&&Near(bodyOrigin[2],900),"body unit transform stays untouched");
        std::memcpy(deformed,palette,sizeof(palette));testPalette=nullptr;RunAcquire();RunBind();
        Check(!std::memcmp(deformed,palette,sizeof(palette)),"cached body palette not deformed twice");testPalette=palette;
    }
    humans=false;std::memcpy(palette,baseline,sizeof(palette));RunAcquire();RunBind();
    Check(!std::memcmp(baseline,palette,sizeof(palette)),"Human toggle also excludes body parts");humans=true;
    *reinterpret_cast<uint8_t**>(body.data()+0x24)=nullptr;RunAcquire();RunBind();
    Check(!std::memcmp(baseline,palette,sizeof(palette)),"ownerless body part excluded");
    *reinterpret_cast<uint8_t**>(body.data()+0x24)=body.data();RunAcquire();RunBind();
    Check(!std::memcmp(baseline,palette,sizeof(palette)),"self-parent body part excluded");
    *reinterpret_cast<uint8_t**>(body.data()+0x24)=model.data();
    model[0x1f]=2;std::memcpy(image+0x400,"uVs00",6);RunAcquire();RunBind();
    Check(!std::memcmp(baseline,palette,sizeof(palette)),"body part with VS owner excluded");
    model[0x1f]=8;std::memcpy(image+0x400,"uHmCustom",10);
    strcpy_s(reinterpret_cast<char*>(image+0x800),256,"uModel");RunAcquire();RunBind();
    Check(!std::memcmp(baseline,palette,sizeof(palette)),"arbitrary attachment does not inherit bounce");
    strcpy_s(reinterpret_cast<char*>(image+0x800),256,"cCustomPartsViewer::uCustomModel");RunAcquire();RunBind();
    Check(Near(palette[3],107.5),"viewer body model follows Human owner");
    testModel=model.data();model[0x1f]=4;
    std::memcpy(image+0x400,"uWp00",6);
    *reinterpret_cast<unsigned*>(model.data()+0x240)=1;
    p[0]=110;p[1]=220;p[2]=330;
    for(unsigned build=0;build<2;++build) {
        profile=&profiles[build];std::memcpy(palette,baseline,sizeof(palette));
        RunAcquire();RunBind();
        Check(Near(palette[0],.75)&&Near(palette[5],1.25),"weapon rig scales in DX9 and DX11");
        Check(Near(palette[3],110)&&Near(palette[7],220)&&Near(palette[11],330),"standalone weapon keeps its own pivot");
        std::memcpy(deformed,palette,sizeof(palette));testPalette=nullptr;RunAcquire();RunBind();
        Check(!std::memcmp(deformed,palette,sizeof(palette)),"weapon palette not scaled twice across cached passes");testPalette=palette;
    }
    weapons=false;std::memcpy(palette,baseline,sizeof(palette));RunAcquire();RunBind();
    Check(!std::memcmp(baseline,palette,sizeof(palette)),"Weapons toggle excludes weapon rigs");weapons=true;
    std::memcpy(image+0x400,"uWeapon",8);RunAcquire();RunBind();
    Check(Near(palette[0],.75),"uWeapon base rig accepted");
    strcpy_s(reinterpret_cast<char*>(image+0x800),256,"uHmCustom");body[0x1f]=8;
    bodyOrigin[0]=100;bodyOrigin[1]=200;bodyOrigin[2]=300;
    *reinterpret_cast<uint8_t**>(model.data()+0x24)=body.data();
    std::memcpy(palette,baseline,sizeof(palette));RunAcquire();
    Check(pending.target.kind==4&&pending.target.owner==body.data()&&pending.target.anchorKind==1,"held weapon resolves Human carrier");
    RunBind();
    Check(Near(palette[3],107.5)&&Near(palette[7],225)&&Near(palette[11],322.5),"weapon grip follows Human deformation");
    humans=false;std::memcpy(palette,baseline,sizeof(palette));RunAcquire();RunBind();
    Check(Near(palette[0],.75)&&Near(palette[3],110)&&Near(palette[7],220),"weapon still bounces independently with Humans off");humans=true;
    strcpy_s(reinterpret_cast<char*>(image+0x800),256,"uVs00");body[0x1f]=2;
    std::memcpy(palette,baseline,sizeof(palette));RunAcquire();RunBind();
    Check(Near(palette[3],107.5)&&Near(palette[7],225),"mounted weapon follows VS carrier");
    suits=false;std::memcpy(palette,baseline,sizeof(palette));RunAcquire();RunBind();
    Check(Near(palette[0],.75)&&Near(palette[3],110),"weapon remains independent with VS off");suits=true;
    *reinterpret_cast<uint8_t**>(model.data()+0x24)=model.data();
    std::memcpy(palette,baseline,sizeof(palette));RunAcquire();RunBind();
    Check(Near(palette[0],.75)&&Near(palette[3],110),"weapon self-parent uses own pivot");
    std::memcpy(image+0x400,"uShell01",9);model[0x1f]=4;
    std::memcpy(palette,baseline,sizeof(palette));RunAcquire();RunBind();
    Check(!std::memcmp(baseline,palette,sizeof(palette)),"projectiles excluded from weapon support");
    std::memcpy(image+0x400,"uOm00",6);RunAcquire();RunBind();
    Check(!std::memcmp(baseline,palette,sizeof(palette)),"ordinary objects excluded from weapon support");
    profile=&profiles[0];
    VirtualFree(image,0,MEM_RELEASE);
}
static unsigned globCalls=0,materialCalls=0;
static uint8_t* seenGlob=nullptr;
alignas(16) static float stockConstants[16]={4,.1f,.2f,.3f,.4f,1,2,3,.4f,.2f,.1f,.37f,1,1,1,0};
static unsigned char __fastcall NativeMaterialMock(uint8_t*,void*,uint8_t* context) {
    ++materialCalls;
    *reinterpret_cast<void**>(context+0x1094)=stockConstants;
    return 1;
}
static void __fastcall NativeGlobMock(uint8_t* glob,void*,uint8_t* context) {
    ++globCalls;seenGlob=glob;
    reinterpret_cast<MaterialBindFn>(MaterialHook<0>)(glob,context);
}
static void GlobTests() {
    Check(Near(bounce::Rainbow(0).r,1)&&Near(bounce::Rainbow(0).g,0),"RGB red at cycle start");
    Check(Near(bounce::Rainbow(1.0/3).g,1)&&Near(bounce::Rainbow(1.0/3).b,0),"RGB green phase");
    Check(Near(bounce::Rainbow(2.0/3).b,1)&&Near(bounce::Rainbow(2.0/3).r,0),"RGB blue phase");
    for(int i=-100;i<=100;++i) {
        const auto c=bounce::Rainbow(i*.013),repeat=bounce::Rainbow(i*.013+1);
        Check(c.r>=0&&c.r<=1&&c.g>=0&&c.g<=1&&c.b>=0&&c.b<=1,"RGB output bounded");
        Check(Near(c.r,repeat.r)&&Near(c.g,repeat.g)&&Near(c.b,repeat.b),"RGB cycle periodic including negative phase");
    }
    LP2ModHost fake={};fake.log=NoLog;host=&fake;
    alignas(16) uint8_t context[0x1200]={},arena[256]={},glob[16]={};
    *reinterpret_cast<void**>(context+0x1094)=stockConstants;
    *reinterpret_cast<void**>(context+0x14)=arena;
    *reinterpret_cast<void**>(context+0x18)=arena+sizeof(arena);
    float baseline[16];std::memcpy(baseline,stockConstants,64);
    rgbGlobs=true;enabled=1;rgbReported=0;drawingGlob=true;
    ApplyGlobRGB(context,2.0/3);
    const float* color=reinterpret_cast<float*>(arena);
    Check(Near(color[8],0)&&Near(color[9],0)&&Near(color[10],1)&&Near(color[15],baseline[15]),"glob constants produce blue albedo preserving texture blend");
    Check(Near(color[12],0)&&Near(color[13],0)&&Near(color[14],1),"glob light-map scale follows rainbow");
    Check(!std::memcmp(arena,baseline,32)&&Near(color[11],baseline[11]),"alpha and unrelated constants preserved");
    Check(!std::memcmp(stockConstants,baseline,64),"shared material constants never modified");
    Check(*reinterpret_cast<void**>(context+0x14)==arena+64,"frame arena owns copied constants");
    Check(*reinterpret_cast<void**>(context+0x1094)==arena&&(*reinterpret_cast<unsigned*>(context+0x124)&3)==3,"private shader block bound and marked dirty");
    for(unsigned mode=0;mode<4;++mode) {
        *reinterpret_cast<void**>(context+0x1094)=stockConstants;
        *reinterpret_cast<void**>(context+0x14)=arena;
        enabled=mode!=0;rgbGlobs=mode!=1;drawingGlob=mode!=2;
        ApplyGlobRGB(context,mode==3?std::numeric_limits<double>::quiet_NaN():0);
        Check(*reinterpret_cast<void**>(context+0x14)==arena,"disabled, unrelated or invalid recolor allocates nothing");
    }
    enabled=1;rgbGlobs=true;drawingGlob=true;
    *reinterpret_cast<void**>(context+0x18)=arena+63;ApplyGlobRGB(context,0);
    Check(*reinterpret_cast<void**>(context+0x14)==arena,"exhausted frame arena skipped safely");
    *reinterpret_cast<void**>(context+0x18)=arena+sizeof(arena);
    materialOriginal[0]=reinterpret_cast<MaterialBindFn>(NativeMaterialMock);
    globDrawOriginal=reinterpret_cast<GlobDrawFn>(NativeGlobMock);
    QueryPerformanceFrequency(&clockFrequency);QueryPerformanceCounter(&rgbEpoch);
    drawingGlob=false;globCalls=materialCalls=0;
    reinterpret_cast<GlobDrawFn>(GlobDrawHook)(glob,context);
    Check(globCalls==1&&seenGlob==glob&&materialCalls==1,"draw/material wrappers preserve native thiscall and result");
    Check(!drawingGlob&&*reinterpret_cast<void**>(context+0x1094)==arena,"glob scope restored after private submission");
    reinterpret_cast<MaterialBindFn>(MaterialHook<0>)(glob,context);
    Check(*reinterpret_cast<void**>(context+0x1094)==stockConstants,"next ordinary material retains stock binding");
    enabled=0;reinterpret_cast<GlobDrawFn>(GlobDrawHook)(glob,context);
    Check(globCalls==2&&*reinterpret_cast<void**>(context+0x1094)==stockConstants,"F6 off draws through native material unchanged");
    enabled=1;
}
static unsigned meshCalls=0,meshGroup=0;
static uint8_t* meshModel=nullptr;
static void __fastcall NativeMeshMock(uint8_t* model,void*,uint8_t* ctx,uintptr_t a,uintptr_t b,float* pos,uintptr_t c,uintptr_t d) {
    ++meshCalls;meshModel=model;meshGroup=drawingRig;
    Check(ctx==reinterpret_cast<uint8_t*>(0x12345678)&&a==11&&b==22&&pos==reinterpret_cast<float*>(0x76543210)&&c==33&&d==44,"mesh thiscall forwards six arguments unchanged");
}
static void RigGlowTests() {
    LP2ModHost fake={};fake.log=NoLog;host=&fake;
    image=static_cast<uint8_t*>(VirtualAlloc(nullptr,4096,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));imageSize=4096;
    uint8_t model[0x40]={};auto** vt=reinterpret_cast<uint8_t**>(image+0x100);
    *reinterpret_cast<void**>(model)=vt;vt[4]=image+0x200;
    uint8_t* dti=image+0x300;vt[4][0]=0xb8;std::memcpy(vt[4]+1,&dti,4);vt[4][5]=0xc3;
    *reinterpret_cast<char**>(dti+4)=reinterpret_cast<char*>(image+0x400);
    struct Case {const char* name;unsigned kind,group;};
    const Case cases[]={{"uHmCustom",8,1},{"uHuman",1,1},{"uVs00",2,2},{"uAk00",3,3},
        {"uAK01",3,3},{"cCustomParts::uCustomModel",0,1},{"cCustomPartsViewer::uCustomModel",0,1},
        {"uWp00",4,0},{"uOm7000",0,0},{"uShell",4,0},{"uVs00",3,0},{"uAk00",2,0}};
    humans=suits=akrid=false;rgbHumans=rgbSuits=rgbAkrid=true;
    for(const auto& t:cases) {
        strcpy_s(reinterpret_cast<char*>(image+0x400),128,t.name);model[0x1f]=static_cast<uint8_t>(t.kind);
        Check(GlowTarget(model)==t.group,"rig RGB DTI filtering independent of bounce settings");
    }
    const char* names[]={"uHmCustom","uVs00","uAk00"};
    for(unsigned i=0;i<3;++i) {
        strcpy_s(reinterpret_cast<char*>(image+0x400),128,names[i]);model[0x1f]=static_cast<uint8_t>(i==0?8:i+1);
        rgbHumans=rgbSuits=rgbAkrid=false;
        Check(GlowTarget(model)==0,"disabled rig RGB category excluded");
        rgbHumans=rgbSuits=rgbAkrid=true;
    }
    strcpy_s(reinterpret_cast<char*>(image+0x400),128,"uAk00");model[0x1f]=3;
    meshRenderOriginal=reinterpret_cast<MeshRenderFn>(NativeMeshMock);drawingRig=2;
    reinterpret_cast<MeshRenderFn>(MeshRenderHook)(model,reinterpret_cast<uint8_t*>(0x12345678),11,22,reinterpret_cast<float*>(0x76543210),33,44);
    Check(meshCalls==1&&meshModel==model&&meshGroup==3&&drawingRig==2,"mesh wrapper restores nested rig scope");
    drawingRig=0;humans=suits=akrid=true;VirtualFree(image,0,MEM_RELEASE);
    alignas(16) uint8_t context[0x1200]={},arena[256]={},material[0x150]={};
    alignas(16) float constants[16]={4,.1f,.2f,.3f,.4f,1,2,3,.4f,.2f,.1f,.37f,8,2,.25f,.5f};
    auto reset=[&]() {
        *reinterpret_cast<void**>(context+0x1094)=constants;
        *reinterpret_cast<void**>(context+0x14)=arena;
        *reinterpret_cast<void**>(context+0x18)=arena+sizeof(arena);
        *reinterpret_cast<unsigned*>(material+0xa0)=3;
        *reinterpret_cast<void**>(material+0x124)=reinterpret_cast<void*>(0x1234);
        enabled=1;drawingRig=3;drawingGlob=false;
    };
    reset();ApplyRigRGB(material,context,2.0/3);
    const float* copy=reinterpret_cast<float*>(arena);
    Check(Near(copy[12],0)&&Near(copy[13],0)&&Near(copy[14],8),"rig emission cycles blue preserving native intensity");
    Check(!std::memcmp(arena,constants,48)&&Near(copy[15],constants[15]),"rig recolor preserves albedo alpha specular and texture blend");
    Check(constants[12]==8&&constants[13]==2&&constants[14]==.25f,"native shared emission constants unchanged");
    Check(*reinterpret_cast<void**>(context+0x14)==arena+64,"rig color copy owned by frame arena");
    for(unsigned mode=0;mode<8;++mode) {
        reset();
        if(mode==0)drawingRig=0;
        if(mode==1)enabled=0;
        if(mode==2)*reinterpret_cast<unsigned*>(material+0xa0)=0;
        if(mode==3)*reinterpret_cast<void**>(material+0x124)=nullptr;
        if(mode==4)*reinterpret_cast<void**>(context+0x18)=arena+63;
        if(mode==5)constants[12]=std::numeric_limits<float>::quiet_NaN();
        if(mode==6)constants[12]=constants[13]=constants[14]=0;
        ApplyRigRGB(material,context,mode==7?std::numeric_limits<double>::quiet_NaN():0);
        Check(*reinterpret_cast<void**>(context+0x1094)==constants&&*reinterpret_cast<void**>(context+0x14)==arena,"non-emissive disabled invalid or exhausted rig draw left native");
        constants[12]=8;constants[13]=2;constants[14]=.25f;
    }
    drawingRig=0;enabled=1;
}
static unsigned effectSetupCalls=0;
alignas(16) static float nativeWorldRows[12]={};
static void __fastcall NativeEffectSetupMock(uint8_t* model,void*,uint8_t* context) {
    ++effectSetupCalls;
    const float* world=reinterpret_cast<float*>(model+0xa0);
    for(unsigned axis=0;axis<3;++axis)for(unsigned col=0;col<4;++col)nativeWorldRows[axis*4+col]=world[col*4+axis];
    *reinterpret_cast<void**>(context+0xc2c)=nativeWorldRows;
}
alignas(16) static float directRows[16],directSource[16];
static uint32_t directArgs[5],directInput[6];
static float seenX87;
__declspec(naked) static void NativeDirectMatrixMock() {
    __asm {
        mov directInput[0],eax
        mov directInput[4],ebx
        mov directInput[8],ecx
        mov directInput[12],edx
        mov directInput[16],esi
        mov directInput[20],edi
        mov edx,[esp+4]
        mov directArgs[0],edx
        mov edx,[esp+8]
        mov directArgs[4],edx
        mov edx,[esp+12]
        mov directArgs[8],edx
        mov edx,[esp+16]
        mov directArgs[12],edx
        mov edx,[esp+20]
        mov directArgs[16],edx
        movups xmm0,directSource[0]
        movups xmm1,directSource[16]
        movups xmm2,directSource[32]
        movups xmm3,directSource[48]
        movups [esi],xmm0
        movups [esi+16],xmm1
        movups [esi+32],xmm2
        movups [esi+48],xmm3
        mov eax,esi
        mov edx,76543210h
        movss xmm0,testFloat
        fld testFloat
        stc
        ret 20
    }
}
__declspec(naked) static void RunDirectMatrix() {
    __asm {
        push ebp
        push ebx
        push esi
        push edi
        mov savedSp,esp
        push 555
        push 444
        push 333
        push 222
        push testModel
        mov eax,0abcdef01h
        mov ebx,11223344h
        mov ecx,12345678h
        mov edx,76543210h
        lea esi,directRows
        mov edi,55667788h
        call DirectMatrixHook
        mov seenEax,eax
        mov seenEbx,ebx
        mov seenEcx,ecx
        mov seenEdx,edx
        mov seenEsi,esi
        mov seenEdi,edi
        pushfd
        pop seenFlags
        movss seenFloat,xmm0
        fstp seenX87
        mov seenSp,esp
        pop edi
        pop esi
        pop ebx
        pop ebp
        ret
    }
}
static SpriteVertex* testSpriteQuad;
static PartQuadVertex* testPartQuad;
static uintptr_t seenQuadArgs[6];
__declspec(naked) static void NativePartQuadMock() {
    __asm {
        mov seenQuadArgs,eax
        mov eax,[esp+4]
        mov seenQuadArgs[4],eax
        mov eax,[esp+8]
        mov seenQuadArgs[8],eax
        mov eax,[esp+12]
        mov seenQuadArgs[12],eax
        mov eax,[esp+16]
        mov seenQuadArgs[16],eax
        mov eax,[esp+20]
        mov seenQuadArgs[20],eax
        mov eax,2468h
        ret 20
    }
}
__declspec(naked) static void RunPartQuad(uint8_t*,uintptr_t,uint8_t*) {
    __asm {
        push ebp
        mov ebp,esp
        mov savedSp,esp
        push 333h
        push 222h
        push 111h
        push testPartQuad
        push dword ptr [ebp+8]
        mov eax,555h
        call PartQuadHook
        mov seenSp,esp
        mov seenEax,eax
        pop ebp
        ret
    }
}
__declspec(naked) static void NativeSpriteCopyMock() {
    __asm {
        mov eax,[esp+8]
        ret
    }
}
__declspec(naked) static void NativeSpriteDrawMock() {
    __asm {
        mov eax,1234h
        ret 4
    }
}
__declspec(naked) static void RunSpriteCopy(uint8_t*,uint8_t*) {
    __asm {
        push ebp
        mov ebp,esp
        and esp,0fffffff0h
        sub esp,240h
        mov eax,[ebp+12]
        mov [esp],eax
        mov savedSp,esp
        push 80h
        push testSpriteQuad
        push 0
        call ArmorSpriteCopyHook
        add esp,12
        mov seenSp,esp
        mov seenEax,eax
        mov esp,ebp
        pop ebp
        ret
    }
}
__declspec(naked) static void RunSpriteDraw(uint8_t*,uint8_t*) {
    __asm {
        mov eax,[esp+8]
        mov edx,[esp+4]
        mov savedSp,esp
        push edx
        call ArmorSpriteDrawHook
        mov seenSp,esp
        mov seenEax,eax
        ret
    }
}
static void AttachedEffectTests() {
    LP2ModHost fake={};fake.log=NoLog;host=&fake;
    image=static_cast<uint8_t*>(VirtualAlloc(nullptr,0x4000,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));imageSize=0x4000;
    auto makeClass=[&](unsigned id,const char* name,int parent)->uint8_t** {
        auto** vt=reinterpret_cast<uint8_t**>(image+0x100+id*64);
        uint8_t* getter=image+0x600+id*16;uint8_t* dti=image+0x800+id*32;
        vt[4]=getter;getter[0]=0xb8;getter[5]=0xc3;std::memcpy(getter+1,&dti,4);
        char* label=reinterpret_cast<char*>(image+0x1000+id*128);strcpy_s(label,128,name);
        *reinterpret_cast<char**>(dti+4)=label;
        if(parent>=0)*reinterpret_cast<uint8_t**>(dti+0x10)=image+0x800+parent*32;
        return vt;
    };
    makeClass(0,"uCoord",-1);makeClass(1,"uBaseEffect",0);
    auto** effectVT=makeClass(2,"uEffect",1);auto** modelVT=makeClass(3,"uSynchroModel",0);
    auto** humanVT=makeClass(4,"uHmCustom",0);auto** vsVT=makeClass(5,"uVs00",0);
    auto** partVT=makeClass(6,"cCustomParts::uCustomModel",0);auto** emitterVT=makeClass(7,"uEffectEmitter",-1);
    auto** shellVT=makeClass(8,"uShell",9);auto** weaponVT=makeClass(9,"uWeapon",0);
    auto** wp20VT=makeClass(10,"uWp20",9);
    alignas(16) uint8_t effect[0x300]={},model[0x260]={},human[0x300]={},suit[0x300]={},part[0x300]={},emitter[0x100]={},other[0x100]={},weapon[0x300]={};
    *reinterpret_cast<void**>(effect)=effectVT;*reinterpret_cast<void**>(model)=modelVT;
    *reinterpret_cast<void**>(human)=humanVT;human[0x1f]=8;
    *reinterpret_cast<void**>(suit)=vsVT;suit[0x1f]=2;
    *reinterpret_cast<void**>(part)=partVT;*reinterpret_cast<void**>(part+0x24)=human;
    *reinterpret_cast<void**>(emitter)=emitterVT;*reinterpret_cast<void**>(emitter+0x40)=part;
    *reinterpret_cast<void**>(other+0x24)=human;
    const float pivot[3]={100,200,300};std::memcpy(human+0xd0,pivot,12);std::memcpy(suit+0xd0,pivot,12);
    const float world[16]={1,0,0,0,0,1,0,0,0,0,1,0,110,220,330,1};std::memcpy(model+0xa0,world,64);
    alignas(16) uint8_t context[0x2100]={},functions[0x2000]={},arena[256]={};
    *reinterpret_cast<void**>(context+0x10)=functions;*reinterpret_cast<void**>(functions+0x1ea0)=image+0x3f00;
    effectSetupOriginal=reinterpret_cast<EffectSetupFn>(NativeEffectSetupMock);
    QueryPerformanceFrequency(&clockFrequency);QueryPerformanceCounter(&epoch);
    bpm=0;amplitude=.25;enabled=1;humans=suits=true;attachedEffectMeshes=true;frameValid=false;
    auto reset=[&]() {
        *reinterpret_cast<void**>(context+0xc2c)=nativeWorldRows;
        *reinterpret_cast<void**>(context+0x14)=arena;*reinterpret_cast<void**>(context+0x18)=arena+sizeof(arena);
        *reinterpret_cast<void**>(effect+0x24)=human;effect[0x115]=0;
    };
    const float affine[16]={1,.2f,.3f,110,.4f,1,.5f,220,.6f,.7f,1,330,0,0,0,1};
    std::memcpy(directSource,affine,64);directMatrixOriginal=reinterpret_cast<void*>(NativeDirectMatrixMock);
    reset();testModel=effect;profile=&profiles[0];RunDirectMatrix();
    Check(directArgs[0]==reinterpret_cast<uintptr_t>(effect)&&directArgs[1]==222&&directArgs[2]==333&&directArgs[3]==444&&directArgs[4]==555,"direct matrix thunk forwards all five original stack arguments");
    Check(directInput[0]==0xabcdef01&&directInput[1]==0x11223344&&directInput[2]==0x12345678&&directInput[3]==0x76543210&&directInput[4]==reinterpret_cast<uintptr_t>(directRows)&&directInput[5]==0x55667788,"direct matrix thunk forwards native register inputs");
    Check(savedSp==seenSp&&seenEax==reinterpret_cast<uintptr_t>(directRows)&&seenEsi==seenEax,"direct matrix thunk preserves returned pointer and callee stack cleanup");
    Check(seenEbx==0x11223344&&seenEcx==0x12345678&&seenEdx==0x76543210&&seenEdi==0x55667788&&(seenFlags&1),"direct matrix callback preserves native registers and flags");
    Check(seenFloat==testFloat&&seenX87==testFloat,"direct matrix callback preserves native SSE and x87 output");
    float expected[16];std::memcpy(expected,affine,64);bounce::Deform(expected,1,pivot,{.75f,1.25f});
    Check(!std::memcmp(directRows,expected,64),"direct EFM matrix follows the same full affine deformation as the rig");
    // The native helper reads its fourth row from BSS zero-vector storage.
    // Only twelve floats enter the renderer; padding has no affine meaning.
    std::memcpy(directSource,affine,64);std::memset(directSource+12,0,16);
    RunDirectMatrix();std::memset(expected+12,0,16);
    Check(!std::memcmp(directRows,expected,64),"native zero-padded EFM matrix is accepted and padding preserved");
    expected[15]=1;
    Check(std::strcmp(EffectClassLabel(effect),"uEffect")==0&&std::strcmp(EffectClassLabel(nullptr),"<unreadable>")==0,"bounded EFM class diagnostics accept native DTI and reject null");
    for(unsigned mode=0;mode<12;++mode) {
        reset();enabled=1;attachedEffectMeshes=true;humans=suits=weapons=true;amplitude=.25;
        std::memcpy(directRows,affine,64);
        if(mode==0)enabled=0;
        if(mode==1)attachedEffectMeshes=false;
        if(mode==2)amplitude=0;
        if(mode==3)humans=false;
        if(mode==4)effect[0x115]=3;
        if(mode==5)*reinterpret_cast<void**>(effect+0x24)=nullptr;
        if(mode==6)*reinterpret_cast<void**>(effect+0x24)=effect;
        if(mode==7){*reinterpret_cast<void**>(effect+0x24)=suit;suits=false;}
        if(mode==8)directRows[0]=std::numeric_limits<float>::infinity();
        if(mode==9)directRows[5]=std::numeric_limits<float>::quiet_NaN();
        if(mode>=10){*reinterpret_cast<void**>(other)=mode==10?shellVT:weaponVT;*reinterpret_cast<void**>(effect+0x24)=other;if(mode==11)weapons=false;}
        float before[16];std::memcpy(before,directRows,64);
        Check(!ApplyDirectEffect(effect,directRows)&&!std::memcmp(before,directRows,64),"direct EFM leaves disabled detached projectile or invalid matrices untouched");
    }
    enabled=1;attachedEffectMeshes=true;humans=suits=weapons=true;amplitude=.25;
    *reinterpret_cast<void**>(weapon)=wp20VT;
    const float weaponPivot[3]={50,60,70};std::memcpy(weapon+0xd0,weaponPivot,12);
    for(unsigned carrier=0;carrier<3;++carrier) {
        reset();*reinterpret_cast<void**>(effect+0x24)=weapon;
        *reinterpret_cast<void**>(weapon+0x24)=carrier==0?human:carrier==1?suit:nullptr;
        Target target={};Check(ResolveEffectOwner(effect,target)&&target.kind==4&&target.owner==(carrier==0?human:carrier==1?suit:weapon)&&target.anchorKind==(carrier==0?1u:carrier==1?2u:0u),"weapon EFM uses exactly the skeletal weapon carrier or standalone pivot");
        std::memcpy(directRows,affine,64);float weaponExpected[16];std::memcpy(weaponExpected,affine,64);
        bounce::Deform(weaponExpected,1,carrier<2?pivot:weaponPivot,{.75f,1.25f});
        Check(ApplyDirectEffect(effect,directRows)&&!std::memcmp(directRows,weaponExpected,64),"uWp20 effect mesh follows full carrier-aligned weapon deformation");
        weapons=false;std::memcpy(directRows,affine,64);
        Check(!ApplyDirectEffect(effect,directRows)&&!std::memcmp(directRows,affine,64),"disabled weapons leave attached effects native without following carrier");weapons=true;
    }
    effectReportCount=0;
    Check(FirstEffectReport("uWp20",nullptr,4)&&!FirstEffectReport("uWp20",nullptr,4)&&FirstEffectReport("uVsE7",nullptr,2),"EFM diagnostics report each distinct rig instead of masking later suits");
    for(unsigned parent=0;parent<3;++parent) {
        reset();*reinterpret_cast<void**>(effect+0x24)=parent==0?suit:parent==1?part:emitter;
        std::memcpy(directRows,affine,64);
        Check(ApplyDirectEffect(effect,directRows)&&!std::memcmp(expected,directRows,64),"direct EFM resolves VS character part and emitter owner chains");
    }
    auto* bounded=static_cast<uint8_t*>(VirtualAlloc(nullptr,8192,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
    Check(bounded!=nullptr,"bounded EFM matrix allocation");
    DWORD old=0;Check(VirtualProtect(bounded+4096,4096,PAGE_NOACCESS,&old)!=0,"EFM matrix padding guard page");
    auto* boundedRows=reinterpret_cast<float*>(bounded+4096-48);std::memcpy(boundedRows,affine,48);reset();
    Check(ApplyDirectEffect(effect,boundedRows)&&!std::memcmp(boundedRows,expected,48),"direct EFM correction accesses only twelve renderer-consumed floats");
    VirtualFree(bounded,0,MEM_RELEASE);
    for(unsigned build=0;build<2;++build) {
        profile=&profiles[build];*reinterpret_cast<void**>(model+profile->effectOwner)=effect;
        reset();Target t={};Check(ResolveEffectTarget(model,t)&&t.owner==human&&t.kind==1,"effect-model owner resolves category-8 Human through uEffect parent");
        uint8_t baseline[sizeof(model)];std::memcpy(baseline,model,sizeof(model));
        const unsigned calls=effectSetupCalls;reinterpret_cast<EffectSetupFn>(EffectSetupHook)(model,context);
        const float* rows=*reinterpret_cast<float**>(context+0xc2c);
        Check(effectSetupCalls==calls+1&&rows==reinterpret_cast<float*>(arena),"effect wrapper calls native setup then binds frame-owned world matrix");
        Check(Near(rows[3],107.5f)&&Near(rows[7],225)&&Near(rows[11],322.5f),"glow position follows identical Human bone-palette deformation");
        Check(Near(rows[0],.75f)&&Near(rows[5],1.25f)&&Near(rows[10],.75f),"glow mesh orientation and size follow the full affine bounce");
        Check(!std::memcmp(model,baseline,sizeof(model))&&!std::memcmp(human+0xd0,pivot,12),"effect model native transform and Human position never mutated");
        Check(*reinterpret_cast<void**>(context+0x14)==arena+48&&*reinterpret_cast<void**>(context+0x203c)==image+0x3f00&&*reinterpret_cast<unsigned*>(context+0x2040)==0xd3d373d4,"native rigid-world shader branch selected with persistent constant storage");
        float first[12];std::memcpy(first,rows,48);
        reinterpret_cast<EffectSetupFn>(EffectSetupHook)(model,context);
        Check(!std::memcmp(first,*reinterpret_cast<void**>(context+0xc2c),48),"repeated effect submissions do not accumulate scale");
        reset();*reinterpret_cast<void**>(effect+0x24)=suit;
        Check(ResolveEffectTarget(model,t)&&t.owner==suit&&t.kind==2,"effect owner resolves VS rig");
        Check(ApplyAttachedEffectWorld(model,context),"VS glow alignment applied");
        reset();*reinterpret_cast<void**>(effect+0x24)=part;
        Check(ResolveEffectTarget(model,t)&&t.owner==human&&t.part,"character-part effect uses Human owner pivot");
        reset();*reinterpret_cast<void**>(effect+0x24)=emitter;
        Check(ResolveEffectTarget(model,t)&&t.owner==human,"verified emitter +40 parent link supported");
        // Native-identity models must acquire the rigid-world branch too.
        std::memcpy(model+0xa0,world,64);std::memset(model+0xd0,0,12);reset();
        Check(ApplyAttachedEffectWorld(model,context),"identity-world effect included");
        rows=*reinterpret_cast<float**>(context+0xc2c);
        Check(Near(rows[3],25)&&Near(rows[7],-50)&&Near(rows[11],75),"identity effect moves around the rig pivot correctly");
        std::memcpy(model+0xa0,world,64);
        for(unsigned mode=0;mode<15;++mode) {
            reset();enabled=1;attachedEffectMeshes=true;amplitude=.25;humans=suits=weapons=true;
            if(mode==0)enabled=0;
            if(mode==1)attachedEffectMeshes=false;
            if(mode==2)amplitude=0;
            if(mode==3)humans=false;
            if(mode==4){*reinterpret_cast<void**>(effect+0x24)=suit;suits=false;}
            if(mode==5)*reinterpret_cast<void**>(effect+0x24)=nullptr;
            if(mode==6)effect[0x115]=3;
            if(mode==7)*reinterpret_cast<void**>(effect+0x24)=effect;
            if(mode==8)*reinterpret_cast<void**>(context+0x18)=arena+47;
            if(mode==9)*reinterpret_cast<float*>(model+0xa0)=std::numeric_limits<float>::quiet_NaN();
            if(mode==10)*reinterpret_cast<float*>(human+0xd0)=std::numeric_limits<float>::quiet_NaN();
            if(mode==11)*reinterpret_cast<void**>(functions+0x1ea0)=nullptr;
            if(mode==12)*reinterpret_cast<float*>(model+0xac)=.1f;
            if(mode==13||mode==14){*reinterpret_cast<void**>(other)=mode==13?shellVT:weaponVT;*reinterpret_cast<void**>(effect+0x24)=other;if(mode==14)weapons=false;}
            Check(!ApplyAttachedEffectWorld(model,context)&&*reinterpret_cast<void**>(context+0x14)==arena&&*reinterpret_cast<void**>(context+0xc2c)==nativeWorldRows,"disabled invalid detached projectile or exhausted effect remains native");
            std::memcpy(model+0xa0,world,64);std::memcpy(human+0xd0,pivot,12);*reinterpret_cast<void**>(functions+0x1ea0)=image+0x3f00;
        }
        enabled=1;attachedEffectMeshes=true;amplitude=.25;humans=suits=weapons=true;
    }
    // One native render-frame serial shares one scale across palette/effect passes.
    Profile testProfile=profiles[0];testProfile.renderFrame=0x3000;profile=&testProfile;
    *reinterpret_cast<unsigned*>(image+0x3000)=7;frameValid=false;amplitude=.25;
    const auto a=FrameBounceScale();amplitude=.5;const auto b=FrameBounceScale();
    Check(Near(a.horizontal,b.horizontal)&&Near(a.vertical,b.vertical),"same-frame palettes and effect meshes share the exact phase sample");
    ++*reinterpret_cast<unsigned*>(image+0x3000);const auto c=FrameBounceScale();
    Check(Near(c.horizontal,.5f)&&Near(c.vertical,1.5f),"next native frame refreshes bounce sampling");
    // This renderer fills translation after its matrix helper returns. Compare
    // the completed draw input, transposed by native submission, to the rig.
    uint8_t drawState[0x54]={},resource[0x44]={};
    *reinterpret_cast<void**>(drawState+0x50)=resource;
    *reinterpret_cast<uintptr_t*>(resource)=reinterpret_cast<uintptr_t>(image)+directEFMProfiles[0].modelVtable;
    char* resourcePath=reinterpret_cast<char*>(resource+4);
    strcpy_s(resourcePath,64,"effect\\efm_WP\\efm6003\\efm6003");
    reset();
    *reinterpret_cast<void**>(effect+0x24)=weapon;
    *reinterpret_cast<void**>(weapon+0x24)=human;
    float finalWorld[16]={0,1,0,0,-1,0,0,0,0,0,1,0,110,220,330,1};
    float shaderRows[12];
    for(unsigned axis=0;axis<3;++axis)
        for(unsigned col=0;col<4;++col) shaderRows[axis*4+col]=finalWorld[col*4+axis];
    bounce::Deform(shaderRows,1,pivot,c);
    FinalEffectCallback(effect,drawState,finalWorld);
    for(unsigned axis=0;axis<3;++axis)
        for(unsigned col=0;col<4;++col)
            Check(Near(finalWorld[col*4+axis],shaderRows[axis*4+col]),"efm6003 final shader transform matches the rig's affine deformation");
    Check(finalWorld[3]==0&&finalWorld[7]==0&&finalWorld[11]==0&&finalWorld[15]==1,"final draw leaves native homogeneous entries intact");
    strcpy_s(resourcePath,64,"effect\\efm_WP\\efm6003\\efm6004");
    float unchanged[16];std::memcpy(unchanged,finalWorld,64);
    FinalEffectCallback(effect,drawState,finalWorld);
    Check(!std::memcmp(unchanged,finalWorld,64),"final submission leaves neighboring resources native");
    testProfile.exe=9;
    uint8_t ringGroups[10*0x230]={},effectList[0x44]={};
    strcpy_s(reinterpret_cast<char*>(effectList+4),64,"effect\\efl_WP\\act_wp1a_and_start");
    *reinterpret_cast<void**>(effect+0xf0)=effectList;
    *reinterpret_cast<uint16_t*>(effect+0x1c0)=10;
    *reinterpret_cast<void**>(effect+0x1cc)=ringGroups;
    auto* group3=ringGroups+3*0x230;
    auto* group4=ringGroups+4*0x230;
    enabled=0;hideArmorGlow=1;armorVisibilityReady=1;
    Check(HideArmorSprite(effect,group3)==1&&HideArmorSprite(effect,group4)==1,
          "F5 hides both Battle Armor sprites independently of F6");
    Check(!HideArmorSprite(effect,ringGroups+5*0x230)&&!HideArmorSprite(effect,ringGroups+8*0x230),
          "F5 leaves all other Battle Armor groups visible");
    group3[0x1dc]=2;
    Check(!HideArmorSprite(effect,group3),"the filter requires the native sprite primitive");
    group3[0x1dc]=0;
    effectList[4]='x';
    Check(!HideArmorSprite(effect,group3),"F5 leaves unrelated effect lists visible");
    effectList[4]='e';
    *reinterpret_cast<void**>(effect+0x24)=suit;
    Check(!HideArmorSprite(effect,group3),"F5 leaves the same group index on other rigs visible");
    *reinterpret_cast<void**>(effect+0x24)=weapon;
    spriteDrawOriginal=reinterpret_cast<void*>(NativeSpriteDrawMock);
    RunSpriteDraw(effect,group3);
    Check(savedSp==seenSp&&seenEax==reinterpret_cast<uintptr_t>(group3),"skipped sprite pops the native draw argument");
    hideArmorGlow=0;
    RunSpriteDraw(effect,group4);
    Check(savedSp==seenSp&&seenEax==0x1234,"visible sprite forwards to native draw");
    enabled=1;
    spriteCopyOriginal=reinterpret_cast<void*>(NativeSpriteCopyMock);
    SpriteVertex quad[4]{};
    for(auto& vertex:quad) {
        vertex.center[0]=110;vertex.center[1]=220;vertex.center[2]=330;
        std::memset(vertex.native,0x69,sizeof(vertex.native));
    }
    testSpriteQuad=quad;
    RunSpriteCopy(effect,group4);
    Check(savedSp==seenSp&&seenEax==reinterpret_cast<uintptr_t>(quad),"quad copy preserves cdecl arguments and stack");
    for(const auto& vertex:quad) {
        Check(Near(vertex.center[0],105)&&Near(vertex.center[1],230)&&Near(vertex.center[2],315),
              "all four vertices share the armor's transformed world center");
        for(auto byte:vertex.native) Check(byte==0x69,"packed sprite data remains intact");
    }
    auto* group0=ringGroups;
    auto* group1=ringGroups+0x230;
    *reinterpret_cast<uint16_t*>(effect+0x1c0)=2;
    auto* listPath=reinterpret_cast<char*>(effectList+4);
    strcpy_s(listPath,64,R"(effect\efl_ak\ak01\act_ak01_gak_taillight)");
    alignas(16) uint8_t enemy[0x100]={};
    *reinterpret_cast<void**>(enemy)=makeClass(11,"uAk01",0);
    enemy[0x1f]=3;
    std::memcpy(enemy+0xd0,pivot,12);
    *reinterpret_cast<void**>(effect+0x24)=enemy;
    auto resetQuad=[&] { for(auto& v:quad){v.center[0]=110;v.center[1]=220;v.center[2]=330;} };
    akrid=true;resetQuad();
    BounceAttachedSprite(effect,group0,quad);
    Check(Near(quad[0].center[1],230),"a stock Akrid taillight is aligned with its owner");
    resetQuad();BounceAttachedSprite(effect,group1,quad);
    Check(quad[0].center[1]==220,"unlisted groups from the same effect stay native");
    akrid=false;BounceAttachedSprite(effect,group0,quad);
    Check(quad[0].center[1]==220,"disabled Akrid bounce leaves its light native");
    akrid=true;effect[0x115]=3;BounceAttachedSprite(effect,group0,quad);
    Check(quad[0].center[1]==220,"parent-independent sprites stay native");
    effect[0x115]=0;
    hideArmorGlow=1;
    Check(!HideArmorSprite(effect,group0),"F5 never hides NPC glow profiles");
    hideArmorGlow=0;
    strcpy_s(listPath,64,R"(effect\efl_hm\act_hm30_and_lamp00)");
    group1[0x1dc]=5;
    *reinterpret_cast<void**>(effect+0x24)=part;
    const float nativeMesh[]={1,0,0,0,0,1,0,0,0,0,1,0,110,220,330,1};
    std::memcpy(finalWorld,nativeMesh,64);
    FinalEffectCallback(effect,drawState,finalWorld,group1);
    Check(Near(finalWorld[13],230),"stock human part glow mesh follows the human carrier at final submission");
    *reinterpret_cast<uint16_t*>(effect+0x1c0)=3;
    std::memcpy(finalWorld,nativeMesh,64);
    FinalEffectCallback(effect,drawState,finalWorld,group1);
    Check(finalWorld[13]==220,"a modified group count does not match the stock profile");
    strcpy_s(listPath,64,R"(effect\efl_HM\act_hm29_1_and_lamp00)");
    *reinterpret_cast<uintptr_t*>(resource)=reinterpret_cast<uintptr_t>(image)+directEFMProfiles[1].modelVtable;
    strcpy_s(resourcePath,64,R"(effect\efm_HM\efm_7011\efm7011)");
    uint8_t partResource[0x44]={};
    *reinterpret_cast<uintptr_t*>(partResource)=*reinterpret_cast<uintptr_t*>(resource);
    strcpy_s(reinterpret_cast<char*>(partResource+4),64,R"(model\hm\hm29\bk2901\bk2901)");
    *reinterpret_cast<void**>(part+0xe0)=partResource;
    FinalEffectCallback(effect,drawState,finalWorld,group1);
    Check(Near(finalWorld[13],230),"an hm29 mesh in the observed three-group split follows the part owner");
    *reinterpret_cast<uint16_t*>(effect+0x1c0)=6;
    resetQuad();BounceAttachedSprite(effect,ringGroups+2*0x230,quad);
    Check(Near(quad[0].center[1],230),"an hm29 glow sprite in the six-group split follows the part owner");
    *reinterpret_cast<void**>(effect+0x24)=human;
    std::memcpy(finalWorld,nativeMesh,64);
    FinalEffectCallback(effect,drawState,finalWorld,group1);
    Check(finalWorld[13]==220,"an hm29 mesh requires a recognized customization part");
    *reinterpret_cast<void**>(effect+0x24)=part;
    strcpy_s(listPath,64,R"(effect\efl_HM\act_hm26_and_lamp00)");
    strcpy_s(resourcePath,64,R"(effect\efm_HM\efm_7008\efm_7008)");
    FinalEffectCallback(effect,drawState,finalWorld,group1);
    Check(finalWorld[13]==220,"a known glow mesh on a different stock part stays native");
    strcpy_s(reinterpret_cast<char*>(partResource+4),64,R"(model\hm\hm26\lg2600\lg2600)");
    FinalEffectCallback(effect,drawState,finalWorld,group1);
    Check(Near(finalWorld[13],230),"a stock leg glow matches its exact provider and mesh in a split group list");
    strcpy_s(listPath,64,R"(effect\efl_HM\act_hm29_3_and_lamp00)");
    strcpy_s(reinterpret_cast<char*>(partResource+4),64,R"(model\hm\hm29\hd2903\hd2903)");
    *reinterpret_cast<uint16_t*>(effect+0x1c0)=25;
    group1[0x1dc]=0;
    resetQuad();BounceAttachedSprite(effect,group1,quad);
    Check(Near(quad[0].center[1],230),"the observed hd2903 sprite layer follows its head part's owner");
    strcpy_s(listPath,64,R"(effect\efl_HM\act_hm27_and_lamp00)");
    strcpy_s(reinterpret_cast<char*>(partResource+4),64,R"(model\hm\hm27\lg2700\lg2700)");
    *reinterpret_cast<uint16_t*>(effect+0x1c0)=19;
    resetQuad();BounceAttachedSprite(effect,group1,quad);
    Check(Near(quad[0].center[1],230),"lg2700 sprites use their stock provider in a split group list");
    group0[0x1dc]=2;
    PartQuadVertex oriented[4]={};
    for(unsigned i=0;i<4;++i) {
        oriented[i].position[0]=110+float(i);
        oriented[i].position[1]=220+float(i);
        oriented[i].position[2]=330-float(i);
        std::memset(oriented[i].native,0x61,sizeof(oriented[i].native));
    }
    partQuadReady=1;
    partQuadOriginal=reinterpret_cast<void*>(NativePartQuadMock);
    testPartQuad=oriented;
    RunPartQuad(effect,0,group0);
    Check(savedSp==seenSp&&seenEax==0x2468,"oriented quad wrapper preserves native return and callee-popped stack");
    const uintptr_t expectedQuadArgs[]={0x555,reinterpret_cast<uintptr_t>(effect),reinterpret_cast<uintptr_t>(oriented),0x111,0x222,0x333};
    Check(!std::memcmp(expectedQuadArgs,seenQuadArgs,sizeof(expectedQuadArgs)),"oriented quad wrapper forwards EAX and all five native arguments");
    for(unsigned i=0;i<4;++i) {
        const auto& vertex=oriented[i];
        Check(Near(vertex.position[0],105+float(i)*0.5f)&&Near(vertex.position[1],230+float(i)*1.5f)&&
              Near(vertex.position[2],315-float(i)*0.5f),"oriented quad corners use the rig deformation");
        for(auto byte:vertex.native) Check(byte==0x61,"oriented quad keeps packed attributes");
    }
    enabled=0;
    BouncePartQuad(effect,group0,oriented);
    Check(Near(oriented[0].position[1],230),"F6 off leaves an oriented quad native");
    enabled=1;
    strcpy_s(reinterpret_cast<char*>(partResource+4),64,R"(model\hm\hm29\hd2903\hd2903)");
    BouncePartQuad(effect,group0,oriented);
    Check(Near(oriented[0].position[1],230),"mismatched part/provider pair leaves an oriented quad native");
    partQuadReady=0;
    armorVisibilityReady=0;
    profile=&profiles[0];frameValid=false;amplitude=.25;bpm=120;
    VirtualFree(image,0,MEM_RELEASE);
}
static unsigned writes=0, failOn=0;
static int __cdecl WriteMock(void* at,const void* data,size_t n) {
    ++writes;if(writes==failOn)return 0;std::memcpy(at,data,n);return 1;
}
static bool started=false;
static int __cdecl StartedMock(){return started;}
static HMODULE actualDll = nullptr;
static void FixtureTest(const char* file,int exe, LP2ModLoadFn load=lp2mod_load, LP2ModPollFn poll=lp2mod_poll) {
    std::ifstream stream(file,std::ios::binary);std::vector<char> bytes((std::istreambuf_iterator<char>(stream)),{});
    Check(bytes.size()>1024,"open unpacked static fixture");
    const auto* dos=reinterpret_cast<IMAGE_DOS_HEADER*>(bytes.data());
    const auto* nt=reinterpret_cast<IMAGE_NT_HEADERS32*>(bytes.data()+dos->e_lfanew);
    auto* mapped=static_cast<uint8_t*>(VirtualAlloc(nullptr,nt->OptionalHeader.SizeOfImage,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));
    Check(mapped!=nullptr,"fixture allocation");
    std::memcpy(mapped,bytes.data(),nt->OptionalHeader.SizeOfHeaders);
    auto* sec=IMAGE_FIRST_SECTION(nt);
    for(unsigned i=0;i<nt->FileHeader.NumberOfSections;++i)std::memcpy(mapped+sec[i].VirtualAddress,bytes.data()+sec[i].PointerToRawData,sec[i].SizeOfRawData);
    LP2ModHost fake={};fake.size=sizeof(fake);fake.version=2;fake.game_base=mapped;fake.game_exe=exe;
    fake.mod_dir=L".\\";fake.log=NoLog;fake.write_code=WriteMock;fake.title_started=StartedMock;
    const Profile& p=profiles[exe==11?0:1];
    // Fixture mapping is data-only, not a Windows PE loader: rebase this vtable pointer explicitly.
    *reinterpret_cast<uint8_t**>(mapped+p.effectSlot)=mapped+p.effectSetup;
    *reinterpret_cast<uint8_t**>(mapped+p.globSlot)=mapped+p.globDraw;
    for(unsigned i=0;i<2;++i)*reinterpret_cast<uint8_t**>(mapped+p.materialSlot[i])=mapped+p.materialBind[i];
    host=nullptr;profile=nullptr;started=false;writes=0;failOn=0;
    image=mapped;imageSize=nt->OptionalHeader.SizeOfImage;
    Check(load(&fake)==0,"fixture accepted by plugin loader");
    fake.version=1;fake.size=offsetof(LP2ModHost,game_version);
    Check(load(&fake)==0,"version 1 host ABI accepted");
    Check(poll()==0&&writes==0,"waits for SteamStub decryption");
    started=true;const uint32_t start=p.setup;
    mapped[start]^=1;Check(poll()==1&&writes==0,"changed engine code fails closed");mapped[start]^=1;
    const auto& direct=directEFMProfiles[exe==11?0:1];
    const unsigned directCount=_countof(direct.sites);
    const unsigned spriteCount=exe==9?_countof(ringSpriteCalls)+_countof(partQuadCalls):0;
    Check(poll()==1&&writes==7+directCount+spriteCount,"palette, RGB and all attached-effect paths installed in fixture");
    if(exe==9) {
        for(uint32_t site:partQuadCalls) {
            int32_t rel=0;std::memcpy(&rel,mapped+site+1,4);
            MEMORY_BASIC_INFORMATION info={};VirtualQuery(mapped+site+5+rel,&info,sizeof(info));
            Check(info.AllocationBase==(actualDll?actualDll:GetModuleHandleW(nullptr)),"loaded plugin owns each oriented quad call target");
        }
    }
    for(uint32_t site:direct.sites) {
        int32_t rel=0;std::memcpy(&rel,mapped+site+1,4);
        MEMORY_BASIC_INFORMATION info={};VirtualQuery(mapped+site+5+rel,&info,sizeof(info));
        Check(info.AllocationBase==(actualDll?actualDll:GetModuleHandleW(nullptr)),"loaded plugin owns each direct EFM matrix call target");
    }
    for(unsigned i=0;i<2;++i) {
        MEMORY_BASIC_INFORMATION info={};VirtualQuery(*reinterpret_cast<void**>(mapped+p.materialSlot[i]),&info,sizeof(info));
        Check(info.AllocationBase==(actualDll?actualDll:GetModuleHandleW(nullptr)),"loaded plugin owns each material bind hook");
    }
    MEMORY_BASIC_INFORMATION effectInfo={};VirtualQuery(*reinterpret_cast<void**>(mapped+p.effectSlot),&effectInfo,sizeof(effectInfo));
    Check(effectInfo.AllocationBase==(actualDll?actualDll:GetModuleHandleW(nullptr)),"loaded plugin owns attached-effect shader hook");
    Check(mapped[p.meshRender]==0xe9&&mapped[p.meshRender+5]==0x90,"rig renderer uses whole six-byte prologue detour");
    int32_t meshRel=0;std::memcpy(&meshRel,mapped+p.meshRender+1,4);
    MEMORY_BASIC_INFORMATION meshInfo={};VirtualQuery(mapped+p.meshRender+5+meshRel,&meshInfo,sizeof(meshInfo));
    Check(meshInfo.AllocationBase==(actualDll?actualDll:GetModuleHandleW(nullptr)),"loaded plugin owns rig detour target");
    if(!actualDll) {
        const auto* bridge=reinterpret_cast<uint8_t*>(meshRenderOriginal);
        Check(!std::memcmp(bridge,"\x55\x8b\xec\x83\xe4\xf0",6)&&bridge[6]==0xe9,"trampoline preserves complete non-relative native instructions");
        int32_t back=0;std::memcpy(&back,bridge+7,4);
        Check(bridge+11+back==mapped+p.meshRender+6,"trampoline resumes after stolen prologue");
        MEMORY_BASIC_INFORMATION bridgeInfo={};VirtualQuery(bridge,&bridgeInfo,sizeof(bridgeInfo));
        Check(bridgeInfo.Protect==PAGE_EXECUTE_READ,"trampoline storage sealed executable and read-only");
    }
    if(!actualDll) {
        Check(CallIs(p.acquireCall,uint32_t(reinterpret_cast<uintptr_t>(AcquireHook)-reinterpret_cast<uintptr_t>(mapped))),"acquire hook target");
        Check(CallIs(p.bindCall,uint32_t(reinterpret_cast<uintptr_t>(BindHook)-reinterpret_cast<uintptr_t>(mapped))),"bind hook target");
        Check(*reinterpret_cast<void**>(mapped+p.globSlot)==reinterpret_cast<void*>(GlobDrawHook),"glob draw hook installed only in selected vtable slot");
    } else {
        for(uint32_t site : {p.acquireCall,p.bindCall}) {
            int32_t rel;std::memcpy(&rel,mapped+site+1,4);
            MEMORY_BASIC_INFORMATION info={};VirtualQuery(mapped+site+5+rel,&info,sizeof(info));
            Check(info.AllocationBase==actualDll,"actual DLL owns hook target");
        }
        MEMORY_BASIC_INFORMATION info={};VirtualQuery(*reinterpret_cast<void**>(mapped+p.globSlot),&info,sizeof(info));
        Check(info.AllocationBase==actualDll,"actual DLL owns glob hook");
    }
    std::memcpy(mapped+start,bytes.data()+sec[0].PointerToRawData+(start-sec[0].VirtualAddress),setupSize);
    writes=0;failOn=2;poll();
    Check(writes==3&&Hash(mapped+start,setupSize)==p.hash,"second hook failure rolls first hook back");
    // A conflicting draw callback disables only RGB; existing palette functionality remains available.
    *reinterpret_cast<uint8_t**>(mapped+p.effectSlot)=mapped+p.effectSetup;
    *reinterpret_cast<uint8_t**>(mapped+p.globSlot)=mapped+p.globDraw;
    for(unsigned i=0;i<2;++i)*reinterpret_cast<uint8_t**>(mapped+p.materialSlot[i])=mapped+p.materialBind[i];
    mapped[p.globDraw]^=1;writes=0;failOn=0;
    Check(poll()==1&&writes==3,"unrecognized glob draw retains palette and attached-effect installation");
    Check(*reinterpret_cast<uint8_t**>(mapped+p.globSlot)==mapped+p.globDraw,"unrecognized glob draw not overwritten");
    mapped[p.globDraw]^=1;
    std::memcpy(mapped+p.meshRender,bytes.data()+sec[0].PointerToRawData+(p.meshRender-sec[0].VirtualAddress),0x6dd);
    for(unsigned failed=3;failed<=5;++failed) {
        std::memcpy(mapped+start,bytes.data()+sec[0].PointerToRawData+(start-sec[0].VirtualAddress),setupSize);
        *reinterpret_cast<uint8_t**>(mapped+p.effectSlot)=mapped+p.effectSetup;
    *reinterpret_cast<uint8_t**>(mapped+p.globSlot)=mapped+p.globDraw;
        for(unsigned i=0;i<2;++i)*reinterpret_cast<uint8_t**>(mapped+p.materialSlot[i])=mapped+p.materialBind[i];
        writes=0;failOn=failed;poll();
        Check(*reinterpret_cast<uint8_t**>(mapped+p.globSlot)==mapped+p.globDraw,"failed RGB install retains native glob draw");
        for(unsigned i=0;i<2;++i)
            Check(*reinterpret_cast<uint8_t**>(mapped+p.materialSlot[i])==mapped+p.materialBind[i],"partial RGB material installation rolled back");
    }
    for(unsigned mode=0;mode<2;++mode) {
        std::memcpy(mapped+start,bytes.data()+sec[0].PointerToRawData+(start-sec[0].VirtualAddress),setupSize);
        *reinterpret_cast<uint8_t**>(mapped+p.effectSlot)=mapped+p.effectSetup;
    *reinterpret_cast<uint8_t**>(mapped+p.globSlot)=mapped+p.globDraw;
        for(unsigned i=0;i<2;++i)*reinterpret_cast<uint8_t**>(mapped+p.materialSlot[i])=mapped+p.materialBind[i];
        if(mode==0)mapped[p.meshRender]^=1;
        writes=0;failOn=mode==1?6:0;poll();
        Check(writes==(mode==0?6u:7u)&&mapped[p.meshRender]!=0xe9,"rig conflict/write failure retains glob RGB and bounce");
        Check(*reinterpret_cast<uint8_t**>(mapped+p.globSlot)!=mapped+p.globDraw,"glob remains hooked after rig failure");
        if(mode==0)mapped[p.meshRender]^=1;
    }
    for(unsigned mode=0;mode<3;++mode) {
        std::memcpy(mapped+start,bytes.data()+sec[0].PointerToRawData+(start-sec[0].VirtualAddress),setupSize);
        std::memcpy(mapped+p.meshRender,bytes.data()+sec[0].PointerToRawData+(p.meshRender-sec[0].VirtualAddress),0x6dd);
        *reinterpret_cast<uint8_t**>(mapped+p.globSlot)=mapped+p.globDraw;
        for(unsigned i=0;i<2;++i)*reinterpret_cast<uint8_t**>(mapped+p.materialSlot[i])=mapped+p.materialBind[i];
        *reinterpret_cast<uint8_t**>(mapped+p.effectSlot)=mapped+p.effectSetup+(mode==1?1:0);
        if(mode==0)mapped[p.effectSetup]^=1;
        writes=0;failOn=mode==2?7:0;poll();
        Check(writes==(mode==2?7u:6u),"effect setup conflict or write failure leaves existing hooks installed");
        Check(*reinterpret_cast<uint8_t**>(mapped+p.effectSlot)==mapped+p.effectSetup+(mode==1?1:0),"unrecognized or failed effect hook is not overwritten");
        if(mode==0)mapped[p.effectSetup]^=1;
    }
    // Exercise direct-hook preflight and every transactional rollback boundary.
    *reinterpret_cast<uint8_t**>(mapped+p.effectSlot)=mapped+p.effectSetup+1;
    for(unsigned mode=0;mode<directCount+3;++mode) {
        std::memcpy(mapped+start,bytes.data()+sec[0].PointerToRawData+(start-sec[0].VirtualAddress),setupSize);
        for(unsigned i=0;i<directCount;++i) {
            const uint32_t site=direct.sites[i],original=i<directMatrixSiteCount?direct.helper:direct.submit;
            const int32_t rel=static_cast<int32_t>(original-site-5);
            mapped[site]=0xe8;std::memcpy(mapped+site+1,&rel,4);
        }
        if(mode==directCount)mapped[direct.helper]^=1;
        if(mode==directCount+1)mapped[direct.sites[directCount-1]]^=1;
        if(mode==directCount+2)mapped[direct.sites[directCount-1]+1]^=1;
        writes=0;failOn=mode<directCount?3+mode:0;
        // Existing RGB and registered-model slots remain hooked, so only the
        // two palette writes precede the direct-matrix install in this retry.
        poll();
        Check(writes==(mode<directCount?3+2*mode:2),"direct EFM preflight and failure rollback write count");
        if(mode==directCount)mapped[direct.helper]^=1;
        if(mode==directCount+1)mapped[direct.sites[directCount-1]]^=1;
        if(mode==directCount+2)mapped[direct.sites[directCount-1]+1]^=1;
        for(unsigned i=0;i<directCount;++i) {
            const uint32_t site=direct.sites[i],original=i<directMatrixSiteCount?direct.helper:direct.submit;
            int32_t rel=0;std::memcpy(&rel,mapped+site+1,4);
            Check(mapped[site]==0xe8&&rel==static_cast<int32_t>(original-site-5),"all direct EFM calls remain native after conflict or failed installation");
        }
    }
    // Per-executable isolation switch disables both new EFM paths on DX11,
    // retaining all six previously working palette/RGB hooks. DX9 stays enabled.
    std::memcpy(mapped+sec[0].VirtualAddress,bytes.data()+sec[0].PointerToRawData,sec[0].SizeOfRawData);
    *reinterpret_cast<uint8_t**>(mapped+p.effectSlot)=mapped+p.effectSetup;
    *reinterpret_cast<uint8_t**>(mapped+p.globSlot)=mapped+p.globDraw;
    for(unsigned i=0;i<2;++i)*reinterpret_cast<uint8_t**>(mapped+p.materialSlot[i])=mapped+p.materialBind[i];
    wchar_t tempRoot[MAX_PATH]={};GetTempPathW(MAX_PATH,tempRoot);
    const auto temp=std::filesystem::path(tempRoot)/(L"LPBounce-isolation-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(exe));
    std::filesystem::create_directory(temp);
    const auto ini=temp/L"LostPlanetBounce.ini";
    {std::ofstream config(ini);config<<"[Bounce]\nAttachedEffectMeshes=1\nAttachedEffectMeshesDX11=0\n";}
    const auto directory=temp.wstring()+L"\\";fake.mod_dir=directory.c_str();writes=0;failOn=0;
    Check(load(&fake)==0&&poll()==1&&writes==(exe==11?6u:7u+directCount+spriteCount),"DX11 attachment isolation retains existing hooks and does not disable DX9 EFM");
    Check(exe!=11||*reinterpret_cast<uint8_t**>(mapped+p.effectSlot)==mapped+p.effectSetup,"DX11 isolation leaves registered EFM vtable native");
    std::filesystem::remove(ini);std::filesystem::remove(temp);
    VirtualFree(mapped,0,MEM_RELEASE);
}
int main(int argc,char** argv) {
    MathTests();HookTests();GlobTests();RigGlowTests();AttachedEffectTests();
    if(argc>=3){FixtureTest(argv[1],11);FixtureTest(argv[2],9);}
    if(argc>=4) {
        actualDll=LoadLibraryA(argv[3]);Check(actualDll!=nullptr,"actual DLL loads");
        auto load=reinterpret_cast<LP2ModLoadFn>(GetProcAddress(actualDll,"lp2mod_load"));
        auto poll=reinterpret_cast<LP2ModPollFn>(GetProcAddress(actualDll,"lp2mod_poll"));
        Check(load&&poll,"undecorated plugin exports resolve");
        FixtureTest(argv[1],11,load,poll);FixtureTest(argv[2],9,load,poll);
        FreeLibrary(actualDll);
    }
    if(argc==5) {
        lpbmusic::Player silentImporter;
        const std::filesystem::path directory(argv[4]);
        Check(silentImporter.Load(directory.c_str()),"actual decoded WAV and beat map load without playing");
        Check(silentImporter.HasTrack(),"imported track ready");
        double phase=0;Check(!silentImporter.Phase(phase),"music clock stays off before user starts playback");
    }
    std::printf("PASS: %d checks; math, x86 hooks, Akrid filtering%s. No game launched.\n",checks,argc>=3?", DX11/DX9 static fixtures":"");
    return 0;
}
