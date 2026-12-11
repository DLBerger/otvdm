#include "ini_model.h"
#include "ini_merge.h"

#include <algorithm>
#include <cctype>
#include <climits>
#include <sstream>

namespace {

std::string Trim(const std::string& s) {
    size_t start = 0;
    while (start < s.size() && (s[start] == ' ' || s[start] == '\t' || s[start] == '\r' || s[start] == '\n')) {
        ++start;
    }
    size_t end = s.size();
    while (end > start && (s[end - 1] == ' ' || s[end - 1] == '\t' || s[end - 1] == '\r' || s[end - 1] == '\n')) {
        --end;
    }
    return s.substr(start, end - start);
}

std::string ToLower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

IniSectionOverrides* FindSection(std::vector<IniSectionOverrides>& list, const std::string& name) {
    std::string target = ToLower(name);
    for (auto& s : list) {
        if (ToLower(s.section) == target) return &s;
    }
    return nullptr;
}

} // namespace

const std::vector<IniOptionDef>& GetOtvdmIniSchema() {
    static const std::vector<IniOptionDef> schema = {
        // Display & Windowing
        {"EnableVisualStyle", IniCategory::Display, IniValueKind::Bool01, IniPathHint::None, "0",
         "Enable visual style (Windows modern common controls theming).\r\n"
         "Default: 0 (disabled). Setting this to 1 will significantly affect compatibility with older Win16 apps.",
         {"0", "1"}, {"0 - Disabled (default)", "1 - Enabled"}},

        {"DisableAero", IniCategory::Display, IniValueKind::Bool01, IniPathHint::None, "1",
         "Disable window theme / DWM Aero styling on 16-bit windows.\r\n"
         "Default: 1 (disabled). Setting this to 0 may affect compatibility a bit.",
         {"0", "1"}, {"0 - Allow window theme", "1 - Disable window theme (default)"}},

        {"FixScreenSize", IniCategory::Display, IniValueKind::Bool01, IniPathHint::None, "0",
         "Fix the reported screen size to account for the Windows taskbar.\r\n"
         "Default: 0.",
         {"0", "1"}, {"0 - Disabled (default)", "1 - Enabled"}},

        {"WindowMode", IniCategory::Display, IniValueKind::Enum, IniPathHint::None, "default",
         "Control how application main windows are opened (can also be overridden via OTVDM_WINDOWMODE).\r\n"
         "default: Use host/app preferred method | normal: Normal window | minimized / maximized / fullscreen / minnoactive / noactive.",
         {"default", "normal", "minimized", "maximized", "fullscreen", "minnoactive", "noactive"},
         {"default - Preferred method", "normal - Normal window", "minimized - Minimized",
          "maximized - Maximized", "fullscreen - Borderless full-screen",
          "minnoactive - Minimized (no focus)", "noactive - Normal (no focus)"}},

        {"AdjustDPI", IniCategory::Display, IniValueKind::Int, IniPathHint::None, "",
         "Override DPI reported to Win16 programs (for example 96 or 120).\r\n"
         "Helpful for Visual Basic apps that overflow on high-DPI displays or when text is too small.",
         {}, {}, false, 0, INT_MAX},

        {"DWMDesktopDCFix", IniCategory::Display, IniValueKind::Bool01, IniPathHint::None, "0",
         "Improve XOR composition on DWM desktop DCs.\r\n"
         "Default: 0.",
         {"0", "1"}, {"0 - Disabled (default)", "1 - Enabled"}},

        {"DWMDesktopDCFixBackgroundColorR", IniCategory::Display, IniValueKind::Int, IniPathHint::None, "254",
         "Red channel (0-255) used by DWMDesktopDCFix. Default: 254.", {}, {}, false, 0, 255},
        {"DWMDesktopDCFixBackgroundColorG", IniCategory::Display, IniValueKind::Int, IniPathHint::None, "254",
         "Green channel (0-255) used by DWMDesktopDCFix. Default: 254.", {}, {}, false, 0, 255},
        {"DWMDesktopDCFixBackgroundColorB", IniCategory::Display, IniValueKind::Int, IniPathHint::None, "254",
         "Blue channel (0-255) used by DWMDesktopDCFix. Default: 254.", {}, {}, false, 0, 255},

        {"ForceFontQuality", IniCategory::Display, IniValueKind::Enum, IniPathHint::None, "-1",
         "Tweak rendering of TrueType fonts.\r\n"
         "-1: No forced quality (default) | 0: Default | 1: Draft | 2: Proof | 3: Non-antialiased | 4: Antialiased | 5: ClearType.",
         {"-1", "0", "1", "2", "3", "4", "5"},
         {"-1 - No forced quality (default)", "0 - Default", "1 - Draft", "2 - Proof",
          "3 - Non-antialiased", "4 - Antialiased", "5 - ClearType"}},

        {"EnableFontAntialias", IniCategory::Display, IniValueKind::Bool01, IniPathHint::None, "0",
         "Legacy font antialias toggle. Setting to 1 is equivalent to ForceFontQuality=3.\r\n"
         "Default: 0.",
         {"0", "1"}, {"0 - Disabled (default)", "1 - Enabled (ForceFontQuality=3)"}},

        {"DIBPalette", IniCategory::Display, IniValueKind::Bool01, IniPathHint::None, "0",
         "Emulate 8bpp (256-color) palette mode using DIBs.\r\n"
         "Default: 0.",
         {"0", "1"}, {"0 - Disabled (default)", "1 - Enabled"}},

        // VM & CPU
        {"vm", IniCategory::VmCpu, IniValueKind::Enum, IniPathHint::None, "vm86.dll",
         "Select the 16-bit CPU/VM backend DLL:\r\n"
         "- vm86.dll: Software x86 emulator (slowest, most compatible & stable, default)\r\n"
         "- haxmvm.dll: Intel HAXM hypervisor (requires Intel HAXM driver)\r\n"
         "- gvm.dll: Google Android Emulator Hypervisor (AMD & Intel)\r\n"
         "- whpxvm.dll: Windows Hypervisor Platform (most stable hypervisor; requires WinHvPlatform32 DLL).",
         {"vm86.dll", "haxmvm.dll", "gvm.dll", "whpxvm.dll"},
         {"vm86.dll - Software emulator (most compatible)", "haxmvm.dll - Intel HAXM hypervisor",
          "gvm.dll - GVM hypervisor", "whpxvm.dll - Windows Hypervisor Platform"}},

        {"ForceSingleProcessor", IniCategory::VmCpu, IniValueKind::Bool01, IniPathHint::None, "0",
         "Force OTVDM onto a single CPU core. Programs requiring tight sync between processes can be more reliable.\r\n"
         "Default: 0.",
         {"0", "1"}, {"0 - Disabled (default)", "1 - Force single CPU core"}},

        {"PeekMessageSleep", IniCategory::VmCpu, IniValueKind::Int, IniPathHint::None, "0",
         "Sleep extra milliseconds in PeekMessage for apps that poll the message queue in a tight 100% CPU loop (e.g. 5).\r\n"
         "Default: 0.", {}, {}, false, 0, INT_MAX},

        {"VDMDOSVER", IniCategory::VmCpu, IniValueKind::String, IniPathHint::None, "8.0",
         "Reported MS-DOS version returned to 16-bit/DOS apps (e.g. 6.22 or 8.0).\r\n"
         "Default: 8.0.", {}, {}},

        {"WINVER", IniCategory::VmCpu, IniValueKind::String, IniPathHint::None, "3.95",
         "Reported Windows version returned to Win16 apps (e.g. 3.1 or 3.95).\r\n"
         "Default: 3.95.", {}, {}},

        {"IAmNotNT", IniCategory::VmCpu, IniValueKind::Bool01, IniPathHint::None, "0",
         "Do not report running under Windows NT (some Win16 apps/installers refuse to run on NT).\r\n"
         "Default: 0 (report Windows NT).",
         {"0", "1"}, {"0 - Report Windows NT (default)", "1 - Hide Windows NT"}},

        // Directories & Redirection
        {"WINDIR", IniCategory::Directories, IniValueKind::String, IniPathHint::Directory, "WINDOWS",
         "Path to the redirected Windows directory (relative paths resolve relative to otvdm.ini).\r\n"
         "Missing directories and required SYSTEM / SYSTEM32 subdirectories are created automatically. Default: WINDOWS.",
         {}, {}},

        {"INIDir", IniCategory::Directories, IniValueKind::String, IniPathHint::Directory, "WINDOWS",
         "Path to redirected Win16 .ini files (win.ini, system.ini, app .ini files).\r\n"
         "Relative paths resolve relative to otvdm.ini. Default: WINDOWS.",
         {}, {}},

        {"EnableRegistryRedirection", IniCategory::Directories, IniValueKind::Bool01, IniPathHint::None, "0",
         "Redirect Win16 registry operations under HKCU\\Software\\otvdm\\HKEY_* instead of the real registry.\r\n"
         "Default: 0.",
         {"0", "1"}, {"0 - Disabled (default)", "1 - Redirect under HKCU\\Software\\otvdm"}},

        {"SeparateTaskbar", IniCategory::Directories, IniValueKind::Enum, IniPathHint::None, "2",
         "Control how taskbar icons are grouped among 16-bit programs.\r\n"
         "0: Don't separate | 1: Separate per otvdm.exe process | 2: Separate per app (default).",
         {"0", "1", "2"},
         {"0 - Don't separate", "1 - Separate per otvdm.exe process", "2 - Separate per app (default)"}},

        {"SeparateWOWVDM", IniCategory::Directories, IniValueKind::Bool01, IniPathHint::None, "1",
         "Run 16-bit applications in separate WOW VDM instances.\r\n"
         "Default: 1.",
         {"0", "1"}, {"0 - Shared VDM", "1 - Separate VDM (default)"}},

        {"EnvironmentVariableLimitation", IniCategory::Directories, IniValueKind::Bool01, IniPathHint::None, "1",
         "Limit environment variable string lengths so legacy Win16 apps don't overflow small buffers.\r\n"
         "Default: 1.",
         {"0", "1"}, {"0 - Unlimited", "1 - Limit length (default)"}},

        // Fonts & Compatibility
        {"EnumFontLimitation", IniCategory::FontsCompat, IniValueKind::Bool01, IniPathHint::None, "0",
         "Limit the number of enumerated fonts (some old programs crash when too many fonts are installed).\r\n"
         "Uses the [EnumFontLimitation] section when enabled. Default: 0.",
         {"0", "1"}, {"0 - Disabled (default)", "1 - Limit fonts"}},

        {"ElevationShim", IniCategory::FontsCompat, IniValueKind::String, IniPathHint::File, "",
         "Run a compatibility shim for elevated processes (requires full path if not in %PATH%).\r\n"
         "Example: isfixload.exe (shims InstallShield HWND_BROADCAST hangs).",
         {}, {}},

        {"dosemu", IniCategory::FontsCompat, IniValueKind::String, IniPathHint::File, "",
         "Application used to launch MS-DOS programs (e.g. msdos.exe or dosbox).\r\n"
         "Default: otvdm.exe.",
         {}, {}},

        // Debug & ISO
        {"WineDebug", IniCategory::DebugIso, IniValueKind::String, IniPathHint::None, "",
         "Wine debug channel specification (equivalent to WINEDEBUG).\r\n"
         "Example: +all,warn-heap or -all. Can be overridden with OTVDM_WINEDEBUG or -winedebug=<spec>.",
         {}, {}},

        {"WINEDEBUG_LOG", IniCategory::DebugIso, IniValueKind::String, IniPathHint::File, "",
         "Redirect Wine/OTVDM debug output (stderr) to a log file instead of the console.\r\n"
         "Relative paths resolve relative to otvdm.ini. Default: empty (stderr).",
         {}, {}},

        {"ISO", IniCategory::DebugIso, IniValueKind::String, IniPathHint::File, "",
         "Mount one or more ISO images (up to 25) in order before running the target executable.\r\n"
         "Can be specified multiple times in otvdm.ini (e.g. ISO=disc1.iso,E and ISO=disc2.iso,F).",
         {}, {}, true},

        {"UnmountISO", IniCategory::DebugIso, IniValueKind::Bool01, IniPathHint::None, "1",
         "Automatically unmount ISOs mounted by OTVDM when the program exits.\r\n"
         "Default: 1.",
         {"0", "1"}, {"0 - Keep mounted", "1 - Unmount on exit (default)"}},

        {"NOTEPAD.EXE", IniCategory::WinDirPrograms, IniValueKind::String, IniPathHint::File, "%SystemRoot%\\notepad.exe",
         "Target executable when a 16-bit app launches a missing NOTEPAD.EXE from redirected WINDIR."},
        {"WRITE.EXE", IniCategory::WinDirPrograms, IniValueKind::String, IniPathHint::File, "%SystemRoot%\\notepad.exe",
         "Target executable when a 16-bit app launches a missing WRITE.EXE from redirected WINDIR."},
        {"PBRUSH.EXE", IniCategory::WinDirPrograms, IniValueKind::String, IniPathHint::File, "%SystemRoot%\\System32\\mspaint.exe",
         "Target executable when a 16-bit app launches a missing PBRUSH.EXE from redirected WINDIR."},
        {"WINHELP.EXE", IniCategory::WinDirPrograms, IniValueKind::String, IniPathHint::File, "winhlp32.exe",
         "Target executable when a 16-bit app launches a missing WINHELP.EXE from redirected WINDIR (relative to OTVDM folder)."},
    };
    return schema;
}

