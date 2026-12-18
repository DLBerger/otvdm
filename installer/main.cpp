#include "installer_engine.h"
#include "constants.h"
#include "lang.h"
#include "playback_file.h"
#include "registry.h"
#include "ui_wizard.h"

#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>

#include <filesystem>
#include <string>

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")

namespace fs = std::filesystem;

namespace {

struct CliArgs {
    enum class Mode { Wizard, Install, Uninstall, UninstallApp, Play, Help };
    Mode mode = Mode::Wizard;
    bool silent = false;
    std::wstring installDir;
    bool hideConsole = true;
    bool hideConsoleExplicit = false;
    bool mergeIni = true;
    bool preserveWindows = true;
    bool createShortcuts = true;
    bool associateHlp = true;
    bool deleteFilesOnUninstall = true;
    std::wstring explicitOldIni;
    std::wstring playFile;
    std::wstring uninstallAppSpec;
    std::wstring langOverride;
};

CliArgs ParseCommandLine() {
    CliArgs args;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return args;

    for (int i = 1; i < argc; ++i) {
        std::wstring a = argv[i];
        if (_wcsicmp(a.c_str(), otvdm_const::kCliInstall) == 0 || _wcsicmp(a.c_str(), L"-install") == 0) {
            args.mode = CliArgs::Mode::Install;
        } else if (_wcsicmp(a.c_str(), otvdm_const::kCliUninstall) == 0 || _wcsicmp(a.c_str(), L"-uninstall") == 0) {
            args.mode = CliArgs::Mode::Uninstall;
        } else if (_wcsnicmp(a.c_str(), otvdm_const::kCliPlayPrefix, 6) == 0) {
            args.mode = CliArgs::Mode::Play;
            args.playFile = a.substr(6);
        } else if (_wcsnicmp(a.c_str(), L"/uninstall-app=", 15) == 0 || _wcsnicmp(a.c_str(), L"-uninstall-app=", 15) == 0) {
            args.mode = CliArgs::Mode::UninstallApp;
            args.uninstallAppSpec = a.substr(15);
        } else if (_wcsicmp(a.c_str(), otvdm_const::kCliSilent) == 0 || _wcsicmp(a.c_str(), otvdm_const::kCliQuiet) == 0 ||
                   _wcsicmp(a.c_str(), otvdm_const::kCliS) == 0) {
            args.silent = true;
        } else if (_wcsicmp(a.c_str(), otvdm_const::kCliConsole) == 0) {
            args.hideConsole = false;
            args.hideConsoleExplicit = true;
        } else if (_wcsicmp(a.c_str(), otvdm_const::kCliNoConsole) == 0) {
            args.hideConsole = true;
            args.hideConsoleExplicit = true;
        } else if (_wcsicmp(a.c_str(), otvdm_const::kCliNoMerge) == 0) {
            args.mergeIni = false;
        } else if (_wcsicmp(a.c_str(), otvdm_const::kCliNoPreserveWin) == 0) {
            args.preserveWindows = false;
        } else if (_wcsicmp(a.c_str(), otvdm_const::kCliNoShortcuts) == 0) {
            args.createShortcuts = false;
        } else if (_wcsicmp(a.c_str(), otvdm_const::kCliNoHlpAssoc) == 0) {
            args.associateHlp = false;
        } else if (_wcsicmp(a.c_str(), otvdm_const::kCliKeepFiles) == 0) {
            args.deleteFilesOnUninstall = false;
        } else if (_wcsnicmp(a.c_str(), otvdm_const::kCliDirPrefix, 5) == 0) {
            args.installDir = a.substr(5);
        } else if (_wcsnicmp(a.c_str(), otvdm_const::kCliIniPrefix, 5) == 0) {
            args.explicitOldIni = a.substr(5);
        } else if (_wcsnicmp(a.c_str(), otvdm_const::kCliLangPrefix, 6) == 0) {
            args.langOverride = a.substr(6);
        } else if (_wcsicmp(a.c_str(), otvdm_const::kCliHelpQ) == 0 || _wcsicmp(a.c_str(), otvdm_const::kCliHelp) == 0 ||
                   _wcsicmp(a.c_str(), L"--help") == 0) {
            args.mode = CliArgs::Mode::Help;
        } else if (!a.empty() && a[0] != L'/' && a[0] != L'-' && args.playFile.empty()) {
            // Bare .otvdm file argument
            if (_wcsicmp(fs::path(a).extension().c_str(), otvdm_const::kExtOtvdm) == 0) {
                args.mode = CliArgs::Mode::Play;
                args.playFile = a;
            }
        }
    }
    LocalFree(argv);
    return args;
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, LPWSTR, int) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    INITCOMMONCONTROLSEX icc = {sizeof(icc), ICC_STANDARD_CLASSES | ICC_LISTVIEW_CLASSES | ICC_PROGRESS_CLASS};
    InitCommonControlsEx(&icc);

    CliArgs args = ParseCommandLine();
    InitializeInstallerLanguage(args.langOverride);

