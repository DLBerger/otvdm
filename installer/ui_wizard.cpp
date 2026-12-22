#include "ui_wizard.h"
#include "constants.h"
#include "ini_model.h"
#include "installer_engine.h"
#include "iso_mount.h"
#include "lang.h"
#include "process_watch.h"
#include "resource.h"
#include "ui_recorder.h"

#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>

#include <atomic>
#include <filesystem>
#include <fstream>
#include <functional>
#include <sstream>
#include <thread>
#include <vector>

#pragma comment(lib, "comdlg32.lib")

namespace fs = std::filesystem;

namespace {

constexpr UINT WM_APP_STEP_RECORDED = WM_APP + 101;
constexpr UINT WM_APP_JOB_EXITED    = WM_APP + 102;
constexpr UINT WM_APP_EXEC_LOG      = WM_APP + 103;
constexpr UINT WM_APP_EXEC_PROG     = WM_APP + 104;
constexpr UINT WM_APP_EXEC_DONE     = WM_APP + 105;
constexpr UINT WM_APP_STEP_DONE     = WM_APP + 106;
constexpr UINT WM_APP_UNINST_SCAN_START = WM_APP + 107;
constexpr UINT WM_APP_UNINST_SCAN_DONE  = WM_APP + 108;
constexpr UINT WM_APP_FINALIZE_STATUS   = WM_APP + 109;
constexpr UINT WM_APP_FINALIZE_DONE     = WM_APP + 110;
constexpr int  ID_WIZBACK           = 0x3023;
constexpr int  ID_WIZNEXT           = 0x3024;
constexpr int  ID_WIZFINISH         = 0x3025;

struct CtrlLocEntry {
    int ctrlId;
    UINT strId;
    const wchar_t* fallback;
};

template <size_t N>
void LocalizeDialog(HWND hDlg, UINT capId, const wchar_t* capFallback, const CtrlLocEntry (&entries)[N]) {
    if (capId != 0 && capFallback) {
        SetWindowTextW(hDlg, LoadLocString(capId, capFallback).c_str());
    }
    for (const auto& e : entries) {
        if (HWND hCtrl = GetDlgItem(hDlg, e.ctrlId)) {
            SetWindowTextW(hCtrl, LoadLocString(e.strId, e.fallback).c_str());
        }
    }
}

std::wstring BrowseFolderDialog(HWND owner, const wchar_t* title) {
    BROWSEINFOW bi = {};
    bi.hwndOwner = owner;
    bi.lpszTitle = title;
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
    std::wstring result;
    if (pidl) {
        wchar_t path[MAX_PATH] = {};
        if (SHGetPathFromIDListW(pidl, path)) result = path;
        CoTaskMemFree(pidl);
    }
    return result;
}

std::wstring OpenFileDialog(HWND owner, const wchar_t* filter, const wchar_t* title, const wchar_t* initialDir = nullptr) {
    wchar_t buf[MAX_PATH] = {};
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = filter;
    ofn.lpstrFile = buf;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrTitle = title;
    ofn.lpstrInitialDir = (initialDir && initialDir[0]) ? initialDir : nullptr;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    if (GetOpenFileNameW(&ofn)) return buf;
    return L"";
}

std::wstring SaveFileDialog(HWND owner,
                            const wchar_t* initialName,
                            const wchar_t* filter,
                            const wchar_t* defExt,
                            const wchar_t* title) {
    wchar_t buf[MAX_PATH] = {};
    if (initialName) wcscpy_s(buf, initialName);
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = filter;
    ofn.lpstrFile = buf;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrDefExt = defExt;
    ofn.lpstrTitle = title;
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    if (GetSaveFileNameW(&ofn)) return buf;
    return L"";
}

std::wstring SanitizeOtvdmFileName(const std::wstring& appName) {
    std::wstring san = appName;
    san.erase(std::remove_if(san.begin(), san.end(), [](wchar_t ch) {
                  return ch < 0x20 || wcschr(L"<>:\"/\\|?*", ch) != nullptr;
              }),
              san.end());
    if (san.empty()) return L"";
    return san + otvdm_const::kExtOtvdm;
}

std::wstring OpenOtvdmWithRelativeCheckbox(HWND owner, const wchar_t* title, bool& outUseRelative) {
    outUseRelative = false;
    HRESULT hrInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    bool needUninit = SUCCEEDED(hrInit);
    std::wstring result;

    IFileOpenDialog* pfd = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                   IID_PPV_ARGS(&pfd))) && pfd) {
        DWORD opts = 0;
        if (SUCCEEDED(pfd->GetOptions(&opts))) {
            pfd->SetOptions(opts | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST | FOS_PATHMUSTEXIST);
        }
        if (title && title[0]) pfd->SetTitle(title);
        COMDLG_FILTERSPEC filters[] = {
            {L"OTVDM Playback Files (*.otvdm)", L"*.otvdm"},
            {L"All Files (*.*)", L"*.*"}
        };
        pfd->SetFileTypes(2, filters);
        pfd->SetDefaultExtension(L"otvdm");

        IFileDialogCustomize* pfdc = nullptr;
        const DWORD kChkRelId = 1001;
        if (SUCCEEDED(pfd->QueryInterface(IID_PPV_ARGS(&pfdc))) && pfdc) {
            pfdc->AddCheckButton(kChkRelId,
                                 LoadLocString(IDS_CHK_USE_REL_PATHS, L"Use relative paths").c_str(),
                                 FALSE);
        }

        if (SUCCEEDED(pfd->Show(owner))) {
            if (pfdc) {
                BOOL checked = FALSE;
                if (SUCCEEDED(pfdc->GetCheckButtonState(kChkRelId, &checked))) {
                    outUseRelative = (checked == TRUE);
                }
            }
            IShellItem* psi = nullptr;
            if (SUCCEEDED(pfd->GetResult(&psi)) && psi) {
                PWSTR pszPath = nullptr;
                if (SUCCEEDED(psi->GetDisplayName(SIGDN_FILESYSPATH, &pszPath)) && pszPath) {
                    result = pszPath;
                    CoTaskMemFree(pszPath);
                }
                psi->Release();
            }
        }
        if (pfdc) pfdc->Release();
        pfd->Release();
    } else {
        result = OpenFileDialog(owner, otvdm_const::kPlanFilter, title);
    }

    if (needUninit) CoUninitialize();
    return result;
}

struct SavedFileDlgData {
    std::wstring title;
    std::wstring message;
    std::wstring filePath;
    bool isError = false;
    HFONT hFont = nullptr;
    HFONT hPathFont = nullptr;
};

INT_PTR CALLBACK SavedFileDlgProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* data = reinterpret_cast<SavedFileDlgData*>(GetWindowLongPtrW(hDlg, GWLP_USERDATA));
    switch (msg) {
    case WM_INITDIALOG: {
        data = reinterpret_cast<SavedFileDlgData*>(lParam);
        SetWindowLongPtrW(hDlg, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(data));
        SetWindowTextW(hDlg, data->title.c_str());

        HDC hdc = GetDC(hDlg);
        int dpiY = GetDeviceCaps(hdc, LOGPIXELSY);
        auto makeUiFont = [&](int pt, int weight) -> HFONT {
            return CreateFontW(-MulDiv(pt, dpiY, 72), 0, 0, 0, weight, FALSE, FALSE, FALSE,
                               DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                               CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
        };
        data->hFont = makeUiFont(9, FW_NORMAL);

        RECT wa = {};
        HMONITOR hMon = MonitorFromWindow(hDlg, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi = {sizeof(mi)};
        if (GetMonitorInfoW(hMon, &mi)) {
            wa = mi.rcWork;
        } else {
            SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
        }
        int maxDlgW = (wa.right - wa.left) * 90 / 100;
        int pad = MulDiv(16, dpiY, 96);
        int iconSz = GetSystemMetrics(SM_CXICON);
        int gap = MulDiv(12, dpiY, 96);
        int leftTextX = pad + iconSz + gap;
        int maxTextW = maxDlgW - leftTextX - pad - MulDiv(16, dpiY, 96);
        if (maxTextW < 240) maxTextW = 240;

        auto measureStr = [&](HFONT f, const std::wstring& s, int& outW, int& outH) {
            HGDIOBJ oldF = SelectObject(hdc, f);
            SIZE sz = {};
            GetTextExtentPoint32W(hdc, s.c_str(), static_cast<int>(s.size()), &sz);
            outW = sz.cx;
            outH = sz.cy;
            SelectObject(hdc, oldF);
        };

        int msgW = 0, msgH = 0;
        measureStr(data->hFont, data->message, msgW, msgH);

        int pathPt = 9;
        int pathW = 0, pathH = 0;
        while (pathPt >= 6) {
            if (data->hPathFont) DeleteObject(data->hPathFont);
            data->hPathFont = makeUiFont(pathPt, FW_NORMAL);
            measureStr(data->hPathFont, data->filePath, pathW, pathH);
            if (pathW <= maxTextW || pathPt == 6) break;
            --pathPt;
        }
        ReleaseDC(hDlg, hdc);

        int textW = (pathW > msgW) ? pathW : msgW;
        int minTextW = MulDiv(240, dpiY, 96);
        if (textW < minTextW) textW = minTextW;
        if (textW > maxTextW) textW = maxTextW;

        int btnW = MulDiv(78, dpiY, 96);
        int btnH = MulDiv(26, dpiY, 96);
        int clientW = leftTextX + textW + pad;
        int minClientW = pad * 2 + btnW;
        if (clientW < minClientW) clientW = minClientW;

        int msgY = pad;
        int pathY = msgY + msgH + MulDiv(6, dpiY, 96);
        int textBottom = pathY + pathH;
        int iconBottom = pad + iconSz;
        int contentBottom = (textBottom > iconBottom) ? textBottom : iconBottom;
        int btnY = contentBottom + MulDiv(14, dpiY, 96);
        int clientH = btnY + btnH + pad;

        HINSTANCE hInst = GetModuleHandleW(nullptr);
        HWND hIcon = CreateWindowExW(0, L"STATIC", nullptr,
                                     WS_CHILD | WS_VISIBLE | SS_ICON | SS_CENTERIMAGE,
                                     pad, pad, iconSz, iconSz, hDlg, nullptr, hInst, nullptr);
        SendMessageW(hIcon, STM_SETICON,
                     reinterpret_cast<WPARAM>(LoadIconW(nullptr, data->isError ? IDI_ERROR : IDI_INFORMATION)), 0);

        HWND hMsg = CreateWindowExW(0, L"STATIC", data->message.c_str(),
                                    WS_CHILD | WS_VISIBLE | SS_NOPREFIX,
                                    leftTextX, msgY, textW, msgH, hDlg, nullptr, hInst, nullptr);
        SendMessageW(hMsg, WM_SETFONT, reinterpret_cast<WPARAM>(data->hFont), FALSE);

        HWND hPath = CreateWindowExW(0, L"STATIC", data->filePath.c_str(),
                                     WS_CHILD | WS_VISIBLE | SS_NOPREFIX,
                                     leftTextX, pathY, textW, pathH, hDlg, nullptr, hInst, nullptr);
        SendMessageW(hPath, WM_SETFONT, reinterpret_cast<WPARAM>(data->hPathFont), FALSE);

        HWND hOk = CreateWindowExW(0, L"BUTTON", L"OK",
                                   WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
                                   (clientW - btnW) / 2, btnY, btnW, btnH, hDlg,
                                   reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDOK)), hInst, nullptr);
        SendMessageW(hOk, WM_SETFONT, reinterpret_cast<WPARAM>(data->hFont), FALSE);

        RECT wr = {0, 0, clientW, clientH};
        AdjustWindowRectEx(&wr, static_cast<DWORD>(GetWindowLongPtrW(hDlg, GWL_STYLE)),
                           FALSE, static_cast<DWORD>(GetWindowLongPtrW(hDlg, GWL_EXSTYLE)));
        int winW = wr.right - wr.left;
        int winH = wr.bottom - wr.top;
        RECT pr = {};
        if (HWND hPar = GetParent(hDlg)) {
            GetWindowRect(hPar, &pr);
        } else {
            pr = wa;
        }
        int x = pr.left + ((pr.right - pr.left) - winW) / 2;
        int y = pr.top + ((pr.bottom - pr.top) - winH) / 2;
        if (x < wa.left) x = wa.left;
        if (y < wa.top) y = wa.top;
        if (x + winW > wa.right) x = wa.right - winW;
        if (y + winH > wa.bottom) y = wa.bottom - winH;
        SetWindowPos(hDlg, nullptr, x, y, winW, winH, SWP_NOZORDER);
        SetFocus(hOk);
        return FALSE;
    }
    case WM_COMMAND:
        if (LOWORD(wParam) == IDOK || LOWORD(wParam) == IDCANCEL) {
            EndDialog(hDlg, IDOK);
            return TRUE;
        }
        break;
    case WM_DESTROY:
        if (data) {
            if (data->hFont) { DeleteObject(data->hFont); data->hFont = nullptr; }
            if (data->hPathFont) { DeleteObject(data->hPathFont); data->hPathFont = nullptr; }
        }
        break;
    }
    return FALSE;
}

void ShowSavedFilePathDialog(HWND hParent,
                             const std::wstring& title,
                             const std::wstring& message,
                             const std::wstring& filePath,
                             bool isError = false) {
    alignas(4) struct {
        DLGTEMPLATE tmpl;
        WORD menu;
        WORD wndClass;
        WORD titleChar;
    } dlg = {};
    dlg.tmpl.style = DS_MODALFRAME | WS_POPUP | WS_CAPTION | WS_SYSMENU;
    dlg.tmpl.cx = 200;
    dlg.tmpl.cy = 80;

    SavedFileDlgData data;
    data.title = title;
    data.message = message;
    data.filePath = filePath;
    data.isError = isError;
    DialogBoxIndirectParamW(GetModuleHandleW(nullptr), &dlg.tmpl, hParent,
                            SavedFileDlgProc, reinterpret_cast<LPARAM>(&data));
}

// ============================================================================
// Shared Visual INI Editor + '>' Option Detail Sub-Panel
// ============================================================================

struct IniRowWidgets {
    size_t schemaIdx = 0;
    HWND hLabel = nullptr;
    HWND hInfoBtn = nullptr;
    HWND hControl = nullptr;
    HWND hRangeHint = nullptr;
    HWND hEditBtn = nullptr;
    bool hasOverride = false;
};

struct IniEditorState {
    std::vector<IniSectionOverrides>* overrides = nullptr;
    std::vector<size_t> visibleSchemaIndices;
    HWND hParentDlg = nullptr;
    HWND hScrollPane = nullptr;
    HFONT hFont = nullptr;
    int scrollY = 0;
    int rowHeight = 38;
    int textHeight = 16;
    int charWidth = 8;
    int maxNamePx = 220;
    int maxCtrlPx = 280;
    int selectedRow = -1;
    std::vector<IniRowWidgets> rows;
};

struct IniFieldEditState {
    const IniOptionDef* opt = nullptr;
    std::vector<IniSectionOverrides>* overrides = nullptr;
};

std::string GetOverrideValue(const std::vector<IniSectionOverrides>& list,
                             const std::string& secName,
                             const std::string& key,
                             bool& outFound) {
    outFound = false;
    for (const auto& sec : list) {
        if (_stricmp(sec.section.c_str(), secName.c_str()) != 0) continue;
        for (const auto& kv : sec.entries) {
            if (_stricmp(kv.first.c_str(), key.c_str()) == 0) {
                outFound = true;
                return kv.second;
            }
        }
    }
    return "";
}

void SetOverrideValue(std::vector<IniSectionOverrides>& list,
                      const std::string& secName,
                      const std::string& key,
                      const std::string* newValueOrNull) {
    for (auto secIt = list.begin(); secIt != list.end(); ++secIt) {
        if (_stricmp(secIt->section.c_str(), secName.c_str()) != 0) continue;
        for (auto it = secIt->entries.begin(); it != secIt->entries.end(); ++it) {
            if (_stricmp(it->first.c_str(), key.c_str()) == 0) {
                if (newValueOrNull) {
                    it->second = *newValueOrNull;
                } else {
                    secIt->entries.erase(it);
                }
                return;
            }
        }
        if (newValueOrNull) {
            secIt->entries.emplace_back(key, *newValueOrNull);
        }
        return;
    }
    if (newValueOrNull) {
        list.push_back({secName, {{key, *newValueOrNull}}});
    }
}

std::vector<std::string> GetAllOverrideValues(const std::vector<IniSectionOverrides>& list,
                                              const std::string& secName,
                                              const std::string& key) {
    std::vector<std::string> out;
    for (const auto& sec : list) {
        if (_stricmp(sec.section.c_str(), secName.c_str()) != 0) continue;
        for (const auto& kv : sec.entries) {
            if (_stricmp(kv.first.c_str(), key.c_str()) == 0) {
                out.push_back(kv.second);
            }
        }
        break;
    }
    return out;
}

void SetAllOverrideValues(std::vector<IniSectionOverrides>& list,
                          const std::string& secName,
                          const std::string& key,
                          const std::vector<std::string>& values) {
    for (auto secIt = list.begin(); secIt != list.end(); ++secIt) {
        if (_stricmp(secIt->section.c_str(), secName.c_str()) != 0) continue;
        auto& ents = secIt->entries;
        ents.erase(std::remove_if(ents.begin(), ents.end(),
                                  [&](const auto& kv) { return _stricmp(kv.first.c_str(), key.c_str()) == 0; }),
                   ents.end());
        for (const auto& v : values) {
            ents.emplace_back(key, v);
        }
        return;
    }
    if (!values.empty()) {
        IniSectionOverrides sec;
        sec.section = secName;
        for (const auto& v : values) sec.entries.emplace_back(key, v);
        list.push_back(std::move(sec));
    }
}

static void SplitIsoEntryDrive(const std::wstring& entry, std::wstring& outPath, wchar_t& outDrive) {
    outPath = entry;
    outDrive = 0;
    size_t comma = entry.rfind(L',');
    if (comma == std::wstring::npos || comma == 0) return;
    std::wstring drv = entry.substr(comma + 1);
    while (!drv.empty() && (drv.front() == L' ' || drv.front() == L'\t')) drv.erase(drv.begin());
    while (!drv.empty() && (drv.back() == L' ' || drv.back() == L'\t')) drv.pop_back();
    if (!drv.empty() && iswalpha(drv[0]) &&
        (drv.size() == 1 || (drv.size() == 2 && drv[1] == L':') ||
         (drv.size() == 3 && drv[1] == L':' && drv[2] == L'\\'))) {
        outDrive = static_cast<wchar_t>(towupper(drv[0]));
        outPath = entry.substr(0, comma);
    }
}

static std::wstring FormatIsoEntryWithDrive(const std::wstring& path, wchar_t drive) {
    if (!drive) return path;
    return path + L"," + drive;
}

static wchar_t GetSelectedIsoDrive(HWND hDlg) {
    LRESULT sel = SendDlgItemMessageW(hDlg, IDC_COMBO_ISO_DRIVE, CB_GETCURSEL, 0, 0);
    if (sel <= 0) return 0;
    wchar_t buf[16] = {};
    SendDlgItemMessageW(hDlg, IDC_COMBO_ISO_DRIVE, CB_GETLBTEXT, static_cast<WPARAM>(sel), reinterpret_cast<LPARAM>(buf));
    return iswalpha(buf[0]) ? static_cast<wchar_t>(towupper(buf[0])) : 0;
}

static void RebuildIsoDriveCombo(HWND hDlg, int excludeIdx, wchar_t selectDrive) {
    HWND hLb = GetDlgItem(hDlg, IDC_LIST_FIELD_MULTI);
    bool used[26] = {};
    LRESULT cnt = SendMessageW(hLb, LB_GETCOUNT, 0, 0);
    for (LRESULT i = 0; i < cnt; ++i) {
        if (static_cast<int>(i) == excludeIdx) continue;
        wchar_t buf[MAX_PATH * 2] = {};
        SendMessageW(hLb, LB_GETTEXT, static_cast<WPARAM>(i), reinterpret_cast<LPARAM>(buf));
        std::wstring path;
        wchar_t drv = 0;
        SplitIsoEntryDrive(buf, path, drv);
        if (drv >= L'A' && drv <= L'Z') {
            used[drv - L'A'] = true;
        }
    }

    HWND hDrv = GetDlgItem(hDlg, IDC_COMBO_ISO_DRIVE);
    SendMessageW(hDrv, CB_RESETCONTENT, 0, 0);
    SendMessageW(hDrv, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Next available"));
    int selIdx = 0;
    for (wchar_t c = L'D'; c <= L'Z'; ++c) {
        if (used[c - L'A']) continue;
        wchar_t label[4] = {c, L':', L'\0'};
        LRESULT added = SendMessageW(hDrv, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label));
        if (selectDrive == c) {
            selIdx = static_cast<int>(added);
        }
    }
    SendMessageW(hDrv, CB_SETCURSEL, selIdx, 0);
}

static void SyncIsoDriveComboToEntry(HWND hDlg, int entryIdx, const std::wstring& entry) {
    std::wstring path;
    wchar_t drv = 0;
    SplitIsoEntryDrive(entry, path, drv);
    RebuildIsoDriveCombo(hDlg, entryIdx, drv);
}

struct AddWinDirProgDlgData {
    std::wstring name;
    std::wstring target;
};

std::wstring GetSystemRootNoSlash() {
    wchar_t sysRoot[MAX_PATH] = {};
    UINT srLen = GetSystemWindowsDirectoryW(sysRoot, MAX_PATH);
    if (srLen == 0 || srLen >= MAX_PATH) {
        srLen = GetWindowsDirectoryW(sysRoot, MAX_PATH);
    }
    while (srLen > 0 && (sysRoot[srLen - 1] == L'\\' || sysRoot[srLen - 1] == L'/')) {
        sysRoot[--srLen] = L'\0';
    }
    return sysRoot;
}

std::wstring NormalizeSystemRootPrefix(const std::wstring& path) {
    std::wstring sysRoot = GetSystemRootNoSlash();
    if (!sysRoot.empty() && path.size() > sysRoot.size() &&
        _wcsnicmp(path.c_str(), sysRoot.c_str(), sysRoot.size()) == 0 &&
        (path[sysRoot.size()] == L'\\' || path[sysRoot.size()] == L'/')) {
        return L"%SystemRoot%" + path.substr(sysRoot.size());
    }
    return path;
}

const std::vector<std::string>& GetDefaultWinDirProgramsList() {
    static const std::vector<std::string> kDefaults = {
        "NOTEPAD.EXE=%SystemRoot%\\notepad.exe",
        "WRITE.EXE=%SystemRoot%\\notepad.exe",
        "PBRUSH.EXE=%SystemRoot%\\System32\\mspaint.exe",
        "WINHELP.EXE=otvdmhlp.exe",
        "WINHLP32.EXE=otvdmhlp.exe",
    };
    return kDefaults;
}

INT_PTR CALLBACK AddWinDirProgDlgProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* data = reinterpret_cast<AddWinDirProgDlgData*>(GetWindowLongPtrW(hDlg, GWLP_USERDATA));
    switch (msg) {
    case WM_INITDIALOG: {
        data = reinterpret_cast<AddWinDirProgDlgData*>(lParam);
        SetWindowLongPtrW(hDlg, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(data));
        static const CtrlLocEntry kAddProgLoc[] = {
            {IDC_STATIC_ADD_PROG_PROMPT, IDS_INI_ADD_PROG_PROMPT, L"Legacy executable name (e.g. CALC.EXE):"},
            {IDC_STATIC_ADD_PROG_TARGET, IDS_INI_ADD_PROG_TARGET, L"Target executable:"},
            {IDC_BTN_ADD_PROG_BROWSE,    IDS_BTN_BROWSE,          L"Browse..."},
            {IDOK,                       IDS_BTN_OK,              L"OK"},
            {IDCANCEL,                   IDS_BTN_CANCEL,          L"Cancel"},
        };
        LocalizeDialog(hDlg, IDS_INI_ADD_WINDIR_PROG, L"Add Program Mapping...", kAddProgLoc);
        SetFocus(GetDlgItem(hDlg, IDC_EDIT_ADD_PROG_NAME));
        return FALSE;
    }
    case WM_COMMAND:
        if (LOWORD(wParam) == IDC_BTN_ADD_PROG_BROWSE) {
            std::wstring sysRoot = GetSystemRootNoSlash();
            std::wstring chosen = OpenFileDialog(hDlg, otvdm_const::kExeFilter, L"Select Target Executable",
                                                 sysRoot.empty() ? nullptr : sysRoot.c_str());
            if (!chosen.empty()) {
                std::wstring normTarget = NormalizeSystemRootPrefix(chosen);
                SetDlgItemTextW(hDlg, IDC_EDIT_ADD_PROG_TARGET, normTarget.c_str());
                wchar_t curName[MAX_PATH] = {};
                GetDlgItemTextW(hDlg, IDC_EDIT_ADD_PROG_NAME, curName, MAX_PATH);
                bool hasName = false;
                for (const wchar_t* p = curName; *p; ++p) {
                    if (!iswspace(*p)) { hasName = true; break; }
                }
                if (!hasName) {
                    std::wstring fn = fs::path(chosen).filename().wstring();
                    for (wchar_t& c : fn) c = static_cast<wchar_t>(towupper(c));
                    SetDlgItemTextW(hDlg, IDC_EDIT_ADD_PROG_NAME, fn.c_str());
                }
            }
            return TRUE;
        }
        if (LOWORD(wParam) == IDOK && data) {
            wchar_t nameBuf[MAX_PATH] = {};
            wchar_t targetBuf[MAX_PATH] = {};
            GetDlgItemTextW(hDlg, IDC_EDIT_ADD_PROG_NAME, nameBuf, MAX_PATH);
            GetDlgItemTextW(hDlg, IDC_EDIT_ADD_PROG_TARGET, targetBuf, MAX_PATH);
            data->name = nameBuf;
            data->target = targetBuf;
            EndDialog(hDlg, IDOK);
            return TRUE;
        }
        if (LOWORD(wParam) == IDCANCEL) {
            EndDialog(hDlg, IDCANCEL);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

bool PromptAddWinDirProgram(HWND hParent, std::wstring& outEntry) {
    AddWinDirProgDlgData data;
    if (DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_ADD_WINDIR_PROG),
                        hParent, AddWinDirProgDlgProc, reinterpret_cast<LPARAM>(&data)) != IDOK) {
        return false;
    }
    auto trim = [](std::wstring& s) {
        while (!s.empty() && iswspace(s.front())) s.erase(s.begin());
        while (!s.empty() && iswspace(s.back())) s.pop_back();
    };
    trim(data.name);
    trim(data.target);
    if (data.name.empty() || data.target.empty()) return false;
    if (data.name.find(L'.') == std::wstring::npos) data.name += L".EXE";
    for (wchar_t& c : data.name) c = static_cast<wchar_t>(towupper(c));
    data.target = NormalizeSystemRootPrefix(data.target);
    outEntry = data.name + L"=" + data.target;
    return true;
}