const char* GetIniSectionForCategory(IniCategory cat) {
    return (cat == IniCategory::WinDirPrograms)
               ? otvdm_const::kIniSectionWinDirPrograms
               : otvdm_const::kIniSectionOtvdm;
}

std::vector<IniSectionOverrides> ExtractIniOverridesFromContent(const std::string& iniContent) {
    std::vector<IniSectionOverrides> result;
    std::string currentSection;

    std::istringstream iss(iniContent);
    std::string line;
    while (std::getline(iss, line)) {
        std::string t = Trim(line);
        if (t.empty() || t[0] == ';' || t[0] == '#') continue;

        if (t.size() >= 2 && t.front() == '[' && t.back() == ']') {
            currentSection = Trim(t.substr(1, t.size() - 2));
            if (!currentSection.empty() && !FindSection(result, currentSection)) {
                result.push_back({currentSection, {}});
            }
            continue;
        }

        size_t eq = t.find('=');
        if (eq == std::string::npos || eq == 0) continue;
        std::string key = Trim(t.substr(0, eq));
        std::string val = t.substr(eq + 1);
        if (key.empty() || currentSection.empty()) continue;

        IniSectionOverrides* sec = FindSection(result, currentSection);
        if (!sec) {
            result.push_back({currentSection, {}});
            sec = &result.back();
        }
        std::string keyLower = ToLower(key);
        bool exists = false;
        for (const auto& kv : sec->entries) {
            if (ToLower(kv.first) == keyLower) {
                exists = true;
                break;
            }
        }
        if (!exists) {
            sec->entries.emplace_back(key, val);
        }
    }
    return result;
}

std::string ApplyIniOverridesToTemplate(const std::vector<IniSectionOverrides>& overrides,
                                        const std::string& templateIniContent) {
    std::string overridesIni = IniOverridesToIniText(overrides);
    return MergeOtvdmIniContent(overridesIni, templateIniContent, nullptr);
}
