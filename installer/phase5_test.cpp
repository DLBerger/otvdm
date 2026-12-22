#include "constants.h"
#include "ini_model.h"
#include "installer_engine.h"
#include "playback_file.h"
#include "registry.h"

#include <windows.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

#define TEST_CHECK(cond)                                                       \
    do {                                                                       \
        if (!(cond)) {                                                         \
            std::cerr << "TEST_CHECK failed at line " << __LINE__ << ": "      \
                      << #cond << "\n";                                        \
            std::exit(1);                                                      \
        }                                                                      \
    } while (0)

namespace fs = std::filesystem;

static std::string ReadAll(const fs::path& p) {
    std::ifstream f(p.c_str(), std::ios::binary);
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

int main() {
    wchar_t tempBase[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, tempBase);
    fs::path work = fs::path(tempBase) / (L"otvdm-p5-test-" + std::to_wstring(GetCurrentProcessId()));
    std::error_code ec;
    fs::remove_all(work, ec);

    fs::path otvdmDir = work / L"otvdm";
    fs::path planPath = work / L"suite.otvdm";
    fs::create_directories(otvdmDir, ec);

    {
        std::ofstream ini((otvdmDir / otvdm_const::kIniFileName).c_str(), std::ios::binary);
        ini << "[otvdm]\r\n;FixScreenSize=0\r\n;AdjustDPI=120\r\n";
    }

    OtvdmPlan plan;
    plan.otvdm.action = otvdm_const::kActionSkip;
    plan.otvdm.installDir = WideToUtf8(otvdmDir.wstring());
    plan.otvdm.hideConsole = true;
    plan.mainIniOverrides.push_back({otvdm_const::kIniSectionOtvdm, {{"FixScreenSize", "1"}}});

    std::string serErr;
    TEST_CHECK(SaveOtvdmPlanFile(planPath.wstring(), plan, serErr));

    OtvdmPlan loaded;
    TEST_CHECK(LoadOtvdmPlanFile(planPath.wstring(), loaded, serErr));

    std::wstring summary, execErr;
    bool ok = ExecuteOtvdmPlan(loaded, work.wstring(), summary, execErr);
    if (!ok) {
        std::wcerr << L"ExecuteOtvdmPlan failed: " << execErr << L"\n";
        return 1;
    }

    TEST_CHECK(fs::exists(otvdmDir / otvdm_const::kIniBackupName));
    std::string mainIni = ReadAll(otvdmDir / otvdm_const::kIniFileName);
    TEST_CHECK(mainIni.find("FixScreenSize=1") != std::string::npos);

    // Per-app otvdm.ini creation test even when otvdmDir has no otvdm.ini
    fs::path emptyOtvdmDir = work / L"empty-otvdm";
    fs::path appTargetDir = work / L"app-target";
    fs::create_directories(emptyOtvdmDir, ec);
    std::vector<IniSectionOverrides> appOverrides = {
        {otvdm_const::kIniSectionOtvdm, {{"WINDOWS", "C:\\APPWIN"}, {"INIDir", "C:\\APPWIN"}}}
    };
    std::wstring writtenIni, iniErr;
    TEST_CHECK(WritePerAppOtvdmIni(emptyOtvdmDir.wstring(), appTargetDir.wstring(), appOverrides, writtenIni, iniErr));
    TEST_CHECK(fs::exists(appTargetDir / otvdm_const::kIniFileName));
    std::string appIni = ReadAll(appTargetDir / otvdm_const::kIniFileName);
    TEST_CHECK(appIni.find("WINDOWS=C:\\APPWIN") != std::string::npos);
    TEST_CHECK(appIni.find("INIDir=C:\\APPWIN") != std::string::npos);

    // Updating existing per-app otvdm.ini should create otvdm.ini.bak
    appOverrides[0].entries.push_back({"AdjustDPI", "96"});
    TEST_CHECK(WritePerAppOtvdmIni(otvdmDir.wstring(), appTargetDir.wstring(), appOverrides, writtenIni, iniErr));
    TEST_CHECK(fs::exists(appTargetDir / otvdm_const::kIniBackupName));
    appIni = ReadAll(appTargetDir / otvdm_const::kIniFileName);
    TEST_CHECK(appIni.find("AdjustDPI=96") != std::string::npos);

    // Pre-launch ScopedAppIniLaunch test: writes temp INI, sets OTVDM_INI + -ini=, cleans up on scope exit
    std::wstring capturedTempIni;
    {
        ScopedAppIniLaunch scoped;
        TEST_CHECK(scoped.Activate(otvdmDir.wstring(), appOverrides, iniErr));
        TEST_CHECK(scoped.active());
        capturedTempIni = scoped.iniPath();
        TEST_CHECK(fs::exists(capturedTempIni));
        TEST_CHECK(scoped.cliArg().find(L"\"-ini=") == 0);

        wchar_t envBuf[MAX_PATH] = {};
        DWORD envLen = GetEnvironmentVariableW(L"OTVDM_INI", envBuf, MAX_PATH);
        TEST_CHECK(envLen > 0 && std::wstring(envBuf) == capturedTempIni);

        std::string tmpContent = ReadAll(fs::path(capturedTempIni));
        TEST_CHECK(tmpContent.find("WINDOWS=C:\\APPWIN") != std::string::npos);
        TEST_CHECK(tmpContent.find("AdjustDPI=96") != std::string::npos);
    }
    TEST_CHECK(!fs::exists(capturedTempIni));
    TEST_CHECK(GetEnvironmentVariableW(L"OTVDM_INI", nullptr, 0) == 0);

    // 32-bit app with 16-bit installer: EnsureWinDirEnvFor32BitApp + plan round-trip
    std::vector<IniSectionOverrides> win32AppOverrides;
    EnsureWinDirEnvFor32BitApp(win32AppOverrides);
    TEST_CHECK(win32AppOverrides.size() == 1);
    TEST_CHECK(win32AppOverrides[0].entries.size() == 3);
    TEST_CHECK(win32AppOverrides[0].entries[0].first == "WINDIR");
    TEST_CHECK(win32AppOverrides[0].entries[0].second == "%SystemRoot%");
    TEST_CHECK(win32AppOverrides[0].entries[1].first == "INIDir");
    TEST_CHECK(win32AppOverrides[0].entries[1].second == "%SystemRoot%");
    TEST_CHECK(win32AppOverrides[0].entries[2].first == "EnableRegistryRedirection");
    TEST_CHECK(win32AppOverrides[0].entries[2].second == "0");

    AppInstallPlan app32;
    app32.name = "Encyclopedia Judaica";
    app32.exePath = "SETUP.EXE";
    app32.is32BitWith16BitInstaller = true;
    app32.postInstallExe = "EJ.EXE";
    app32.postInstallArgs = "/RegServer";
    app32.postInstallAutoClose = true;
    app32.postInstallScript = "scripts\\install_ej.ps1";
    app32.postInstallScriptShowConsole = true;
    app32.preUninstallScript = "scripts\\uninstall_ej.bat";
    app32.preUninstallScriptShowConsole = true;
    OtvdmPlan plan32;
    plan32.otvdm.action = otvdm_const::kActionInstall;
    plan32.applications.push_back(app32);
    OtvdmPlan parsed32;
    TEST_CHECK(DeserializeOtvdmPlan(SerializeOtvdmPlan(plan32), parsed32, serErr));
    TEST_CHECK(parsed32.otvdm.action == otvdm_const::kActionInstall);
    TEST_CHECK(parsed32.applications.size() == 1);
    TEST_CHECK(parsed32.applications[0].is32BitWith16BitInstaller == true);
    TEST_CHECK(parsed32.applications[0].postInstallExe == "EJ.EXE");
    TEST_CHECK(parsed32.applications[0].postInstallArgs == "/RegServer");
    TEST_CHECK(parsed32.applications[0].postInstallAutoClose == true);
    TEST_CHECK(parsed32.applications[0].postInstallScript == "scripts\\install_ej.ps1");
    TEST_CHECK(parsed32.applications[0].postInstallScriptShowConsole == true);
    TEST_CHECK(parsed32.applications[0].preUninstallScript == "scripts\\uninstall_ej.bat");
    TEST_CHECK(parsed32.applications[0].preUninstallScriptShowConsole == true);

    // UninstallString command splitting and UAC elevation wrapping
    std::wstring uExe, uArgs;
    SplitUninstallCommand(L"C:\\PROGRA~2\\ENYCLO~1\\UNWISE.EXE C:\\PROGRA~2\\ENYCLO~1\\INSTALL.LOG", uExe, uArgs);
    TEST_CHECK(uExe == L"C:\\PROGRA~2\\ENYCLO~1\\UNWISE.EXE");
    TEST_CHECK(uArgs == L"C:\\PROGRA~2\\ENYCLO~1\\INSTALL.LOG");

    SplitUninstallCommand(L"\"C:\\Program Files (x86)\\My App\\unins000.exe\" /SILENT", uExe, uArgs);
    TEST_CHECK(uExe == L"C:\\Program Files (x86)\\My App\\unins000.exe");
    TEST_CHECK(uArgs == L"/SILENT");

    std::wstring wrappedUninst = BuildElevatedUninstallCommand(
        L"C:\\PROGRA~2\\ENYCLO~1\\UNWISE.EXE C:\\PROGRA~2\\ENYCLO~1\\INSTALL.LOG");
    TEST_CHECK(wrappedUninst.find(L"powershell.exe\" -NoProfile -WindowStyle Hidden -EncodedCommand ") != std::wstring::npos);
    // Already-wrapped or MSI commands are left unchanged
    TEST_CHECK(BuildElevatedUninstallCommand(wrappedUninst) == wrappedUninst);
    TEST_CHECK(BuildElevatedUninstallCommand(L"MsiExec.exe /X{1234}") == L"MsiExec.exe /X{1234}");

    // Safe directory cleanup checks
    TEST_CHECK(!IsSafeAppInstallDir(L"C:\\"));
    TEST_CHECK(!IsSafeAppInstallDir(L"C:\\Windows\\System32"));
    TEST_CHECK(!IsSafeAppInstallDir(L"C:\\Program Files (x86)\\otvdm", L"C:\\Program Files (x86)\\otvdm"));
    TEST_CHECK(IsSafeAppInstallDir(L"C:\\Program Files (x86)\\Encyclopaedia Judaica", L"C:\\Program Files (x86)\\otvdm"));
    std::wstring wrappedWithCleanup = BuildElevatedUninstallCommand(
        L"C:\\PROGRA~2\\ENYCLO~1\\UNWISE.EXE C:\\PROGRA~2\\ENYCLO~1\\INSTALL.LOG",
        L"C:\\PROGRA~2\\ENYCLO~1");
    TEST_CHECK(wrappedWithCleanup.find(L"powershell.exe\" -NoProfile -WindowStyle Hidden -EncodedCommand ") != std::wstring::npos);

    // Early pre-uninstall script copy test (replaces stale extension)
    fs::path preSrc = work / L"my_pre_uninstall.ps1";
    {
        std::ofstream pf(preSrc.c_str(), std::ios::binary);
        pf << "Write-Host 'pre-uninstall'\n";
    }
    fs::path staleBat = appTargetDir / L"otvdm-pre-uninstall.bat";
    {
        std::ofstream sf(staleBat.c_str(), std::ios::binary);
        sf << "@echo old\n";
    }
    AppInstallPlan preApp;
    preApp.preUninstallScript = "my_pre_uninstall.ps1";
    std::wstring preDest, preErr;
    TEST_CHECK(CopyPreUninstallScriptToAppDir(preApp, appTargetDir.wstring(), work.wstring(), preDest, preErr));
    TEST_CHECK(!fs::exists(staleBat));
    TEST_CHECK(preDest == (appTargetDir / L"otvdm-pre-uninstall.ps1").wstring());
    TEST_CHECK(fs::exists(preDest));
    TEST_CHECK(ReadAll(fs::path(preDest)).find("pre-uninstall") != std::string::npos);

    fs::remove_all(work, ec);
    std::cout << "All Phase 5 playback plan tests passed!\n";
    return 0;
}
