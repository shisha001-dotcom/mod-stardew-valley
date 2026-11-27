// SDV Mod Manager - trinh quan ly mod thay the file (LayeredFS) cho Stardew Valley tren Switch
#include <switch.h>
#include <dirent.h>
#include <sys/stat.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <vector>

static const char* TITLE_ID   = "0100E65002BB8000";
static const char* CFG_DIR    = "sdmc:/switch/sdv_modmanager";
static const char* MODS_DIR   = "sdmc:/switch/sdv_modmanager/mods";
static const char* ENABLED_F  = "sdmc:/switch/sdv_modmanager/enabled.txt";
static const char* MANIFEST_F = "sdmc:/switch/sdv_modmanager/manifest.txt";

using std::string;
using std::vector;

struct Mod {
    string name, root;           // root = thu muc chua "Content/"
    vector<string> files;        // duong dan tuong doi (dung '/')
    bool valid = false, enabled = false;
    size_t overridden = 0;       // so file bi mod sau de len
    size_t overrides = 0;        // so file de len mod truoc
};

static string romfsDir() { return string("sdmc:/atmosphere/contents/") + TITLE_ID + "/romfs"; }
static bool isDir(const string& p) { struct stat s; return stat(p.c_str(), &s) == 0 && S_ISDIR(s.st_mode); }

static void mkdirs(const string& path) {
    for (size_t i = 0; i < path.size(); i++) {
        if (path[i] == '/' && i > 6) mkdir(path.substr(0, i).c_str(), 0777);
    }
    mkdir(path.c_str(), 0777);
}

static vector<string> readLines(const string& p) {
    vector<string> out; std::ifstream f(p); string l;
    while (std::getline(f, l)) {
        if (!l.empty() && l.back() == '\r') l.pop_back();
        if (!l.empty()) out.push_back(l);
    }
    return out;
}
static void writeLines(const string& p, const vector<string>& v) {
    std::ofstream f(p, std::ios::trunc);
    for (auto& l : v) f << l << "\n";
}

static void listFiles(const string& base, const string& rel, vector<string>& out) {
    DIR* d = opendir((rel.empty() ? base : base + "/" + rel).c_str());
    if (!d) return;
    while (dirent* e = readdir(d)) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        string r = rel.empty() ? e->d_name : rel + "/" + e->d_name;
        if (isDir(base + "/" + r)) listFiles(base, r, out);
        else out.push_back(r);
    }
    closedir(d);
}

static bool copyFile(const string& src, const string& dst) {
    FILE* in = fopen(src.c_str(), "rb");
    if (!in) return false;
    size_t slash = dst.find_last_of('/');
    if (slash != string::npos) mkdirs(dst.substr(0, slash));
    FILE* out = fopen(dst.c_str(), "wb");
    if (!out) { fclose(in); return false; }
    static char buf[1 << 16];
    size_t n; bool ok = true;
    while ((n = fread(buf, 1, sizeof buf, in)) > 0)
        if (fwrite(buf, 1, n, out) != n) { ok = false; break; }
    fclose(in);
    if (fclose(out) != 0) ok = false;
    return ok;
}

static void computeConflicts(vector<Mod>& mods) {
    for (auto& m : mods) { m.overridden = m.overrides = 0; }
    std::map<string, size_t> owner;   // file -> chi so mod cuoi cung de len
    for (size_t i = 0; i < mods.size(); i++) {
        if (!mods[i].enabled) continue;
        for (auto& f : mods[i].files) {
            auto it = owner.find(f);
            if (it != owner.end()) { mods[it->second].overridden++; mods[i].overrides++; }
            owner[f] = i;
        }
    }
}

static vector<Mod> scanMods() {
    vector<Mod> mods;
    mkdirs(MODS_DIR);
    std::set<string> en; for (auto& l : readLines(ENABLED_F)) en.insert(l);
    DIR* d = opendir(MODS_DIR);
    if (d) {
        while (dirent* e = readdir(d)) {
            if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
            string p = string(MODS_DIR) + "/" + e->d_name;
            if (!isDir(p)) continue;
            Mod m; m.name = e->d_name;
            if (isDir(p + "/romfs/Content")) m.root = p + "/romfs";
            else if (isDir(p + "/Content"))  m.root = p;
            if (!m.root.empty()) { m.valid = true; listFiles(m.root, "", m.files); }
            m.enabled = m.valid && en.count(m.name);
            mods.push_back(std::move(m));
        }
        closedir(d);
    }
    std::sort(mods.begin(), mods.end(), [](const Mod& a, const Mod& b) { return a.name < b.name; });
    computeConflicts(mods);
    return mods;
}

static void removeInstalled() {
    string root = romfsDir();
    vector<string> dirs;
    for (auto& l : readLines(MANIFEST_F)) {
        remove((root + "/" + l).c_str());
        for (size_t p = l.find_last_of('/'); p != string::npos; p = l.find_last_of('/', p - 1)) {
            dirs.push_back(l.substr(0, p));
            if (p == 0) break;
        }
    }
    std::sort(dirs.begin(), dirs.end(), [](const string& a, const string& b) { return a.size() > b.size(); });
    for (auto& d : dirs) rmdir((root + "/" + d).c_str());   // chi xoa duoc thu muc rong
    remove(MANIFEST_F);
}