INT_PTR CALLBACK IniFieldEditProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* st = reinterpret_cast<IniFieldEditState*>(GetWindowLongPtrW(hDlg, GWLP_USERDATA));
    switch (msg) {
    case WM_INITDIALOG: {
        st = reinterpret_cast<IniFieldEditState*>(lParam);
        SetWindowLongPtrW(hDlg, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
        const IniOptionDef* opt = st->opt;

        SetDlgItemTextW(hDlg, IDC_STATIC_FIELD_NAME, Utf8ToWide(opt->key).c_str());
        SetDlgItemTextW(hDlg, IDC_EDIT_FIELD_DESC, Utf8ToWide(opt->description).c_str());
        static const CtrlLocEntry kFieldLoc[] = {
            {IDC_CHK_INI_DEFAULT,  IDS_DLG_FIELD_DEFAULT, L"Use Default (commented in otvdm.ini)"},
            {IDC_BTN_FIELD_BROWSE, IDS_BTN_BROWSE,        L"Browse..."},
            {IDC_BTN_MULTI_ADD,    IDS_BTN_ADD,           L"Add..."},
            {IDC_BTN_MULTI_DEL,    IDS_BTN_REMOVE,        L"Remove"},
            {IDC_BTN_MULTI_UP,     IDS_BTN_MOVE_UP,       L"Move Up"},
            {IDC_BTN_MULTI_DOWN,   IDS_BTN_MOVE_DOWN,     L"Move Down"},
            {IDC_STATIC_ISO_DRIVE, IDS_DLG_FIELD_DRIVE,   L"Drive Letter:"},
            {IDOK,                 IDS_BTN_OK,            L"OK"},
            {IDCANCEL,             IDS_BTN_CANCEL,        L"Cancel"},
        };
        LocalizeDialog(hDlg, IDS_DLG_FIELD_CAP, L"Edit otvdm.ini Option", kFieldLoc);

        bool isMulti = opt->allowMultiple;
        bool isIso = (isMulti && _stricmp(opt->key, "ISO") == 0);
        bool isWinDirProg = (isMulti && _stricmp(opt->key, otvdm_const::kIniSectionWinDirPrograms) == 0);
        bool useCombo = (!isMulti && (opt->kind == IniValueKind::Bool01 || opt->kind == IniValueKind::Enum));

        const char* secName = GetIniSectionForCategory(opt->category);
        std::vector<std::string> multiVals;
        if (isWinDirProg) {
            for (const auto& sec : *st->overrides) {
                if (_stricmp(sec.section.c_str(), otvdm_const::kIniSectionWinDirPrograms) == 0) {
                    for (const auto& kv : sec.entries) {
                        multiVals.push_back(kv.first + "=" + kv.second);
                    }
                    break;
                }
            }
        } else if (isMulti) {
            multiVals = GetAllOverrideValues(*st->overrides, secName, opt->key);
        }
        bool hasOverride = false;
        std::string curVal = isMulti
            ? (multiVals.empty() ? std::string("") : multiVals[0])
            : GetOverrideValue(*st->overrides, secName, opt->key, hasOverride);
        if (isMulti) hasOverride = !multiVals.empty();
        if (isWinDirProg && !hasOverride) {
            multiVals = GetDefaultWinDirProgramsList();
        }
        std::string displayVal = hasOverride ? curVal : opt->defaultValue;

        CheckDlgButton(hDlg, IDC_CHK_INI_DEFAULT, hasOverride ? BST_UNCHECKED : BST_CHECKED);

        ShowWindow(GetDlgItem(hDlg, IDC_COMBO_INI_VAL), useCombo ? SW_SHOW : SW_HIDE);
        ShowWindow(GetDlgItem(hDlg, IDC_EDIT_INI_VAL), (!isMulti && !useCombo) ? SW_SHOW : SW_HIDE);
        ShowWindow(GetDlgItem(hDlg, IDC_BTN_FIELD_BROWSE),
                   (!isMulti && !useCombo && opt->pathHint != IniPathHint::None) ? SW_SHOW : SW_HIDE);

        int multiCmd = isMulti ? SW_SHOW : SW_HIDE;
        ShowWindow(GetDlgItem(hDlg, IDC_LIST_FIELD_MULTI), multiCmd);
        ShowWindow(GetDlgItem(hDlg, IDC_BTN_MULTI_ADD), multiCmd);
        ShowWindow(GetDlgItem(hDlg, IDC_BTN_MULTI_DEL), multiCmd);
        ShowWindow(GetDlgItem(hDlg, IDC_BTN_MULTI_UP), multiCmd);
        ShowWindow(GetDlgItem(hDlg, IDC_BTN_MULTI_DOWN), multiCmd);
        ShowWindow(GetDlgItem(hDlg, IDC_STATIC_ISO_DRIVE), isIso ? SW_SHOW : SW_HIDE);
        ShowWindow(GetDlgItem(hDlg, IDC_COMBO_ISO_DRIVE), isIso ? SW_SHOW : SW_HIDE);

        if (isMulti) {
            HWND hLb = GetDlgItem(hDlg, IDC_LIST_FIELD_MULTI);
            SendMessageW(hLb, LB_RESETCONTENT, 0, 0);
            for (const auto& v : multiVals) {
                SendMessageW(hLb, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(Utf8ToWide(v).c_str()));
            }
            if (!multiVals.empty()) {
                SendMessageW(hLb, LB_SETCURSEL, 0, 0);
                if (isIso) SyncIsoDriveComboToEntry(hDlg, 0, Utf8ToWide(multiVals[0]));
            } else if (isIso) {
                RebuildIsoDriveCombo(hDlg, -1, 0);
            }
            BOOL en = hasOverride ? TRUE : FALSE;
            EnableWindow(hLb, en);
            EnableWindow(GetDlgItem(hDlg, IDC_BTN_MULTI_ADD), TRUE);
            EnableWindow(GetDlgItem(hDlg, IDC_BTN_MULTI_DEL), en);
            EnableWindow(GetDlgItem(hDlg, IDC_BTN_MULTI_UP), en);
            EnableWindow(GetDlgItem(hDlg, IDC_BTN_MULTI_DOWN), en);
            EnableWindow(GetDlgItem(hDlg, IDC_COMBO_ISO_DRIVE), TRUE);
        } else if (useCombo) {
            HWND hCombo = GetDlgItem(hDlg, IDC_COMBO_INI_VAL);
            SendMessageW(hCombo, CB_RESETCONTENT, 0, 0);
            int selIdx = 0;
            for (size_t i = 0; i < opt->enumChoices.size(); ++i) {
                const char* label = (i < opt->enumLabels.size()) ? opt->enumLabels[i] : opt->enumChoices[i];
                SendMessageW(hCombo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(Utf8ToWide(label).c_str()));
                if (_stricmp(displayVal.c_str(), opt->enumChoices[i]) == 0) {
                    selIdx = static_cast<int>(i);
                }
            }
            SendMessageW(hCombo, CB_SETCURSEL, selIdx, 0);
            EnableWindow(hCombo, hasOverride ? TRUE : FALSE);
        } else {
            SetDlgItemTextW(hDlg, IDC_EDIT_INI_VAL, Utf8ToWide(displayVal).c_str());
            EnableWindow(GetDlgItem(hDlg, IDC_EDIT_INI_VAL), hasOverride ? TRUE : FALSE);
            EnableWindow(GetDlgItem(hDlg, IDC_BTN_FIELD_BROWSE), hasOverride ? TRUE : FALSE);
        }

        // Focus the OK button so nothing in the description is highlighted
        SetFocus(GetDlgItem(hDlg, IDOK));
        return FALSE;
    }
    case WM_COMMAND: {
        if (!st) break;
        WORD id = LOWORD(wParam);
        WORD code = HIWORD(wParam);
        if (id == IDC_CHK_INI_DEFAULT) {
            bool isDef = (IsDlgButtonChecked(hDlg, IDC_CHK_INI_DEFAULT) == BST_CHECKED);
            if (isDef && _stricmp(st->opt->key, otvdm_const::kIniSectionWinDirPrograms) == 0) {
                HWND hLb = GetDlgItem(hDlg, IDC_LIST_FIELD_MULTI);
                SendMessageW(hLb, LB_RESETCONTENT, 0, 0);
                for (const auto& v : GetDefaultWinDirProgramsList()) {
                    SendMessageW(hLb, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(Utf8ToWide(v).c_str()));
                }
                SendMessageW(hLb, LB_SETCURSEL, 0, 0);
            }
            EnableWindow(GetDlgItem(hDlg, IDC_EDIT_INI_VAL), isDef ? FALSE : TRUE);
            EnableWindow(GetDlgItem(hDlg, IDC_COMBO_INI_VAL), isDef ? FALSE : TRUE);
            EnableWindow(GetDlgItem(hDlg, IDC_BTN_FIELD_BROWSE), isDef ? FALSE : TRUE);
            EnableWindow(GetDlgItem(hDlg, IDC_LIST_FIELD_MULTI), isDef ? FALSE : TRUE);
            EnableWindow(GetDlgItem(hDlg, IDC_BTN_MULTI_DEL), isDef ? FALSE : TRUE);
            EnableWindow(GetDlgItem(hDlg, IDC_BTN_MULTI_UP), isDef ? FALSE : TRUE);
            EnableWindow(GetDlgItem(hDlg, IDC_BTN_MULTI_DOWN), isDef ? FALSE : TRUE);
            return TRUE;
        }
        if (id == IDC_LIST_FIELD_MULTI && code == LBN_SELCHANGE && _stricmp(st->opt->key, "ISO") == 0) {
            HWND hLb = GetDlgItem(hDlg, IDC_LIST_FIELD_MULTI);
            LRESULT sel = SendMessageW(hLb, LB_GETCURSEL, 0, 0);
            if (sel != LB_ERR) {
                wchar_t buf[MAX_PATH * 2] = {};
                SendMessageW(hLb, LB_GETTEXT, static_cast<WPARAM>(sel), reinterpret_cast<LPARAM>(buf));
                SyncIsoDriveComboToEntry(hDlg, static_cast<int>(sel), buf);
            }
            return TRUE;
        }
        if (id == IDC_COMBO_ISO_DRIVE && code == CBN_SELCHANGE && _stricmp(st->opt->key, "ISO") == 0) {
            HWND hLb = GetDlgItem(hDlg, IDC_LIST_FIELD_MULTI);
            LRESULT sel = SendMessageW(hLb, LB_GETCURSEL, 0, 0);
            if (sel != LB_ERR) {
                wchar_t buf[MAX_PATH * 2] = {};
                SendMessageW(hLb, LB_GETTEXT, static_cast<WPARAM>(sel), reinterpret_cast<LPARAM>(buf));
                std::wstring path;
                wchar_t oldDrv = 0;
                SplitIsoEntryDrive(buf, path, oldDrv);
                std::wstring updated = FormatIsoEntryWithDrive(path, GetSelectedIsoDrive(hDlg));
                SendMessageW(hLb, LB_DELETESTRING, static_cast<WPARAM>(sel), 0);
                SendMessageW(hLb, LB_INSERTSTRING, static_cast<WPARAM>(sel), reinterpret_cast<LPARAM>(updated.c_str()));
                SendMessageW(hLb, LB_SETCURSEL, static_cast<WPARAM>(-1), 0);
                RebuildIsoDriveCombo(hDlg, -1, 0);
            }
            return TRUE;
        }
        if (id == IDC_BTN_MULTI_ADD) {
            bool isIso = (_stricmp(st->opt->key, "ISO") == 0);
            bool isWinDirProg = (_stricmp(st->opt->key, otvdm_const::kIniSectionWinDirPrograms) == 0);
            std::wstring addedEntry;
            if (isWinDirProg) {
                PromptAddWinDirProgram(hDlg, addedEntry);
            } else {
                const wchar_t* filter = isIso ? otvdm_const::kIsoFilter : L"All Files (*.*)\0*.*\0";
                std::wstring chosen = OpenFileDialog(hDlg, filter, L"Add Item");
                if (!chosen.empty()) {
                    addedEntry = isIso ? FormatIsoEntryWithDrive(chosen, GetSelectedIsoDrive(hDlg)) : chosen;
                }
            }
            if (!addedEntry.empty()) {
                CheckDlgButton(hDlg, IDC_CHK_INI_DEFAULT, BST_UNCHECKED);
                HWND hLb = GetDlgItem(hDlg, IDC_LIST_FIELD_MULTI);
                EnableWindow(hLb, TRUE);
                EnableWindow(GetDlgItem(hDlg, IDC_BTN_MULTI_DEL), TRUE);
                EnableWindow(GetDlgItem(hDlg, IDC_BTN_MULTI_UP), TRUE);
                EnableWindow(GetDlgItem(hDlg, IDC_BTN_MULTI_DOWN), TRUE);
                SendMessageW(hLb, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(addedEntry.c_str()));
                if (isIso) {
                    SendMessageW(hLb, LB_SETCURSEL, static_cast<WPARAM>(-1), 0);
                    RebuildIsoDriveCombo(hDlg, -1, 0);
                } else {
                    LRESULT cnt = SendMessageW(hLb, LB_GETCOUNT, 0, 0);
                    SendMessageW(hLb, LB_SETCURSEL, static_cast<WPARAM>(cnt - 1), 0);
                }
            }
            return TRUE;
        }
        if (id == IDC_BTN_MULTI_DEL) {
            HWND hLb = GetDlgItem(hDlg, IDC_LIST_FIELD_MULTI);
            LRESULT sel = SendMessageW(hLb, LB_GETCURSEL, 0, 0);
            if (sel != LB_ERR) {
                CheckDlgButton(hDlg, IDC_CHK_INI_DEFAULT, BST_UNCHECKED);
                SendMessageW(hLb, LB_DELETESTRING, static_cast<WPARAM>(sel), 0);
                if (_stricmp(st->opt->key, "ISO") == 0) {
                    RebuildIsoDriveCombo(hDlg, -1, 0);
                }
            }
            return TRUE;
        }
        if (id == IDC_BTN_MULTI_UP || id == IDC_BTN_MULTI_DOWN) {
            HWND hLb = GetDlgItem(hDlg, IDC_LIST_FIELD_MULTI);
            LRESULT sel = SendMessageW(hLb, LB_GETCURSEL, 0, 0);
            LRESULT cnt = SendMessageW(hLb, LB_GETCOUNT, 0, 0);
            LRESULT target = (id == IDC_BTN_MULTI_UP) ? (sel - 1) : (sel + 1);
            if (sel != LB_ERR && target >= 0 && target < cnt) {
                CheckDlgButton(hDlg, IDC_CHK_INI_DEFAULT, BST_UNCHECKED);
                wchar_t buf[MAX_PATH * 2] = {};
                SendMessageW(hLb, LB_GETTEXT, static_cast<WPARAM>(sel), reinterpret_cast<LPARAM>(buf));
                SendMessageW(hLb, LB_DELETESTRING, static_cast<WPARAM>(sel), 0);
                SendMessageW(hLb, LB_INSERTSTRING, static_cast<WPARAM>(target), reinterpret_cast<LPARAM>(buf));
                SendMessageW(hLb, LB_SETCURSEL, static_cast<WPARAM>(target), 0);
            }
            return TRUE;
        }
        if (id == IDC_BTN_FIELD_BROWSE) {
            std::wstring chosen;
            if (st->opt->pathHint == IniPathHint::Directory) {
                chosen = BrowseFolderDialog(hDlg, LoadLocString(IDS_BROWSE_DIR, L"Select directory:").c_str());
            } else {
                chosen = OpenFileDialog(hDlg, L"All Files (*.*)\0*.*\0", L"Select file");
            }
            if (!chosen.empty()) {
                SetDlgItemTextW(hDlg, IDC_EDIT_INI_VAL, chosen.c_str());
            }
            return TRUE;
        }
        if (id == IDOK) {
            const char* secName = GetIniSectionForCategory(st->opt->category);
            bool isDef = (IsDlgButtonChecked(hDlg, IDC_CHK_INI_DEFAULT) == BST_CHECKED);
            if (_stricmp(st->opt->key, otvdm_const::kIniSectionWinDirPrograms) == 0) {
                for (auto it = st->overrides->begin(); it != st->overrides->end();) {
                    if (_stricmp(it->section.c_str(), otvdm_const::kIniSectionWinDirPrograms) == 0) {
                        it = st->overrides->erase(it);
                    } else {
                        ++it;
                    }
                }
                if (!isDef) {
                    HWND hLb = GetDlgItem(hDlg, IDC_LIST_FIELD_MULTI);
                    LRESULT cnt = SendMessageW(hLb, LB_GETCOUNT, 0, 0);
                    IniSectionOverrides sec;
                    sec.section = otvdm_const::kIniSectionWinDirPrograms;
                    for (LRESULT i = 0; i < cnt; ++i) {
                        wchar_t buf[MAX_PATH * 2] = {};
                        SendMessageW(hLb, LB_GETTEXT, static_cast<WPARAM>(i), reinterpret_cast<LPARAM>(buf));
                        std::string item = WideToUtf8(buf);
                        size_t eq = item.find('=');
                        if (eq != std::string::npos && eq > 0) {
                            sec.entries.emplace_back(item.substr(0, eq), item.substr(eq + 1));
                        }
                    }
                    if (!sec.entries.empty()) st->overrides->push_back(std::move(sec));
                }
            } else if (st->opt->allowMultiple) {
                if (isDef) {
                    SetAllOverrideValues(*st->overrides, secName, st->opt->key, {});
                } else {
                    HWND hLb = GetDlgItem(hDlg, IDC_LIST_FIELD_MULTI);
                    LRESULT cnt = SendMessageW(hLb, LB_GETCOUNT, 0, 0);
                    std::vector<std::string> vals;
                    for (LRESULT i = 0; i < cnt; ++i) {
                        wchar_t buf[MAX_PATH * 2] = {};
                        SendMessageW(hLb, LB_GETTEXT, static_cast<WPARAM>(i), reinterpret_cast<LPARAM>(buf));
                        if (buf[0]) vals.push_back(WideToUtf8(buf));
                    }
                    SetAllOverrideValues(*st->overrides, secName, st->opt->key, vals);
                }
            } else if (isDef) {
                SetOverrideValue(*st->overrides, secName, st->opt->key, nullptr);
            } else {
                bool useCombo = (st->opt->kind == IniValueKind::Bool01 || st->opt->kind == IniValueKind::Enum);
                std::string val;
                if (useCombo) {
                    LRESULT sel = SendDlgItemMessageW(hDlg, IDC_COMBO_INI_VAL, CB_GETCURSEL, 0, 0);
                    if (sel != CB_ERR && static_cast<size_t>(sel) < st->opt->enumChoices.size()) {
                        val = st->opt->enumChoices[static_cast<size_t>(sel)];
                    }
                } else {
                    wchar_t buf[512] = {};
                    GetDlgItemTextW(hDlg, IDC_EDIT_INI_VAL, buf, 512);
                    val = WideToUtf8(buf);
                }
                SetOverrideValue(*st->overrides, secName, st->opt->key, &val);
            }
            EndDialog(hDlg, IDOK);
            return TRUE;
        }
        if (id == IDCANCEL) {
            EndDialog(hDlg, IDCANCEL);
            return TRUE;
        }
        break;
    }
    }
    return FALSE;
}

constexpr int kIdIniInfoBase = 20000;
constexpr int kIdIniCtrlBase = 21000;
constexpr int kIdIniEditBase = 22000;
constexpr int kIdIniHintBase = 23000;

std::wstring FormatComplexDisplayValue(IniEditorState* st, const IniOptionDef& opt, bool& outHasOverride) {
    outHasOverride = false;
    const char* secName = GetIniSectionForCategory(opt.category);
    if (_stricmp(opt.key, otvdm_const::kIniSectionWinDirPrograms) == 0) {
        std::vector<std::string> items;
        for (const auto& sec : *st->overrides) {
            if (_stricmp(sec.section.c_str(), otvdm_const::kIniSectionWinDirPrograms) == 0) {
                for (const auto& kv : sec.entries) items.push_back(kv.first + "=" + kv.second);
                break;
            }
        }
        outHasOverride = !items.empty();
        if (items.size() == 1) return Utf8ToWide(items[0]);
        if (items.size() > 1) return std::to_wstring(items.size()) + L" items (" + Utf8ToWide(items[0]) + L", ...)";
        return L"Default (4 items: NOTEPAD.EXE, WRITE.EXE, PBRUSH.EXE, WINHELP.EXE)";
    }
    if (opt.allowMultiple) {
        auto multi = GetAllOverrideValues(*st->overrides, secName, opt.key);
        outHasOverride = !multi.empty();
        if (multi.size() == 1) return Utf8ToWide(multi[0]);
        if (multi.size() > 1) return std::to_wstring(multi.size()) + L" items (" + Utf8ToWide(multi[0]) + L", ...)";
        return L"Default (none)";
    }
    std::string val = GetOverrideValue(*st->overrides, secName, opt.key, outHasOverride);
    if (outHasOverride) return Utf8ToWide(val);
    std::wstring def = (!opt.defaultValue || !opt.defaultValue[0]) ? L"(empty)" : Utf8ToWide(opt.defaultValue);
    return L"Default (" + def + L")";
}

void UpdateResetCurrentButton(IniEditorState* st) {
    if (!st || !st->hParentDlg) return;
    HWND hBtn = GetDlgItem(st->hParentDlg, IDC_BTN_INI_RESET_CUR);
    if (!hBtn) return;
    bool en = (st->selectedRow >= 0 &&
               static_cast<size_t>(st->selectedRow) < st->rows.size() &&
               st->rows[static_cast<size_t>(st->selectedRow)].hasOverride);
    EnableWindow(hBtn, en ? TRUE : FALSE);
}

void SetSelectedIniRow(IniEditorState* st, int row) {
    if (!st) return;
    if (row < -1 || (row >= 0 && static_cast<size_t>(row) >= st->rows.size())) row = -1;
    if (st->selectedRow != row) {
        st->selectedRow = row;
        if (st->hScrollPane) InvalidateRect(st->hScrollPane, nullptr, TRUE);
    }
    UpdateResetCurrentButton(st);
}

void CommitIntRowEdit(IniEditorState* st, size_t rowIdx) {
    if (!st || rowIdx >= st->rows.size()) return;
    IniRowWidgets& row = st->rows[rowIdx];
    const auto& opt = GetOtvdmIniSchema()[row.schemaIdx];
    if (opt.kind != IniValueKind::Int || !row.hControl) return;

    wchar_t buf[64] = {};
    GetWindowTextW(row.hControl, buf, 64);
    std::wstring s(buf);
    while (!s.empty() && iswspace(s.front())) s.erase(s.begin());
    while (!s.empty() && iswspace(s.back())) s.pop_back();

    if (s.empty()) {
        SetOverrideValue(*st->overrides, otvdm_const::kIniSectionOtvdm, opt.key, nullptr);
        row.hasOverride = false;
        UpdateResetCurrentButton(st);
        return;
    }

    wchar_t* endPtr = nullptr;
    long long parsed = wcstoll(s.c_str(), &endPtr, 10);
    if (endPtr == s.c_str() || *endPtr != L'\0') {
        bool had = false;
        std::string prev = GetOverrideValue(*st->overrides, otvdm_const::kIniSectionOtvdm, opt.key, had);
        SetWindowTextW(row.hControl, had ? Utf8ToWide(prev).c_str() : L"");
        return;
    }

    if (parsed < opt.minInt) parsed = opt.minInt;
    if (parsed > opt.maxInt) parsed = opt.maxInt;
    std::string norm = std::to_string(static_cast<int>(parsed));
    std::wstring wNorm = Utf8ToWide(norm);
    if (wNorm != s) {
        SetWindowTextW(row.hControl, wNorm.c_str());
    }
    SetOverrideValue(*st->overrides, otvdm_const::kIniSectionOtvdm, opt.key, &norm);
    row.hasOverride = true;
    UpdateResetCurrentButton(st);
}

LRESULT CALLBACK IniIntEditSubclassProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam,
                                         UINT_PTR uIdSubclass, DWORD_PTR dwRefData) {
    if (msg == WM_GETDLGCODE && lParam) {
        auto* m = reinterpret_cast<MSG*>(lParam);
        if (m->message == WM_KEYDOWN && m->wParam == VK_RETURN) {
            return DLGC_WANTMESSAGE;
        }
    }
    if (msg == WM_KEYDOWN && wParam == VK_RETURN) {
        auto* st = reinterpret_cast<IniEditorState*>(dwRefData);
        CommitIntRowEdit(st, static_cast<size_t>(uIdSubclass));
        SetFocus(GetParent(hwnd));
        return 0;
    }
    if (msg == WM_CHAR && wParam == VK_RETURN) {
        return 0;
    }
    if (msg == WM_NCDESTROY) {
        RemoveWindowSubclass(hwnd, IniIntEditSubclassProc, uIdSubclass);
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

void CommitAllIntEdits(IniEditorState* st) {
    if (!st) return;
    for (size_t i = 0; i < st->rows.size(); ++i) {
        CommitIntRowEdit(st, i);
    }
}

void LayoutIniScrollRows(IniEditorState* st) {
    if (!st || !st->hScrollPane) return;
    RECT rc = {};
    GetClientRect(st->hScrollPane, &rc);
    int W = rc.right - rc.left;
    if (W <= 40) return;

    int labelH = st->textHeight + 4;
    int editH = st->textHeight + 10;
    int btnSize = (st->textHeight + 8 > 24) ? (st->textHeight + 8) : 24;
    int hintW = st->charWidth * 10;

    int nameW = st->maxNamePx;
    int maxAllowedNameW = (W * 55) / 100;
    if (nameW > maxAllowedNameW) nameW = maxAllowedNameW;
    if (nameW < 100) nameW = 100;
    int infoX = 10 + nameW + 6;
    int ctrlX = infoX + btnSize + 6;
    int ctrlW = W - ctrlX - 10;
    if (ctrlW < 80) ctrlW = 80;

    int nControls = 0;
    for (const auto& r : st->rows) {
        if (r.hLabel) ++nControls;
        if (r.hInfoBtn) ++nControls;
        if (r.hControl) ++nControls;
        if (r.hRangeHint) ++nControls;
        if (r.hEditBtn) ++nControls;
    }
    if (nControls == 0) return;

    HDWP hdwp = BeginDeferWindowPos(nControls);
    const auto& schema = GetOtvdmIniSchema();
    for (size_t i = 0; i < st->rows.size(); ++i) {
        const auto& r = st->rows[i];
        const auto& opt = schema[r.schemaIdx];
        int y = static_cast<int>(i) * st->rowHeight - st->scrollY;

        if (r.hLabel) {
            hdwp = DeferWindowPos(hdwp, r.hLabel, nullptr, 10, y + (st->rowHeight - labelH) / 2, nameW, labelH, SWP_NOZORDER | SWP_NOACTIVATE);
        }
        if (r.hInfoBtn) {
            hdwp = DeferWindowPos(hdwp, r.hInfoBtn, nullptr, infoX, y + (st->rowHeight - btnSize) / 2, btnSize, btnSize, SWP_NOZORDER | SWP_NOACTIVATE);
        }
        if (opt.kind == IniValueKind::Bool01 || opt.kind == IniValueKind::Enum) {
            if (r.hControl) {
                int comboH = editH;
                RECT crc = {};
                if (GetWindowRect(r.hControl, &crc) && (crc.bottom - crc.top) > 0) {
                    comboH = crc.bottom - crc.top;
                }
                hdwp = DeferWindowPos(hdwp, r.hControl, nullptr, ctrlX, y + (st->rowHeight - comboH) / 2, ctrlW, editH * 6, SWP_NOZORDER | SWP_NOACTIVATE);
            }
        } else if (opt.kind == IniValueKind::Int) {
            int editW = (ctrlW > hintW + 40) ? (ctrlW - hintW - 8) : ctrlW;
            if (r.hControl) {
                hdwp = DeferWindowPos(hdwp, r.hControl, nullptr, ctrlX, y + (st->rowHeight - editH) / 2, editW, editH, SWP_NOZORDER | SWP_NOACTIVATE);
            }
            if (r.hRangeHint) {
                hdwp = DeferWindowPos(hdwp, r.hRangeHint, nullptr, ctrlX + editW + 8, y + (st->rowHeight - labelH) / 2, hintW, labelH, SWP_NOZORDER | SWP_NOACTIVATE);
            }
        } else {
            int valW = (ctrlW > btnSize + 10) ? (ctrlW - btnSize - 8) : ctrlW;
            if (r.hControl) {
                hdwp = DeferWindowPos(hdwp, r.hControl, nullptr, ctrlX, y + (st->rowHeight - labelH) / 2, valW, labelH, SWP_NOZORDER | SWP_NOACTIVATE);
            }
            if (r.hEditBtn) {
                hdwp = DeferWindowPos(hdwp, r.hEditBtn, nullptr, ctrlX + valW + 8, y + (st->rowHeight - btnSize) / 2, btnSize, btnSize, SWP_NOZORDER | SWP_NOACTIVATE);
            }
        }
    }
    EndDeferWindowPos(hdwp);
}

void UpdateIniScrollBar(IniEditorState* st) {
    if (!st || !st->hScrollPane) return;
    RECT rc = {};
    GetClientRect(st->hScrollPane, &rc);
    int pageH = rc.bottom - rc.top;
    int totalH = static_cast<int>(st->rows.size()) * st->rowHeight;
    int maxScroll = (totalH > pageH) ? (totalH - pageH) : 0;
    if (st->scrollY > maxScroll) st->scrollY = maxScroll;
    if (st->scrollY < 0) st->scrollY = 0;

    SCROLLINFO si = {};
    si.cbSize = sizeof(si);
    si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
    si.nMin = 0;
    si.nMax = (totalH > 0) ? (totalH - 1) : 0;
    si.nPage = (pageH > 0) ? static_cast<UINT>(pageH) : 1;
    si.nPos = st->scrollY;
    SetScrollInfo(st->hScrollPane, SB_VERT, &si, TRUE);
}

void ScrollIniPaneTo(IniEditorState* st, int newY) {
    if (!st || !st->hScrollPane) return;
    RECT rc = {};
    GetClientRect(st->hScrollPane, &rc);
    int pageH = rc.bottom - rc.top;
    int totalH = static_cast<int>(st->rows.size()) * st->rowHeight;
    int maxScroll = (totalH > pageH) ? (totalH - pageH) : 0;
    if (newY < 0) newY = 0;
    if (newY > maxScroll) newY = maxScroll;
    if (newY == st->scrollY) return;
    st->scrollY = newY;
    UpdateIniScrollBar(st);
    LayoutIniScrollRows(st);
    UpdateResetCurrentButton(st);
    InvalidateRect(st->hScrollPane, nullptr, TRUE);
}

void ShowIniOptionInfoPopup(HWND hDlg, IniEditorState* st, int row) {
    if (row < 0 || static_cast<size_t>(row) >= st->visibleSchemaIndices.size()) return;
    const auto& opt = GetOtvdmIniSchema()[st->visibleSchemaIndices[static_cast<size_t>(row)]];
    std::wstring title = Utf8ToWide(opt.key) + L" - Option Info";
    std::wstring body = Utf8ToWide(opt.description) +
                        L"\r\n\r\nDefault value: " +
                        ((!opt.defaultValue || !opt.defaultValue[0]) ? L"(empty)" : Utf8ToWide(opt.defaultValue));
    MessageBoxW(hDlg, body.c_str(), title.c_str(), MB_OK | MB_ICONINFORMATION);
}

void OpenSelectedIniFieldEditor(HWND hDlg, IniEditorState* st, int row) {
    if (row < 0 || static_cast<size_t>(row) >= st->visibleSchemaIndices.size()) return;
    size_t schemaIdx = st->visibleSchemaIndices[static_cast<size_t>(row)];
    IniFieldEditState fst;
    fst.opt = &GetOtvdmIniSchema()[schemaIdx];
    fst.overrides = st->overrides;
    if (DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_INI_FIELD_EDIT),
                        hDlg, IniFieldEditProc, reinterpret_cast<LPARAM>(&fst)) == IDOK) {
        if (static_cast<size_t>(row) < st->rows.size()) {
            IniRowWidgets& rw = st->rows[static_cast<size_t>(row)];
            std::wstring text = FormatComplexDisplayValue(st, *fst.opt, rw.hasOverride);
            if (rw.hControl) {
                SetWindowTextW(rw.hControl, text.c_str());
                InvalidateRect(rw.hControl, nullptr, TRUE);
            }
            UpdateResetCurrentButton(st);
        }
    }
}

void PopulateIniList(HWND hDlg, IniEditorState* st) {
    if (!st || !st->hScrollPane) return;
    for (const auto& r : st->rows) {
        if (r.hLabel) DestroyWindow(r.hLabel);
        if (r.hInfoBtn) DestroyWindow(r.hInfoBtn);
        if (r.hControl) DestroyWindow(r.hControl);
        if (r.hRangeHint) DestroyWindow(r.hRangeHint);
        if (r.hEditBtn) DestroyWindow(r.hEditBtn);
    }
    st->rows.clear();
    st->visibleSchemaIndices.clear();
    st->scrollY = 0;
    st->selectedRow = -1;

    int catSel = static_cast<int>(SendDlgItemMessageW(hDlg, IDC_COMBO_INI_CAT, CB_GETCURSEL, 0, 0));
    const auto& schema = GetOtvdmIniSchema();
    HINSTANCE hInst = GetModuleHandleW(nullptr);

    for (size_t i = 0; i < schema.size(); ++i) {
        const auto& opt = schema[i];
        if (catSel > 0 && static_cast<int>(opt.category) != (catSel - 1)) continue;

        int row = static_cast<int>(st->visibleSchemaIndices.size());
        st->visibleSchemaIndices.push_back(i);
        const char* secName = GetIniSectionForCategory(opt.category);

        IniRowWidgets rw;
        rw.schemaIdx = i;

        std::wstring wKey = Utf8ToWide(opt.key);
        rw.hLabel = CreateWindowExW(0, L"STATIC", wKey.c_str(),
                                    WS_CHILD | WS_VISIBLE | SS_LEFT | SS_CENTERIMAGE | SS_ENDELLIPSIS,
                                    0, 0, 100, 20, st->hScrollPane, nullptr, hInst, nullptr);
        if (st->hFont) SendMessageW(rw.hLabel, WM_SETFONT, reinterpret_cast<WPARAM>(st->hFont), FALSE);

        rw.hInfoBtn = CreateWindowExW(0, L"BUTTON", L"i",
                                      WS_CHILD | WS_VISIBLE | BS_OWNERDRAW | WS_TABSTOP,
                                      0, 0, 22, 22, st->hScrollPane,
                                      reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdIniInfoBase + row)),
                                      hInst, nullptr);

        if (opt.kind == IniValueKind::Bool01 || opt.kind == IniValueKind::Enum) {
            rw.hControl = CreateWindowExW(0, L"COMBOBOX", nullptr,
                                          WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP,
                                          0, 0, 120, 180, st->hScrollPane,
                                          reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdIniCtrlBase + row)),
                                          hInst, nullptr);
            if (st->hFont) SendMessageW(rw.hControl, WM_SETFONT, reinterpret_cast<WPARAM>(st->hFont), FALSE);

            std::wstring defLabel = L"Default (" + Utf8ToWide(opt.defaultValue) + L")";
            SendMessageW(rw.hControl, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(defLabel.c_str()));

            bool hasOverride = false;
            std::string curVal = GetOverrideValue(*st->overrides, secName, opt.key, hasOverride);
            int selIdx = 0;
            for (size_t c = 0; c < opt.enumChoices.size(); ++c) {
                const char* label = (c < opt.enumLabels.size() && opt.enumLabels[c] && opt.enumLabels[c][0])
                                        ? opt.enumLabels[c]
                                        : opt.enumChoices[c];
                SendMessageW(rw.hControl, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(Utf8ToWide(label).c_str()));
                if (hasOverride && _stricmp(curVal.c_str(), opt.enumChoices[c]) == 0) {
                    selIdx = static_cast<int>(1 + c);
                }
            }
            SendMessageW(rw.hControl, CB_SETCURSEL, selIdx, 0);
            rw.hasOverride = hasOverride;
        } else if (opt.kind == IniValueKind::Int) {
            bool hasOverride = false;
            std::string curVal = GetOverrideValue(*st->overrides, secName, opt.key, hasOverride);
            rw.hasOverride = hasOverride;

            rw.hControl = CreateWindowExW(0, L"EDIT", hasOverride ? Utf8ToWide(curVal).c_str() : L"",
                                          WS_CHILD | WS_VISIBLE | WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL,
                                          0, 0, 100, 22, st->hScrollPane,
                                          reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdIniCtrlBase + row)),
                                          hInst, nullptr);
            if (st->hFont) SendMessageW(rw.hControl, WM_SETFONT, reinterpret_cast<WPARAM>(st->hFont), FALSE);
            SetWindowSubclass(rw.hControl, IniIntEditSubclassProc, static_cast<UINT_PTR>(row),
                              reinterpret_cast<DWORD_PTR>(st));

            std::wstring cue = (!opt.defaultValue || !opt.defaultValue[0])
                                   ? L"Default (none)"
                                   : (L"Default (" + Utf8ToWide(opt.defaultValue) + L")");
            SendMessageW(rw.hControl, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(cue.c_str()));

            std::wstring hint = (opt.maxInt == INT_MAX)
                                    ? (L">= " + std::to_wstring(opt.minInt))
                                    : (std::to_wstring(opt.minInt) + L".." + std::to_wstring(opt.maxInt));
            rw.hRangeHint = CreateWindowExW(0, L"STATIC", hint.c_str(),
                                            WS_CHILD | WS_VISIBLE | SS_LEFT | SS_CENTERIMAGE,
                                            0, 0, 54, 18, st->hScrollPane,
                                            reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdIniHintBase + row)),
                                            hInst, nullptr);
            if (st->hFont) SendMessageW(rw.hRangeHint, WM_SETFONT, reinterpret_cast<WPARAM>(st->hFont), FALSE);
        } else {
            std::wstring valText = FormatComplexDisplayValue(st, opt, rw.hasOverride);
            rw.hControl = CreateWindowExW(0, L"STATIC", valText.c_str(),
                                          WS_CHILD | WS_VISIBLE | SS_LEFT | SS_CENTERIMAGE | SS_PATHELLIPSIS | SS_NOTIFY,
                                          0, 0, 120, 18, st->hScrollPane,
                                          reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdIniCtrlBase + row)),
                                          hInst, nullptr);
            if (st->hFont) SendMessageW(rw.hControl, WM_SETFONT, reinterpret_cast<WPARAM>(st->hFont), FALSE);

            rw.hEditBtn = CreateWindowExW(0, L"BUTTON", L"...",
                                          WS_CHILD | WS_VISIBLE | BS_OWNERDRAW | WS_TABSTOP,
                                          0, 0, 24, 22, st->hScrollPane,
                                          reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdIniEditBase + row)),
                                          hInst, nullptr);
        }

        st->rows.push_back(rw);
    }

    UpdateIniScrollBar(st);
    LayoutIniScrollRows(st);
    UpdateResetCurrentButton(st);
    InvalidateRect(st->hScrollPane, nullptr, TRUE);
}

