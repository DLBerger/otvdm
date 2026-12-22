#pragma once

#include <string>
#include <utility>
#include <vector>

struct IniSectionOverrides {
    std::string section;
    std::vector<std::pair<std::string, std::string>> entries;
};

struct RecordedStep {
    enum class Type {
        WaitWindow,
        SetText,
        SetCheck,
        SelectItem,
        ClickButton,
        ClickRelative,
        SendKeys
    };

    Type type = Type::WaitWindow;
    std::string title;
    std::string className;
    int timeoutMs = 30000;
    int controlId = 0;
    int childIndex = -1;
    std::string caption;
    std::string text;
    bool isMasked = false;
    bool checked = false;
    std::string itemText;
    int index = -1;
    double xPercent = 0.0;
    double yPercent = 0.0;
    std::string button = "left";
    std::string keys;
};

struct AppInstallPlan {
    std::string name;
    std::string sourceType = "exe"; // "exe", "iso", or "otvdm"
    std::string otvdmPath;
    std::string isoPath;
    std::string isoMode = "mount";  // "mount" or "copy"
    std::string isoCopyDir;
    bool cleanupIsoCopy = true;     // "Temporary" checkbox (checked by default)
    bool useAutorun = true;
    std::string exePath;
    std::string exeArgs;
    std::string targetDir;
    bool is32BitWith16BitInstaller = false;
    std::string postInstallExe;       // Optional program to run once elevated after install (absolute or relative to targetDir)
    std::string postInstallArgs;      // Optional command-line arguments (e.g. /RegServer)
    bool postInstallAutoClose = false;// Auto-close window after startup initialization
    std::string postInstallScript;    // Optional .bat/.cmd/.ps1 script to run elevated after install
    bool postInstallScriptShowConsole = false;
    std::string preUninstallScript;   // Optional .bat/.cmd/.ps1 script copied to appDir as otvdm-pre-uninstall.<ext>
    bool preUninstallScriptShowConsole = false;
    std::vector<IniSectionOverrides> perAppIniOverrides;
    std::vector<RecordedStep> steps;
    bool useRelativePath = false;   // Transient UI flag when adding .otvdm before root is saved
};

struct OtvdmInstallPlan {
    std::string action = "install"; // "install", "upgrade", or "skip"
    std::string installDir;
    bool hideConsole = true;
    bool mergeIni = true;
    bool preserveWindows = true;
    bool createShortcuts = true;
    bool associateHlp = true;
};

struct OtvdmPlan {
    int schemaVersion = 1;
    OtvdmInstallPlan otvdm;
    std::vector<IniSectionOverrides> mainIniOverrides;
    std::vector<AppInstallPlan> applications;
};

std::string SerializeOtvdmPlan(const OtvdmPlan& plan);
bool DeserializeOtvdmPlan(const std::string& jsonText, OtvdmPlan& outPlan, std::string& errorOut);

bool SaveOtvdmPlanFile(const std::wstring& path, const OtvdmPlan& plan, std::string& errorOut);
bool LoadOtvdmPlanFile(const std::wstring& path, OtvdmPlan& outPlan, std::string& errorOut);

// Serializes IniSectionOverrides into standard INI text suitable for MergeOtvdmIniContent.
std::string IniOverridesToIniText(const std::vector<IniSectionOverrides>& overrides);

// Relative/suffix-stripping path helpers for nested .otvdm files and exe/iso sources.
bool IsRelativeOtvdmPath(const std::wstring& p);
std::wstring MakeRelativeOtvdmPath(const std::wstring& baseDir, const std::wstring& fullPath);
std::wstring ResolvePathRelativeToOtvdmDir(const std::wstring& otvdmDir, const std::wstring& storedPath);
