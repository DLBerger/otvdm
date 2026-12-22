#pragma once

#include "playback_file.h"
#include "registry.h"

#include <atomic>
#include <functional>
#include <string>
#include <vector>

struct InstallOptions {
    std::wstring installDir;
    bool hideConsole = true;
    bool mergeIni = true;
    bool preserveWindows = true;
    bool createShortcuts = true;
    bool associateHlp = true;
    std::wstring explicitOldIni;
    std::vector<IniSectionOverrides> mainIniOverrides;
};

struct UninstallOptions {
    std::wstring installDir;
    bool deleteFiles = true;
};

using EngineLogCallback = std::function<void(const std::wstring&)>;
using EngineProgressCallback = std::function<void(int percent)>;

std::wstring Utf8ToWide(const std::string& s);
std::string WideToUtf8(const std::wstring& w);

std::wstring GetSelfExePath();
std::wstring GetDefaultOtvdmInstallDir();
std::wstring SuggestIsoCopyDir(const std::wstring& otvdmInstallDir, const std::wstring& appName);

// Reads the template otvdm.ini from an existing install or staged payload.
bool LoadTemplateOtvdmIni(std::string& outContent);

// Ensures [otvdm] WINDIR=%SystemRoot%, INIDir=%SystemRoot%, and EnableRegistryRedirection=0
// are present in overrides (used for 32-bit apps with a 16-bit installer).
void EnsureWinDirEnvFor32BitApp(std::vector<IniSectionOverrides>& overrides);

// Writes a per-application otvdm.ini into targetAppDir using overrides merged
// onto otvdmDir\otvdm.ini (or the built-in template if missing).
bool WritePerAppOtvdmIni(const std::wstring& otvdmDir,
                         const std::wstring& targetAppDir,
                         const std::vector<IniSectionOverrides>& overrides,
                         std::wstring& outIniPath,
                         std::wstring& errorOut);

// RAII helper that writes a temporary per-application otvdm.ini before
// launching a 16-bit installer, sets OTVDM_INI in the environment, and
// provides the -ini=<file> CLI argument. Cleans up on scope exit.
class ScopedAppIniLaunch {
public:
    ScopedAppIniLaunch() = default;
    ~ScopedAppIniLaunch();
    ScopedAppIniLaunch(const ScopedAppIniLaunch&) = delete;
    ScopedAppIniLaunch& operator=(const ScopedAppIniLaunch&) = delete;

    bool Activate(const std::wstring& otvdmDir,
                  const std::vector<IniSectionOverrides>& overrides,
                  std::wstring& errorOut);
    bool ActivateExisting(const std::wstring& existingIniPath);

    bool active() const { return !tempIniPath_.empty(); }
    const std::wstring& iniPath() const { return tempIniPath_; }
    std::wstring cliArg() const;

private:
    std::wstring tempIniPath_;
    std::wstring prevEnvIni_;
    bool hadPrevEnv_ = false;
    bool deleteOnExit_ = true;
};

// Installs or upgrades OTVDM, applying optional mainIniOverrides.
bool PerformOtvdmInstall(const InstallOptions& opts,
                         const ExistingInstallInfo& existing,
                         std::wstring& summaryOut,
                         std::wstring& errorOut,
                         EngineLogCallback onLog = nullptr);

// Uninstalls OTVDM registry integration, shortcuts, and optionally files.
bool PerformOtvdmUninstall(const UninstallOptions& opts,
                           const ExistingInstallInfo& existing,
                           bool& outScheduledSelfDelete,
                           std::wstring& summaryOut,
                           std::wstring& errorOut,
                           EngineLogCallback onLog = nullptr);

// Executes Step 1 (OTVDM install/upgrade or main otvdm.ini overrides).
bool ExecuteOtvdmStep(const OtvdmPlan& plan,
                      const std::wstring& planBaseDir,
                      std::wstring& errorOut,
                      EngineLogCallback onLog = nullptr);

// Copies app.preUninstallScript (if configured) into targetAppDir as
// otvdm-pre-uninstall.<ext>. Returns true if no script is configured or copy
// succeeded; sets preUninstallDestOut on success.
bool CopyPreUninstallScriptToAppDir(const AppInstallPlan& app,
                                    const std::wstring& targetAppDir,
                                    const std::wstring& planBaseDir,
                                    std::wstring& preUninstallDestOut,
                                    std::wstring& errorOut,
                                    EngineLogCallback onLog = nullptr);

// Completes post-installer steps for an installed application: copies any
// pre-uninstall script, wraps newly created Windows Uninstall entries, writes
// per-app otvdm.ini (if not already written before launch), fixes 16-bit
// shortcut icons, runs any post-install script elevated, and runs any
// post-install elevated executable.
bool FinalizeAppInstallation(const AppInstallPlan& app,
                             const std::wstring& appName,
                             const std::wstring& otvdmDir,
                             const std::wstring& hostExe,
                             const std::wstring& targetAppDir,
                             const std::wstring& workDir,
                             const std::wstring& planBaseDir,
                             const std::wstring& isoCopyDirForWrap,
                             const std::vector<IniSectionOverrides>& effectiveOverrides,
                             bool wroteIniBeforeLaunch,
                             const UninstallSnapshot& beforeUninstall,
                             const std::atomic<bool>* cancelFlag,
                             std::wstring& errorOut,
                             EngineLogCallback onLog = nullptr,
                             const std::wstring& existingPreUninstallDest = L"");

// Executes a single queued application install (plan.applications[appIndex]),
// polling |cancelFlag| to abort and unwind partial files/mounts if requested.
bool ExecuteSingleAppInstall(const OtvdmPlan& plan,
                             size_t appIndex,
                             const std::wstring& planBaseDir,
                             const std::atomic<bool>* cancelFlag,
                             std::wstring& errorOut,
                             EngineLogCallback onLog = nullptr,
                             EngineProgressCallback onProgress = nullptr);

// Executes a full .otvdm playback plan (OTVDM install/upgrade + main otvdm.ini
// + 0..N applications with ISO mount/copy, UI replay, and per-app otvdm.ini).
bool ExecuteOtvdmPlan(const OtvdmPlan& plan,
                      const std::wstring& planBaseDir,
                      std::wstring& summaryOut,
                      std::wstring& errorOut,
                      EngineLogCallback onLog = nullptr,
                      EngineProgressCallback onProgress = nullptr);
