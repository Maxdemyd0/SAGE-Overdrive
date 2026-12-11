#include "../ra3_stable_install.h"
#include <iostream>
using namespace stable_ra3;

static void check(bool ok, const char* why) { if (!ok) throw std::runtime_error(why); }
static void put(const fs::path& path, const char* data) {
    std::ofstream file(path, std::ios::binary);
    file.exceptions(std::ios::badbit | std::ios::failbit);
    file << data;
}
static std::string read(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    check(bool(f), "read failed");
    return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
}

int wmain(int argc, wchar_t** argv) {
    wchar_t dir[MAX_PATH]{}, name[MAX_PATH]{};
    if (argc!=2 || !GetTempPathW(MAX_PATH,dir) || !GetTempFileNameW(dir,L"sgt",0,name)) return 1;
    fs::path root(name);
    fs::remove(root);
    fs::create_directory(root);
    try {
        auto bundle=root/L"bundle", game=root/L"Data", desktop=root/L"profile"/L"Desktop";
        fs::create_directory(bundle); fs::create_directory(game);
        auto ini=desktop/L"overdrive.ini";
        auto run=[&]{return install(bundle,game,[&]{return applyProfile(desktop);});};
        put(bundle/L"d3d9.dll","stable d3d"); put(bundle/L"d3dx9_29.dll","stable d3dx");
        check(run().empty(),"fresh install produced a backup");
        check(sameContents(ini,argv[1]),"installed profile differs from the embedded source");
        check(GetPrivateProfileIntW(L"patch",L"fps_preset",0,ini.c_str())==60 &&
              GetPrivateProfileIntW(L"patch",L"ra3_experimental_dual_clock_15hz",0,ini.c_str())==1,"profile lookup failed");
        put(ini,"original settings");
        auto first=run();
        check(read(first)=="original settings","existing profile backup missing");
        check(run().empty(),"identical reinstall created backup");
        put(ini,"later custom settings");
        auto second=run();
        check(first!=second && read(second)=="later custom settings" && read(first)=="original settings","backup collision");
        fs::remove(bundle/L"d3dx9_29.dll");
        put(game/L"d3d9.dll","previous proxy");
        put(ini,"keep these settings");
        bool failed=false;
        try {run();} catch(const std::exception&){failed=true;}
        check(failed && read(game/L"d3d9.dll")=="previous proxy" && read(ini)=="keep these settings","incomplete bundle modified install");
        put(bundle/L"d3dx9_29.dll","stable d3dx");
        fs::remove(game/L"d3dx9_29.dll");
        HANDLE lock=CreateFileW(ini.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
        check(lock!=INVALID_HANDLE_VALUE,"profile lock failed");
        failed=false;
        try {run();} catch(const std::exception&){failed=true;}
        CloseHandle(lock);
        check(failed && read(ini)=="keep these settings" && read(game/L"d3d9.dll")=="previous proxy" &&
              !fs::exists(game/L"d3dx9_29.dll"),"failed profile activation did not roll back DLLs");
        fs::remove_all(root);
        return 0;
    } catch(const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