LRESULT CALLBACK IniScrollPaneProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* st = reinterpret_cast<IniEditorState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
    case WM_CREATE: {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        st = reinterpret_cast<IniEditorState*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
        return 0;
    }
    case WM_SIZE:
        if (st) {
            UpdateIniScrollBar(st);
            LayoutIniScrollRows(st);
        }
        return 0;
    case WM_ERASEBKGND: {
        HDC hdc = reinterpret_cast<HDC>(wParam);
        RECT rc = {};
        GetClientRect(hwnd, &rc);
        FillRect(hdc, &rc, GetSysColorBrush(COLOR_WINDOW));
        return 1;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps = {};
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc = {};
        GetClientRect(hwnd, &rc);
        FillRect(hdc, &rc, GetSysColorBrush(COLOR_WINDOW));
        if (st && st->selectedRow >= 0 && static_cast<size_t>(st->selectedRow) < st->rows.size()) {
            int y = st->selectedRow * st->rowHeight - st->scrollY;
            RECT bar = {0, y + 4, 4, y + st->rowHeight - 4};
            HBRUSH accent = CreateSolidBrush(RGB(0, 102, 204));
            FillRect(hdc, &bar, accent);
            DeleteObject(accent);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_LBUTTONDOWN: {
        if (st) {
            int y = static_cast<short>(HIWORD(lParam)) + st->scrollY;
            int row = (st->rowHeight > 0) ? (y / st->rowHeight) : -1;
            if (row >= 0 && static_cast<size_t>(row) < st->rows.size()) {
                SetSelectedIniRow(st, row);
            }
            SetFocus(hwnd);
        }
        return 0;
    }
    case WM_CTLCOLORSTATIC: {
        HDC hdc = reinterpret_cast<HDC>(wParam);
        HWND hCtl = reinterpret_cast<HWND>(lParam);
        int ctlId = GetDlgCtrlID(hCtl);
        SetBkMode(hdc, TRANSPARENT);
        if (st && ctlId >= kIdIniCtrlBase && ctlId < kIdIniEditBase) {
            size_t row = static_cast<size_t>(ctlId - kIdIniCtrlBase);
            bool hasOv = (row < st->rows.size()) ? st->rows[row].hasOverride : false;
            SetTextColor(hdc, hasOv ? RGB(0, 90, 175) : RGB(115, 115, 115));
        } else if (ctlId >= kIdIniHintBase) {
            SetTextColor(hdc, RGB(130, 130, 130));
        } else {
            SetTextColor(hdc, GetSysColor(COLOR_WINDOWTEXT));
        }
        return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_WINDOW));
    }
    case WM_DRAWITEM: {
        auto* dis = reinterpret_cast<LPDRAWITEMSTRUCT>(lParam);
        if (!dis) break;
        FillRect(dis->hDC, &dis->rcItem, GetSysColorBrush(COLOR_WINDOW));
        COLORREF fg = (dis->itemState & ODS_SELECTED) ? RGB(0, 90, 175) : RGB(80, 95, 115);
        HPEN pen = CreatePen(PS_SOLID, 1, fg);
        HGDIOBJ oldPen = SelectObject(dis->hDC, pen);
        HGDIOBJ oldBrush = SelectObject(dis->hDC, GetStockObject(NULL_BRUSH));
        int cx = (dis->rcItem.left + dis->rcItem.right) / 2;
        int cy = (dis->rcItem.top + dis->rcItem.bottom) / 2;

        if (dis->CtlID >= kIdIniInfoBase && dis->CtlID < kIdIniCtrlBase) {
            Ellipse(dis->hDC, cx - 7, cy - 7, cx + 8, cy + 8);
            SetBkMode(dis->hDC, TRANSPARENT);
            SetTextColor(dis->hDC, fg);
            RECT tr = {cx - 6, cy - 7, cx + 7, cy + 7};
            HFONT useFont = (st && st->hFont) ? st->hFont : static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
            HGDIOBJ oldFont = SelectObject(dis->hDC, useFont);
            DrawTextW(dis->hDC, L"i", 1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            SelectObject(dis->hDC, oldFont);
        } else if (dis->CtlID >= kIdIniEditBase && dis->CtlID < kIdIniHintBase) {
            Rectangle(dis->hDC, cx - 6, cy - 5, cx + 5, cy + 6);
            MoveToEx(dis->hDC, cx - 1, cy + 1, nullptr);
            LineTo(dis->hDC, cx + 7, cy - 7);
        }

        if (dis->itemState & ODS_FOCUS) {
            DrawFocusRect(dis->hDC, &dis->rcItem);
        }
        SelectObject(dis->hDC, oldBrush);
        SelectObject(dis->hDC, oldPen);
        DeleteObject(pen);
        return TRUE;
    }
    case WM_VSCROLL: {
        if (!st) break;
        SCROLLINFO si = {};
        si.cbSize = sizeof(si);
        si.fMask = SIF_ALL;
        GetScrollInfo(hwnd, SB_VERT, &si);
        int pos = si.nPos;
        switch (LOWORD(wParam)) {
        case SB_LINEUP:     pos -= st->rowHeight; break;
        case SB_LINEDOWN:   pos += st->rowHeight; break;
        case SB_PAGEUP:     pos -= static_cast<int>(si.nPage); break;
        case SB_PAGEDOWN:   pos += static_cast<int>(si.nPage); break;
        case SB_THUMBTRACK: pos = si.nTrackPos; break;
        }
        ScrollIniPaneTo(st, pos);
        return 0;
    }
    case WM_MOUSEWHEEL: {
        if (!st) break;
        int delta = GET_WHEEL_DELTA_WPARAM(wParam);
        ScrollIniPaneTo(st, st->scrollY - (delta * st->rowHeight * 2) / WHEEL_DELTA);
        return 0;
    }
    case WM_COMMAND: {
        if (!st) break;
        int id = LOWORD(wParam);
        WORD code = HIWORD(wParam);
        if (id >= kIdIniInfoBase && id < kIdIniCtrlBase) {
            int row = id - kIdIniInfoBase;
            if (code == BN_SETFOCUS || code == BN_CLICKED) SetSelectedIniRow(st, row);
            if (code == BN_CLICKED) {
                ShowIniOptionInfoPopup(st->hParentDlg, st, row);
            }
            return 0;
        }
        if (id >= kIdIniEditBase && id < kIdIniHintBase) {
            int row = id - kIdIniEditBase;
            if (code == BN_SETFOCUS || code == BN_CLICKED) SetSelectedIniRow(st, row);
            if (code == BN_CLICKED) {
                OpenSelectedIniFieldEditor(st->hParentDlg, st, row);
            }
            return 0;
        }
        if (id >= kIdIniCtrlBase && id < kIdIniEditBase) {
            int row = id - kIdIniCtrlBase;
            if (row < 0 || static_cast<size_t>(row) >= st->rows.size()) break;
            const auto& opt = GetOtvdmIniSchema()[st->rows[static_cast<size_t>(row)].schemaIdx];
            const char* secName = GetIniSectionForCategory(opt.category);
            if (code == CBN_SETFOCUS || code == EN_SETFOCUS) {
                SetSelectedIniRow(st, row);
                return 0;
            }
            if ((opt.kind == IniValueKind::Bool01 || opt.kind == IniValueKind::Enum) && code == CBN_SELCHANGE) {
                SetSelectedIniRow(st, row);
                HWND hCb = st->rows[static_cast<size_t>(row)].hControl;
                LRESULT sel = SendMessageW(hCb, CB_GETCURSEL, 0, 0);
                if (sel == 0) {
                    SetOverrideValue(*st->overrides, secName, opt.key, nullptr);
                    st->rows[static_cast<size_t>(row)].hasOverride = false;
                } else if (sel > 0 && static_cast<size_t>(sel - 1) < opt.enumChoices.size()) {
                    std::string val = opt.enumChoices[static_cast<size_t>(sel - 1)];
                    SetOverrideValue(*st->overrides, secName, opt.key, &val);
                    st->rows[static_cast<size_t>(row)].hasOverride = true;
                }
                UpdateResetCurrentButton(st);
                return 0;
            }
            if (opt.kind == IniValueKind::Int && code == EN_CHANGE) {
                wchar_t buf[64] = {};
                GetWindowTextW(st->rows[static_cast<size_t>(row)].hControl, buf, 64);
                st->rows[static_cast<size_t>(row)].hasOverride = (buf[0] != L'\0');
                SetSelectedIniRow(st, row);
                return 0;
            }
            if (opt.kind == IniValueKind::Int && code == EN_KILLFOCUS) {
                CommitIntRowEdit(st, static_cast<size_t>(row));
                return 0;
            }
            if (opt.kind == IniValueKind::String && code == STN_CLICKED) {
                SetSelectedIniRow(st, row);
                OpenSelectedIniFieldEditor(st->hParentDlg, st, row);
                return 0;
            }
        }
        break;
    }
    case WM_DESTROY:
        if (st) {
            st->rows.clear();
            st->hScrollPane = nullptr;
        }
        break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void MeasureIniSchemaWidths(HWND hDlg, IniEditorState* st) {
    if (!st) return;
    HDC hdc = GetDC(hDlg);
    HGDIOBJ oldF = st->hFont ? SelectObject(hdc, st->hFont) : nullptr;
    int maxName = 160;
    int maxCtrl = 240;
    for (const auto& opt : GetOtvdmIniSchema()) {
        std::wstring wKey = Utf8ToWide(opt.key);
        SIZE sz = {};
        if (GetTextExtentPoint32W(hdc, wKey.c_str(), static_cast<int>(wKey.size()), &sz)) {
            if (sz.cx > maxName) maxName = sz.cx;
        }
        if (opt.defaultValue && opt.defaultValue[0]) {
            std::wstring def = L"Default (" + Utf8ToWide(opt.defaultValue) + L")";
            if (GetTextExtentPoint32W(hdc, def.c_str(), static_cast<int>(def.size()), &sz)) {
                if (sz.cx > maxCtrl) maxCtrl = sz.cx;
            }
        }
        for (const char* lbl : opt.enumLabels) {
            if (!lbl) continue;
            std::wstring wLbl = Utf8ToWide(lbl);
            if (GetTextExtentPoint32W(hdc, wLbl.c_str(), static_cast<int>(wLbl.size()), &sz)) {
                if (sz.cx > maxCtrl) maxCtrl = sz.cx;
            }
        }
    }
    if (oldF) SelectObject(hdc, oldF);
    ReleaseDC(hDlg, hdc);
    st->maxNamePx = maxName + 12;
    st->maxCtrlPx = maxCtrl + 38;
}

void InitIniEditorControls(HWND hDlg, IniEditorState* st) {
    st->hParentDlg = hDlg;
    st->hFont = reinterpret_cast<HFONT>(SendMessageW(hDlg, WM_GETFONT, 0, 0));

    // Compute DPI-aware row height and column widths from dialog font
    if (st->hFont) {
        HDC hdc = GetDC(hDlg);
        HGDIOBJ oldF = SelectObject(hdc, st->hFont);
        TEXTMETRICW tm = {};
        if (GetTextMetricsW(hdc, &tm)) {
            st->textHeight = (tm.tmHeight > 12) ? tm.tmHeight : 12;
            st->charWidth = (tm.tmAveCharWidth > 6) ? tm.tmAveCharWidth : 6;
            int editH = st->textHeight + 10;
            st->rowHeight = (editH + 14 > 38) ? (editH + 14) : 38;
        }
        SelectObject(hdc, oldF);
        ReleaseDC(hDlg, hdc);
    }
    MeasureIniSchemaWidths(hDlg, st);

    HWND hCat = GetDlgItem(hDlg, IDC_COMBO_INI_CAT);
    SendMessageW(hCat, CB_RESETCONTENT, 0, 0);
    std::wstring winDirCatLabel = LoadLocString(IDS_INI_CAT_WINDIR_PROGS, L"WinDir Programs");
    const wchar_t* cats[] = {
        L"All Categories", L"Display & Windowing", L"VM & CPU",
        L"Directories & Redirection", L"Fonts & Compatibility", L"Debug & ISO",
        winDirCatLabel.c_str()
    };
    for (const wchar_t* c : cats) SendMessageW(hCat, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(c));
    SendMessageW(hCat, CB_SETCURSEL, 0, 0);

    static bool s_classReg = false;
    if (!s_classReg) {
        WNDCLASSW wc = {};
        wc.style = CS_DBLCLKS;
        wc.lpfnWndProc = IniScrollPaneProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
        wc.lpszClassName = L"OtvdmIniScrollPane";
        RegisterClassW(&wc);
        s_classReg = true;
    }

    HWND hPlaceholder = GetDlgItem(hDlg, IDC_LIST_INI_OPTS);
    RECT rc = {};
    GetWindowRect(hPlaceholder, &rc);
    MapWindowPoints(HWND_DESKTOP, hDlg, reinterpret_cast<LPPOINT>(&rc), 2);
    ShowWindow(hPlaceholder, SW_HIDE);

    if (st->hScrollPane) {
        DestroyWindow(st->hScrollPane);
        st->hScrollPane = nullptr;
    }
    st->hScrollPane = CreateWindowExW(
        WS_EX_CONTROLPARENT, L"OtvdmIniScrollPane", L"",
        WS_CHILD | WS_VISIBLE | WS_BORDER | WS_VSCROLL | WS_TABSTOP | WS_CLIPCHILDREN,
        rc.left, rc.top, rc.right - rc.left, rc.bottom - rc.top,
        hDlg, nullptr, GetModuleHandleW(nullptr), st);

    PopulateIniList(hDlg, st);
}

bool HandleIniEditorCommand(HWND hDlg, IniEditorState* st, WPARAM wParam) {
    WORD id = LOWORD(wParam);
    WORD code = HIWORD(wParam);

    if (id == IDC_COMBO_INI_CAT && code == CBN_SELCHANGE) {
        CommitAllIntEdits(st);
        PopulateIniList(hDlg, st);
        return true;
    }
    if (id == IDC_BTN_INI_RESET_CUR) {
        if (st->selectedRow >= 0 && static_cast<size_t>(st->selectedRow) < st->rows.size()) {
            IniRowWidgets& rw = st->rows[static_cast<size_t>(st->selectedRow)];
            const auto& opt = GetOtvdmIniSchema()[rw.schemaIdx];
            const char* secName = GetIniSectionForCategory(opt.category);
            if (_stricmp(opt.key, otvdm_const::kIniSectionWinDirPrograms) == 0) {
                for (auto it = st->overrides->begin(); it != st->overrides->end();) {
                    if (_stricmp(it->section.c_str(), otvdm_const::kIniSectionWinDirPrograms) == 0) {
                        it = st->overrides->erase(it);
                    } else {
                        ++it;
                    }
                }
            } else if (opt.allowMultiple) {
                SetAllOverrideValues(*st->overrides, secName, opt.key, {});
            } else {
                SetOverrideValue(*st->overrides, secName, opt.key, nullptr);
            }
            rw.hasOverride = false;
            if (opt.kind == IniValueKind::Bool01 || opt.kind == IniValueKind::Enum) {
                SendMessageW(rw.hControl, CB_SETCURSEL, 0, 0);
            } else if (opt.kind == IniValueKind::Int) {
                SetWindowTextW(rw.hControl, L"");
            } else {
                std::wstring defText = FormatComplexDisplayValue(st, opt, rw.hasOverride);
                SetWindowTextW(rw.hControl, defText.c_str());
                InvalidateRect(rw.hControl, nullptr, TRUE);
            }
            UpdateResetCurrentButton(st);
        }
        return true;
    }
    if (id == IDC_BTN_INI_RESET_ALL) {
        const auto& schema = GetOtvdmIniSchema();
        for (size_t idx : st->visibleSchemaIndices) {
            const auto& opt = schema[idx];
            const char* secName = GetIniSectionForCategory(opt.category);
            if (_stricmp(opt.key, otvdm_const::kIniSectionWinDirPrograms) == 0) {
                for (auto it = st->overrides->begin(); it != st->overrides->end();) {
                    if (_stricmp(it->section.c_str(), otvdm_const::kIniSectionWinDirPrograms) == 0) {
                        it = st->overrides->erase(it);
                    } else {
                        ++it;
                    }
                }
            } else if (opt.allowMultiple) {
                SetAllOverrideValues(*st->overrides, secName, opt.key, {});
            } else {
                SetOverrideValue(*st->overrides, secName, opt.key, nullptr);
            }
        }
        PopulateIniList(hDlg, st);
        return true;
    }
    if (id == IDC_BTN_INI_LOAD) {
        std::wstring path = OpenFileDialog(hDlg, otvdm_const::kIniFilter, L"Load otvdm.ini");
        if (!path.empty()) {
            std::ifstream in(path.c_str(), std::ios::binary);
            if (in) {
                std::ostringstream ss;
                ss << in.rdbuf();
                *st->overrides = ExtractIniOverridesFromContent(ss.str());
                PopulateIniList(hDlg, st);
            } else {
                MessageBoxW(hDlg,
                            LoadLocString(IDS_ERR_LOAD_INI, L"Failed to open INI file.").c_str(),
                            LoadLocString(IDS_ERR_LOAD_INI_TITLE, L"Load INI Error").c_str(),
                            MB_OK | MB_ICONERROR);
            }
        }
        return true;
    }
    if (id == IDC_BTN_INI_SAVE) {
        CommitAllIntEdits(st);
        std::wstring path = SaveFileDialog(hDlg, otvdm_const::kIniFileName, otvdm_const::kIniFilter,
                                           otvdm_const::kIniDefExt, L"Save otvdm.ini");
        if (!path.empty()) {
            std::string tmpl;
            if (!LoadTemplateOtvdmIni(tmpl)) {
                tmpl = "[otvdm]\r\n";
            }
            std::string outData = ApplyIniOverridesToTemplate(*st->overrides, tmpl);
            std::ofstream out(path.c_str(), std::ios::binary | std::ios::trunc);
            if (out && out.write(outData.data(), static_cast<std::streamsize>(outData.size())).good()) {
                ShowSavedFilePathDialog(hDlg,
                                        LoadLocString(IDS_DLG_SAVE_INI_TITLE, L"Save INI"),
                                        LoadLocString(IDS_DLG_SAVED_INI_MSG, L"Saved INI file:"),
                                        path);
            } else {
                ShowSavedFilePathDialog(hDlg,
                                        LoadLocString(IDS_ERR_SAVE_INI_TITLE, L"Save INI Error"),
                                        LoadLocString(IDS_ERR_SAVE_INI_MSG, L"Failed to save INI file:"),
                                        path, true);
            }
        }
        return true;
    }
    return false;
}

bool HandleIniListNotify(HWND /*hDlg*/, IniEditorState* /*st*/, LPARAM /*lParam*/) {
    return false;
}

// Single-page Aero Wizard for per-application otvdm.ini (reuses IDD_PAGE_INI_EDITOR)
INT_PTR CALLBACK IniEditorPageProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam);

bool RunAppIniWizard(HWND hParent, const std::wstring& appName, std::vector<IniSectionOverrides>& overrides) {
    std::vector<IniSectionOverrides> tempOverrides = overrides;
    WizardContext appCtx;
    appCtx.singlePageIniOverrides = &tempOverrides;
    appCtx.singlePageIniTitle = appName.empty()
                                    ? L"Customize Application otvdm.ini"
                                    : (L"Customize " + appName + L" otvdm.ini");

    PROPSHEETPAGEW page = {};
    page.dwSize = sizeof(PROPSHEETPAGEW);
    page.dwFlags = PSP_DEFAULT | PSP_USEHEADERTITLE | PSP_USEHEADERSUBTITLE;
    page.hInstance = GetModuleHandleW(nullptr);
    page.pszTemplate = MAKEINTRESOURCEW(IDD_PAGE_INI_EDITOR);
    page.pfnDlgProc = IniEditorPageProc;
    page.pszHeaderTitle = appCtx.singlePageIniTitle.c_str();
    page.pszHeaderSubTitle = L"Configure per-application otvdm.ini settings for this 16-bit application.";
    page.lParam = reinterpret_cast<LPARAM>(&appCtx);

    PROPSHEETHEADERW psh = {};
    psh.dwSize = sizeof(PROPSHEETHEADERW);
    psh.dwFlags = PSH_PROPSHEETPAGE | PSH_AEROWIZARD | PSH_WIZARD | PSH_USEICONID;
    psh.hwndParent = hParent;
    psh.hInstance = GetModuleHandleW(nullptr);
    psh.pszIcon = MAKEINTRESOURCEW(IDI_APP_ICON);
    psh.pszCaption = appCtx.singlePageIniTitle.c_str();
    psh.nPages = 1;
    psh.nStartPage = 0;
    psh.ppsp = &page;

    if (PropertySheetW(&psh) > 0) {
        overrides = std::move(tempOverrides);
        return true;
    }
    return false;
}

// ============================================================================
// Live Recording Status Modal
// ============================================================================

struct RecordModalState {
    WatchedJob* job = nullptr;
    UiRecorder* recorder = nullptr;
    std::atomic<HWND> hDlg{nullptr};
    std::atomic<bool> userFinished{false};
    int stepCount = 0;
    std::thread waitThread;
};

INT_PTR CALLBACK RecordStatusDlgProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* st = reinterpret_cast<RecordModalState*>(GetWindowLongPtrW(hDlg, GWLP_USERDATA));
    switch (msg) {
    case WM_INITDIALOG: {
        st = reinterpret_cast<RecordModalState*>(lParam);
        SetWindowLongPtrW(hDlg, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
        st->hDlg.store(hDlg);
        static const CtrlLocEntry kRecLoc[] = {
            {IDC_STATIC_REC_STATE, IDS_RECORDING_ACTIVE,   L"Recording active..."},
            {IDC_STATIC_REC_COUNT, IDS_DLG_REC_COUNT_INIT, L"Captured steps: 0"},
            {IDC_BTN_REC_PAUSE,    IDS_DLG_REC_PAUSE,      L"Pause"},
            {IDC_BTN_REC_STOP,     IDS_DLG_REC_FINISH,     L"Finish && Save"},
        };
        LocalizeDialog(hDlg, IDS_DLG_REC_CAP, L"Recording Application Install", kRecLoc);
        st->waitThread = std::thread([hDlg, st]() {
            st->job->WaitForAllExit(INFINITE);
            if (!st->userFinished.load()) {
                PostMessageW(hDlg, WM_APP_JOB_EXITED, 0, 0);
            }
        });
        return TRUE;
    }
    case WM_APP_STEP_RECORDED: {
        if (!st) break;
        ++st->stepCount;
        std::wstring countStr = L"Captured steps: " + std::to_wstring(st->stepCount);
        SetDlgItemTextW(hDlg, IDC_STATIC_REC_COUNT, countStr.c_str());
        auto* textPtr = reinterpret_cast<std::wstring*>(lParam);
        if (textPtr) {
            SetDlgItemTextW(hDlg, IDC_STATIC_REC_LAST, textPtr->c_str());
            delete textPtr;
        }
        return TRUE;
    }
    case WM_APP_JOB_EXITED:
        if (st && st->waitThread.joinable()) st->waitThread.join();
        EndDialog(hDlg, IDOK);
        return TRUE;
    case WM_COMMAND:
        if (!st) break;
        if (LOWORD(wParam) == IDC_BTN_REC_PAUSE) {
            if (st->recorder->IsPaused()) {
                st->recorder->Resume();
                SetDlgItemTextW(hDlg, IDC_BTN_REC_PAUSE, LoadLocString(IDS_DLG_REC_PAUSE, L"Pause").c_str());
                SetDlgItemTextW(hDlg, IDC_STATIC_REC_STATE, LoadLocString(IDS_RECORDING_ACTIVE, L"Recording active...").c_str());
            } else {
                st->recorder->Pause();
                SetDlgItemTextW(hDlg, IDC_BTN_REC_PAUSE, LoadLocString(IDS_DLG_REC_RESUME, L"Resume").c_str());
                SetDlgItemTextW(hDlg, IDC_STATIC_REC_STATE, LoadLocString(IDS_RECORDING_PAUSED, L"Recording paused.").c_str());
            }
            return TRUE;
        }
        if (LOWORD(wParam) == IDC_BTN_REC_STOP) {
            st->userFinished = true;
            // Allow finishing cleanly without killing lingering child helpers if user says install is done
            if (st->waitThread.joinable()) st->waitThread.detach();
            EndDialog(hDlg, IDOK);
            return TRUE;
        }
        break;
    }
    return FALSE;
}

// ============================================================================
// Add / Edit Application Modal
// ============================================================================

struct AppEditState {
    AppInstallPlan app;
    WizardContext* wiz = nullptr;
    bool tempIso2048Approved = false;
    std::wstring editingOtvdmPath;
};

struct IsoNonStandardState {
    IsoAnalysis analysis;
};

struct IsoProgressTaskState {
    std::wstring caption;
    std::wstring statusPrefix;
    std::function<bool(IsoProgressCallback, std::wstring&)> task;
    std::wstring errorOut;
    bool ok = false;
};

constexpr UINT WM_ISO_PROG = WM_APP + 10;
constexpr UINT WM_ISO_DONE = WM_APP + 11;