    if (args.mode == CliArgs::Mode::Help) {
        const wchar_t* helpText =
            L"OTVDM Setup Usage:\n\n"
            L"  otvdm-setup.exe [options]\n\n"
            L"Options:\n"
            L"  /play=<file>      Run an .otvdm playback file\n"
            L"  /install          Install or upgrade OTVDM\n"
            L"  /uninstall        Uninstall existing OTVDM installation\n"
            L"  /silent           Run without UI prompts\n"
            L"  /dir=<path>       Target installation directory\n"
            L"  /noconsole        Use otvdmw.exe (hide console, default)\n"
            L"  /console          Use otvdm.exe (show console)\n"
            L"  /nomerge          Overwrite otvdm.ini instead of merging\n"
            L"  /ini=<path>       Explicit old otvdm.ini path to merge from\n"
            L"  /nopreservewin    Overwrite WINDOWS\\WIN.INI and SYSTEM.INI\n"
            L"  /noshortcuts      Skip Start Menu shortcuts\n"
            L"  /keepfiles        Keep installed files during /uninstall\n"
            L"  /lang=<tag>       Override UI language (e.g. en-US, ja-JP, he-IL)\n";
        MessageBoxW(nullptr, helpText, L"OTVDM Setup Help", MB_OK | MB_ICONINFORMATION);
        CoUninitialize();
        return 0;
    }

    if (args.mode == CliArgs::Mode::UninstallApp) {
        int rc = RunWrappedAppUninstall(args.uninstallAppSpec);
        CoUninitialize();
        return rc;
    }

    ExistingInstallInfo existing = DetectExistingInstallation();

    if (args.mode == CliArgs::Mode::Install) {
        InstallOptions iopts;
        iopts.installDir = !args.installDir.empty()
                               ? args.installDir
                               : ((existing.isInstalled && !existing.installDir.empty())
                                      ? existing.installDir
                                      : GetDefaultOtvdmInstallDir());
        iopts.hideConsole = args.hideConsoleExplicit
                                ? args.hideConsole
                                : (existing.isInstalled ? existing.hideConsole : true);
        iopts.mergeIni = args.mergeIni;
        iopts.preserveWindows = args.preserveWindows;
        iopts.createShortcuts = args.createShortcuts;
        iopts.associateHlp = args.associateHlp;
        iopts.explicitOldIni = args.explicitOldIni;

        std::wstring summary, err;
        bool ok = PerformOtvdmInstall(iopts, existing, summary, err);
        if (!args.silent) {
            MessageBoxW(nullptr, ok ? summary.c_str() : err.c_str(),
                        L"OTVDM Setup", MB_OK | (ok ? MB_ICONINFORMATION : MB_ICONERROR));
        }
        CoUninitialize();
        return ok ? 0 : 1;
    }

    if (args.mode == CliArgs::Mode::Uninstall) {
        if (!args.silent) {
            if (MessageBoxW(nullptr, L"Uninstall OTVDM from this system?", L"OTVDM Uninstall",
                            MB_YESNO | MB_ICONQUESTION) != IDYES) {
                CoUninitialize();
                return 0;
            }
        }
        UninstallOptions uopts;
        uopts.installDir = !args.installDir.empty() ? args.installDir : existing.installDir;
        uopts.deleteFiles = args.deleteFilesOnUninstall;
        bool scheduledSelf = false;
        std::wstring summary, err;
        bool ok = PerformOtvdmUninstall(uopts, existing, scheduledSelf, summary, err);
        if (!args.silent) {
            MessageBoxW(nullptr, ok ? summary.c_str() : err.c_str(),
                        L"OTVDM Uninstall", MB_OK | (ok ? MB_ICONINFORMATION : MB_ICONERROR));
        }
        CoUninitialize();
        return ok ? 0 : 1;
    }

    if (args.mode == CliArgs::Mode::Play) {
        OtvdmPlan plan;
        std::string parseErr;
        if (!LoadOtvdmPlanFile(args.playFile, plan, parseErr)) {
            if (!args.silent) {
                MessageBoxW(nullptr, Utf8ToWide(parseErr).c_str(), L"OTVDM Playback Error", MB_OK | MB_ICONERROR);
            }
            CoUninitialize();
            return 1;
        }
        if (args.silent) {
            std::wstring summary, err;
            bool ok = ExecuteOtvdmPlan(plan, fs::path(args.playFile).parent_path().wstring(), summary, err);
            CoUninitialize();
            return ok ? 0 : 1;
        }
        WizardContext ctx;
        ctx.action = WizardAction::Playback;
        ctx.existing = existing;
        ctx.plan = std::move(plan);
        ctx.loadedPlanPath = args.playFile;
        ctx.loadedPlanDir = fs::path(args.playFile).parent_path().wstring();
        RunInstallerWizard(hInstance, ctx);
        CoUninitialize();
        return 0;
    }

    WizardContext ctx;
    ctx.existing = existing;
    ctx.plan.otvdm.action = existing.isInstalled ? otvdm_const::kActionUpgrade : otvdm_const::kActionInstall;
    ctx.plan.otvdm.installDir = WideToUtf8(
        (existing.isInstalled && !existing.installDir.empty())
            ? existing.installDir
            : GetDefaultOtvdmInstallDir());
    ctx.plan.otvdm.hideConsole = existing.isInstalled ? existing.hideConsole : true;

    RunInstallerWizard(hInstance, ctx);
    CoUninitialize();
    return 0;
}