static bool saveEnabled(const vector<Mod>& mods) {
    vector<string> v; for (auto& m : mods) if (m.enabled) v.push_back(m.name);
    writeLines(ENABLED_F, v); return true;
}

static size_t applyMods(const vector<Mod>& mods, size_t& failed) {
    removeInstalled();
    failed = 0;
    string root = romfsDir();
    vector<string> manifest; std::set<string> seen;
    for (auto& m : mods) {
        if (!m.enabled) continue;
        for (auto& f : m.files) {
            if (copyFile(m.root + "/" + f, root + "/" + f)) {
                if (seen.insert(f).second) manifest.push_back(f);
            } else failed++;
        }
    }
    writeLines(MANIFEST_F, manifest);
    saveEnabled(mods);
    return manifest.size();
}

int main(int, char**) {
    consoleInit(NULL);
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    PadState pad; padInitializeDefault(&pad);
    mkdirs(CFG_DIR);

    vector<Mod> mods = scanMods();
    size_t cursor = 0; bool dirty = false, confirmClear = false;
    string status = "San sang.";
    const size_t PAGE = 22;

    while (appletMainLoop()) {
        padUpdate(&pad);
        u64 down = padGetButtonsDown(&pad);
        if (down & HidNpadButton_Plus) break;

        if (confirmClear) {
            if (down & HidNpadButton_A) {
                removeInstalled();
                for (auto& m : mods) m.enabled = false;
                saveEnabled(mods); computeConflicts(mods);
                dirty = false; status = "Da go toan bo mod, tro ve ban goc.";
                confirmClear = false;
            } else if (down & HidNpadButton_B) { confirmClear = false; status = "Da huy."; }
        } else {
            if (!mods.empty()) {
                if ((down & HidNpadButton_Down) && cursor + 1 < mods.size()) cursor++;
                if ((down & HidNpadButton_Up) && cursor > 0) cursor--;
                if (down & HidNpadButton_Right) cursor = std::min(mods.size() - 1, cursor + PAGE);
                if (down & HidNpadButton_Left) cursor = cursor > PAGE ? cursor - PAGE : 0;
                if (down & HidNpadButton_A) {
                    Mod& m = mods[cursor];
                    if (m.valid) { m.enabled = !m.enabled; dirty = true; computeConflicts(mods); status = "Da doi trang thai (chua Apply)."; }
                    else status = "Mod khong hop le: thieu Content/.";
                }
                if (down & HidNpadButton_L) { for (auto& m : mods) m.enabled = m.valid; dirty = true; computeConflicts(mods); status = "Bat tat ca (chua Apply)."; }
                if (down & HidNpadButton_R) { for (auto& m : mods) m.enabled = false; dirty = true; computeConflicts(mods); status = "Tat tat ca (chua Apply)."; }
            }
            if (down & HidNpadButton_Y) {
                status = "Dang ap dung..."; consoleUpdate(NULL);
                size_t failed; size_t n = applyMods(mods, failed);
                dirty = false;
                status = "Xong! Da chep " + std::to_string(n) + " file." +
                         (failed ? " LOI: " + std::to_string(failed) + " file khong chep duoc!" : "") +
                         " Hay dong han game roi mo lai.";
            }
            if (down & HidNpadButton_X) { mods = scanMods(); cursor = 0; dirty = false; status = "Da quet lai."; }
            if (down & HidNpadButton_Minus) { confirmClear = true; status = "Go TOAN BO mod da cai? A: dong y, B: huy."; }
        }

        consoleClear();
        printf("== SDV Mod Manager (LayeredFS) ==\n");
        printf("Title ID: %s\n", TITLE_ID);
        printf("Mods: %s\n", MODS_DIR);
        if (!isDir(string("sdmc:/atmosphere/contents/") + TITLE_ID))
            printf("(Chua co thu muc contents cua game - se tu tao khi Apply)\n");
        printf("\n");

        if (mods.empty()) {
            printf("Khong co mod. Bo thu muc mod vao duong dan tren roi bam X.\n");
        } else {
            size_t start = (cursor / PAGE) * PAGE;
            for (size_t i = start; i < mods.size() && i < start + PAGE; i++) {
                const Mod& m = mods[i];
                printf("%s [%c] %.46s", i == cursor ? ">" : " ",
                       !m.valid ? '!' : (m.enabled ? 'X' : ' '), m.name.c_str());
                if (!m.valid) printf("  (khong hop le)");
                else {
                    printf("  %zu file", m.files.size());
                    if (m.enabled && m.overridden) printf("  [bi de %zu]", m.overridden);
                }
                printf("\n");
            }
            printf("\nTrang %zu/%zu\n", cursor / PAGE + 1, (mods.size() - 1) / PAGE + 1);
        }
        printf("\n%s%s\n", dirty ? "* Co thay doi chua Apply\n" : "", status.c_str());
        printf("\nLen/Xuong: chon | Trai/Phai: doi trang | A: bat/tat\n");
        printf("Y: Apply | X: quet lai | L: bat het | R: tat het | -: go sach | +: thoat\n");
        printf("Mod xep theo ten; mod o duoi de len file trung cua mod o tren.\n");
        consoleUpdate(NULL);
    }
    consoleExit(NULL);
    return 0;
}