INT_PTR CALLBACK IsoProgressDlgProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam) {

    auto* st = reinterpret_cast<IsoProgressTaskState*>(GetWindowLongPtrW(hDlg, GWLP_USERDATA));
    if (msg == WM_INITDIALOG) {
        st = reinterpret_cast<IsoProgressTaskState*>(lParam);
        SetWindowLongPtrW(hDlg, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
        static const CtrlLocEntry kIsoProgLoc[] = {
            {IDC_STATIC_ISO_PROG, IDS_DLG_ISOPROG_WORK, L"Working..."},
        };
        LocalizeDialog(hDlg, IDS_DLG_ISOPROG_CAP, L"Processing ISO Image...", kIsoProgLoc);
        if (st) {
            SetWindowTextW(hDlg, st->caption.c_str());
            SetDlgItemTextW(hDlg, IDC_STATIC_ISO_PROG, (st->statusPrefix + L" (0%)").c_str());
            SendDlgItemMessageW(hDlg, IDC_ISO_PROGRESS_BAR, PBM_SETRANGE, 0, MAKELPARAM(0, 100));
            SendDlgItemMessageW(hDlg, IDC_ISO_PROGRESS_BAR, PBM_SETPOS, 0, 0);
            std::thread([hDlg, st]() {
                auto cb = [hDlg](int pct) {
                    PostMessageW(hDlg, WM_ISO_PROG, static_cast<WPARAM>(pct), 0);
                };
                st->ok = st->task(cb, st->errorOut);
                PostMessageW(hDlg, WM_ISO_DONE, 0, 0);
            }).detach();
        }
        return TRUE;
    }
    if (msg == WM_ISO_PROG && st) {
        int pct = static_cast<int>(wParam);
        if (pct < 0) pct = 0;
        if (pct > 100) pct = 100;
        SendDlgItemMessageW(hDlg, IDC_ISO_PROGRESS_BAR, PBM_SETPOS, static_cast<WPARAM>(pct), 0);
        SetDlgItemTextW(hDlg, IDC_STATIC_ISO_PROG,
                        (st->statusPrefix + L" (" + std::to_wstring(pct) + L"%)").c_str());
        return TRUE;
    }
    if (msg == WM_ISO_DONE) {
        EndDialog(hDlg, (st && st->ok) ? IDOK : IDCANCEL);
        return TRUE;
    }
    return FALSE;
}

bool RunIsoTaskWithProgress(HWND hDlg,
                            const std::wstring& caption,
                            const std::wstring& statusPrefix,
                            std::function<bool(IsoProgressCallback, std::wstring&)> task,
                            std::wstring& errorOut) {
    IsoProgressTaskState st;
    st.caption = caption;
    st.statusPrefix = statusPrefix;
    st.task = std::move(task);
    DialogBoxParamW(GetModuleHandleW(nullptr),
                    MAKEINTRESOURCEW(IDD_ISO_PROGRESS),
                    hDlg, IsoProgressDlgProc,
                    reinterpret_cast<LPARAM>(&st));
    errorOut = st.errorOut;
    return st.ok;
}

struct FinalizeTaskState {
    std::wstring caption;
    std::wstring initialMsg;
    std::function<bool(EngineLogCallback, std::wstring&)> task;
    std::wstring errorOut;
    bool ok = false;
    std::thread worker;
};

INT_PTR CALLBACK FinalizeProgressDlgProc(HWND hDlg, UINT msg, WPARAM, LPARAM lParam) {
    auto* st = reinterpret_cast<FinalizeTaskState*>(GetWindowLongPtrW(hDlg, GWLP_USERDATA));
    switch (msg) {
    case WM_INITDIALOG: {
        st = reinterpret_cast<FinalizeTaskState*>(lParam);
        SetWindowLongPtrW(hDlg, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
        if (st) {
            SetWindowTextW(hDlg, st->caption.c_str());
            SetDlgItemTextW(hDlg, IDC_STATIC_SCAN_MSG, st->initialMsg.c_str());
            SendDlgItemMessageW(hDlg, IDC_PROGRESS_SCAN, PBM_SETMARQUEE, TRUE, 30);
            HWND hOwner = GetWindow(hDlg, GW_OWNER);
            if (hOwner) {
                RECT rcOwner = {}, rcDlg = {};
                GetWindowRect(hOwner, &rcOwner);
                GetWindowRect(hDlg, &rcDlg);
                int x = rcOwner.left + ((rcOwner.right - rcOwner.left) - (rcDlg.right - rcDlg.left)) / 2;
                int y = rcOwner.top + ((rcOwner.bottom - rcOwner.top) - (rcDlg.bottom - rcDlg.top)) / 2;
                SetWindowPos(hDlg, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            }
            st->worker = std::thread([hDlg, st]() {
                auto logCb = [hDlg](const std::wstring& line) {
                    if (line.rfind(L"  [script] ", 0) == 0) return;
                    auto* copy = new std::wstring(line);
                    if (!PostMessageW(hDlg, WM_APP_FINALIZE_STATUS, 0, reinterpret_cast<LPARAM>(copy))) {
                        delete copy;
                    }
                };
                st->ok = st->task(logCb, st->errorOut);
                PostMessageW(hDlg, WM_APP_FINALIZE_DONE, 0, 0);
            });
        }
        return TRUE;
    }
    case WM_APP_FINALIZE_STATUS: {
        auto* line = reinterpret_cast<std::wstring*>(lParam);
        if (line) {
            SetDlgItemTextW(hDlg, IDC_STATIC_SCAN_MSG, line->c_str());
            delete line;
        }
        return TRUE;
    }
    case WM_APP_FINALIZE_DONE:
        if (st && st->worker.joinable()) st->worker.join();
        EndDialog(hDlg, (st && st->ok) ? IDOK : IDCANCEL);
        return TRUE;
    case WM_CLOSE:
        return TRUE;
    }
    return FALSE;
}

bool RunFinalizeTaskWithProgress(HWND hDlg,
                                 const std::wstring& caption,
                                 const std::wstring& initialMsg,
                                 std::function<bool(EngineLogCallback, std::wstring&)> task,
                                 std::wstring& errorOut) {
    FinalizeTaskState st;
    st.caption = caption;
    st.initialMsg = initialMsg;
    st.task = std::move(task);
    DialogBoxParamW(GetModuleHandleW(nullptr),
                    MAKEINTRESOURCEW(IDD_SCAN_PROGRESS),
                    hDlg, FinalizeProgressDlgProc,
                    reinterpret_cast<LPARAM>(&st));
    if (st.worker.joinable()) st.worker.join();
    errorOut = st.errorOut;
    return st.ok;
}

INT_PTR CALLBACK IsoNonStandardDlgProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_INITDIALOG) {
        auto* st = reinterpret_cast<IsoNonStandardState*>(lParam);
        static const CtrlLocEntry kIsoNonStdLoc[] = {
            {IDC_BTN_ISO_TEMP,     IDS_DLG_ISO_TEMP,     L"Create Temporary 2048-Byte ISO for Install (Auto-Delete)"},
            {IDC_BTN_ISO_CONVERT,  IDS_DLG_ISO_CONVERT,  L"Convert && Save New 2048-Byte ISO Now..."},
            {IDC_BTN_ISO_COPYMODE, IDS_DLG_ISO_COPYMODE, L"Switch to Copy / Extract Mode Instead"},
            {IDCANCEL,             IDS_BTN_CANCEL,       L"Cancel"},
        };
        LocalizeDialog(hDlg, IDS_DLG_ISO_CAP, L"Non-Standard ISO Sector Size Detected", kIsoNonStdLoc);
        std::wstring warn =
            L"This ISO image uses a non-standard sector layout:\r\n  " +
            (st ? st->analysis.description : L"Unknown sector size") +
            L"\r\n\r\nWindows cannot mount non-2048-byte ISOs directly. Choose how to proceed:\r\n"
            L"  - Create a temporary 2048-byte ISO for this install (auto-deleted when done/aborted)\r\n"
            L"  - Convert and save a permanent 2048-byte ISO now and use it instead";
        SetDlgItemTextW(hDlg, IDC_STATIC_ISO_WARN, warn.c_str());
        return TRUE;
    }
    if (msg == WM_COMMAND) {
        WORD id = LOWORD(wParam);
        if (id == IDC_BTN_ISO_TEMP || id == IDC_BTN_ISO_CONVERT ||
            id == IDC_BTN_ISO_COPYMODE || id == IDCANCEL) {
            EndDialog(hDlg, id);
            return TRUE;
        }
    }
    return FALSE;
}

bool PromptNonStandardIso(HWND hDlg,
                          const std::wstring& isoPath,
                          bool& outUseTemp2048,
                          bool& outSwitchToCopy,
                          std::wstring& outConvertedPath) {
    outUseTemp2048 = false;
    outSwitchToCopy = false;
    outConvertedPath.clear();

    IsoAnalysis info;
    if (!AnalyzeIsoFile(isoPath, info) || !info.valid || info.isStandard2048) {
        return true;
    }

    IsoNonStandardState dlgSt{info};
    INT_PTR res = DialogBoxParamW(GetModuleHandleW(nullptr),
                                  MAKEINTRESOURCEW(IDD_ISO_NONSTANDARD),
                                  hDlg, IsoNonStandardDlgProc,
                                  reinterpret_cast<LPARAM>(&dlgSt));
    if (res == IDC_BTN_ISO_TEMP) {
        outUseTemp2048 = true;
        return true;
    }
    if (res == IDC_BTN_ISO_COPYMODE) {
        outSwitchToCopy = true;
        return true;
    }
    if (res == IDC_BTN_ISO_CONVERT) {
        std::wstring defName = fs::path(isoPath).stem().wstring() + L"-2048.iso";
        std::wstring dstPath = SaveFileDialog(
            hDlg, defName.c_str(), otvdm_const::kIsoFilter, L"iso",
            L"Save Converted 2048-Byte ISO");
        if (dstPath.empty()) return false;

        std::wstring err;
        bool ok = RunIsoTaskWithProgress(
            hDlg,
            L"Converting ISO to 2048-Byte Format",
            L"Converting ISO image...",
            [&](IsoProgressCallback cb, std::wstring& e) {
                return ConvertIsoToStandard2048(isoPath, dstPath, e, std::move(cb));
            },
            err);
        if (!ok) {
            MessageBoxW(hDlg, err.c_str(), LoadLocString(IDS_ERR_ISO_CONV_TITLE, L"ISO Conversion Error").c_str(), MB_OK | MB_ICONERROR);
            return false;
        }
        outConvertedPath = dstPath;
        return true;
    }
    return false;
}

struct AppScriptsDlgState {
    AppInstallPlan* app = nullptr;
    std::wstring targetDir;
    std::wstring sourceDir;
    std::wstring planDir;
};

static bool HasNonSpaceText(HWND hDlg, int ctrlId) {
    wchar_t buf[MAX_PATH] = {};
    GetDlgItemTextW(hDlg, ctrlId, buf, MAX_PATH);
    for (const wchar_t* p = buf; *p; ++p) {
        if (!iswspace(*p)) return true;
    }
    return false;
}

static std::wstring TrimWideCopy(std::wstring s) {
    while (!s.empty() && iswspace(s.back())) s.pop_back();
    size_t lead = 0;
    while (lead < s.size() && iswspace(s[lead])) ++lead;
    if (lead > 0) s.erase(0, lead);
    return s;
}

static bool IsPathInsideDir(const std::wstring& dir, const std::wstring& filePath) {
    if (dir.empty() || filePath.empty()) return false;
    std::wstring normDir = fs::path(dir).lexically_normal().wstring();
    while (!normDir.empty() && (normDir.back() == L'\\' || normDir.back() == L'/')) {
        normDir.pop_back();
    }
    std::wstring normFile = fs::path(filePath).lexically_normal().wstring();
    return (!normDir.empty() && normFile.size() > normDir.size() &&
            _wcsnicmp(normFile.c_str(), normDir.c_str(), normDir.size()) == 0 &&
            (normFile[normDir.size()] == L'\\' || normFile[normDir.size()] == L'/'));
}

static void RelativizeScriptForSave(const std::wstring& baseDir, const std::wstring& saveDir, std::string& scriptField) {
    if (scriptField.empty() || saveDir.empty()) return;
    std::wstring raw = TrimWideCopy(Utf8ToWide(scriptField));
    if (raw.empty()) return;
    std::wstring full = raw;
    if (!baseDir.empty()) {
        std::wstring resolved = ResolvePathRelativeToOtvdmDir(baseDir, raw);
        if (!resolved.empty()) full = resolved;
    }
    if (IsPathInsideDir(saveDir, full)) {
        scriptField = WideToUtf8(MakeRelativeOtvdmPath(saveDir, full));
    }
}

static void UpdateAppScriptsEnableStates(HWND hDlg) {
    bool hasPostScript = HasNonSpaceText(hDlg, IDC_EDIT_POST_SCRIPT);
    bool hasPostExe = HasNonSpaceText(hDlg, IDC_EDIT_POST_EXE);
    bool hasPreUninst = HasNonSpaceText(hDlg, IDC_EDIT_PRE_UNINST_SCRIPT);

    EnableWindow(GetDlgItem(hDlg, IDC_CHK_POST_SCRIPT_CONSOLE), hasPostScript);
    EnableWindow(GetDlgItem(hDlg, IDC_EDIT_POST_ARGS), hasPostExe);
    EnableWindow(GetDlgItem(hDlg, IDC_CHK_POST_AUTOCLOSE), hasPostExe);
    EnableWindow(GetDlgItem(hDlg, IDC_CHK_PRE_UNINST_CONSOLE), hasPreUninst);
}

static INT_PTR CALLBACK AppScriptsDlgProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* st = reinterpret_cast<AppScriptsDlgState*>(GetWindowLongPtrW(hDlg, GWLP_USERDATA));
    switch (msg) {
    case WM_INITDIALOG: {
        st = reinterpret_cast<AppScriptsDlgState*>(lParam);
        SetWindowLongPtrW(hDlg, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
        static const CtrlLocEntry kScriptsLoc[] = {
            {IDC_LBL_POST_SCRIPT_GRP,     IDS_DLG_SCRIPTS_POST_GRP,       L"Post-Install Script (.bat, .cmd, .ps1)"},
            {IDC_LBL_POST_SCRIPT,         IDS_DLG_SCRIPTS_SCRIPT_LBL,     L"Script:"},
            {IDC_BTN_BROWSE_POST_SCRIPT,  IDS_BTN_BROWSE,                 L"Browse..."},
            {IDC_CHK_POST_SCRIPT_CONSOLE, IDS_DLG_SCRIPTS_SHOW_CON,       L"Show console window (output is also captured to Setup log)"},
            {IDC_LBL_POST_GRP,            IDS_DLG_APP_POST_GRP,           L"Post-Install Elevated Program (Optional)"},
            {IDC_LBL_POST_EXE,            IDS_DLG_APP_POST_EXE,           L"Program:"},
            {IDC_BTN_BROWSE_POST,         IDS_BTN_BROWSE,                 L"Browse..."},
            {IDC_LBL_POST_ARGS,           IDS_DLG_APP_POST_ARGS,          L"Args:"},
            {IDC_CHK_POST_AUTOCLOSE,      IDS_DLG_APP_POST_AUTOCLOSE,     L"Auto-close after startup"},
            {IDC_LBL_PRE_UNINST_GRP,      IDS_DLG_SCRIPTS_PRE_GRP,        L"Pre-Uninstall Script (.bat, .cmd, .ps1)"},
            {IDC_LBL_PRE_UNINST_SCRIPT,   IDS_DLG_SCRIPTS_SCRIPT_LBL,     L"Script:"},
            {IDC_BTN_BROWSE_PRE_UNINST,   IDS_BTN_BROWSE,                 L"Browse..."},
            {IDC_CHK_PRE_UNINST_CONSOLE,  IDS_DLG_SCRIPTS_SHOW_CON_UNINST,L"Show console window during uninstall"},
            {IDC_LBL_SCRIPTS_HELP_GRP,    IDS_DLG_SCRIPTS_HELP_GRP,       L"How Scripts Run"},
            {IDOK,                        IDS_BTN_OK,                     L"OK"},
            {IDCANCEL,                    IDS_BTN_CANCEL,                 L"Cancel"},
        };
        LocalizeDialog(hDlg, IDS_DLG_SCRIPTS_CAP, L"Scripts & Post-Install Actions", kScriptsLoc);

        std::wstring helpText;
        helpText += LoadLocString(
            IDS_DLG_SCRIPTS_HELP_1,
            L"Scripts run elevated (Administrator):\r\n"
            L"  .bat / .cmd : cmd.exe /c <script>\r\n"
            L"  .ps1        : powershell.exe -NoProfile -ExecutionPolicy Bypass -File <script>\r\n"
            L"Non-zero exit codes log a warning and continue.\r\n\r\n");
        helpText += LoadLocString(
            IDS_DLG_SCRIPTS_HELP_2,
            L"Execution order (install):\r\n"
            L"  1) 16-bit installer\r\n"
            L"  2) Copy pre-uninstall script to App Folder as otvdm-pre-uninstall.<ext>\r\n"
            L"  3) Post-install script\r\n"
            L"  4) Post-install elevated program\r\n"
            L"On uninstall, otvdm-pre-uninstall.<ext> runs elevated before the uninstaller.\r\n\r\n");
        helpText += LoadLocString(
            IDS_DLG_SCRIPTS_HELP_3,
            L"Working directory:\r\n"
            L"  App Folder (%CD% in cmd, Get-Location in PowerShell).\r\n"
            L"  Inside the script, %~dp0 (.bat/.cmd) or $PSScriptRoot (.ps1)\r\n"
            L"  points to the folder containing the script itself.\r\n\r\n");
        helpText += LoadLocString(
            IDS_DLG_SCRIPTS_HELP_4,
            L"Environment variables:\r\n"
            L"  OTVDM_DIR        - OTVDM installation folder (e.g. C:\\otvdm)\r\n"
            L"  OTVDM_APP_NAME   - Application display name\r\n"
            L"  OTVDM_APP_DIR    - Installed application folder (App Folder)\r\n");
        helpText += LoadLocString(
            IDS_DLG_SCRIPTS_HELP_5,
            L"  OTVDM_SOURCE_DIR - Installer source folder (post-install only)\r\n"
            L"  OTVDM_PLAN_DIR   - Folder containing the .otvdm file (post-install only)\r\n\r\n"
            L"If Show console window is checked, a live console opens and output is also captured to the Setup log.\r\n\r\n");
        helpText += LoadLocString(
            IDS_DLG_SCRIPTS_HELP_6,
            L"Example (PowerShell post-install .ps1):\r\n"
            L"  Copy-Item $PSScriptRoot\\app.sdb $env:OTVDM_APP_DIR\r\n"
            L"  sdbinst.exe -q $env:OTVDM_APP_DIR\\app.sdb\r\n"
            L"Example (Batch pre-uninstall .bat):\r\n"
            L"  sdbinst.exe -u -q %OTVDM_APP_DIR%\\app.sdb");
        SetDlgItemTextW(hDlg, IDC_EDIT_SCRIPTS_HELP, helpText.c_str());
        SendDlgItemMessageW(hDlg, IDC_EDIT_SCRIPTS_HELP, EM_SETSEL, 0, 0);
        SendDlgItemMessageW(hDlg, IDC_EDIT_SCRIPTS_HELP, EM_SCROLLCARET, 0, 0);

        SetDlgItemTextW(hDlg, IDC_EDIT_POST_SCRIPT, Utf8ToWide(st->app->postInstallScript).c_str());
        CheckDlgButton(hDlg, IDC_CHK_POST_SCRIPT_CONSOLE,
                       st->app->postInstallScriptShowConsole ? BST_CHECKED : BST_UNCHECKED);
        SetDlgItemTextW(hDlg, IDC_EDIT_POST_EXE, Utf8ToWide(st->app->postInstallExe).c_str());
        SetDlgItemTextW(hDlg, IDC_EDIT_POST_ARGS, Utf8ToWide(st->app->postInstallArgs).c_str());
        CheckDlgButton(hDlg, IDC_CHK_POST_AUTOCLOSE,
                       st->app->postInstallAutoClose ? BST_CHECKED : BST_UNCHECKED);
        SetDlgItemTextW(hDlg, IDC_EDIT_PRE_UNINST_SCRIPT, Utf8ToWide(st->app->preUninstallScript).c_str());
        CheckDlgButton(hDlg, IDC_CHK_PRE_UNINST_CONSOLE,
                       st->app->preUninstallScriptShowConsole ? BST_CHECKED : BST_UNCHECKED);
        UpdateAppScriptsEnableStates(hDlg);
        return TRUE;
    }
    case WM_COMMAND: {
        if (!st) break;
        WORD id = LOWORD(wParam);
        if ((id == IDC_EDIT_POST_SCRIPT || id == IDC_EDIT_POST_EXE || id == IDC_EDIT_PRE_UNINST_SCRIPT) &&
            HIWORD(wParam) == EN_CHANGE) {
            UpdateAppScriptsEnableStates(hDlg);
            return TRUE;
        }
        if (id == IDC_BTN_BROWSE_POST_SCRIPT || id == IDC_BTN_BROWSE_PRE_UNINST) {
            bool isPost = (id == IDC_BTN_BROWSE_POST_SCRIPT);
            std::error_code ec;
            const wchar_t* initialDir = nullptr;
            if (!st->planDir.empty() && fs::exists(st->planDir, ec)) {
                initialDir = st->planDir.c_str();
            } else if (!st->sourceDir.empty() && fs::exists(st->sourceDir, ec)) {
                initialDir = st->sourceDir.c_str();
            }
            std::wstring title = isPost
                ? LoadLocString(IDS_BROWSE_POST_SCRIPT, L"Select Post-Install Script")
                : LoadLocString(IDS_BROWSE_PRE_UNINST_SCRIPT, L"Select Pre-Uninstall Script");
            std::wstring chosen = OpenFileDialog(hDlg, otvdm_const::kScriptFilter, title.c_str(), initialDir);
            if (!chosen.empty()) {
                std::wstring valueToStore = chosen;
                if (!st->planDir.empty() && IsPathInsideDir(st->planDir, chosen)) {
                    valueToStore = MakeRelativeOtvdmPath(st->planDir, chosen);
                }
                SetDlgItemTextW(hDlg, isPost ? IDC_EDIT_POST_SCRIPT : IDC_EDIT_PRE_UNINST_SCRIPT,
                                valueToStore.c_str());
                UpdateAppScriptsEnableStates(hDlg);
            }
            return TRUE;
        }
        if (id == IDC_BTN_BROWSE_POST) {
            std::error_code ec;
            const wchar_t* initialDir = (!st->targetDir.empty() && fs::exists(st->targetDir, ec))
                                            ? st->targetDir.c_str()
                                            : nullptr;
            std::wstring chosen = OpenFileDialog(
                hDlg,
                otvdm_const::kExeFilter,
                LoadLocString(IDS_BROWSE_POST_EXE, L"Select Post-Install Program").c_str(),
                initialDir);
            if (!chosen.empty()) {
                std::wstring valueToStore = chosen;
                if (!st->targetDir.empty() && IsPathInsideDir(st->targetDir, chosen)) {
                    std::wstring normTarget = fs::path(st->targetDir).lexically_normal().wstring();
                    while (!normTarget.empty() && (normTarget.back() == L'\\' || normTarget.back() == L'/')) {
                        normTarget.pop_back();
                    }
                    std::wstring normChosen = fs::path(chosen).lexically_normal().wstring();
                    valueToStore = normChosen.substr(normTarget.size() + 1);
                }
                SetDlgItemTextW(hDlg, IDC_EDIT_POST_EXE, valueToStore.c_str());
                UpdateAppScriptsEnableStates(hDlg);
            }
            return TRUE;
        }
        if (id == IDOK) {
            wchar_t buf[MAX_PATH] = {};
            GetDlgItemTextW(hDlg, IDC_EDIT_POST_SCRIPT, buf, MAX_PATH);
            st->app->postInstallScript = WideToUtf8(TrimWideCopy(buf));
            st->app->postInstallScriptShowConsole = (IsDlgButtonChecked(hDlg, IDC_CHK_POST_SCRIPT_CONSOLE) == BST_CHECKED);

            GetDlgItemTextW(hDlg, IDC_EDIT_POST_EXE, buf, MAX_PATH);
            st->app->postInstallExe = WideToUtf8(TrimWideCopy(buf));
            GetDlgItemTextW(hDlg, IDC_EDIT_POST_ARGS, buf, MAX_PATH);
            st->app->postInstallArgs = WideToUtf8(buf);
            st->app->postInstallAutoClose = (IsDlgButtonChecked(hDlg, IDC_CHK_POST_AUTOCLOSE) == BST_CHECKED);

            GetDlgItemTextW(hDlg, IDC_EDIT_PRE_UNINST_SCRIPT, buf, MAX_PATH);
            st->app->preUninstallScript = WideToUtf8(TrimWideCopy(buf));
            st->app->preUninstallScriptShowConsole = (IsDlgButtonChecked(hDlg, IDC_CHK_PRE_UNINST_CONSOLE) == BST_CHECKED);

            EndDialog(hDlg, IDOK);
            return TRUE;
        }
        if (id == IDCANCEL) {
            EndDialog(hDlg, IDCANCEL);
            return TRUE;
        }
        break;
    }
    }
    return FALSE;
}

void UpdateAppEditEnableStates(HWND hDlg) {
    bool isIso = (IsDlgButtonChecked(hDlg, IDC_RAD_SRC_ISO) == BST_CHECKED);
    bool isCopy = (IsDlgButtonChecked(hDlg, IDC_RAD_ISO_COPY) == BST_CHECKED);
    bool is32Bit = (IsDlgButtonChecked(hDlg, IDC_CHK_32BIT_APP) == BST_CHECKED);

    bool hasTargetDir = HasNonSpaceText(hDlg, IDC_EDIT_APP_TARGET);
    bool canEditAppIni = (!is32Bit && hasTargetDir);

    EnableWindow(GetDlgItem(hDlg, IDC_RAD_ISO_MOUNT), isIso);
    EnableWindow(GetDlgItem(hDlg, IDC_RAD_ISO_COPY), isIso);
    EnableWindow(GetDlgItem(hDlg, IDC_CHK_AUTORUN), isIso);
    EnableWindow(GetDlgItem(hDlg, IDC_CHK_ISO_TEMP), isIso && isCopy);
    EnableWindow(GetDlgItem(hDlg, IDC_EDIT_ISO_COPY_DIR), isIso && isCopy);
    EnableWindow(GetDlgItem(hDlg, IDC_BTN_BROWSE_ISOCOPY), isIso && isCopy);
    EnableWindow(GetDlgItem(hDlg, IDC_BTN_APP_INI), canEditAppIni);
    EnableWindow(GetDlgItem(hDlg, IDC_BTN_CLEAR_APP_INI), canEditAppIni);
}

void UpdateStepsLabel(HWND hDlg, const AppInstallPlan& app) {
    std::wstring s = L"Recorded steps: " + std::to_wstring(app.steps.size());
    if (!app.perAppIniOverrides.empty()) {
        s += L"  |  Custom app otvdm.ini configured";
    }
    SetDlgItemTextW(hDlg, IDC_STATIC_STEPS_INFO, s.c_str());
}

void ReadAppEditFields(HWND hDlg, AppInstallPlan& app) {
    wchar_t buf[MAX_PATH] = {};
    GetDlgItemTextW(hDlg, IDC_EDIT_APP_NAME, buf, MAX_PATH);
    app.name = WideToUtf8(buf);

    bool isIso = (IsDlgButtonChecked(hDlg, IDC_RAD_SRC_ISO) == BST_CHECKED);
    app.sourceType = isIso ? otvdm_const::kSourceIso : otvdm_const::kSourceExe;

    GetDlgItemTextW(hDlg, IDC_EDIT_SRC_PATH, buf, MAX_PATH);
    if (isIso) {
        app.isoPath = WideToUtf8(buf);
    } else {
        app.isoPath.clear();
    }

    bool isCopy = (IsDlgButtonChecked(hDlg, IDC_RAD_ISO_COPY) == BST_CHECKED);
    app.isoMode = isCopy ? otvdm_const::kIsoModeCopy : otvdm_const::kIsoModeMount;
    GetDlgItemTextW(hDlg, IDC_EDIT_ISO_COPY_DIR, buf, MAX_PATH);
    app.isoCopyDir = WideToUtf8(buf);
    app.cleanupIsoCopy = (IsDlgButtonChecked(hDlg, IDC_CHK_ISO_TEMP) == BST_CHECKED);
    app.useAutorun = (IsDlgButtonChecked(hDlg, IDC_CHK_AUTORUN) == BST_CHECKED);

    GetDlgItemTextW(hDlg, IDC_EDIT_APP_EXE, buf, MAX_PATH);
    app.exePath = WideToUtf8(buf);
    if (!isIso && app.exePath.empty()) {
        GetDlgItemTextW(hDlg, IDC_EDIT_SRC_PATH, buf, MAX_PATH);
        app.exePath = WideToUtf8(buf);
    }

    GetDlgItemTextW(hDlg, IDC_EDIT_APP_ARGS, buf, MAX_PATH);
    app.exeArgs = WideToUtf8(buf);
    GetDlgItemTextW(hDlg, IDC_EDIT_APP_TARGET, buf, MAX_PATH);
    app.targetDir = WideToUtf8(buf);
    app.is32BitWith16BitInstaller = (IsDlgButtonChecked(hDlg, IDC_CHK_32BIT_APP) == BST_CHECKED);
    if (app.is32BitWith16BitInstaller) {
        EnsureWinDirEnvFor32BitApp(app.perAppIniOverrides);
    }
}

INT_PTR CALLBACK AppEditDlgProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* st = reinterpret_cast<AppEditState*>(GetWindowLongPtrW(hDlg, GWLP_USERDATA));
    switch (msg) {
    case WM_INITDIALOG: {
        st = reinterpret_cast<AppEditState*>(lParam);
        SetWindowLongPtrW(hDlg, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
        static const CtrlLocEntry kAppEditLoc[] = {
            {IDC_LBL_APP_NAME,    IDS_DLG_APP_NAME,        L"App Name:"},
            {IDC_LBL_SRC_TYPE,    IDS_DLG_APP_SRC_TYPE,    L"Source Type:"},
            {IDC_RAD_SRC_EXE,     IDS_DLG_APP_RAD_EXE,     L"Installer Executable (.exe)"},
            {IDC_RAD_SRC_ISO,     IDS_DLG_APP_RAD_ISO,     L"ISO Disc Image (.iso)"},
            {IDC_LBL_SRC_PATH,    IDS_DLG_APP_SRC_PATH,    L"Source Path:"},
            {IDC_BTN_BROWSE_SRC,  IDS_BTN_BROWSE,          L"Browse..."},
            {IDC_LBL_ISO_GRP,     IDS_DLG_APP_ISO_GRP,     L"ISO Options"},
            {IDC_RAD_ISO_MOUNT,   IDS_DLG_APP_ISO_MOUNT,   L"Mount ISO directly"},
            {IDC_RAD_ISO_COPY,    IDS_DLG_APP_ISO_COPY,    L"Copy / Extract ISO to folder:"},
            {IDC_CHK_ISO_TEMP,    IDS_DLG_APP_ISO_TEMP,    L"Temporary"},
            {IDC_BTN_BROWSE_ISOCOPY, IDS_BTN_BROWSE,       L"Browse..."},
            {IDC_CHK_AUTORUN,     IDS_DLG_APP_AUTORUN,     L"Auto-detect AUTORUN.INF / SETUP.EXE"},
            {IDC_LBL_APP_EXE,     IDS_DLG_APP_EXE,         L"Installer EXE:"},
            {IDC_LBL_APP_ARGS,    IDS_DLG_APP_ARGS,        L"Args:"},
            {IDC_LBL_APP_TARGET,  IDS_DLG_APP_TARGET,      L"App Folder:"},
            {IDC_BTN_BROWSE_TARGET, IDS_BTN_BROWSE,        L"Browse..."},
            {IDC_CHK_32BIT_APP,   IDS_DLG_APP_32BIT,       L"32-bit application with 16-bit installer"},
            {IDC_BTN_APP_SCRIPTS, IDS_DLG_APP_SCRIPTS_BTN, L"Post-install script, Post-install elevated run, and Pre-uninstall script..."},
            {IDC_BTN_APP_INI,     IDS_DLG_APP_EDIT_INI,    L"Edit App otvdm.ini..."},
            {IDC_BTN_CLEAR_APP_INI, IDS_DLG_APP_CLEAR_INI, L"Clear App otvdm.ini"},
            {IDC_BTN_APP_RECORD,  IDS_DLG_APP_RECORD,      L"Launch && Record..."},
            {IDC_BTN_CLEAR_STEPS, IDS_DLG_APP_CLEAR_STEPS, L"Clear Steps"},
            {IDC_STATIC_STEPS_INFO, IDS_DLG_APP_STEPS_INIT, L"Recorded steps: 0"},
            {IDC_BTN_APP_SAVE_OTVDM, IDS_DLG_APP_SAVE_OTVDM, L"Save to .otvdm file..."},
            {IDOK,                IDS_BTN_SAVE,            L"Save"},
            {IDCANCEL,            IDS_BTN_CANCEL,          L"Cancel"},
        };
        LocalizeDialog(hDlg, IDS_DLG_APP_CAP, L"Configure 16-bit Application", kAppEditLoc);

        SetDlgItemTextW(hDlg, IDC_EDIT_APP_NAME, Utf8ToWide(st->app.name).c_str());
        bool isIso = (st->app.sourceType == otvdm_const::kSourceIso);
        CheckRadioButton(hDlg, IDC_RAD_SRC_EXE, IDC_RAD_SRC_ISO, isIso ? IDC_RAD_SRC_ISO : IDC_RAD_SRC_EXE);
        SetDlgItemTextW(hDlg, IDC_EDIT_SRC_PATH,
                        Utf8ToWide(isIso ? st->app.isoPath : st->app.exePath).c_str());

        bool isCopy = (st->app.isoMode == otvdm_const::kIsoModeCopy);
        CheckRadioButton(hDlg, IDC_RAD_ISO_MOUNT, IDC_RAD_ISO_COPY, isCopy ? IDC_RAD_ISO_COPY : IDC_RAD_ISO_MOUNT);
        SetDlgItemTextW(hDlg, IDC_EDIT_ISO_COPY_DIR, Utf8ToWide(st->app.isoCopyDir).c_str());
        CheckDlgButton(hDlg, IDC_CHK_ISO_TEMP, st->app.cleanupIsoCopy ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(hDlg, IDC_CHK_AUTORUN, st->app.useAutorun ? BST_CHECKED : BST_UNCHECKED);

        SetDlgItemTextW(hDlg, IDC_EDIT_APP_EXE, Utf8ToWide(st->app.exePath).c_str());
        SetDlgItemTextW(hDlg, IDC_EDIT_APP_ARGS, Utf8ToWide(st->app.exeArgs).c_str());
        SetDlgItemTextW(hDlg, IDC_EDIT_APP_TARGET, Utf8ToWide(st->app.targetDir).c_str());
        CheckDlgButton(hDlg, IDC_CHK_32BIT_APP,
                       st->app.is32BitWith16BitInstaller ? BST_CHECKED : BST_UNCHECKED);
        UpdateAppEditEnableStates(hDlg);
        UpdateStepsLabel(hDlg, st->app);
        return TRUE;
    }
    case WM_COMMAND: {
        if (!st) break;
        WORD id = LOWORD(wParam);
        if (id == IDC_RAD_SRC_EXE || id == IDC_RAD_SRC_ISO || id == IDC_RAD_ISO_MOUNT || id == IDC_RAD_ISO_COPY) {
            UpdateAppEditEnableStates(hDlg);
            if (id == IDC_RAD_ISO_COPY) {
                wchar_t copyBuf[MAX_PATH] = {};
                GetDlgItemTextW(hDlg, IDC_EDIT_ISO_COPY_DIR, copyBuf, MAX_PATH);
                if (!copyBuf[0]) {
                    wchar_t nameBuf[MAX_PATH] = {};
                    GetDlgItemTextW(hDlg, IDC_EDIT_APP_NAME, nameBuf, MAX_PATH);
                    std::wstring otvdmDir = Utf8ToWide(st->wiz->plan.otvdm.installDir);
                    SetDlgItemTextW(hDlg, IDC_EDIT_ISO_COPY_DIR, SuggestIsoCopyDir(otvdmDir, nameBuf).c_str());
                }
            }
            return TRUE;
        }
        if (id == IDC_BTN_BROWSE_SRC) {
            bool isIso = (IsDlgButtonChecked(hDlg, IDC_RAD_SRC_ISO) == BST_CHECKED);
            std::wstring chosen = OpenFileDialog(
                hDlg,
                isIso ? otvdm_const::kIsoFilter : otvdm_const::kExeFilter,
                L"Select Installer Source");
            if (!chosen.empty()) {
                if (isIso) {
                    bool useTemp2048 = false;
                    bool switchCopy = false;
                    std::wstring convertedPath;
                    if (!PromptNonStandardIso(hDlg, chosen, useTemp2048, switchCopy, convertedPath)) {
                        return TRUE;
                    }
                    st->tempIso2048Approved = useTemp2048;
                    if (!convertedPath.empty()) {
                        chosen = convertedPath;
                    } else if (switchCopy) {
                        CheckRadioButton(hDlg, IDC_RAD_ISO_MOUNT, IDC_RAD_ISO_COPY, IDC_RAD_ISO_COPY);
                        UpdateAppEditEnableStates(hDlg);
                    }
                }
                SetDlgItemTextW(hDlg, IDC_EDIT_SRC_PATH, chosen.c_str());
                if (!isIso) SetDlgItemTextW(hDlg, IDC_EDIT_APP_EXE, chosen.c_str());
                wchar_t nameBuf[MAX_PATH] = {};
                GetDlgItemTextW(hDlg, IDC_EDIT_APP_NAME, nameBuf, MAX_PATH);
                if (!nameBuf[0]) {
                    SetDlgItemTextW(hDlg, IDC_EDIT_APP_NAME, fs::path(chosen).stem().wstring().c_str());
                }
            }
            return TRUE;
        }
        if (id == IDC_BTN_BROWSE_ISOCOPY) {
            std::wstring f = BrowseFolderDialog(hDlg, LoadLocString(IDS_BROWSE_ISO_COPY_DIR, L"Select folder to extract/copy ISO contents:").c_str());
            if (!f.empty()) SetDlgItemTextW(hDlg, IDC_EDIT_ISO_COPY_DIR, f.c_str());
            return TRUE;
        }
        if (id == IDC_EDIT_APP_TARGET && HIWORD(wParam) == EN_CHANGE) {
            UpdateAppEditEnableStates(hDlg);
            return TRUE;
        }
        if ((id == IDC_EDIT_SRC_PATH || id == IDC_EDIT_APP_EXE) && HIWORD(wParam) == EN_CHANGE) {
            if (IsDlgButtonChecked(hDlg, IDC_RAD_SRC_ISO) != BST_CHECKED) {
                int otherId = (id == IDC_EDIT_SRC_PATH) ? IDC_EDIT_APP_EXE : IDC_EDIT_SRC_PATH;
                wchar_t curBuf[MAX_PATH] = {};
                wchar_t otherBuf[MAX_PATH] = {};
                GetDlgItemTextW(hDlg, id, curBuf, MAX_PATH);
                GetDlgItemTextW(hDlg, otherId, otherBuf, MAX_PATH);
                if (wcscmp(curBuf, otherBuf) != 0) {
                    SetDlgItemTextW(hDlg, otherId, curBuf);
                }
            }
            return TRUE;
        }
        if (id == IDC_BTN_BROWSE_TARGET) {
            std::wstring f = BrowseFolderDialog(hDlg, LoadLocString(IDS_BROWSE_APP_TARGET_DIR, L"Select application installation folder:").c_str());
            if (!f.empty()) {
                SetDlgItemTextW(hDlg, IDC_EDIT_APP_TARGET, f.c_str());
                UpdateAppEditEnableStates(hDlg);
            }
            return TRUE;
        }
        if (id == IDC_CHK_32BIT_APP) {
            st->app.is32BitWith16BitInstaller = (IsDlgButtonChecked(hDlg, IDC_CHK_32BIT_APP) == BST_CHECKED);
            if (st->app.is32BitWith16BitInstaller) {
                EnsureWinDirEnvFor32BitApp(st->app.perAppIniOverrides);
            }
            UpdateAppEditEnableStates(hDlg);
            UpdateStepsLabel(hDlg, st->app);
            return TRUE;
        }
        if (id == IDC_BTN_APP_SCRIPTS) {
            AppScriptsDlgState sctx;
            AppInstallPlan tempCopy = st->app;
            sctx.app = &tempCopy;
            wchar_t tbuf[MAX_PATH] = {};
            GetDlgItemTextW(hDlg, IDC_EDIT_APP_TARGET, tbuf, MAX_PATH);
            sctx.targetDir = TrimWideCopy(tbuf);
            if (!st->editingOtvdmPath.empty()) {
                sctx.planDir = fs::path(st->editingOtvdmPath).parent_path().wstring();
            } else if (st->wiz && !st->wiz->loadedPlanDir.empty()) {
                sctx.planDir = st->wiz->loadedPlanDir;
            }
            wchar_t sbuf[MAX_PATH] = {};
            GetDlgItemTextW(hDlg, IDC_EDIT_SRC_PATH, sbuf, MAX_PATH);
            std::wstring srcPath = TrimWideCopy(sbuf);
            if (!srcPath.empty()) {
                std::wstring resolvedSrc = ResolvePathRelativeToOtvdmDir(sctx.planDir, srcPath);
                if (resolvedSrc.empty()) resolvedSrc = srcPath;
                sctx.sourceDir = fs::path(resolvedSrc).parent_path().wstring();
            }
            if (DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_APP_SCRIPTS), hDlg,
                                AppScriptsDlgProc, reinterpret_cast<LPARAM>(&sctx)) == IDOK) {
                st->app.postInstallScript = tempCopy.postInstallScript;
                st->app.postInstallScriptShowConsole = tempCopy.postInstallScriptShowConsole;
                st->app.postInstallExe = tempCopy.postInstallExe;
                st->app.postInstallArgs = tempCopy.postInstallArgs;
                st->app.postInstallAutoClose = tempCopy.postInstallAutoClose;
                st->app.preUninstallScript = tempCopy.preUninstallScript;
                st->app.preUninstallScriptShowConsole = tempCopy.preUninstallScriptShowConsole;
            }
            return TRUE;
        }
        if (id == IDC_BTN_APP_INI) {
            wchar_t nameBuf[256] = {};
            GetDlgItemTextW(hDlg, IDC_EDIT_APP_NAME, nameBuf, 256);
            RunAppIniWizard(hDlg, nameBuf, st->app.perAppIniOverrides);
            UpdateStepsLabel(hDlg, st->app);
            return TRUE;
        }
        if (id == IDC_BTN_CLEAR_APP_INI) {
            st->app.perAppIniOverrides.clear();
            UpdateStepsLabel(hDlg, st->app);
            return TRUE;
        }
        if (id == IDC_BTN_CLEAR_STEPS) {
            st->app.steps.clear();
            UpdateStepsLabel(hDlg, st->app);
            return TRUE;
        }
        if (id == IDC_BTN_APP_RECORD) {
            ReadAppEditFields(hDlg, st->app);
            std::wstring otvdmDir = Utf8ToWide(st->wiz->plan.otvdm.installDir);
            if (otvdmDir.empty() && st->wiz->existing.isInstalled) otvdmDir = st->wiz->existing.installDir;
            if (otvdmDir.empty()) otvdmDir = GetDefaultOtvdmInstallDir();
            std::wstring exeName = st->wiz->plan.otvdm.hideConsole ? otvdm_const::kExeNoConsole : otvdm_const::kExeConsole;
            std::wstring hostExe = (fs::path(otvdmDir) / exeName).wstring();
            if (!fs::exists(hostExe) && st->wiz->existing.isInstalled && !st->wiz->existing.installDir.empty()) {
                std::wstring cand = (fs::path(st->wiz->existing.installDir) / exeName).wstring();
                if (fs::exists(cand)) {
                    otvdmDir = st->wiz->existing.installDir;
                    hostExe = cand;
                }
            }

            if (!fs::exists(hostExe)) {
                int ans = MessageBoxW(hDlg,
                    LoadLocString(IDS_PROMPT_OTVDM_REQ_MSG, L"OTVDM is not installed at the target folder yet. Install OTVDM now so the app can be recorded?").c_str(),
                    LoadLocString(IDS_PROMPT_OTVDM_REQ_TITLE, L"OTVDM Required").c_str(), MB_YESNO | MB_ICONQUESTION);
                if (ans != IDYES) return TRUE;

                InstallOptions iopts;
                iopts.installDir = otvdmDir;
                iopts.hideConsole = st->wiz->plan.otvdm.hideConsole;
                iopts.mergeIni = st->wiz->plan.otvdm.mergeIni;
                iopts.preserveWindows = st->wiz->plan.otvdm.preserveWindows;
                iopts.createShortcuts = st->wiz->plan.otvdm.createShortcuts;
                iopts.associateHlp = st->wiz->plan.otvdm.associateHlp;
                iopts.mainIniOverrides = st->wiz->plan.mainIniOverrides;
                std::wstring sum, err;
                if (!PerformOtvdmInstall(iopts, st->wiz->existing, sum, err)) {
                    MessageBoxW(hDlg, err.c_str(), LoadLocString(IDS_ERR_OTVDM_INST_TITLE, L"OTVDM Install Error").c_str(), MB_OK | MB_ICONERROR);
                    return TRUE;
                }
                st->wiz->existing = DetectExistingInstallation();
            }

            MountedIso mountedIso;
            std::wstring sourceRoot, exeToRun, exeArgs = Utf8ToWide(st->app.exeArgs), workDir, err;
            bool isIsoCopy = false;
            std::wstring isoCopyDir = Utf8ToWide(st->app.isoCopyDir);
            std::wstring tempIso2048Path;

            struct RecGuard {
                MountedIso& m;
                bool& cleanup;
                std::wstring& dir;
                std::wstring& tempIso;
                ~RecGuard() {
                    UnmountIsoImage(m);
                    if (cleanup && !dir.empty()) {
                        std::error_code ec;
                        fs::remove_all(dir, ec);
                    }
                    if (!tempIso.empty()) {
                        std::error_code ec;
                        fs::remove(tempIso, ec);
                    }
                }
            } guard{mountedIso, isIsoCopy, isoCopyDir, tempIso2048Path};

            std::wstring planBaseDir;
            if (!st->editingOtvdmPath.empty()) {
                planBaseDir = fs::path(st->editingOtvdmPath).parent_path().wstring();
            } else if (st->wiz && !st->wiz->loadedPlanDir.empty()) {
                planBaseDir = st->wiz->loadedPlanDir;
            }

            if (st->app.sourceType == otvdm_const::kSourceIso) {
                std::wstring rawIso = Utf8ToWide(st->app.isoPath);
                std::wstring isoPath = ResolvePathRelativeToOtvdmDir(planBaseDir, rawIso);
                if (isoPath.empty()) isoPath = rawIso;
                std::wstring mode = Utf8ToWide(st->app.isoMode);
                if (mode != otvdm_const::kIsoModeCopyW) {
                    IsoAnalysis isoInfo;
                    if (AnalyzeIsoFile(isoPath, isoInfo) && isoInfo.valid && !isoInfo.isStandard2048) {
                        bool useTemp2048 = st->tempIso2048Approved;
                        if (!useTemp2048) {
                            bool switchCopy = false;
                            std::wstring convertedPath;
                            if (!PromptNonStandardIso(hDlg, isoPath, useTemp2048, switchCopy, convertedPath)) {
                                UpdateStepsLabel(hDlg, st->app);
                                return TRUE;
                            }
                            if (!convertedPath.empty()) {
                                isoPath = convertedPath;
                                std::wstring storedConv = (IsRelativeOtvdmPath(rawIso) && !planBaseDir.empty())
                                                              ? MakeRelativeOtvdmPath(planBaseDir, convertedPath)
                                                              : convertedPath;
                                st->app.isoPath = WideToUtf8(storedConv);
                                SetDlgItemTextW(hDlg, IDC_EDIT_SRC_PATH, storedConv.c_str());
                            } else if (switchCopy) {
                                mode = otvdm_const::kIsoModeCopyW;
                                st->app.isoMode = WideToUtf8(mode);
                                CheckRadioButton(hDlg, IDC_RAD_ISO_MOUNT, IDC_RAD_ISO_COPY, IDC_RAD_ISO_COPY);
                                UpdateAppEditEnableStates(hDlg);
                            }
                        }
                        if (useTemp2048) {
                            wchar_t tmpBase[MAX_PATH] = {};
                            if (GetTempPathW(MAX_PATH, tmpBase) > 0) {
                                tempIso2048Path = std::wstring(tmpBase) + L"otvdm-temp2048-" +
                                                  std::to_wstring(GetCurrentProcessId()) + L"-" +
                                                  std::to_wstring(GetTickCount64()) + L".iso";
                                if (!RunIsoTaskWithProgress(
                                        hDlg,
                                        L"Preparing Temporary 2048-Byte ISO",
                                        L"Converting non-standard ISO...",
                                        [&](IsoProgressCallback cb, std::wstring& e) {
                                            return ConvertIsoToStandard2048(isoPath, tempIso2048Path, e, std::move(cb));
                                        },
                                        err)) {
                                    UpdateStepsLabel(hDlg, st->app);
                                    MessageBoxW(hDlg, err.c_str(), LoadLocString(IDS_ERR_ISO_CONV_TITLE, L"ISO Conversion Error").c_str(), MB_OK | MB_ICONERROR);
                                    return TRUE;
                                }
                                isoPath = tempIso2048Path;
                            }
                        }
                    }
                }
                if (mode == otvdm_const::kIsoModeCopyW && isoCopyDir.empty()) {
                    isoCopyDir = SuggestIsoCopyDir(otvdmDir, Utf8ToWide(st->app.name));
                }
                isIsoCopy = (mode == otvdm_const::kIsoModeCopyW && st->app.cleanupIsoCopy);
                bool prepOk = false;
                if (mode == otvdm_const::kIsoModeCopyW) {
                    prepOk = RunIsoTaskWithProgress(
                        hDlg,
                        L"Copying / Extracting ISO",
                        L"Copying ISO contents...",
                        [&](IsoProgressCallback cb, std::wstring& e) {
                            return PrepareIsoSource(isoPath, mode, isoCopyDir, mountedIso, sourceRoot, e, std::move(cb));
                        },
                        err);
                } else {
                    prepOk = PrepareIsoSource(isoPath, mode, isoCopyDir, mountedIso, sourceRoot, err, nullptr);
                }
                if (!prepOk) {
                    UpdateStepsLabel(hDlg, st->app);
                    MessageBoxW(hDlg, err.c_str(), LoadLocString(IDS_ERR_ISO_TITLE, L"ISO Error").c_str(), MB_OK | MB_ICONERROR);
                    return TRUE;
                }
                workDir = sourceRoot;
                if (st->app.useAutorun || st->app.exePath.empty()) {
                    AutorunCommand ac = DetectInstallerInDirectory(sourceRoot);
                    if (ac.found) {
                        exeToRun = (fs::path(sourceRoot) / ac.exeRelativePath).wstring();
                        if (exeArgs.empty()) exeArgs = ac.arguments;
                    } else if (!st->app.exePath.empty()) {
                        exeToRun = (fs::path(sourceRoot) / Utf8ToWide(st->app.exePath)).wstring();
                    }
                } else {
                    exeToRun = (fs::path(sourceRoot) / Utf8ToWide(st->app.exePath)).wstring();
                }
            } else {
                std::wstring rawExe = Utf8ToWide(st->app.exePath);
                exeToRun = ResolvePathRelativeToOtvdmDir(planBaseDir, rawExe);
                if (exeToRun.empty()) exeToRun = rawExe;
                std::error_code ecExe;
                if (!exeToRun.empty() && fs::exists(exeToRun, ecExe)) {
                    fs::path absExe = fs::absolute(exeToRun, ecExe);
                    if (!ecExe) exeToRun = absExe.wstring();
                }
                workDir = fs::path(exeToRun).parent_path().wstring();
            }

            std::error_code ecExists;
            if (exeToRun.empty() || !fs::exists(exeToRun, ecExists)) {
                UpdateStepsLabel(hDlg, st->app);
                MessageBoxW(hDlg,
                            LoadLocString(IDS_ERR_REC_NO_EXE, L"Installer executable not found.").c_str(),
                            LoadLocString(IDS_ERR_REC_TITLE, L"Record Error").c_str(),
                            MB_OK | MB_ICONERROR);
                return TRUE;
            }

            auto watchRoots = GetDefaultInstallWatchRoots(otvdmDir);
            DirectorySnapshot beforeSnap = CaptureDirectorySnapshot(watchRoots);
            UninstallSnapshot beforeUninstall = CaptureUninstallSnapshot();

            ScopedAppIniLaunch scopedIni;
            bool wroteRecIniBefore = false;
            if (!st->app.perAppIniOverrides.empty()) {
                std::wstring recTargetDir = Utf8ToWide(st->app.targetDir);
                if (!st->app.is32BitWith16BitInstaller && !recTargetDir.empty()) {
                    std::wstring writtenIni;
                    if (!WritePerAppOtvdmIni(otvdmDir, recTargetDir, st->app.perAppIniOverrides, writtenIni, err)) {
                        UpdateStepsLabel(hDlg, st->app);
                        MessageBoxW(hDlg, err.c_str(), LoadLocString(IDS_ERR_APP_INI_TITLE, L"Per-App otvdm.ini Error").c_str(), MB_OK | MB_ICONERROR);
                        return TRUE;
                    }
                    if (!writtenIni.empty()) {
                        scopedIni.ActivateExisting(writtenIni);
                        wroteRecIniBefore = true;
                    }
                } else if (!scopedIni.Activate(otvdmDir, st->app.perAppIniOverrides, err)) {
                    UpdateStepsLabel(hDlg, st->app);
                    MessageBoxW(hDlg, err.c_str(), LoadLocString(IDS_ERR_APP_INI_TITLE, L"Per-App otvdm.ini Error").c_str(), MB_OK | MB_ICONERROR);
                    return TRUE;
                }
            }

            std::wstring earlyPreUninstallDest;
            {
                std::wstring earlyTargetDir = Utf8ToWide(st->app.targetDir);
                std::error_code ecDir;
                if (!st->app.preUninstallScript.empty() && !earlyTargetDir.empty() &&
                    fs::exists(earlyTargetDir, ecDir) && fs::is_directory(earlyTargetDir, ecDir)) {
                    std::wstring preErr;
                    if (!CopyPreUninstallScriptToAppDir(st->app, earlyTargetDir, planBaseDir, earlyPreUninstallDest, preErr)) {
                        UpdateStepsLabel(hDlg, st->app);
                        MessageBoxW(hDlg, preErr.c_str(),
                                    LoadLocString(IDS_APP_TITLE, L"OTVDM Setup").c_str(),
                                    MB_OK | MB_ICONWARNING);
                        return TRUE;
                    }
                }
            }

            std::wstring launchArgs;
            if (scopedIni.active()) {
                launchArgs += scopedIni.cliArg() + L" ";
            }
            launchArgs += L"\"" + exeToRun + L"\"";
            if (!exeArgs.empty()) launchArgs += L" " + exeArgs;

            WatchedJob job;
            if (!job.Launch(hostExe, launchArgs, workDir, err)) {
                UpdateStepsLabel(hDlg, st->app);
                MessageBoxW(hDlg, err.c_str(), LoadLocString(IDS_ERR_LAUNCH_TITLE, L"Launch Error").c_str(), MB_OK | MB_ICONERROR);
                return TRUE;
            }

            UiRecorder recorder;
            RecordModalState recSt;
            recSt.job = &job;
            recSt.recorder = &recorder;

            recorder.Start(&job, [&](const RecordedStep& step) {
                HWND hRecDlg = recSt.hDlg.load();
                if (hRecDlg && IsWindow(hRecDlg)) {
                    auto* label = new std::wstring(Utf8ToWide(
                        step.type == RecordedStep::Type::WaitWindow ? ("Window: " + step.title) :
                        step.type == RecordedStep::Type::SetText ? ("SetText: " + (step.isMasked ? "****" : step.text)) :
                        step.type == RecordedStep::Type::ClickButton ? ("Click: " + step.caption) :
                        "Recorded input"));
                    PostMessageW(hRecDlg, WM_APP_STEP_RECORDED, 0, reinterpret_cast<LPARAM>(label));
                }
            });

            DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_RECORD_STATUS),
                            hDlg, RecordStatusDlgProc, reinterpret_cast<LPARAM>(&recSt));
            recorder.Stop();
            st->app.steps = recorder.GetSteps();

            auto newDirs = FindNewAppDirectories(watchRoots, beforeSnap, true);
            if (!newDirs.empty() && st->app.targetDir.empty()) {
                st->app.targetDir = WideToUtf8(newDirs.front());
                SetDlgItemTextW(hDlg, IDC_EDIT_APP_TARGET, newDirs.front().c_str());
                UpdateAppEditEnableStates(hDlg);
            }
            wchar_t targetBuf[MAX_PATH] = {};
            GetDlgItemTextW(hDlg, IDC_EDIT_APP_TARGET, targetBuf, MAX_PATH);
            std::wstring targetDir = targetBuf[0] ? std::wstring(targetBuf) : Utf8ToWide(st->app.targetDir);
            std::wstring appName = Utf8ToWide(st->app.name);
            if (appName.empty()) appName = fs::path(exeToRun).stem().wstring();
            std::vector<IniSectionOverrides> effectiveOverrides = st->app.perAppIniOverrides;
            if (st->app.is32BitWith16BitInstaller) {
                EnsureWinDirEnvFor32BitApp(effectiveOverrides);
            }
            std::wstring finCaption = appName.empty()
                                          ? L"Completing Application Setup"
                                          : (appName + L" - Completing Setup");
            std::wstring finErr;
            if (!RunFinalizeTaskWithProgress(
                    hDlg,
                    finCaption,
                    L"Running post-install tasks...",
                    [&](EngineLogCallback logCb, std::wstring& e) {
                        return FinalizeAppInstallation(
                            st->app, appName, otvdmDir, hostExe, targetDir, workDir,
                            planBaseDir, isIsoCopy ? isoCopyDir : L"",
                            effectiveOverrides, wroteRecIniBefore,
                            beforeUninstall, nullptr, e, std::move(logCb), earlyPreUninstallDest);
                    },
                    finErr)) {
                if (!finErr.empty()) {
                    MessageBoxW(hDlg, finErr.c_str(),
                                LoadLocString(IDS_APP_TITLE, L"OTVDM Setup").c_str(),
                                MB_OK | MB_ICONWARNING);
                }
            }
            UpdateStepsLabel(hDlg, st->app);
            return TRUE;
        }
        if (id == IDC_BTN_APP_SAVE_OTVDM) {
            AppInstallPlan tempApp = st->app;
            ReadAppEditFields(hDlg, tempApp);
            std::wstring defaultName;
            if (!st->editingOtvdmPath.empty()) {
                defaultName = fs::path(st->editingOtvdmPath).filename().wstring();
            } else if (!tempApp.name.empty()) {
                defaultName = SanitizeOtvdmFileName(Utf8ToWide(tempApp.name));
            }
            std::wstring path = SaveFileDialog(hDlg, defaultName.c_str(),
                                               otvdm_const::kPlanFilter,
                                               otvdm_const::kPlanDefExt,
                                               LoadLocString(IDS_DLG_APP_SAVE_OTVDM, L"Save to .otvdm file...").c_str());
            if (!path.empty()) {
                std::wstring saveDir = fs::path(path).parent_path().wstring();
                std::wstring origDir = !st->editingOtvdmPath.empty()
                                           ? fs::path(st->editingOtvdmPath).parent_path().wstring()
                                           : (st->wiz ? st->wiz->loadedPlanDir : L"");
                RelativizeScriptForSave(origDir, saveDir, tempApp.postInstallScript);
                RelativizeScriptForSave(origDir, saveDir, tempApp.preUninstallScript);
                OtvdmPlan singlePlan;
                singlePlan.otvdm.action = otvdm_const::kActionSkip;
                singlePlan.applications.push_back(tempApp);
                std::string err;
                if (SaveOtvdmPlanFile(path, singlePlan, err)) {
                    st->editingOtvdmPath = path;
                    ShowSavedFilePathDialog(hDlg,
                                            LoadLocString(IDS_APP_TITLE, L"OTVDM Setup"),
                                            LoadLocString(IDS_DLG_SAVED_PLAN_MSG, L"Saved playback file:"),
                                            path);
                } else {
                    std::wstring errMsg = err.empty()
                        ? LoadLocString(IDS_ERR_SAVE_PLAN_MSG, L"Failed to save playback file:")
                        : FormatLocString(IDS_ERR_SAVE_PLAN_DETAIL, L"Failed to save playback file (%1):", {Utf8ToWide(err)});
                    ShowSavedFilePathDialog(hDlg, LoadLocString(IDS_ERR_SAVE_TITLE, L"Save Error"), errMsg, path, true);
                }
            }
            return TRUE;
        }
        if (id == IDOK) {
            ReadAppEditFields(hDlg, st->app);
            EndDialog(hDlg, IDOK);
            return TRUE;
        }
        if (id == IDCANCEL) {
            EndDialog(hDlg, IDCANCEL);
            return TRUE;
        }
        break;
    }
    }
    return FALSE;
}

