#pragma once

#include "playback_file.h"
#include "registry.h"

#include <windows.h>
#include <string>

enum class WizardAction {
    Install,
    ModifyIni,
    AppsOnly,
    Uninstall,
    UninstallApp,
    Playback
};

struct WizardContext {
    WizardAction action = WizardAction::Install;
    ExistingInstallInfo existing;
    OtvdmPlan plan;
    std::wstring loadedPlanPath;
    std::wstring loadedPlanDir;
    bool iniLoadedFromExisting = false;
    std::vector<IniSectionOverrides>* singlePageIniOverrides = nullptr;
    std::wstring singlePageIniTitle;
    bool isNestedOtvdmEditor = false;
};

// Runs the native Win32 Aero Wizard (PSH_AEROWIZARD).
int RunInstallerWizard(HINSTANCE hInstance, WizardContext& ctx);
