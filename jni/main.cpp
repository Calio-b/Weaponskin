#include <mod/amlmod.h>
#include <android/log.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdint.h>
#include <unistd.h>
#include <atomic>
#include <map>
#include <string>
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

MYMOD(net.weaponskin.sa, WeaponSkin, 1.0, Abang)
#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "WeaponSkin", __VA_ARGS__)
#define BASE "/storage/emulated/0/android_unprotected/data/com.rockstargames.gtasa/files/weaponskin/"

struct RwImage { int flags, width, height, depth, stride; uint8_t* pixels; void* palette; };
struct Weapon { int id; const char* name; };
static const Weapon weapons[] = {
 {331,"brassknuckle"},{333,"golfclub"},{334,"nitestick"},{335,"knifecur"},{336,"bat"},{337,"shovel"},
 {338,"poolcue"},{339,"katana"},{341,"chnsaw"},{346,"colt45"},{347,"silenced"},{348,"desert_eagle"},
 {349,"chromegun"},{350,"sawnoff"},{351,"shotgspa"},{352,"micro_uzi"},{353,"mp5lng"},{355,"ak47"},
 {356,"m4"},{357,"cuntgun"},{358,"sniper"},{359,"rocketla"},{360,"heatseek"},{361,"flame"},
 {362,"minigun"},{372,"tec9"}};

static void* (*FindPlayerPed)(int);
static void* (*ImageCreate)(int,int,int);
static void  (*ImageDestroy)(void*);
static void  (*FindFormat)(void*,int,int*,int*,int*,int*);
static void* (*RasterCreate)(int,int,int,int);
static void* (*SetFromImage)(void*,void*);
static void* (*TextureCreate)(void*);
static void  (*SetTexture)(void*,void*);
static void  (*ForAllAtomics)(void*, void*(*)(void*,void*), void*);
static void  (*ForAllMaterials)(void*, void*(*)(void*,void*), void*);
static void** modelInfos;
static char* rsGlobal;

static std::map<std::string,int> cfg;
static std::map<std::string,void*> cache;
struct Saved { void* clump = nullptr; std::map<void*,void*> orig; int applied = 0; };
static std::map<int,Saved> saved;
static std::atomic<int> currentModel{-1};
static std::atomic<bool> tapped{false};

static void SaveCfg() {
    FILE* f = fopen(BASE "config.ini", "w");
    if(!f) return;
    for(auto& p : cfg) fprintf(f, "%s=%d\n", p.first.c_str(), p.second);
    fclose(f);
}
static void LoadCfg() {
    // tombol: posisi dalam persen layar. skin: 0 = asli, 1-10
    cfg = {{"tombol_x",45},{"tombol_y",0},{"tombol_lebar",10},{"tombol_tinggi",12}};
    for(auto& w : weapons) cfg[w.name] = 0;
    FILE* f = fopen(BASE "config.ini", "r");
    if(!f) { SaveCfg(); return; }
    char line[128], key[64]; int val;
    while(fgets(line, sizeof(line), f))
        if(sscanf(line, " %63[^= ] = %d", key, &val) == 2) cfg[key] = val;
    fclose(f);
}

static std::string SkinPath(const char* name, int n) {
    char p[300];
    snprintf(p, sizeof(p), BASE "%s/%s%02d.png", name, name, n);
    return p;
}
static void* LoadSkin(const std::string& path) {
    auto it = cache.find(path);
    if(it != cache.end()) return it->second;
    int w, h, c;
    uint8_t* px = stbi_load(path.c_str(), &w, &h, &c, 4);
    if(!px) { LOG("gagal baca %s", path.c_str()); return nullptr; }
    void* tex = nullptr;
    RwImage* img = (RwImage*)ImageCreate(w, h, 32);
    if(img) {
        img->pixels = px; img->stride = w * 4;
        int rw, rh, rd, flags;
        FindFormat(img, 4, &rw, &rh, &rd, &flags);
        void* raster = RasterCreate(rw, rh, rd, flags);
        if(raster && SetFromImage(raster, img)) tex = TextureCreate(raster);
        ImageDestroy(img);
    }
    stbi_image_free(px);
    if(tex) { *(uint32_t*)((char*)tex + 96) = 0x1102; cache[path] = tex; }
    return tex;
}

struct Job { Saved* s; void* tex; };
static void* OnMaterial(void* mat, void* data) {
    Job* job = (Job*)data;
    void*& current = *(void**)mat;
    if(!job->s->orig.count(mat)) {
        if(!current) return mat;
        const char* nm = (const char*)current + 32;
        if(strstr(nm, "muzzle") || strstr(nm, "icon")) return mat;
        ++*(int*)((char*)current + 100); // tahan texture asli
        job->s->orig[mat] = current;
    }
    SetTexture(mat, job->tex ? job->tex : job->s->orig[mat]);
    return mat;
}
static void* OnAtomic(void* atomic, void* data) {
    void* geo = *(void**)((char*)atomic + 48);
    if(geo) ForAllMaterials(geo, OnMaterial, data);
    return atomic;
}