// ============================================================================
// Wizard Page Procedures
// ============================================================================

WizardContext* GetWizCtx(HWND hDlg, LPARAM lParam, UINT msg) {
    if (msg == WM_INITDIALOG) {
        auto* psp = reinterpret_cast<PROPSHEETPAGEW*>(lParam);
        auto* ctx = reinterpret_cast<WizardContext*>(psp->lParam);
        SetWindowLongPtrW(hDlg, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(ctx));
        return ctx;
    }
    return reinterpret_cast<WizardContext*>(GetWindowLongPtrW(hDlg, GWLP_USERDATA));
}

std::wstring PadLabelToWidth(HWND hDlg, HFONT hFont, const std::wstring& text, int targetWidth) {
    HDC hdc = GetDC(hDlg);
    HFONT f = hFont ? hFont : reinterpret_cast<HFONT>(SendMessageW(hDlg, WM_GETFONT, 0, 0));
    HGDIOBJ oldF = f ? SelectObject(hdc, f) : nullptr;
    SIZE szText = {}, szHair = {}, szNbsp = {};
    GetTextExtentPoint32W(hdc, text.c_str(), static_cast<int>(text.size()), &szText);
    GetTextExtentPoint32W(hdc, L"\x200A", 1, &szHair);
    GetTextExtentPoint32W(hdc, L"\x00A0", 1, &szNbsp);
    if (oldF) SelectObject(hdc, oldF);
    ReleaseDC(hDlg, hdc);

    int diff = targetWidth - szText.cx;
    if (diff <= 0) return text;

    std::wstring leftPad, rightPad;
    if (szNbsp.cx > 0) {
        int nPairs = diff / (2 * szNbsp.cx);
        leftPad.append(static_cast<size_t>(nPairs), L'\x00A0');
        rightPad.append(static_cast<size_t>(nPairs), L'\x00A0');
        diff -= nPairs * 2 * szNbsp.cx;
    }
    if (szHair.cx > 0 && diff > 0) {
        int nHairs = (diff + szHair.cx / 2) / szHair.cx;
        int lh = nHairs / 2;
        int rh = nHairs - lh;
        leftPad.append(static_cast<size_t>(lh), L'\x200A');
        rightPad.append(static_cast<size_t>(rh), L'\x200A');
    }
    return leftPad + text + rightPad;
}

void ApplyUniformWizardButtons(HWND hDlg, DWORD wizButtons, const std::wstring& primaryText, HFONT hFont = nullptr) {
    std::wstring nextTxt   = LoadLocString(IDS_BTN_NEXT, L"Next");
    std::wstring instTxt   = LoadLocString(IDS_BTN_INSTALL, L"Install");
    std::wstring finTxt    = LoadLocString(IDS_BTN_FINISHED, L"Finished");
    std::wstring cancelTxt = LoadLocString(IDS_BTN_CANCEL, L"Cancel");

    HDC hdc = GetDC(hDlg);
    HFONT f = hFont ? hFont : reinterpret_cast<HFONT>(SendMessageW(hDlg, WM_GETFONT, 0, 0));
    HGDIOBJ oldF = f ? SelectObject(hdc, f) : nullptr;
    auto measureW = [&](const std::wstring& s) -> int {
        SIZE sz = {};
        GetTextExtentPoint32W(hdc, s.c_str(), static_cast<int>(s.size()), &sz);
        return sz.cx;
    };
    int maxW = measureW(nextTxt);
    for (const auto& s : {instTxt, finTxt, cancelTxt, primaryText}) {
        int w = measureW(s);
        if (w > maxW) maxW = w;
    }
    if (oldF) SelectObject(hdc, oldF);
    ReleaseDC(hDlg, hdc);

    std::wstring paddedPrimary = PadLabelToWidth(hDlg, f, primaryText, maxW);
    std::wstring paddedCancel  = PadLabelToWidth(hDlg, f, cancelTxt, maxW);
    HWND hSheet = GetParent(hDlg);
    if (wizButtons & (PSWIZB_FINISH | PSWIZB_DISABLEDFINISH)) {
        SendMessageW(hSheet, PSM_SETFINISHTEXTW, 0, reinterpret_cast<LPARAM>(paddedPrimary.c_str()));
    } else if (wizButtons & PSWIZB_NEXT) {
        SendMessageW(hSheet, PSM_SETNEXTTEXTW, 0, reinterpret_cast<LPARAM>(paddedPrimary.c_str()));
    }
    SendMessageW(hSheet, PSM_SETWIZBUTTONS, 0, wizButtons);
    SendMessageW(hSheet, PSM_SETBUTTONTEXTW, PSWIZB_CANCEL, reinterpret_cast<LPARAM>(paddedCancel.c_str()));
}

static void RefreshWelcomeStatus(HWND hDlg, WizardContext* ctx) {
    if (!ctx) return;
    ctx->existing = DetectExistingInstallation();
    std::wstring status;
    if (ctx->existing.isInstalled) {
        if (!ctx->existing.version.empty() && !ctx->existing.installDir.empty()) {
            status = FormatLocString(IDS_STATUS_INSTALLED_VER_DIR, L"Installed (v%1) at: %2",
                                     {ctx->existing.version, ctx->existing.installDir});
        } else if (!ctx->existing.installDir.empty()) {
            status = FormatLocString(IDS_STATUS_INSTALLED_AT, L"Installed at: %1",
                                     {ctx->existing.installDir});
        } else if (!ctx->existing.version.empty()) {
            status = FormatLocString(IDS_STATUS_INSTALLED_VER, L"Installed (v%1)",
                                     {ctx->existing.version});
        } else {
            status = LoadLocString(IDS_STATUS_INSTALLED, L"Installed");
        }
    } else {
        status = LoadLocString(IDS_STATUS_NOT_INSTALLED, L"OTVDM is not currently installed on this system.");
    }
    SetDlgItemTextW(hDlg, IDC_STATIC_STATUS, status.c_str());
    EnableWindow(GetDlgItem(hDlg, IDC_RAD_ACTION_UNINST), ctx->existing.isInstalled ? TRUE : FALSE);
    if (!ctx->existing.isInstalled && IsDlgButtonChecked(hDlg, IDC_RAD_ACTION_UNINST) == BST_CHECKED) {
        CheckRadioButton(hDlg, IDC_RAD_ACTION_INSTALL, IDC_RAD_ACTION_UNINST_APP, IDC_RAD_ACTION_INSTALL);
    }
}