static void Update() {
    int model = currentModel;
    bool tap = tapped.exchange(false);
    const char* name = nullptr;
    for(auto& w : weapons) if(w.id == model) name = w.name;
    if(!name) return;

    int& skin = cfg[name];
    if(tap) {
        // pindah ke skin berikutnya yang file-nya ada
        do { skin = (skin + 1) % 11; }
        while(skin && access(SkinPath(name, skin).c_str(), R_OK) != 0);
        SaveCfg();
    }
    void* info = modelInfos[model];
    if(!info) return;
    void* clump = *(void**)((char*)info + 0x28);
    if(!clump) return;
    Saved& s = saved[model];
    if(s.clump != clump) { s = Saved(); s.clump = clump; }
    if(s.applied == skin) return;
    Job job = { &s, skin >= 1 && skin <= 10 ? LoadSkin(SkinPath(name, skin)) : nullptr };
    ForAllAtomics(clump, OnAtomic, &job);
    s.applied = skin;
}

static void (*oProcess)();
static void hProcess() { oProcess(); Update(); }

static void (*oAddWeapon)(void*,int);
static void hAddWeapon(void* ped, int model) {
    oAddWeapon(ped, model);
    if(ped == FindPlayerPed(-1)) currentModel = model;
}
static void (*oRemoveWeapon)(void*,int);
static void hRemoveWeapon(void* ped, int model) {
    oRemoveWeapon(ped, model);
    if(ped == FindPlayerPed(-1) && currentModel == model) currentModel = -1;
}
static void (*oTouch)(int,int,int,int);
static void hTouch(int type, int finger, int x, int y) {
    if(type == 2 && currentModel >= 0) {
        int sw = *(int*)(rsGlobal + 8), sh = *(int*)(rsGlobal + 12);
        int bx = sw * cfg["tombol_x"] / 100, by = sh * cfg["tombol_y"] / 100;
        if(x >= bx && x <= bx + sw * cfg["tombol_lebar"] / 100 &&
           y >= by && y <= by + sh * cfg["tombol_tinggi"] / 100) tapped = true;
    }
    oTouch(type, finger, x, y);
}

ON_MOD_LOAD() {
    void* h = aml->GetLibHandle("libGTASA.so");
    if(!h) return;
    bool ok = true;
    auto sym = [&](const char* n) {
        void* p = (void*)aml->GetSym(h, n);
        if(!p) { LOG("simbol hilang: %s", n); ok = false; }
        return p;
    };
#define GET(var, n) *(void**)&var = sym(n)
    GET(FindPlayerPed, "_Z13FindPlayerPedi");
    GET(ImageCreate, "_Z13RwImageCreateiii");
    GET(ImageDestroy, "_Z14RwImageDestroyP7RwImage");
    GET(FindFormat, "_Z23RwImageFindRasterFormatP7RwImageiPiS1_S1_S1_");
    GET(RasterCreate, "_Z14RwRasterCreateiiii");
    GET(SetFromImage, "_Z20RwRasterSetFromImageP8RwRasterP7RwImage");
    GET(TextureCreate, "_Z15RwTextureCreateP8RwRaster");
    GET(SetTexture, "_Z20RpMaterialSetTextureP10RpMaterialP9RwTexture");
    GET(ForAllAtomics, "_Z19RpClumpForAllAtomicsP7RpClumpPFP8RpAtomicS2_PvES3_");
    GET(ForAllMaterials, "_Z25RpGeometryForAllMaterialsP10RpGeometryPFP10RpMaterialS2_PvES3_");
    GET(modelInfos, "_ZN10CModelInfo16ms_modelInfoPtrsE");
    GET(rsGlobal, "RsGlobal");
    void* process = sym("_ZN5CGame7ProcessEv");
    void* add = sym("_ZN4CPed14AddWeaponModelEi");
    void* rem = sym("_ZN4CPed17RemoveWeaponModelEi");
    void* touch = sym("_Z14AND_TouchEventiiii");
    if(!ok) return;
    LoadCfg();
    aml->Hook(process, (void*)hProcess, (void**)&oProcess);
    aml->Hook(add, (void*)hAddWeapon, (void**)&oAddWeapon);
    aml->Hook(rem, (void*)hRemoveWeapon, (void**)&oRemoveWeapon);
    aml->Hook(touch, (void*)hTouch, (void**)&oTouch);
    LOG("aktif");
}