INT_PTR CALLBACK WelcomePageProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam) {
    WizardContext* ctx = GetWizCtx(hDlg, lParam, msg);
    switch (msg) {
    case WM_INITDIALOG: {
        static const CtrlLocEntry kWelcomeLoc[] = {
            {IDC_LBL_WELCOME_STATUS_GRP,  IDS_DLG_WELCOME_STATUS_GRP,     L"Current System Status"},
            {IDC_LBL_WELCOME_ACTION,      IDS_DLG_WELCOME_ACTION,         L"Choose an action:"},
            {IDC_RAD_ACTION_INSTALL,      IDS_DLG_WELCOME_RAD_INSTALL,    L"Install or upgrade OTVDM (with optional apps)"},
            {IDC_RAD_ACTION_INI,          IDS_DLG_WELCOME_RAD_INI,        L"Modify existing otvdm.ini configuration"},
            {IDC_RAD_ACTION_UNINST,       IDS_DLG_WELCOME_RAD_UNINST,     L"Uninstall OTVDM"},
            {IDC_RAD_ACTION_APPS,         IDS_DLG_WELCOME_RAD_APPS,       L"Install and record 16-bit applications"},
            {IDC_RAD_ACTION_OPEN_OTVDM,   IDS_DLG_WELCOME_RAD_OPEN_OTVDM, L"Install or modify an existing .otvdm file"},
            {IDC_RAD_ACTION_UNINST_APP,   IDS_DLG_WELCOME_RAD_UNINST_APP, L"Uninstall 16-bit applications"},
        };
        LocalizeDialog(hDlg, 0, nullptr, kWelcomeLoc);
        CheckRadioButton(hDlg, IDC_RAD_ACTION_INSTALL, IDC_RAD_ACTION_UNINST_APP, IDC_RAD_ACTION_INSTALL);
        RefreshWelcomeStatus(hDlg, ctx);
        return TRUE;
    }
    case WM_NOTIFY: {
        auto* nm = reinterpret_cast<NMHDR*>(lParam);
        if (nm->code == PSN_SETACTIVE) {
            RefreshWelcomeStatus(hDlg, ctx);
            ApplyUniformWizardButtons(hDlg, PSWIZB_NEXT, LoadLocString(IDS_BTN_NEXT, L"Next"));
            return TRUE;
        }
        if (nm->code == PSN_WIZNEXT && ctx) {
            if (IsDlgButtonChecked(hDlg, IDC_RAD_ACTION_UNINST) == BST_CHECKED) {
                ctx->action = WizardAction::Uninstall;
                SetWindowLongPtrW(hDlg, DWLP_MSGRESULT, IDD_PAGE_UNINSTALL);
                return TRUE;
            }
            if (IsDlgButtonChecked(hDlg, IDC_RAD_ACTION_UNINST_APP) == BST_CHECKED) {
                ctx->action = WizardAction::UninstallApp;
                SetWindowLongPtrW(hDlg, DWLP_MSGRESULT, IDD_PAGE_UNINSTALL_APP);
                return TRUE;
            }
            if (IsDlgButtonChecked(hDlg, IDC_RAD_ACTION_INI) == BST_CHECKED) {
                ctx->action = WizardAction::ModifyIni;
                ctx->plan.otvdm.action = otvdm_const::kActionSkip;
                if (ctx->existing.isInstalled && !ctx->existing.installDir.empty()) {
                    if (ctx->plan.otvdm.installDir.empty()) {
                        ctx->plan.otvdm.installDir = WideToUtf8(ctx->existing.installDir);
                    }
                    if (!ctx->iniLoadedFromExisting && ctx->plan.mainIniOverrides.empty()) {
                        fs::path curIniPath = fs::path(ctx->existing.installDir) / otvdm_const::kIniFileName;
                        std::ifstream in(curIniPath.c_str(), std::ios::binary);
                        if (in) {
                            std::ostringstream ss;
                            ss << in.rdbuf();
                            ctx->plan.mainIniOverrides = ExtractIniOverridesFromContent(ss.str());
                        }
                        ctx->iniLoadedFromExisting = true;
                    }
                }
                SetWindowLongPtrW(hDlg, DWLP_MSGRESULT, IDD_PAGE_INI_EDITOR);
                return TRUE;
            }
            if (IsDlgButtonChecked(hDlg, IDC_RAD_ACTION_OPEN_OTVDM) == BST_CHECKED) {
                std::wstring path = OpenFileDialog(hDlg, otvdm_const::kPlanFilter,
                                                   LoadLocString(IDS_DLG_WELCOME_RAD_OPEN_OTVDM,
                                                                 L"Install or modify an existing .otvdm file").c_str());
                if (path.empty()) {
                    SetWindowLongPtrW(hDlg, DWLP_MSGRESULT, -1);
                    return TRUE;
                }
                OtvdmPlan loadedPlan;
                std::string err;
                if (!LoadOtvdmPlanFile(path, loadedPlan, err)) {
                    MessageBoxW(hDlg, Utf8ToWide(err).c_str(),
                                LoadLocString(IDS_ERR_LOAD_TITLE, L"Load Error").c_str(),
                                MB_OK | MB_ICONERROR);
                    SetWindowLongPtrW(hDlg, DWLP_MSGRESULT, -1);
                    return TRUE;
                }
                ctx->action = WizardAction::Playback;
                ctx->plan = std::move(loadedPlan);
                ctx->loadedPlanPath = path;
                ctx->loadedPlanDir = fs::path(path).parent_path().wstring();
                SetWindowLongPtrW(hDlg, DWLP_MSGRESULT, IDD_PAGE_EXECUTE);
                return TRUE;
            }
            if (IsDlgButtonChecked(hDlg, IDC_RAD_ACTION_APPS) == BST_CHECKED) {
                ctx->action = WizardAction::AppsOnly;
                ctx->plan.otvdm.action = otvdm_const::kActionSkip;
                ctx->loadedPlanPath.clear();
                ctx->loadedPlanDir.clear();
                SetWindowLongPtrW(hDlg, DWLP_MSGRESULT, IDD_PAGE_EXECUTE);
                return TRUE;
            }
            ctx->action = WizardAction::Install;
            ctx->plan.otvdm.action = ctx->existing.isInstalled ? otvdm_const::kActionUpgrade : otvdm_const::kActionInstall;
            ctx->loadedPlanPath.clear();
            ctx->loadedPlanDir.clear();
            SetWindowLongPtrW(hDlg, DWLP_MSGRESULT, IDD_PAGE_INSTALL_OPTS);
            return TRUE;
        }
        break;
    }
    }
    return FALSE;
}

INT_PTR CALLBACK InstallOptsPageProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam) {
    WizardContext* ctx = GetWizCtx(hDlg, lParam, msg);
    switch (msg) {
    case WM_INITDIALOG: {
        static const CtrlLocEntry kInstOptsLoc[] = {
            {IDC_LBL_INSTALL_DIR,      IDS_DLG_INSTALL_DIR,      L"OTVDM destination folder:"},
            {IDC_BTN_BROWSE,           IDS_BTN_BROWSE,           L"Browse..."},
            {IDC_LBL_INSTALL_OPTS_GRP, IDS_DLG_INSTALL_OPTS_GRP, L"Integration && Upgrade Options"},
            {IDC_CHK_HIDE_CONSOLE,     IDS_DLG_CHK_HIDE_CONSOLE, L"Hide console window (use otvdmw.exe, recommended)"},
            {IDC_CHK_MERGE_INI,        IDS_DLG_CHK_MERGE_INI,    L"Smart-merge existing otvdm.ini settings (saves otvdm.ini.bak)"},
            {IDC_CHK_PRESERVE_WIN,     IDS_DLG_CHK_PRESERVE_WIN, L"Preserve existing WINDOWS folder files (WIN.INI, SYSTEM.INI)"},
            {IDC_CHK_SHORTCUTS,        IDS_DLG_CHK_SHORTCUTS,    L"Create Start Menu shortcuts"},
            {IDC_CHK_ASSOC_HLP,        IDS_DLG_CHK_ASSOC_HLP,    L"Register OTVDM Help Viewer (otvdmhlp.exe) for .hlp files"},
            {IDC_LBL_ASSOC_HLP_NOTE,   IDS_DLG_CHK_ASSOC_HLP_NOTE, L"Note: On Windows 10/11, you may still need to choose OTVDM Help Viewer once via Open with / Default Apps to make it the default for .hlp files."},
        };
        LocalizeDialog(hDlg, 0, nullptr, kInstOptsLoc);
        return TRUE;
    }
    case WM_COMMAND:
        if (LOWORD(wParam) == IDC_BTN_BROWSE) {
            std::wstring f = BrowseFolderDialog(hDlg, LoadLocString(IDS_BROWSE_OTVDM_DIR, L"Select OTVDM installation folder:").c_str());
            if (!f.empty()) SetDlgItemTextW(hDlg, IDC_EDIT_DIR, f.c_str());
            return TRUE;
        }
        break;
    case WM_NOTIFY: {
        auto* nm = reinterpret_cast<NMHDR*>(lParam);
        if (nm->code == PSN_SETACTIVE && ctx) {
            ctx->existing = DetectExistingInstallation();
            std::wstring dir = Utf8ToWide(ctx->plan.otvdm.installDir);
            if (dir.empty()) {
                dir = (ctx->existing.isInstalled && !ctx->existing.installDir.empty())
                          ? ctx->existing.installDir
                          : GetDefaultOtvdmInstallDir();
            }
            SetDlgItemTextW(hDlg, IDC_EDIT_DIR, dir.c_str());
            CheckDlgButton(hDlg, IDC_CHK_HIDE_CONSOLE, ctx->plan.otvdm.hideConsole ? BST_CHECKED : BST_UNCHECKED);
            CheckDlgButton(hDlg, IDC_CHK_MERGE_INI, ctx->plan.otvdm.mergeIni ? BST_CHECKED : BST_UNCHECKED);
            CheckDlgButton(hDlg, IDC_CHK_PRESERVE_WIN, ctx->plan.otvdm.preserveWindows ? BST_CHECKED : BST_UNCHECKED);
            CheckDlgButton(hDlg, IDC_CHK_SHORTCUTS, ctx->plan.otvdm.createShortcuts ? BST_CHECKED : BST_UNCHECKED);
            CheckDlgButton(hDlg, IDC_CHK_ASSOC_HLP, ctx->plan.otvdm.associateHlp ? BST_CHECKED : BST_UNCHECKED);
            ApplyUniformWizardButtons(hDlg, PSWIZB_BACK | PSWIZB_NEXT, LoadLocString(IDS_BTN_NEXT, L"Next"));
            return TRUE;
        }
        if ((nm->code == PSN_WIZNEXT || nm->code == PSN_WIZBACK) && ctx) {
            wchar_t dirBuf[MAX_PATH] = {};
            GetDlgItemTextW(hDlg, IDC_EDIT_DIR, dirBuf, MAX_PATH);
            ctx->plan.otvdm.installDir = WideToUtf8(dirBuf);
            ctx->plan.otvdm.hideConsole = (IsDlgButtonChecked(hDlg, IDC_CHK_HIDE_CONSOLE) == BST_CHECKED);
            ctx->plan.otvdm.mergeIni = (IsDlgButtonChecked(hDlg, IDC_CHK_MERGE_INI) == BST_CHECKED);
            ctx->plan.otvdm.preserveWindows = (IsDlgButtonChecked(hDlg, IDC_CHK_PRESERVE_WIN) == BST_CHECKED);
            ctx->plan.otvdm.createShortcuts = (IsDlgButtonChecked(hDlg, IDC_CHK_SHORTCUTS) == BST_CHECKED);
            ctx->plan.otvdm.associateHlp = (IsDlgButtonChecked(hDlg, IDC_CHK_ASSOC_HLP) == BST_CHECKED);
            if (nm->code == PSN_WIZBACK) {
                SetWindowLongPtrW(hDlg, DWLP_MSGRESULT, IDD_PAGE_WELCOME);
                return TRUE;
            }
            if (ctx->plan.otvdm.action == otvdm_const::kActionSkip) {
                ctx->plan.otvdm.action = ctx->existing.isInstalled
                                             ? otvdm_const::kActionUpgrade
                                             : otvdm_const::kActionInstall;
            }
            SetWindowLongPtrW(hDlg, DWLP_MSGRESULT, IDD_PAGE_INI_EDITOR);
            return TRUE;
        }
        break;
    }
    }
    return FALSE;
}

INT_PTR CALLBACK IniEditorPageProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam) {
    WizardContext* ctx = GetWizCtx(hDlg, lParam, msg);
    auto* iniSt = reinterpret_cast<IniEditorState*>(GetWindowLongPtrW(hDlg, DWLP_USER));
    switch (msg) {
    case WM_INITDIALOG: {
        static const CtrlLocEntry kIniPageLoc[] = {
            {IDC_LBL_INI_CAT,       IDS_DLG_INI_CAT,       L"Category:"},
            {IDC_BTN_INI_RESET_CUR, IDS_DLG_INI_RESET_CUR, L"Reset Current"},
            {IDC_BTN_INI_RESET_ALL, IDS_DLG_INI_RESET_CAT, L"Reset Category"},
            {IDC_BTN_INI_LOAD,      IDS_DLG_INI_LOAD,      L"Load INI..."},
            {IDC_BTN_INI_SAVE,      IDS_DLG_INI_SAVE,      L"Save INI..."},
            {IDC_BTN_INI_EDIT,      IDS_DLG_INI_EDIT_SEL,  L"Edit Selected >"},
        };
        LocalizeDialog(hDlg, 0, nullptr, kIniPageLoc);
        iniSt = new IniEditorState();
        SetWindowLongPtrW(hDlg, DWLP_USER, reinterpret_cast<LONG_PTR>(iniSt));
        iniSt->overrides = (ctx && ctx->singlePageIniOverrides)
                               ? ctx->singlePageIniOverrides
                               : &ctx->plan.mainIniOverrides;
        InitIniEditorControls(hDlg, iniSt);
        return TRUE;
    }
    case WM_DESTROY:
        if (iniSt) {
            delete iniSt;
            SetWindowLongPtrW(hDlg, DWLP_USER, 0);
        }
        break;
    case WM_COMMAND:
        if (iniSt && HandleIniEditorCommand(hDlg, iniSt, wParam)) return TRUE;
        break;
    case WM_NOTIFY: {
        if (iniSt && HandleIniListNotify(hDlg, iniSt, lParam)) return TRUE;
        auto* nm = reinterpret_cast<NMHDR*>(lParam);
        if (nm->code == PSN_SETACTIVE) {
            if (ctx) ctx->existing = DetectExistingInstallation();
            if (ctx && ctx->singlePageIniOverrides) {
                ApplyUniformWizardButtons(hDlg, PSWIZB_FINISH, LoadLocString(IDS_BTN_OK, L"OK"));
            } else {
                ApplyUniformWizardButtons(hDlg, PSWIZB_BACK | PSWIZB_NEXT, LoadLocString(IDS_BTN_NEXT, L"Next"));
                if (ctx && ctx->action == WizardAction::ModifyIni && !ctx->iniLoadedFromExisting &&
                    ctx->existing.isInstalled && !ctx->existing.installDir.empty() &&
                    ctx->plan.mainIniOverrides.empty()) {
                    fs::path curIniPath = fs::path(ctx->existing.installDir) / otvdm_const::kIniFileName;
                    std::ifstream in(curIniPath.c_str(), std::ios::binary);
                    if (in) {
                        std::ostringstream ss;
                        ss << in.rdbuf();
                        ctx->plan.mainIniOverrides = ExtractIniOverridesFromContent(ss.str());
                    }
                    ctx->iniLoadedFromExisting = true;
                }
            }
            if (iniSt) PopulateIniList(hDlg, iniSt);
            return TRUE;
        }
        if (nm->code == PSN_WIZBACK && ctx && !ctx->singlePageIniOverrides) {
            if (iniSt) CommitAllIntEdits(iniSt);
            bool skipOtvdmOpts = (ctx->plan.otvdm.action == otvdm_const::kActionSkip);
            int prev = skipOtvdmOpts ? IDD_PAGE_WELCOME : IDD_PAGE_INSTALL_OPTS;
            SetWindowLongPtrW(hDlg, DWLP_MSGRESULT, prev);
            return TRUE;
        }
        if (nm->code == PSN_WIZNEXT && (!ctx || !ctx->singlePageIniOverrides)) {
            if (iniSt) CommitAllIntEdits(iniSt);
            SetWindowLongPtrW(hDlg, DWLP_MSGRESULT, IDD_PAGE_EXECUTE);
            return TRUE;
        }
        if (nm->code == PSN_WIZFINISH && ctx && ctx->singlePageIniOverrides) {
            if (iniSt) CommitAllIntEdits(iniSt);
            return FALSE;
        }
        break;
    }
    }
    return FALSE;
}

constexpr int kIdStepChkBase  = 30000;
constexpr int kIdStepEditBase = 31000;
constexpr int kIdStepAddBase  = 32000;
constexpr int kIdStepDelBase  = 33000;
constexpr int kIdStepUpBase   = 34000;
constexpr int kIdStepDownBase = 35000;

struct ExecStepRowWidgets {
    HWND hCheck = nullptr;
    HWND hEditBtn = nullptr;
    HWND hDelBtn = nullptr;
    HWND hUpBtn = nullptr;
    HWND hDownBtn = nullptr;
};

struct ExecStepsState {
    WizardContext* wiz = nullptr;
    HWND hPage = nullptr;
    HWND hScrollPane = nullptr;
    HFONT hFont = nullptr;
    int scrollY = 0;
    int rowHeight = 32;
    int btnHeight = 24;
    int textHeight = 16;
    bool stepInstallOtvdm = true;
    bool stepTest16 = false;
    std::vector<bool> appChecked;
    std::vector<ExecStepRowWidgets> rows;
    std::atomic<bool> running{false};
    std::atomic<bool> cancelRequested{false};
};

void UpdateExecInstallButton(HWND hDlg, ExecStepsState* st) {
    if (!st) return;
    bool anyChecked = st->stepInstallOtvdm || st->stepTest16;
    if (!anyChecked) {
        for (bool c : st->appChecked) {
            if (c) { anyChecked = true; break; }
        }
    }
    std::wstring primaryTxt = anyChecked
                                  ? LoadLocString(IDS_BTN_INSTALL, L"Install")
                                  : LoadLocString(IDS_BTN_FINISHED, L"Finished");
    DWORD wizBtns = st->running.load() ? PSWIZB_DISABLEDFINISH : (PSWIZB_BACK | PSWIZB_FINISH);
    ApplyUniformWizardButtons(hDlg, wizBtns, primaryTxt, st->hFont);
}

void LayoutExecStepRows(ExecStepsState* st) {
    if (!st || !st->hScrollPane || st->rows.empty()) return;
    RECT rc = {};
    GetClientRect(st->hScrollPane, &rc);
    int W = rc.right - rc.left;
    if (W <= 40) return;

    int btnH = (st->btnHeight > 16) ? st->btnHeight : (st->textHeight + 2);
    int chkH = st->textHeight + 2;
    int editW = st->textHeight * 3 + 2;
    int sqW = btnH;
    int gap = 3;
    int rightPad = 8;

    int nControls = 0;
    for (const auto& r : st->rows) {
        if (r.hCheck) ++nControls;
        if (r.hEditBtn) ++nControls;
        if (r.hDelBtn) ++nControls;
        if (r.hUpBtn) ++nControls;
        if (r.hDownBtn) ++nControls;
    }
    if (nControls == 0) return;

    HDWP hdwp = BeginDeferWindowPos(nControls);
    for (size_t i = 0; i < st->rows.size(); ++i) {
        const auto& r = st->rows[i];
        int y = static_cast<int>(i) * st->rowHeight - st->scrollY;
        int btnY = y + (st->rowHeight - btnH) / 2;
        int chkY = y + (st->rowHeight - chkH) / 2;

        int rightX = W - rightPad;
        if (r.hDownBtn) {
            rightX -= sqW;
            hdwp = DeferWindowPos(hdwp, r.hDownBtn, nullptr, rightX, btnY, sqW, btnH, SWP_NOZORDER | SWP_NOACTIVATE);
            rightX -= gap;
        }
        if (r.hUpBtn) {
            rightX -= sqW;
            hdwp = DeferWindowPos(hdwp, r.hUpBtn, nullptr, rightX, btnY, sqW, btnH, SWP_NOZORDER | SWP_NOACTIVATE);
            rightX -= gap;
        }
        if (r.hDelBtn) {
            rightX -= sqW;
            hdwp = DeferWindowPos(hdwp, r.hDelBtn, nullptr, rightX, btnY, sqW, btnH, SWP_NOZORDER | SWP_NOACTIVATE);
            rightX -= gap;
        }
        if (r.hEditBtn) {
            rightX -= editW;
            hdwp = DeferWindowPos(hdwp, r.hEditBtn, nullptr, rightX, btnY, editW, btnH, SWP_NOZORDER | SWP_NOACTIVATE);
            rightX -= gap * 2;
        }
        if (r.hCheck) {
            int chkW = (rightX > 20) ? (rightX - 10) : 40;
            hdwp = DeferWindowPos(hdwp, r.hCheck, nullptr, 10, chkY, chkW, chkH, SWP_NOZORDER | SWP_NOACTIVATE);
        }
    }
    EndDeferWindowPos(hdwp);
}

void UpdateExecStepsScrollBar(ExecStepsState* st) {
    if (!st || !st->hScrollPane) return;
    RECT rc = {};
    GetClientRect(st->hScrollPane, &rc);
    int pageH = rc.bottom - rc.top;
    int totalH = static_cast<int>(st->rows.size()) * st->rowHeight;
    int maxScroll = (totalH > pageH) ? (totalH - pageH) : 0;
    if (st->scrollY > maxScroll) st->scrollY = maxScroll;
    if (st->scrollY < 0) st->scrollY = 0;

    SCROLLINFO si = {};
    si.cbSize = sizeof(si);
    si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
    si.nMin = 0;
    si.nMax = (totalH > 0) ? (totalH - 1) : 0;
    si.nPage = (pageH > 0) ? static_cast<UINT>(pageH) : 1;
    si.nPos = st->scrollY;
    SetScrollInfo(st->hScrollPane, SB_VERT, &si, TRUE);
}

void ScrollExecStepsTo(ExecStepsState* st, int newY) {
    if (!st || !st->hScrollPane) return;
    RECT rc = {};
    GetClientRect(st->hScrollPane, &rc);
    int pageH = rc.bottom - rc.top;
    int totalH = static_cast<int>(st->rows.size()) * st->rowHeight;
    int maxScroll = (totalH > pageH) ? (totalH - pageH) : 0;
    if (newY < 0) newY = 0;
    if (newY > maxScroll) newY = maxScroll;
    if (newY == st->scrollY) return;
    st->scrollY = newY;
    UpdateExecStepsScrollBar(st);
    LayoutExecStepRows(st);
    InvalidateRect(st->hScrollPane, nullptr, TRUE);
}

void PopulateExecSteps(HWND hDlg, ExecStepsState* st) {
    if (!st || !st->hScrollPane || !st->wiz) return;
    for (const auto& r : st->rows) {
        if (r.hCheck) DestroyWindow(r.hCheck);
        if (r.hEditBtn) DestroyWindow(r.hEditBtn);
        if (r.hDelBtn) DestroyWindow(r.hDelBtn);
        if (r.hUpBtn) DestroyWindow(r.hUpBtn);
        if (r.hDownBtn) DestroyWindow(r.hDownBtn);
    }
    st->rows.clear();

    const auto& apps = st->wiz->plan.applications;
    if (st->appChecked.size() != apps.size()) {
        st->appChecked.assign(apps.size(), true);
    }

    HINSTANCE hInst = GetModuleHandleW(nullptr);
    BOOL en = st->running.load() ? FALSE : TRUE;

    auto makeBtn = [&](const wchar_t* text, int id, BOOL enabled) -> HWND {
        HWND b = CreateWindowExW(0, L"BUTTON", text,
                                 WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON | WS_TABSTOP,
                                 0, 0, 24, 22, st->hScrollPane,
                                 reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                 hInst, nullptr);
        if (st->hFont) SendMessageW(b, WM_SETFONT, reinterpret_cast<WPARAM>(st->hFont), FALSE);
        EnableWindow(b, enabled);
        return b;
    };

    // Row 0: Install / Upgrade OTVDM
    std::wstring editLabel = LoadLocString(IDS_BTN_EDIT, L"Edit...");
    {
        ExecStepRowWidgets rw;
        std::wstring lbl = st->wiz->existing.isInstalled
                               ? LoadLocString(IDS_STEP_UPGRADE_OTVDM, L"Upgrade OTVDM")
                               : LoadLocString(IDS_STEP_INSTALL_OTVDM, L"Install OTVDM");
        rw.hCheck = CreateWindowExW(0, L"BUTTON", lbl.c_str(),
                                    WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX | WS_TABSTOP,
                                    0, 0, 180, 20, st->hScrollPane,
                                    reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdStepChkBase + 0)),
                                    hInst, nullptr);
        if (st->hFont) SendMessageW(rw.hCheck, WM_SETFONT, reinterpret_cast<WPARAM>(st->hFont), FALSE);
        SendMessageW(rw.hCheck, BM_SETCHECK, st->stepInstallOtvdm ? BST_CHECKED : BST_UNCHECKED, 0);
        EnableWindow(rw.hCheck, en);
        rw.hEditBtn = makeBtn(editLabel.c_str(), kIdStepEditBase + 0, en);
        st->rows.push_back(rw);
    }

    // Row 1: Test 16-bit App (unchecked by default)
    {
        ExecStepRowWidgets rw;
        std::wstring testLbl = LoadLocString(IDS_STEP_TEST_16, L"Test 16-bit App");
        rw.hCheck = CreateWindowExW(0, L"BUTTON", testLbl.c_str(),
                                    WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX | WS_TABSTOP,
                                    0, 0, 180, 20, st->hScrollPane,
                                    reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdStepChkBase + 1)),
                                    hInst, nullptr);
        if (st->hFont) SendMessageW(rw.hCheck, WM_SETFONT, reinterpret_cast<WPARAM>(st->hFont), FALSE);
        SendMessageW(rw.hCheck, BM_SETCHECK, st->stepTest16 ? BST_CHECKED : BST_UNCHECKED, 0);
        EnableWindow(rw.hCheck, en);
        st->rows.push_back(rw);
    }

    // Row 2+: Install <application name>
    std::wstring instPrefix = LoadLocString(IDS_STEP_INSTALL_PREFIX, L"Install ");
    for (size_t k = 0; k < apps.size(); ++k) {
        int r = static_cast<int>(2 + k);
        ExecStepRowWidgets rw;
        std::wstring appName = apps[k].name.empty() ? (L"Application " + std::to_wstring(k + 1)) : Utf8ToWide(apps[k].name);
        std::wstring lbl = instPrefix + appName;
        if (apps[k].sourceType == otvdm_const::kSourceOtvdm && !apps[k].otvdmPath.empty()) {
            lbl += L" (" + Utf8ToWide(apps[k].otvdmPath) + L")";
        }
        rw.hCheck = CreateWindowExW(0, L"BUTTON", lbl.c_str(),
                                    WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX | WS_TABSTOP,
                                    0, 0, 180, 20, st->hScrollPane,
                                    reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdStepChkBase + r)),
                                    hInst, nullptr);
        if (st->hFont) SendMessageW(rw.hCheck, WM_SETFONT, reinterpret_cast<WPARAM>(st->hFont), FALSE);
        SendMessageW(rw.hCheck, BM_SETCHECK, st->appChecked[k] ? BST_CHECKED : BST_UNCHECKED, 0);
        EnableWindow(rw.hCheck, en);

        rw.hEditBtn = makeBtn(editLabel.c_str(), kIdStepEditBase + r, en);
        rw.hDelBtn  = makeBtn(L"-", kIdStepDelBase + r, en);
        rw.hUpBtn   = makeBtn(L"\x2191", kIdStepUpBase + r, (en && k > 0) ? TRUE : FALSE);
        rw.hDownBtn = makeBtn(L"\x2193", kIdStepDownBase + r, (en && (k + 1 < apps.size())) ? TRUE : FALSE);
        st->rows.push_back(rw);
    }

    UpdateExecStepsScrollBar(st);
    LayoutExecStepRows(st);
    UpdateExecInstallButton(hDlg, st);
    InvalidateRect(st->hScrollPane, nullptr, TRUE);
}

INT_PTR CALLBACK ExecutePageProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam);

LRESULT CALLBACK ExecStepsPaneProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* st = reinterpret_cast<ExecStepsState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
    case WM_CREATE: {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        st = reinterpret_cast<ExecStepsState*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
        return 0;
    }
    case WM_SIZE:
        if (st) {
            UpdateExecStepsScrollBar(st);
            LayoutExecStepRows(st);
        }
        return 0;
    case WM_ERASEBKGND: {
        HDC hdc = reinterpret_cast<HDC>(wParam);
        RECT rc = {};
        GetClientRect(hwnd, &rc);
        FillRect(hdc, &rc, GetSysColorBrush(COLOR_WINDOW));
        return 1;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps = {};
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc = {};
        GetClientRect(hwnd, &rc);
        FillRect(hdc, &rc, GetSysColorBrush(COLOR_WINDOW));
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN: {
        HDC hdc = reinterpret_cast<HDC>(wParam);
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, GetSysColor(COLOR_WINDOWTEXT));
        return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_WINDOW));
    }
    case WM_VSCROLL: {
        if (!st) break;
        SCROLLINFO si = {};
        si.cbSize = sizeof(si);
        si.fMask = SIF_ALL;
        GetScrollInfo(hwnd, SB_VERT, &si);
        int pos = si.nPos;
        switch (LOWORD(wParam)) {
        case SB_LINEUP:     pos -= st->rowHeight; break;
        case SB_LINEDOWN:   pos += st->rowHeight; break;
        case SB_PAGEUP:     pos -= static_cast<int>(si.nPage); break;
        case SB_PAGEDOWN:   pos += static_cast<int>(si.nPage); break;
        case SB_THUMBTRACK: pos = si.nTrackPos; break;
        }
        ScrollExecStepsTo(st, pos);
        return 0;
    }
    case WM_MOUSEWHEEL: {
        if (!st) break;
        int delta = GET_WHEEL_DELTA_WPARAM(wParam);
        ScrollExecStepsTo(st, st->scrollY - (delta * st->rowHeight * 2) / WHEEL_DELTA);
        return 0;
    }
    case WM_COMMAND: {
        if (!st || !st->wiz) break;
        int id = LOWORD(wParam);
        WORD code = HIWORD(wParam);
        if (code != BN_CLICKED) break;

        if (id >= kIdStepChkBase && id < kIdStepEditBase) {
            int r = id - kIdStepChkBase;
            bool checked = (SendMessageW(reinterpret_cast<HWND>(lParam), BM_GETCHECK, 0, 0) == BST_CHECKED);
            if (r == 0) {
                st->stepInstallOtvdm = checked;
                if (!checked) {
                    st->wiz->plan.otvdm.action = otvdm_const::kActionSkip;
                } else {
                    st->wiz->plan.otvdm.action = st->wiz->existing.isInstalled
                                                     ? otvdm_const::kActionUpgrade
                                                     : otvdm_const::kActionInstall;
                }
            } else if (r == 1) {
                st->stepTest16 = checked;
            } else {
                size_t k = static_cast<size_t>(r - 2);
                if (k < st->appChecked.size()) st->appChecked[k] = checked;
            }
            UpdateExecInstallButton(st->hPage, st);
            return 0;
        }
        if (id >= kIdStepEditBase && id < kIdStepAddBase) {
            int r = id - kIdStepEditBase;
            if (r == 0) {
                PropSheet_SetCurSelByID(GetParent(st->hPage), IDD_PAGE_INSTALL_OPTS);
                return 0;
            }
            size_t k = static_cast<size_t>(r - 2);
            if (k < st->wiz->plan.applications.size()) {
                AppInstallPlan& targetApp = st->wiz->plan.applications[k];
                if (targetApp.sourceType == otvdm_const::kSourceOtvdm) {
                    std::wstring rawOtvdm = Utf8ToWide(targetApp.otvdmPath);
                    std::wstring resolved = ResolvePathRelativeToOtvdmDir(st->wiz->loadedPlanDir, rawOtvdm);
                    if (resolved.empty()) {
                        MessageBoxW(st->hPage,
                                    (L"Cannot find referenced .otvdm file:\n" + rawOtvdm).c_str(),
                                    LoadLocString(IDS_ERR_LOAD_TITLE, L"Load Error").c_str(),
                                    MB_OK | MB_ICONERROR);
                        return 0;
                    }
                    OtvdmPlan childPlan;
                    std::string err;
                    if (!LoadOtvdmPlanFile(resolved, childPlan, err)) {
                        MessageBoxW(st->hPage, Utf8ToWide(err).c_str(),
                                    LoadLocString(IDS_ERR_LOAD_TITLE, L"Load Error").c_str(),
                                    MB_OK | MB_ICONERROR);
                        return 0;
                    }
                    if (childPlan.applications.size() == 1) {
                        AppEditState est;
                        est.wiz = st->wiz;
                        est.app = childPlan.applications[0];
                        est.editingOtvdmPath = resolved;
                        if (DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_APP_EDIT),
                                            st->hPage, AppEditDlgProc, reinterpret_cast<LPARAM>(&est)) == IDOK) {
                            childPlan.applications[0] = std::move(est.app);
                            std::wstring saveTarget = est.editingOtvdmPath.empty() ? resolved : est.editingOtvdmPath;
                            if (!SaveOtvdmPlanFile(saveTarget, childPlan, err)) {
                                MessageBoxW(st->hPage, Utf8ToWide(err).c_str(),
                                            LoadLocString(IDS_ERR_SAVE_TITLE, L"Save Error").c_str(),
                                            MB_OK | MB_ICONERROR);
                            } else {
                                if (!childPlan.applications[0].name.empty()) {
                                    targetApp.name = childPlan.applications[0].name;
                                }
                                PopulateExecSteps(st->hPage, st);
                            }
                        }
                    } else {
                        WizardContext childCtx;
                        childCtx.action = WizardAction::Playback;
                        childCtx.existing = st->wiz->existing;
                        childCtx.plan = std::move(childPlan);
                        childCtx.loadedPlanPath = resolved;
                        childCtx.loadedPlanDir = fs::path(resolved).parent_path().wstring();
                        childCtx.isNestedOtvdmEditor = true;

                        PROPSHEETPAGEW psp = {};
                        psp.dwSize = sizeof(psp);
                        psp.dwFlags = PSP_DEFAULT | PSP_USEHEADERTITLE | PSP_USEHEADERSUBTITLE;
                        psp.hInstance = GetModuleHandleW(nullptr);
                        psp.pszTemplate = MAKEINTRESOURCEW(IDD_PAGE_EXECUTE);
                        psp.pfnDlgProc = ExecutePageProc;
                        psp.lParam = reinterpret_cast<LPARAM>(&childCtx);
                        std::wstring title = LoadLocString(IDS_WIZARD_EXEC_TITLE, L"Install");
                        std::wstring sub = fs::path(resolved).filename().wstring();
                        psp.pszHeaderTitle = title.c_str();
                        psp.pszHeaderSubTitle = sub.c_str();
                        HPROPSHEETPAGE hPage = CreatePropertySheetPageW(&psp);
                        if (hPage) {
                            PROPSHEETHEADERW psh = {};
                            psh.dwSize = sizeof(psh);
                            psh.dwFlags = PSH_AEROWIZARD | PSH_NOCONTEXTHELP | PSH_USEICONID;
                            psh.hwndParent = st->hPage;
                            psh.hInstance = GetModuleHandleW(nullptr);
                            psh.pszIcon = MAKEINTRESOURCEW(IDI_APP_ICON);
                            std::wstring cap = fs::path(resolved).filename().wstring();
                            psh.pszCaption = cap.c_str();
                            psh.nPages = 1;
                            psh.phpage = &hPage;
                            PropertySheetW(&psh);
                            PopulateExecSteps(st->hPage, st);
                        }
                    }
                } else {
                    AppEditState est;
                    est.wiz = st->wiz;
                    est.app = targetApp;
                    if (DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_APP_EDIT),
                                        st->hPage, AppEditDlgProc, reinterpret_cast<LPARAM>(&est)) == IDOK) {
                        targetApp = std::move(est.app);
                        if (k < st->appChecked.size()) st->appChecked[k] = true;
                        PopulateExecSteps(st->hPage, st);
                    }
                }
            }
            return 0;
        }
        if (id >= kIdStepAddBase && id < kIdStepDelBase) {
            size_t k = static_cast<size_t>((id - kIdStepAddBase) - 2);
            if (k < st->wiz->plan.applications.size()) {
                AppEditState est;
                est.wiz = st->wiz;
                if (DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_APP_EDIT),
                                    st->hPage, AppEditDlgProc, reinterpret_cast<LPARAM>(&est)) == IDOK) {
                    st->wiz->plan.applications.insert(st->wiz->plan.applications.begin() + static_cast<ptrdiff_t>(k + 1),
                                                      std::move(est.app));
                    st->appChecked.insert(st->appChecked.begin() + static_cast<ptrdiff_t>(k + 1), true);
                    PopulateExecSteps(st->hPage, st);
                }
            }
            return 0;
        }
        if (id >= kIdStepDelBase && id < kIdStepUpBase) {
            size_t k = static_cast<size_t>((id - kIdStepDelBase) - 2);
            if (k < st->wiz->plan.applications.size()) {
                st->wiz->plan.applications.erase(st->wiz->plan.applications.begin() + static_cast<ptrdiff_t>(k));
                if (k < st->appChecked.size()) {
                    st->appChecked.erase(st->appChecked.begin() + static_cast<ptrdiff_t>(k));
                }
                PopulateExecSteps(st->hPage, st);
            }
            return 0;
        }
        if (id >= kIdStepUpBase && id < kIdStepDownBase) {
            size_t k = static_cast<size_t>((id - kIdStepUpBase) - 2);
            if (k > 0 && k < st->wiz->plan.applications.size()) {
                std::swap(st->wiz->plan.applications[k], st->wiz->plan.applications[k - 1]);
                std::swap(st->appChecked[k], st->appChecked[k - 1]);
                PopulateExecSteps(st->hPage, st);
            }
            return 0;
        }
        if (id >= kIdStepDownBase) {
            size_t k = static_cast<size_t>((id - kIdStepDownBase) - 2);
            if (k + 1 < st->wiz->plan.applications.size()) {
                std::swap(st->wiz->plan.applications[k], st->wiz->plan.applications[k + 1]);
                std::swap(st->appChecked[k], st->appChecked[k + 1]);
                PopulateExecSteps(st->hPage, st);
            }
            return 0;
        }
        break;
    }
    case WM_DESTROY:
        if (st) {
            st->rows.clear();
            st->hScrollPane = nullptr;
        }
        break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void RunTest16ProofOfLife(HWND hDlg, WizardContext* ctx) {
    std::wstring otvdmDir = Utf8ToWide(ctx->plan.otvdm.installDir);
    if (otvdmDir.empty() && ctx->existing.isInstalled) otvdmDir = ctx->existing.installDir;
    if (otvdmDir.empty()) otvdmDir = GetDefaultOtvdmInstallDir();
    fs::path testExe = fs::path(otvdmDir) / otvdm_const::kTest16RelPath;
    if (!fs::exists(testExe)) {
        PostMessageW(hDlg, WM_APP_EXEC_LOG, 0,
                     reinterpret_cast<LPARAM>(new std::wstring(L"TEST16.EXE not found at: " + testExe.wstring())));
        return;
    }
    AllowSetForegroundWindow(ASFW_ANY);
    SHELLEXECUTEINFOW sei = {};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    sei.hwnd = hDlg;
    sei.lpVerb = L"open";
    sei.lpFile = testExe.c_str();
    std::wstring work = testExe.parent_path().wstring();
    sei.lpDirectory = work.c_str();
    sei.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&sei)) {
        PostMessageW(hDlg, WM_APP_EXEC_LOG, 0,
                     reinterpret_cast<LPARAM>(new std::wstring(L"Failed to launch TEST16.EXE via NtVdm64.")));
        return;
    }
    for (int i = 0; i < 100; ++i) {
        HWND hTest = FindWindowW(nullptr, otvdm_const::kTest16WindowTitle);
        if (hTest && IsWindowVisible(hTest)) {
            DWORD fgTid = GetWindowThreadProcessId(GetForegroundWindow(), nullptr);
            DWORD testTid = GetWindowThreadProcessId(hTest, nullptr);
            DWORD curTid = GetCurrentThreadId();
            if (fgTid != curTid) AttachThreadInput(curTid, fgTid, TRUE);
            if (testTid != curTid) AttachThreadInput(curTid, testTid, TRUE);
            SetWindowPos(hTest, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
            SetForegroundWindow(hTest);
            BringWindowToTop(hTest);
            SetActiveWindow(hTest);
            SetWindowPos(hTest, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            if (testTid != curTid) AttachThreadInput(curTid, testTid, FALSE);
            if (fgTid != curTid) AttachThreadInput(curTid, fgTid, FALSE);
            break;
        }
        Sleep(100);
    }
    if (sei.hProcess) {
        WaitForSingleObject(sei.hProcess, INFINITE);
        CloseHandle(sei.hProcess);
    }
}

static void SaveEditLogToFile(HWND hDlg, int editCtrlId, const wchar_t* defaultFileName) {
    HWND hLog = GetDlgItem(hDlg, editCtrlId);
    if (!hLog) return;
    int len = GetWindowTextLengthW(hLog);
    if (len <= 0) return;
    std::wstring logText(static_cast<size_t>(len), L'\0');
    GetWindowTextW(hLog, &logText[0], len + 1);
    std::wstring path = SaveFileDialog(hDlg,
                                       defaultFileName,
                                       otvdm_const::kLogFilter,
                                       otvdm_const::kLogDefExt,
                                       LoadLocString(IDS_DLG_EXEC_SAVE_LOG, L"Save Log...").c_str());
    if (!path.empty()) {
        std::string utf8 = WideToUtf8(logText);
        std::ofstream out(path.c_str(), std::ios::binary | std::ios::trunc);
        if (out && out.write(utf8.data(), static_cast<std::streamsize>(utf8.size()))) {
            out.close();
            ShowSavedFilePathDialog(hDlg,
                                    LoadLocString(IDS_APP_TITLE, L"OTVDM Setup"),
                                    LoadLocString(IDS_DLG_SAVED_LOG_MSG, L"Saved log file:"),
                                    path);
        } else {
            ShowSavedFilePathDialog(hDlg,
                                    LoadLocString(IDS_ERR_SAVE_TITLE, L"Save Error"),
                                    LoadLocString(IDS_ERR_SAVE_LOG_MSG, L"Failed to save log file:"),
                                    path, true);
        }
    }
}

void StartCheckedInstallSteps(HWND hDlg, WizardContext* ctx, ExecStepsState* st) {
    if (!ctx || !st || st->running.exchange(true)) return;
    st->cancelRequested = false;

    SendMessageW(GetParent(hDlg), PSM_SETWIZBUTTONS, 0, PSWIZB_DISABLEDFINISH);
    EnableWindow(GetDlgItem(hDlg, IDC_BTN_EXEC_ADD_APP), FALSE);
    EnableWindow(GetDlgItem(hDlg, IDC_BTN_EXEC_LOAD), FALSE);
    EnableWindow(GetDlgItem(hDlg, IDC_BTN_SAVE_PLAN), FALSE);
    PopulateExecSteps(hDlg, st);
    SetDlgItemTextW(hDlg, IDC_EDIT_LOG, L"");
    EnableWindow(GetDlgItem(hDlg, IDC_BTN_SAVE_LOG), FALSE);
    SendDlgItemMessageW(hDlg, IDC_PROGRESS_BAR, PBM_SETPOS, 0, 0);

    bool doOtvdm = st->stepInstallOtvdm;
    bool doTest16 = st->stepTest16;
    std::vector<bool> doApps = st->appChecked;

    std::thread([hDlg, ctx, st, doOtvdm, doTest16, doApps]() {
        auto logCb = [hDlg](const std::wstring& line) {
            PostMessageW(hDlg, WM_APP_EXEC_LOG, 0, reinterpret_cast<LPARAM>(new std::wstring(line)));
        };
        int totalSteps = (doOtvdm ? 1 : 0) + (doTest16 ? 1 : 0);
        for (bool c : doApps) if (c) ++totalSteps;
        if (totalSteps == 0) totalSteps = 1;
        int doneSteps = 0;

        std::wstring err;
        bool ok = true;

        if (ok && doOtvdm && !st->cancelRequested.load()) {
            ok = ExecuteOtvdmStep(ctx->plan, ctx->loadedPlanDir, err, logCb);
            if (ok) {
                PostMessageW(hDlg, WM_APP_STEP_DONE, 0, 1);
                ++doneSteps;
                PostMessageW(hDlg, WM_APP_EXEC_PROG, static_cast<WPARAM>((doneSteps * 100) / totalSteps), 0);
            }
        }
        if (ok && doTest16 && !st->cancelRequested.load()) {
            logCb(L"Running Test 16-bit App (TEST16.EXE)...");
            RunTest16ProofOfLife(hDlg, ctx);
            PostMessageW(hDlg, WM_APP_STEP_DONE, 1, 1);
            ++doneSteps;
            PostMessageW(hDlg, WM_APP_EXEC_PROG, static_cast<WPARAM>((doneSteps * 100) / totalSteps), 0);
        }
        for (size_t k = 0; ok && k < doApps.size(); ++k) {
            if (!doApps[k]) continue;
            if (st->cancelRequested.load()) {
                ok = false;
                err = L"Cancelled by user.";
                break;
            }
            int base = (doneSteps * 100) / totalSteps;
            int next = ((doneSteps + 1) * 100) / totalSteps;
            auto appProg = [hDlg, base, next](int p) {
                PostMessageW(hDlg, WM_APP_EXEC_PROG, static_cast<WPARAM>(base + (p * (next - base)) / 100), 0);
            };
            ok = ExecuteSingleAppInstall(ctx->plan, k, ctx->loadedPlanDir, &st->cancelRequested, err, logCb, appProg);
            if (ok) {
                PostMessageW(hDlg, WM_APP_STEP_DONE, static_cast<WPARAM>(2 + k), 1);
                ++doneSteps;
                PostMessageW(hDlg, WM_APP_EXEC_PROG, static_cast<WPARAM>((doneSteps * 100) / totalSteps), 0);
            }
        }

        std::wstring msg;
        if (ok) {
            msg = doOtvdm
                ? LoadLocString(IDS_EXEC_DONE_RESTART_EXP,
                                L"All selected steps completed.\n\nRestart Windows Explorer (or sign out and back in) to load the 16-bit icon overlay.")
                : LoadLocString(IDS_EXEC_DONE, L"All selected steps completed.");
        } else {
            msg = err;
        }
        PostMessageW(hDlg, WM_APP_EXEC_DONE, ok ? 1 : 0, reinterpret_cast<LPARAM>(new std::wstring(msg)));
    }).detach();
}

INT_PTR CALLBACK ExecutePageProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam) {
    WizardContext* ctx = GetWizCtx(hDlg, lParam, msg);
    auto* execSt = reinterpret_cast<ExecStepsState*>(GetWindowLongPtrW(hDlg, DWLP_USER));
    switch (msg) {
    case WM_INITDIALOG: {
        execSt = new ExecStepsState();
        SetWindowLongPtrW(hDlg, DWLP_USER, reinterpret_cast<LONG_PTR>(execSt));
        static const CtrlLocEntry kExecLoc[] = {
            {IDC_BTN_EXEC_ADD_APP, IDS_DLG_EXEC_ADD_APP, L"Add 16-bit Application..."},
            {IDC_BTN_EXEC_LOAD,    IDS_DLG_EXEC_LOAD,    L"Add .otvdm file..."},
            {IDC_BTN_SAVE_PLAN,    IDS_DLG_EXEC_SAVE,     L"Save to .otvdm file..."},
            {IDC_BTN_SAVE_LOG,     IDS_DLG_EXEC_SAVE_LOG, L"Save Log..."},
        };
        LocalizeDialog(hDlg, 0, nullptr, kExecLoc);
        EnableWindow(GetDlgItem(hDlg, IDC_BTN_SAVE_LOG), FALSE);
        execSt->wiz = ctx;
        execSt->hPage = hDlg;
        execSt->hFont = reinterpret_cast<HFONT>(SendMessageW(hDlg, WM_GETFONT, 0, 0));
        if (execSt->hFont) {
            HDC hdc = GetDC(hDlg);
            HGDIOBJ oldF = SelectObject(hdc, execSt->hFont);
            TEXTMETRICW tm = {};
            if (GetTextMetricsW(hdc, &tm)) {
                execSt->textHeight = (tm.tmHeight > 12) ? tm.tmHeight : 12;
            }
            SelectObject(hdc, oldF);
            ReleaseDC(hDlg, hdc);
        }
        int compactBtnH = (execSt->textHeight + 2 > 18) ? (execSt->textHeight + 2) : 18;
        execSt->btnHeight = compactBtnH;
        execSt->rowHeight = compactBtnH + 2;

        static bool s_stepsReg = false;
        if (!s_stepsReg) {
            WNDCLASSW wc = {};
            wc.style = CS_DBLCLKS;
            wc.lpfnWndProc = ExecStepsPaneProc;
            wc.hInstance = GetModuleHandleW(nullptr);
            wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
            wc.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
            wc.lpszClassName = L"OtvdmExecStepsPane";
            RegisterClassW(&wc);
            s_stepsReg = true;
        }

        HWND hPlaceholder = GetDlgItem(hDlg, IDC_EXEC_STEPS_HOST);
        RECT rc = {};
        GetWindowRect(hPlaceholder, &rc);
        MapWindowPoints(HWND_DESKTOP, hDlg, reinterpret_cast<LPPOINT>(&rc), 2);
        ShowWindow(hPlaceholder, SW_HIDE);

        execSt->hScrollPane = CreateWindowExW(
            WS_EX_CONTROLPARENT, L"OtvdmExecStepsPane", L"",
            WS_CHILD | WS_VISIBLE | WS_BORDER | WS_VSCROLL | WS_TABSTOP | WS_CLIPCHILDREN,
            rc.left, rc.top, rc.right - rc.left, rc.bottom - rc.top,
            hDlg, nullptr, GetModuleHandleW(nullptr), execSt);

        SendDlgItemMessageW(hDlg, IDC_PROGRESS_BAR, PBM_SETRANGE, 0, MAKELPARAM(0, 100));
        return TRUE;
    }
    case WM_DESTROY:
        if (execSt) {
            if (execSt->hScrollPane) {
                DestroyWindow(execSt->hScrollPane);
                execSt->hScrollPane = nullptr;
            }
            delete execSt;
            SetWindowLongPtrW(hDlg, DWLP_USER, 0);
        }
        break;
    case WM_COMMAND: {
        if (!ctx || !execSt) break;
        WORD id = LOWORD(wParam);
        if (id == IDC_BTN_EXEC_ADD_APP && !execSt->running.load()) {
            AppEditState est;
            est.wiz = ctx;
            if (DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_APP_EDIT),
                                hDlg, AppEditDlgProc, reinterpret_cast<LPARAM>(&est)) == IDOK) {
                ctx->plan.applications.push_back(std::move(est.app));
                execSt->appChecked.push_back(true);
                PopulateExecSteps(hDlg, execSt);
            }
            return TRUE;
        }
        if (id == IDC_BTN_EXEC_LOAD && !execSt->running.load()) {
            bool useRel = false;
            std::wstring path = OpenOtvdmWithRelativeCheckbox(
                hDlg,
                LoadLocString(IDS_DLG_EXEC_LOAD, L"Add .otvdm file...").c_str(),
                useRel);
            if (!path.empty()) {
                std::string err;
                OtvdmPlan loadedPlan;
                if (LoadOtvdmPlanFile(path, loadedPlan, err)) {
                    AppInstallPlan ref;
                    ref.sourceType = otvdm_const::kSourceOtvdm;
                    ref.useRelativePath = useRel;
                    if (useRel && !ctx->loadedPlanDir.empty()) {
                        ref.otvdmPath = WideToUtf8(MakeRelativeOtvdmPath(ctx->loadedPlanDir, path));
                    } else {
                        ref.otvdmPath = WideToUtf8(path);
                    }
                    if (loadedPlan.applications.size() == 1 && !loadedPlan.applications[0].name.empty()) {
                        ref.name = loadedPlan.applications[0].name;
                    } else {
                        ref.name = WideToUtf8(fs::path(path).stem().wstring());
                    }
                    ctx->plan.applications.push_back(std::move(ref));
                    execSt->appChecked.push_back(true);
                    PopulateExecSteps(hDlg, execSt);
                } else {
                    MessageBoxW(hDlg, Utf8ToWide(err).c_str(), LoadLocString(IDS_ERR_LOAD_TITLE, L"Load Error").c_str(), MB_OK | MB_ICONERROR);
                }
            }
            return TRUE;
        }
        if (id == IDC_BTN_SAVE_PLAN) {
            ctx->plan.otvdm.action = execSt->stepInstallOtvdm
                                         ? (ctx->existing.isInstalled ? otvdm_const::kActionUpgrade : otvdm_const::kActionInstall)
                                         : otvdm_const::kActionSkip;
            std::wstring defaultName;
            if (!ctx->loadedPlanPath.empty()) {
                defaultName = fs::path(ctx->loadedPlanPath).filename().wstring();
            } else if (ctx->plan.applications.size() == 1 && !ctx->plan.applications[0].name.empty()) {
                defaultName = SanitizeOtvdmFileName(Utf8ToWide(ctx->plan.applications[0].name));
            }
            std::wstring path = SaveFileDialog(hDlg, defaultName.c_str(),
                                               otvdm_const::kPlanFilter,
                                               otvdm_const::kPlanDefExt,
                                               LoadLocString(IDS_DLG_EXEC_SAVE, L"Save to .otvdm file...").c_str());
            if (!path.empty()) {
                std::wstring saveDir = fs::path(path).parent_path().wstring();
                for (auto& app : ctx->plan.applications) {
                    if (app.sourceType == otvdm_const::kSourceOtvdm && app.useRelativePath && !app.otvdmPath.empty()) {
                        std::wstring raw = Utf8ToWide(app.otvdmPath);
                        std::wstring full = ResolvePathRelativeToOtvdmDir(ctx->loadedPlanDir, raw);
                        if (full.empty()) full = raw;
                        app.otvdmPath = WideToUtf8(MakeRelativeOtvdmPath(saveDir, full));
                    } else if (app.sourceType != otvdm_const::kSourceOtvdm) {
                        RelativizeScriptForSave(ctx->loadedPlanDir, saveDir, app.postInstallScript);
                        RelativizeScriptForSave(ctx->loadedPlanDir, saveDir, app.preUninstallScript);
                    }
                }
                std::string err;
                if (SaveOtvdmPlanFile(path, ctx->plan, err)) {
                    ctx->loadedPlanPath = path;
                    ctx->loadedPlanDir = saveDir;
                    PopulateExecSteps(hDlg, execSt);
                    ShowSavedFilePathDialog(hDlg,
                                            LoadLocString(IDS_APP_TITLE, L"OTVDM Setup"),
                                            LoadLocString(IDS_DLG_SAVED_PLAN_MSG, L"Saved playback file:"),
                                            path);
                } else {
                    std::wstring errMsg = err.empty()
                        ? LoadLocString(IDS_ERR_SAVE_PLAN_MSG, L"Failed to save playback file:")
                        : FormatLocString(IDS_ERR_SAVE_PLAN_DETAIL, L"Failed to save playback file (%1):", {Utf8ToWide(err)});
                    ShowSavedFilePathDialog(hDlg, LoadLocString(IDS_ERR_SAVE_TITLE, L"Save Error"), errMsg, path, true);
                }
            }
            return TRUE;
        }
        if (id == IDC_BTN_SAVE_LOG) {
            SaveEditLogToFile(hDlg, IDC_EDIT_LOG, otvdm_const::kDefaultLogName);
            return TRUE;
        }
        break;
    }
    case WM_APP_STEP_DONE: {
        if (!execSt) break;
        int r = static_cast<int>(wParam);
        if (r == 0) {
            execSt->stepInstallOtvdm = false;
            if (ctx) ctx->plan.otvdm.action = otvdm_const::kActionSkip;
        } else if (r == 1) {
            execSt->stepTest16 = false;
        } else {
            size_t k = static_cast<size_t>(r - 2);
            if (k < execSt->appChecked.size()) execSt->appChecked[k] = false;
        }
        if (static_cast<size_t>(r) < execSt->rows.size() && execSt->rows[static_cast<size_t>(r)].hCheck) {
            SendMessageW(execSt->rows[static_cast<size_t>(r)].hCheck, BM_SETCHECK, BST_UNCHECKED, 0);
        }
        UpdateExecInstallButton(hDlg, execSt);
        return TRUE;
    }
    case WM_APP_EXEC_LOG: {
        auto* line = reinterpret_cast<std::wstring*>(lParam);
        if (line) {
            HWND hLog = GetDlgItem(hDlg, IDC_EDIT_LOG);
            int len = GetWindowTextLengthW(hLog);
            SendMessageW(hLog, EM_SETSEL, len, len);
            std::wstring msgLine = *line + L"\r\n";
            SendMessageW(hLog, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(msgLine.c_str()));
            EnableWindow(GetDlgItem(hDlg, IDC_BTN_SAVE_LOG), TRUE);
            delete line;
        }
        return TRUE;
    }
    case WM_APP_EXEC_PROG:
        SendDlgItemMessageW(hDlg, IDC_PROGRESS_BAR, PBM_SETPOS, wParam, 0);
        return TRUE;
    case WM_APP_EXEC_DONE: {
        if (!execSt) break;
        execSt->running = false;
        execSt->cancelRequested = false;
        HWND hSheet = GetParent(hDlg);
        if (IsIconic(hSheet)) ShowWindow(hSheet, SW_RESTORE);
        SetForegroundWindow(hSheet);
        if (ctx) ctx->existing = DetectExistingInstallation();
        EnableWindow(GetDlgItem(hDlg, IDC_BTN_EXEC_ADD_APP), TRUE);
        EnableWindow(GetDlgItem(hDlg, IDC_BTN_EXEC_LOAD), TRUE);
        EnableWindow(GetDlgItem(hDlg, IDC_BTN_SAVE_PLAN), TRUE);
        PopulateExecSteps(hDlg, execSt);
        auto* resText = reinterpret_cast<std::wstring*>(lParam);
        if (resText) {
            MessageBoxW(hDlg, resText->c_str(), LoadLocString(IDS_APP_TITLE, L"OTVDM Setup").c_str(),
                        MB_OK | (wParam ? MB_ICONINFORMATION : MB_ICONERROR));
            delete resText;
        }
        return TRUE;
    }
    case WM_NOTIFY: {
        auto* nm = reinterpret_cast<NMHDR*>(lParam);
        if (nm->code == PSN_SETACTIVE && ctx && execSt) {
            ctx->existing = DetectExistingInstallation();
            execSt->stepInstallOtvdm = (ctx->plan.otvdm.action != otvdm_const::kActionSkip);
            execSt->stepTest16 = false;
            execSt->appChecked.assign(ctx->plan.applications.size(), true);
            PopulateExecSteps(hDlg, execSt);
            return TRUE;
        }
        if (nm->code == PSN_WIZBACK && ctx && execSt) {
            if (ctx->isNestedOtvdmEditor || execSt->running.load()) {
                SetWindowLongPtrW(hDlg, DWLP_MSGRESULT, -1);
                return TRUE;
            }
            int prev = (ctx->action == WizardAction::AppsOnly || ctx->action == WizardAction::Playback)
                           ? IDD_PAGE_WELCOME
                           : IDD_PAGE_INI_EDITOR;
            SetWindowLongPtrW(hDlg, DWLP_MSGRESULT, prev);
            return TRUE;
        }
        if (nm->code == PSN_WIZFINISH && ctx && execSt) {
            bool anyChecked = execSt->stepInstallOtvdm || execSt->stepTest16;
            if (!anyChecked) {
                for (bool c : execSt->appChecked) {
                    if (c) { anyChecked = true; break; }
                }
            }
            if (anyChecked) {
                StartCheckedInstallSteps(hDlg, ctx, execSt);
                SetWindowLongPtrW(hDlg, DWLP_MSGRESULT, TRUE);
                return TRUE;
            }
            return FALSE;
        }
        if (nm->code == PSN_QUERYCANCEL && execSt) {
            if (execSt->running.load()) {
                execSt->cancelRequested = true;
                PostMessageW(hDlg, WM_APP_EXEC_LOG, 0,
                             reinterpret_cast<LPARAM>(new std::wstring(L"Cancel requested; aborting active step...")));
                SetWindowLongPtrW(hDlg, DWLP_MSGRESULT, TRUE);
                return TRUE;
            }
            return FALSE;
        }
        break;
    }
    }
    return FALSE;
}

INT_PTR CALLBACK UninstallPageProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam) {
    WizardContext* ctx = GetWizCtx(hDlg, lParam, msg);
    switch (msg) {
    case WM_INITDIALOG: {
        static const CtrlLocEntry kUninstLoc[] = {
            {IDC_LBL_UNINST_GRP,   IDS_DLG_UNINST_GRP,       L"Installed OTVDM"},
            {IDC_STATIC_UNINST_INFO, IDS_STATUS_DETECTING,   L"Detecting..."},
            {IDC_CHK_DELETE_FILES, IDS_DLG_UNINST_DEL_FILES, L"Delete installed program files from disk"},
        };
        LocalizeDialog(hDlg, 0, nullptr, kUninstLoc);
        CheckDlgButton(hDlg, IDC_CHK_DELETE_FILES, BST_CHECKED);
        return TRUE;
    }
    case WM_NOTIFY: {
        auto* nm = reinterpret_cast<NMHDR*>(lParam);
        if (nm->code == PSN_SETACTIVE && ctx) {
            ctx->existing = DetectExistingInstallation();
            ApplyUniformWizardButtons(hDlg,
                                      PSWIZB_BACK | (ctx->existing.isInstalled ? PSWIZB_FINISH : PSWIZB_DISABLEDFINISH),
                                      LoadLocString(IDS_BTN_UNINSTALL, L"Uninstall"));
            std::wstring info = ctx->existing.isInstalled
                                    ? FormatLocString(IDS_STATUS_INSTALLED_AT, L"Installed at: %1", {ctx->existing.installDir})
                                    : LoadLocString(IDS_STATUS_NONE_DETECTED, L"No active OTVDM installation detected.");
            SetDlgItemTextW(hDlg, IDC_STATIC_UNINST_INFO, info.c_str());
            return TRUE;
        }
        if (nm->code == PSN_WIZFINISH && ctx) {
            if (!ctx->existing.isInstalled) {
                SetWindowLongPtrW(hDlg, DWLP_MSGRESULT, TRUE);
                return TRUE;
            }
            UninstallOptions uopts;
            uopts.installDir = ctx->existing.installDir;
            uopts.deleteFiles = (IsDlgButtonChecked(hDlg, IDC_CHK_DELETE_FILES) == BST_CHECKED);
            bool scheduledSelf = false;
            std::wstring summary, err;
            if (PerformOtvdmUninstall(uopts, ctx->existing, scheduledSelf, summary, err)) {
                SetDlgItemTextW(hDlg, IDC_STATIC_UNINST_PROG, LoadLocString(IDS_UNINSTALL_COMPLETE, L"Uninstall complete.").c_str());
                ctx->existing = DetectExistingInstallation();
                std::wstring info = ctx->existing.isInstalled
                                        ? FormatLocString(IDS_STATUS_INSTALLED_AT, L"Installed at: %1", {ctx->existing.installDir})
                                        : LoadLocString(IDS_STATUS_NONE_DETECTED, L"No active OTVDM installation detected.");
                SetDlgItemTextW(hDlg, IDC_STATIC_UNINST_INFO, info.c_str());
                ApplyUniformWizardButtons(hDlg,
                                          PSWIZB_BACK | (ctx->existing.isInstalled ? PSWIZB_FINISH : PSWIZB_DISABLEDFINISH),
                                          LoadLocString(IDS_BTN_UNINSTALL, L"Uninstall"));
                MessageBoxW(hDlg, summary.c_str(), LoadLocString(IDS_UNINSTALL_TITLE, L"OTVDM Uninstall").c_str(), MB_OK | MB_ICONINFORMATION);
                if (scheduledSelf) {
                    return FALSE;
                }
            } else {
                MessageBoxW(hDlg, err.c_str(), LoadLocString(IDS_UNINSTALL_ERROR, L"Uninstall Error").c_str(), MB_OK | MB_ICONERROR);
            }
            SetWindowLongPtrW(hDlg, DWLP_MSGRESULT, TRUE);
            return TRUE;
        }
        if (nm->code == PSN_WIZBACK) {
            SetWindowLongPtrW(hDlg, DWLP_MSGRESULT, IDD_PAGE_WELCOME);
            return TRUE;
        }
        break;
    }
    }
    return FALSE;
}

struct UninstallAppScanResult {
    ExistingInstallInfo existing;
    std::vector<InstalledAppEntry> entries;
};

struct UninstallAppPageState {
    WizardContext* wiz = nullptr;
    std::vector<InstalledAppEntry> entries;
    HWND hScanDlg = nullptr;
    bool scanning = false;
};

static INT_PTR CALLBACK ScanProgressDlgProc(HWND hDlg, UINT msg, WPARAM, LPARAM) {
    switch (msg) {
    case WM_INITDIALOG: {
        SetWindowTextW(hDlg, LoadLocString(IDS_SCAN_APPS_TITLE, L"Uninstall 16-bit Applications").c_str());
        SetDlgItemTextW(hDlg, IDC_STATIC_SCAN_MSG,
                        LoadLocString(IDS_SCAN_APPS_MSG, L"Searching for installed 16-bit applications...").c_str());
        SendDlgItemMessageW(hDlg, IDC_PROGRESS_SCAN, PBM_SETMARQUEE, TRUE, 30);
        HWND hOwner = GetWindow(hDlg, GW_OWNER);
        if (hOwner) {
            RECT rcOwner = {}, rcDlg = {};
            GetWindowRect(hOwner, &rcOwner);
            GetWindowRect(hDlg, &rcDlg);
            int x = rcOwner.left + ((rcOwner.right - rcOwner.left) - (rcDlg.right - rcDlg.left)) / 2;
            int y = rcOwner.top + ((rcOwner.bottom - rcOwner.top) - (rcDlg.bottom - rcDlg.top)) / 2;
            SetWindowPos(hDlg, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        }
        return TRUE;
    }
    case WM_CLOSE:
        return TRUE;
    }
    return FALSE;
}

static std::wstring FindUninstallerCommandInDir(const std::wstring& dir) {
    if (dir.empty()) return L"";
    std::error_code ec;
    fs::path p(dir);
    if (!fs::is_directory(p, ec)) return L"";
    fs::path unwise = p / L"unwise.exe";
    fs::path logFile = p / L"INSTALL.LOG";
    if (fs::exists(unwise, ec)) {
        if (fs::exists(logFile, ec)) {
            return L"\"" + unwise.wstring() + L"\" \"" + logFile.wstring() + L"\"";
        }
        return L"\"" + unwise.wstring() + L"\"";
    }
    for (const auto& entry : fs::directory_iterator(p, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        std::wstring ext = entry.path().extension().wstring();
        for (wchar_t& c : ext) c = static_cast<wchar_t>(towlower(c));
        if (ext != L".exe") continue;
        std::wstring fname = entry.path().filename().wstring();
        for (wchar_t& c : fname) c = static_cast<wchar_t>(towlower(c));
        if (fname.rfind(L"uninst", 0) == 0) {
            return L"\"" + entry.path().wstring() + L"\"";
        }
    }
    return L"";
}

static void UpdateUninstallAppSelectionInfo(HWND hDlg, const UninstallAppPageState* st) {
    if (!st) return;
    HWND hList = GetDlgItem(hDlg, IDC_LIST_UNINST_APPS);
    UINT selCount = 0;
    if (st->entries.empty()) {
        SetDlgItemTextW(hDlg, IDC_STATIC_UNINST_APP_INFO,
                        LoadLocString(IDS_UNINST_APP_NONE,
                                      L"No detected 16-bit apps. Use Browse to select an exe or .otvdm file.").c_str());
    } else {
        selCount = hList ? ListView_GetSelectedCount(hList) : 0;
        SetDlgItemTextW(hDlg, IDC_STATIC_UNINST_APP_INFO,
                        FormatLocString(IDS_UNINST_APP_COUNT,
                                        L"%1 application(s) detected.  %2 selected to uninstall.",
                                        {std::to_wstring(st->entries.size()), std::to_wstring(selCount)}).c_str());
    }
    ApplyUniformWizardButtons(hDlg,
                              PSWIZB_BACK | (selCount > 0 ? PSWIZB_FINISH : PSWIZB_DISABLEDFINISH),
                              LoadLocString(IDS_BTN_UNINSTALL, L"Uninstall"));
}

static void AdjustUninstallAppListColumns(HWND hList, const UninstallAppPageState* st) {
    if (!hList || !st) return;
    HDC hdc = GetDC(hList);
    HFONT f = reinterpret_cast<HFONT>(SendMessageW(hList, WM_GETFONT, 0, 0));
    HGDIOBJ oldF = f ? SelectObject(hdc, f) : nullptr;
    auto measureText = [&](const std::wstring& s) -> int {
        if (!hdc || s.empty()) return 0;
        SIZE sz = {};
        GetTextExtentPoint32W(hdc, s.c_str(), static_cast<int>(s.size()), &sz);
        return sz.cx;
    };

    const int kCellPad = 18;
    const int kHeaderPad = 20;
    int col0 = measureText(LoadLocString(IDS_COL_APPLICATION, L"Application")) + kHeaderPad;
    int col1 = measureText(LoadLocString(IDS_COL_VERSION, L"Version")) + kHeaderPad;
    int col2 = measureText(LoadLocString(IDS_COL_LOCATION, L"Location")) + kHeaderPad;

    for (const auto& e : st->entries) {
        std::wstring appName = e.displayName.size() > 36 ? e.displayName.substr(0, 36) : e.displayName;
        int w0 = measureText(appName) + kCellPad;
        if (w0 > col0) col0 = w0;

        if (!e.displayVersion.empty()) {
            int w1 = measureText(e.displayVersion) + kCellPad;
            if (w1 > col1) col1 = w1;
        }

        const std::wstring& loc = !e.installDir.empty() ? e.installDir : e.uninstallCmd;
        if (!loc.empty()) {
            int w2 = measureText(loc) + kCellPad;
            if (w2 > col2) col2 = w2;
        }
    }

    if (oldF) SelectObject(hdc, oldF);
    if (hdc) ReleaseDC(hList, hdc);

    RECT rc = {};
    GetClientRect(hList, &rc);
    int minCol2 = (rc.right - rc.left) - col0 - col1;
    if (minCol2 > col2) col2 = minCol2;

    ListView_SetColumnWidth(hList, 0, col0);
    ListView_SetColumnWidth(hList, 1, col1);
    ListView_SetColumnWidth(hList, 2, col2);
}

static void PopulateUninstallAppListView(HWND hDlg, UninstallAppPageState* st) {
    HWND hList = GetDlgItem(hDlg, IDC_LIST_UNINST_APPS);
    if (!hList || !st) return;
    ListView_DeleteAllItems(hList);

    for (size_t i = 0; i < st->entries.size(); ++i) {
        const auto& e = st->entries[i];
        LVITEMW item = {};
        item.mask = LVIF_TEXT;
        item.iItem = static_cast<int>(i);
        item.pszText = const_cast<LPWSTR>(e.displayName.c_str());
        int idx = ListView_InsertItem(hList, &item);
        if (idx >= 0) {
            ListView_SetItemText(hList, idx, 1, const_cast<LPWSTR>(e.displayVersion.c_str()));
            std::wstring loc = !e.installDir.empty() ? e.installDir : e.uninstallCmd;
            ListView_SetItemText(hList, idx, 2, const_cast<LPWSTR>(loc.c_str()));
        }
    }

    if (!st->entries.empty()) {
        ListView_SetItemState(hList, 0, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    }
    AdjustUninstallAppListColumns(hList, st);
    UpdateUninstallAppSelectionInfo(hDlg, st);
}

static void StartAsyncUninstallAppScan(HWND hDlg, UninstallAppPageState* st) {
    if (!st || !st->wiz || st->scanning) return;
    st->scanning = true;
    HWND hList = GetDlgItem(hDlg, IDC_LIST_UNINST_APPS);
    if (hList) ListView_DeleteAllItems(hList);
    SetDlgItemTextW(hDlg, IDC_STATIC_UNINST_APP_INFO, L"");
    EnableWindow(GetDlgItem(hDlg, IDC_BTN_UNINST_APP_BROWSE), FALSE);
    ApplyUniformWizardButtons(hDlg, PSWIZB_DISABLEDFINISH, LoadLocString(IDS_BTN_UNINSTALL, L"Uninstall"));

    HWND hSheet = GetParent(hDlg);
    st->hScanDlg = CreateDialogParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_SCAN_PROGRESS),
                                      hSheet ? hSheet : hDlg, ScanProgressDlgProc, 0);
    if (st->hScanDlg) {
        ShowWindow(st->hScanDlg, SW_SHOW);
        UpdateWindow(st->hScanDlg);
    }
    if (hSheet) EnableWindow(hSheet, FALSE);

    std::thread([hDlg]() {
        auto* res = new UninstallAppScanResult();
        res->existing = DetectExistingInstallation();
        res->entries = DiscoverUninstallableApps(res->existing.installDir);
        if (!PostMessageW(hDlg, WM_APP_UNINST_SCAN_DONE, 0, reinterpret_cast<LPARAM>(res))) {
            delete res;
        }
    }).detach();
}

static bool AddOrFocusUninstallAppEntry(std::vector<InstalledAppEntry>& entries,
                                        InstalledAppEntry&& incoming,
                                        int& focusIndexOut,
                                        bool& listChangedOut) {
    auto sameNoCase = [](const std::wstring& a, const std::wstring& b) -> bool {
        return !a.empty() && !b.empty() && _wcsicmp(a.c_str(), b.c_str()) == 0;
    };
    for (size_t i = 0; i < entries.size(); ++i) {
        if (sameNoCase(entries[i].installDir, incoming.installDir) ||
            sameNoCase(entries[i].uninstallCmd, incoming.uninstallCmd)) {
            if (entries[i].isoCopyDir.empty() && !incoming.isoCopyDir.empty()) {
                entries[i].isoCopyDir = incoming.isoCopyDir;
            }
            if (entries[i].uninstallCmd.empty() && !incoming.uninstallCmd.empty()) {
                entries[i].uninstallCmd = incoming.uninstallCmd;
                listChangedOut = true;
            }
            if (entries[i].installDir.empty() && !incoming.installDir.empty()) {
                entries[i].installDir = incoming.installDir;
                listChangedOut = true;
            }
            focusIndexOut = static_cast<int>(i);
            return false;
        }
    }
    entries.push_back(std::move(incoming));
    focusIndexOut = static_cast<int>(entries.size()) - 1;
    listChangedOut = true;
    return true;
}

static bool RunSelectedAppUninstalls(HWND hDlg, UninstallAppPageState* st) {
    if (!st || !st->wiz) return false;
    HWND hList = GetDlgItem(hDlg, IDC_LIST_UNINST_APPS);
    std::vector<int> selectedIndices;
    if (hList) {
        int sel = -1;
        while ((sel = ListView_GetNextItem(hList, sel, LVNI_SELECTED)) >= 0) {
            if (sel < static_cast<int>(st->entries.size())) {
                selectedIndices.push_back(sel);
            }
        }
    }
    if (selectedIndices.empty()) return false;

    std::wstring warnList;
    for (int sel : selectedIndices) {
        if (st->entries[sel].requiresConfirm) {
            warnList += L"\n- " + st->entries[sel].displayName;
            if (!st->entries[sel].installDir.empty()) {
                warnList += L" (" + st->entries[sel].installDir + L")";
            }
        }
    }
    if (!warnList.empty()) {
        std::wstring title = LoadLocString(IDS_UNINSTALL_TITLE, L"OTVDM Uninstall");
        if (MessageBoxW(hDlg,
                        FormatLocString(IDS_UNINST_EXEC_WARN1,
                                        L"The selected items include one or more non-16-bit executables with no uninstaller:%1\n\nAre you sure you want to proceed?",
                                        {warnList}).c_str(),
                        title.c_str(),
                        MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) {
            return false;
        }
        if (MessageBoxW(hDlg,
                        FormatLocString(IDS_UNINST_EXEC_WARN2,
                                        L"FINAL WARNING: This action can permanently delete the following folder(s) and all their contents, and cannot be undone:%1\n\nProceed anyway?",
                                        {warnList}).c_str(),
                        title.c_str(),
                        MB_YESNO | MB_ICONSTOP | MB_DEFBUTTON2) != IDYES) {
            return false;
        }
    }

    bool deleteDirs = (IsDlgButtonChecked(hDlg, IDC_CHK_UNINST_APP_FILES) == BST_CHECKED);
    HWND hSheet = GetParent(hDlg);
    HWND hLog = GetDlgItem(hDlg, IDC_EDIT_UNINST_LOG);
    SetDlgItemTextW(hDlg, IDC_EDIT_UNINST_LOG, L"");
    EnableWindow(GetDlgItem(hDlg, IDC_BTN_UNINST_SAVE_LOG), FALSE);
    auto appendLog = [&](const std::wstring& line) {
        if (!hLog) return;
        int len = GetWindowTextLengthW(hLog);
        SendMessageW(hLog, EM_SETSEL, len, len);
        std::wstring msgLine = line + L"\r\n";
        SendMessageW(hLog, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(msgLine.c_str()));
        EnableWindow(GetDlgItem(hDlg, IDC_BTN_UNINST_SAVE_LOG), TRUE);
        UpdateWindow(hLog);
    };
    std::wstring allSummaries, allErrors;
    int okCount = 0;
    for (int sel : selectedIndices) {
        std::wstring summary, err;
        if (PerformAppUninstall(st->entries[sel], st->wiz->existing.installDir, deleteDirs, summary, err, appendLog)) {
            ++okCount;
            if (!summary.empty()) {
                appendLog(summary);
                if (!allSummaries.empty()) allSummaries += L"\r\n\r\n";
                allSummaries += summary;
            }
        } else if (!err.empty()) {
            appendLog(L"Error: " + err);
            if (!allErrors.empty()) allErrors += L"\r\n\r\n";
            allErrors += err;
        }
    }
    SetForegroundWindow(hSheet);
    if (!allSummaries.empty()) {
        MessageBoxW(hDlg, allSummaries.c_str(),
                    LoadLocString(IDS_UNINSTALL_TITLE, L"OTVDM Uninstall").c_str(), MB_OK | MB_ICONINFORMATION);
    }
    if (!allErrors.empty()) {
        MessageBoxW(hDlg, allErrors.c_str(),
                    LoadLocString(IDS_UNINSTALL_ERROR, L"Uninstall Error").c_str(), MB_OK | MB_ICONERROR);
    }
    if (okCount > 0) {
        PostMessageW(hDlg, WM_APP_UNINST_SCAN_START, 0, 0);
    }
    return true;
}

INT_PTR CALLBACK UninstallAppPageProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* st = reinterpret_cast<UninstallAppPageState*>(GetWindowLongPtrW(hDlg, DWLP_USER));
    switch (msg) {
    case WM_INITDIALOG: {
        auto* ps = reinterpret_cast<PROPSHEETPAGEW*>(lParam);
        auto* ctx = ps ? reinterpret_cast<WizardContext*>(ps->lParam) : nullptr;
        st = new UninstallAppPageState();
        st->wiz = ctx;
        SetWindowLongPtrW(hDlg, DWLP_USER, reinterpret_cast<LONG_PTR>(st));

        static const CtrlLocEntry kUninstAppLoc[] = {
            {IDC_LBL_UNINST_APP_LIST,    IDS_DLG_UNINST_APP_LIST,    L"Detected 16-bit / OTVDM-installed applications:"},
            {IDC_BTN_UNINST_APP_BROWSE,  IDS_DLG_UNINST_APP_BROWSE,  L"Browse .exe/.otvdm..."},
            {IDC_CHK_UNINST_APP_FILES,   IDS_DLG_UNINST_APP_FILES,   L"Remove leftover application folder and copied ISO, if present"},
            {IDC_BTN_UNINST_SAVE_LOG,    IDS_DLG_EXEC_SAVE_LOG,      L"Save Log..."},
        };
        LocalizeDialog(hDlg, 0, nullptr, kUninstAppLoc);
        CheckDlgButton(hDlg, IDC_CHK_UNINST_APP_FILES, BST_CHECKED);
        EnableWindow(GetDlgItem(hDlg, IDC_BTN_UNINST_SAVE_LOG), FALSE);

        HWND hList = GetDlgItem(hDlg, IDC_LIST_UNINST_APPS);
        if (hList) {
            ListView_SetExtendedListViewStyle(hList, LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES);
            std::wstring colApp = LoadLocString(IDS_COL_APPLICATION, L"Application");
            std::wstring colVer = LoadLocString(IDS_COL_VERSION, L"Version");
            std::wstring colLoc = LoadLocString(IDS_COL_LOCATION, L"Location");
            LVCOLUMNW col = {};
            col.mask = LVCF_TEXT | LVCF_WIDTH;
            col.cx = 175;
            col.pszText = const_cast<LPWSTR>(colApp.c_str());
            ListView_InsertColumn(hList, 0, &col);
            col.cx = 75;
            col.pszText = const_cast<LPWSTR>(colVer.c_str());
            ListView_InsertColumn(hList, 1, &col);
            col.cx = 260;
            col.pszText = const_cast<LPWSTR>(colLoc.c_str());
            ListView_InsertColumn(hList, 2, &col);
        }
        return TRUE;
    }
    case WM_DESTROY:
        if (st) {
            if (st->hScanDlg) {
                DestroyWindow(st->hScanDlg);
                st->hScanDlg = nullptr;
            }
            delete st;
            SetWindowLongPtrW(hDlg, DWLP_USER, 0);
        }
        break;
    case WM_APP_UNINST_SCAN_START:
        if (st) StartAsyncUninstallAppScan(hDlg, st);
        return TRUE;
    case WM_APP_UNINST_SCAN_DONE: {
        auto* res = reinterpret_cast<UninstallAppScanResult*>(lParam);
        if (st) {
            st->scanning = false;
            if (st->hScanDlg) {
                DestroyWindow(st->hScanDlg);
                st->hScanDlg = nullptr;
            }
        }
        HWND hSheet = GetParent(hDlg);
        if (hSheet) EnableWindow(hSheet, TRUE);
        EnableWindow(GetDlgItem(hDlg, IDC_BTN_UNINST_APP_BROWSE), TRUE);
        if (st && st->wiz && res) {
            st->wiz->existing = std::move(res->existing);
            st->entries = std::move(res->entries);
            PopulateUninstallAppListView(hDlg, st);
        }
        delete res;
        return TRUE;
    }
    case WM_COMMAND:
        if (!st) break;
        if (LOWORD(wParam) == IDC_BTN_UNINST_SAVE_LOG) {
            SaveEditLogToFile(hDlg, IDC_EDIT_UNINST_LOG, otvdm_const::kDefaultUninstallLogName);
            return TRUE;
        }
        if (LOWORD(wParam) == IDC_BTN_UNINST_APP_BROWSE) {
            std::wstring title = LoadLocString(IDS_UNINST_APP_BROWSE_TITLE,
                                               L"Select Uninstaller, App Exe, or .otvdm File");
            std::wstring chosen = OpenFileDialog(
                hDlg,
                L"Executables & Playback Files (*.exe;*.otvdm)\0*.exe;*.otvdm\0All Files (*.*)\0*.*\0",
                title.c_str());
            if (chosen.empty()) return TRUE;

            fs::path cp(chosen);
            std::wstring ext = cp.extension().wstring();
            for (wchar_t& c : ext) c = static_cast<wchar_t>(towlower(c));

            int focusIdx = -1;
            bool listChanged = false;
            if (ext == L".otvdm") {
                OtvdmPlan plan;
                std::string err;
                if (!LoadOtvdmPlanFile(chosen, plan, err)) {
                    MessageBoxW(hDlg, Utf8ToWide(err).c_str(),
                                LoadLocString(IDS_ERR_LOAD_TITLE, L"Load Error").c_str(), MB_OK | MB_ICONERROR);
                    return TRUE;
                }
                std::wstring notAddedMsg;
                std::wstring addedMissingMsg;
                for (const auto& app : plan.applications) {
                    InstalledAppEntry e;
                    e.displayName = Utf8ToWide(app.name);
                    e.installDir = Utf8ToWide(app.targetDir);
                    e.isoCopyDir = Utf8ToWide(app.isoCopyDir);

                    std::error_code ec;
                    bool hasTarget = !e.installDir.empty() && fs::exists(e.installDir, ec);
                    bool hasIso = !e.isoCopyDir.empty() && fs::exists(e.isoCopyDir, ec);

                    std::wstring missingDetails;
                    if (!e.installDir.empty() && !hasTarget) {
                        missingDetails += L"\r\n" + FormatLocString(
                            IDS_UNINST_OTVDM_NO_TARGET, L"  Target folder not found: %1", {e.installDir});
                    }
                    if (!e.isoCopyDir.empty() && !hasIso) {
                        missingDetails += L"\r\n" + FormatLocString(
                            IDS_UNINST_OTVDM_NO_ISO, L"  Copied ISO folder not found: %1", {e.isoCopyDir});
                    }
                    if (e.installDir.empty() && e.isoCopyDir.empty()) {
                        missingDetails += L"\r\n" + LoadLocString(
                            IDS_UNINST_OTVDM_NO_PATHS, L"  No target or copied ISO folder specified.");
                    }

                    if (!hasTarget && !hasIso) {
                        notAddedMsg += L"\r\n- " + e.displayName + missingDetails;
                        continue;
                    }

                    std::wstring otvdmDir = st->wiz ? st->wiz->existing.installDir : L"";
                    if (hasTarget && !IsSafeAppInstallDir(e.installDir, otvdmDir)) {
                        MessageBoxW(hDlg,
                                    FormatLocString(IDS_UNINST_PROTECTED_DIR,
                                                    L"Cannot uninstall protected or OTVDM directory:\n%1\n\nUse 'Uninstall OTVDM' on the Welcome page to remove OTVDM itself.",
                                                    {e.installDir}).c_str(),
                                    LoadLocString(IDS_UNINSTALL_ERROR, L"Uninstall Error").c_str(),
                                    MB_OK | MB_ICONWARNING);
                        continue;
                    }

                    if (!missingDetails.empty()) {
                        addedMissingMsg += L"\r\n- " + e.displayName + missingDetails;
                    }
                    e.uninstallCmd = hasTarget ? FindUninstallerCommandInDir(e.installDir) : L"";
                    AddOrFocusUninstallAppEntry(st->entries, std::move(e), focusIdx, listChanged);
                }

                if (!notAddedMsg.empty() || !addedMissingMsg.empty()) {
                    std::wstring warn;
                    if (!notAddedMsg.empty()) {
                        warn += LoadLocString(IDS_UNINST_OTVDM_NOT_ADDED,
                                              L"Not added (folders not found on disk):") + notAddedMsg;
                    }
                    if (!addedMissingMsg.empty()) {
                        if (!warn.empty()) warn += L"\r\n\r\n";
                        warn += LoadLocString(IDS_UNINST_OTVDM_ADDED_MISSING,
                                              L"Added with missing folder(s):") + addedMissingMsg;
                    }
                    MessageBoxW(hDlg, warn.c_str(),
                                LoadLocString(IDS_UNINST_OTVDM_WARN_TITLE, L"OTVDM File Warning").c_str(),
                                MB_OK | MB_ICONWARNING);
                }
            } else {
                InstalledAppEntry e;
                std::wstring dir = cp.parent_path().wstring();
                std::wstring otvdmDir = st->wiz ? st->wiz->existing.installDir : L"";
                std::error_code ecOtvdm;
                bool isOtvdmSelfDir = fs::exists(cp.parent_path() / L"otvdm.exe", ecOtvdm) ||
                                      fs::exists(cp.parent_path() / L"otvdmw.exe", ecOtvdm);
                if (isOtvdmSelfDir || !IsSafeAppInstallDir(dir, otvdmDir)) {
                    MessageBoxW(hDlg,
                                FormatLocString(IDS_UNINST_PROTECTED_DIR,
                                                L"Cannot uninstall protected or OTVDM directory:\n%1\n\nUse 'Uninstall OTVDM' on the Welcome page to remove OTVDM itself.",
                                                {dir}).c_str(),
                                LoadLocString(IDS_UNINSTALL_ERROR, L"Uninstall Error").c_str(),
                                MB_OK | MB_ICONWARNING);
                    return TRUE;
                }
                std::wstring fname = cp.filename().wstring();
                std::wstring fnameLow = fname;
                for (wchar_t& c : fnameLow) c = static_cast<wchar_t>(towlower(c));
                bool isUninstExe = (fnameLow.rfind(L"unwise", 0) == 0 || fnameLow.rfind(L"uninst", 0) == 0);
                std::wstring foundUninst = isUninstExe ? L"" : FindUninstallerCommandInDir(dir);
                bool needsConfirm = (!isUninstExe && !Is16BitNeExecutable(chosen) && foundUninst.empty());
                if (needsConfirm) {
                    std::wstring title = LoadLocString(IDS_UNINSTALL_TITLE, L"OTVDM Uninstall");
                    if (MessageBoxW(hDlg,
                                    FormatLocString(IDS_UNINST_NOT_16BIT_EXE,
                                                    L"%1 does not appear to be a 16-bit application or uninstaller, and no uninstaller was found in that folder.\n\nAre you sure you want to add it to the uninstall list?",
                                                    {fname}).c_str(),
                                    title.c_str(),
                                    MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) {
                        return TRUE;
                    }
                    if (MessageBoxW(hDlg,
                                    FormatLocString(IDS_UNINST_ADD_WARN2,
                                                    L"WARNING: If you proceed to uninstall %1 with folder removal enabled, the entire folder below and all files inside it may be permanently deleted:\n%2\n\nDo you really want to add this item?",
                                                    {fname, dir}).c_str(),
                                    title.c_str(),
                                    MB_YESNO | MB_ICONSTOP | MB_DEFBUTTON2) != IDYES) {
                        return TRUE;
                    }
                }
                e.installDir = dir;
                e.requiresConfirm = needsConfirm;
                if (isUninstExe) {
                    e.displayName = cp.parent_path().filename().wstring();
                    if (e.displayName.empty()) e.displayName = fname;
                    if (fnameLow == L"unwise.exe" && fs::exists(cp.parent_path() / L"INSTALL.LOG")) {
                        e.uninstallCmd = L"\"" + chosen + L"\" \"" + (cp.parent_path() / L"INSTALL.LOG").wstring() + L"\"";
                    } else {
                        e.uninstallCmd = L"\"" + chosen + L"\"";
                    }
                } else {
                    e.displayName = cp.stem().wstring();
                    e.uninstallCmd = foundUninst;
                }
                AddOrFocusUninstallAppEntry(st->entries, std::move(e), focusIdx, listChanged);
            }
            if (listChanged) {
                PopulateUninstallAppListView(hDlg, st);
            }
            if (focusIdx >= 0) {
                HWND hList = GetDlgItem(hDlg, IDC_LIST_UNINST_APPS);
                if (hList) {
                    ListView_SetItemState(hList, -1, 0, LVIS_SELECTED);
                    ListView_SetItemState(hList, focusIdx, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
                    ListView_EnsureVisible(hList, focusIdx, FALSE);
                }
            }
            return TRUE;
        }
        break;
    case WM_NOTIFY: {
        auto* nm = reinterpret_cast<NMHDR*>(lParam);
        if (nm->idFrom == IDC_LIST_UNINST_APPS && nm->code == LVN_ITEMCHANGED) {
            UpdateUninstallAppSelectionInfo(hDlg, st);
            return TRUE;
        }
        if (nm->idFrom == IDC_LIST_UNINST_APPS && nm->code == LVN_KEYDOWN) {
            auto* kd = reinterpret_cast<NMLVKEYDOWN*>(lParam);
            if ((kd->wVKey == 'A' || kd->wVKey == 'a') && (GetKeyState(VK_CONTROL) & 0x8000)) {
                HWND hList = GetDlgItem(hDlg, IDC_LIST_UNINST_APPS);
                if (hList) ListView_SetItemState(hList, -1, LVIS_SELECTED, LVIS_SELECTED);
                return TRUE;
            }
        }
        if (nm->code == PSN_SETACTIVE && st) {
            HWND hList = GetDlgItem(hDlg, IDC_LIST_UNINST_APPS);
            if (hList) ListView_DeleteAllItems(hList);
            SetDlgItemTextW(hDlg, IDC_STATIC_UNINST_APP_INFO, L"");
            EnableWindow(GetDlgItem(hDlg, IDC_BTN_UNINST_APP_BROWSE), FALSE);
            ApplyUniformWizardButtons(hDlg, PSWIZB_DISABLEDFINISH, LoadLocString(IDS_BTN_UNINSTALL, L"Uninstall"));
            PostMessageW(hDlg, WM_APP_UNINST_SCAN_START, 0, 0);
            return TRUE;
        }
        if (nm->code == PSN_WIZFINISH && st) {
            RunSelectedAppUninstalls(hDlg, st);
            SetWindowLongPtrW(hDlg, DWLP_MSGRESULT, TRUE);
            return TRUE;
        }
        if (nm->code == PSN_WIZBACK) {
            SetWindowLongPtrW(hDlg, DWLP_MSGRESULT, IDD_PAGE_WELCOME);
            return TRUE;
        }
        break;
    }
    }
    return FALSE;
}

} // namespace

int RunInstallerWizard(HINSTANCE hInstance, WizardContext& ctx) {
    struct PageDef {
        int dlgId;
        DLGPROC proc;
        UINT titleId;
        UINT subId;
    };
    const PageDef defs[] = {
        {IDD_PAGE_WELCOME, WelcomePageProc, IDS_WIZARD_WELCOME_TITLE, IDS_WIZARD_WELCOME_SUB},
        {IDD_PAGE_INSTALL_OPTS, InstallOptsPageProc, IDS_WIZARD_INSTALL_TITLE, IDS_WIZARD_INSTALL_SUB},
        {IDD_PAGE_INI_EDITOR, IniEditorPageProc, IDS_WIZARD_INI_TITLE, IDS_WIZARD_INI_SUB},
        {IDD_PAGE_EXECUTE, ExecutePageProc, IDS_WIZARD_EXEC_TITLE, IDS_WIZARD_EXEC_SUB},
        {IDD_PAGE_UNINSTALL, UninstallPageProc, IDS_WIZARD_UNINST_TITLE, IDS_WIZARD_UNINST_SUB},
        {IDD_PAGE_UNINSTALL_APP, UninstallAppPageProc, IDS_WIZARD_UNINST_APP_TITLE, IDS_WIZARD_UNINST_APP_SUB},
    };

    std::wstring titles[6];
    std::wstring subs[6];
    PROPSHEETPAGEW pages[6] = {};
    for (int i = 0; i < 6; ++i) {
        titles[i] = (defs[i].dlgId == IDD_PAGE_EXECUTE)
                        ? LoadLocString(IDS_WIZARD_INSTALL_PAGE_TITLE, L"Install")
                        : LoadLocString(defs[i].titleId, L"OTVDM Setup");
        subs[i] = LoadLocString(defs[i].subId, L"");
        pages[i].dwSize = sizeof(PROPSHEETPAGEW);
        pages[i].dwFlags = PSP_DEFAULT | PSP_USEHEADERTITLE | PSP_USEHEADERSUBTITLE;
        pages[i].hInstance = hInstance;
        pages[i].pszTemplate = MAKEINTRESOURCEW(defs[i].dlgId);
        pages[i].pfnDlgProc = defs[i].proc;
        pages[i].pszHeaderTitle = titles[i].c_str();
        pages[i].pszHeaderSubTitle = subs[i].c_str();
        pages[i].lParam = reinterpret_cast<LPARAM>(&ctx);
    }

    std::wstring appTitle = LoadLocString(IDS_APP_TITLE, L"OTVDM Setup");
    PROPSHEETHEADERW psh = {};
    psh.dwSize = sizeof(PROPSHEETHEADERW);
    psh.dwFlags = PSH_PROPSHEETPAGE | PSH_AEROWIZARD | PSH_WIZARD | PSH_USEICONID;
    psh.hInstance = hInstance;
    psh.pszIcon = MAKEINTRESOURCEW(IDI_APP_ICON);
    psh.pszCaption = appTitle.c_str();
    psh.nPages = 6;
    psh.nStartPage = (ctx.action == WizardAction::Playback) ? 3 : 0;
    psh.ppsp = pages;

    return static_cast<int>(PropertySheetW(&psh));
}
