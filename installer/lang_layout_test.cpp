#include "lang.h"
#include "resource.h"

#include <windows.h>
#include <commctrl.h>

#include <cstdio>
#include <string>
#include <vector>

namespace {

struct LangEntry {
    const wchar_t* tag;
    LANGID langId;
};

constexpr LangEntry kLangs[] = {
    {L"en-US", MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US)},
    {L"en-GB", MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_UK)},
    {L"fr-FR", MAKELANGID(LANG_FRENCH, SUBLANG_FRENCH)},
    {L"fr-CA", MAKELANGID(LANG_FRENCH, SUBLANG_FRENCH_CANADIAN)},
    {L"it-IT", MAKELANGID(LANG_ITALIAN, SUBLANG_ITALIAN)},
    {L"de-DE", MAKELANGID(LANG_GERMAN, SUBLANG_GERMAN)},
    {L"es-ES", MAKELANGID(LANG_SPANISH, SUBLANG_SPANISH_MODERN)},
    {L"es-MX", MAKELANGID(LANG_SPANISH, SUBLANG_SPANISH_MEXICAN)},
    {L"ja-JP", MAKELANGID(LANG_JAPANESE, SUBLANG_JAPANESE_JAPAN)},
    {L"zh-CN", MAKELANGID(LANG_CHINESE, SUBLANG_CHINESE_SIMPLIFIED)},
    {L"zh-TW", MAKELANGID(LANG_CHINESE, SUBLANG_CHINESE_TRADITIONAL)},
    {L"ko-KR", MAKELANGID(LANG_KOREAN, SUBLANG_KOREAN)},
    {L"pt-BR", MAKELANGID(LANG_PORTUGUESE, SUBLANG_PORTUGUESE_BRAZILIAN)},
    {L"pt-PT", MAKELANGID(LANG_PORTUGUESE, SUBLANG_PORTUGUESE)},
    {L"ru-RU", MAKELANGID(LANG_RUSSIAN, SUBLANG_RUSSIAN_RUSSIA)},
    {L"nl-NL", MAKELANGID(LANG_DUTCH, SUBLANG_DUTCH)},
    {L"pl-PL", MAKELANGID(LANG_POLISH, SUBLANG_POLISH_POLAND)},
    {L"tr-TR", MAKELANGID(LANG_TURKISH, SUBLANG_TURKISH_TURKEY)},
    {L"nb-NO", MAKELANGID(LANG_NORWEGIAN, SUBLANG_NORWEGIAN_BOKMAL)},
    {L"uk-UA", MAKELANGID(LANG_UKRAINIAN, SUBLANG_UKRAINIAN_UKRAINE)},
    {L"vi-VN", MAKELANGID(LANG_VIETNAMESE, SUBLANG_VIETNAMESE_VIETNAM)},
    {L"id-ID", MAKELANGID(LANG_INDONESIAN, SUBLANG_INDONESIAN_INDONESIA)},
    {L"hi-IN", MAKELANGID(LANG_HINDI, SUBLANG_HINDI_INDIA)},
    {L"sv-SE", MAKELANGID(LANG_SWEDISH, SUBLANG_SWEDISH)},
    {L"da-DK", MAKELANGID(LANG_DANISH, SUBLANG_DANISH_DENMARK)},
    {L"fi-FI", MAKELANGID(LANG_FINNISH, SUBLANG_FINNISH_FINLAND)},
    {L"el-GR", MAKELANGID(LANG_GREEK, SUBLANG_GREEK_GREECE)},
    {L"cs-CZ", MAKELANGID(LANG_CZECH, SUBLANG_CZECH_CZECH_REPUBLIC)},
    {L"hu-HU", MAKELANGID(LANG_HUNGARIAN, SUBLANG_HUNGARIAN_HUNGARY)},
    {L"ro-RO", MAKELANGID(LANG_ROMANIAN, SUBLANG_ROMANIAN_ROMANIA)},
    {L"bg-BG", MAKELANGID(LANG_BULGARIAN, SUBLANG_BULGARIAN_BULGARIA)},
    {L"hr-HR", MAKELANGID(LANG_CROATIAN, SUBLANG_CROATIAN_CROATIA)},
    {L"sk-SK", MAKELANGID(LANG_SLOVAK, SUBLANG_SLOVAK_SLOVAKIA)},
    {L"sl-SI", MAKELANGID(LANG_SLOVENIAN, SUBLANG_SLOVENIAN_SLOVENIA)},
    {L"lt-LT", MAKELANGID(LANG_LITHUANIAN, SUBLANG_LITHUANIAN)},
    {L"lv-LV", MAKELANGID(LANG_LATVIAN, SUBLANG_LATVIAN_LATVIA)},
    {L"et-EE", MAKELANGID(LANG_ESTONIAN, SUBLANG_ESTONIAN_ESTONIA)},
    {L"th-TH", MAKELANGID(LANG_THAI, SUBLANG_THAI_THAILAND)},
    {L"he-IL", MAKELANGID(LANG_HEBREW, SUBLANG_HEBREW_ISRAEL)},
    {L"ar-SA", MAKELANGID(LANG_ARABIC, SUBLANG_ARABIC_SAUDI_ARABIA)},
};

std::wstring LoadStringForLang(HMODULE hMod, UINT id, LANGID langId) {
    UINT blockId = (id / 16) + 1;
    UINT idxInBlock = id % 16;
    HRSRC hRes = FindResourceExW(hMod, RT_STRING, MAKEINTRESOURCEW(blockId), langId);
    if (!hRes) return L"";
    HGLOBAL hMem = LoadResource(hMod, hRes);
    if (!hMem) return L"";
    const WORD* p = static_cast<const WORD*>(LockResource(hMem));
    DWORD sizeBytes = SizeofResource(hMod, hRes);
    if (!p || sizeBytes < 2) return L"";
    const WORD* end = reinterpret_cast<const WORD*>(reinterpret_cast<const BYTE*>(p) + sizeBytes);
    for (UINT i = 0; i < 16 && p < end; ++i) {
        WORD len = *p++;
        if (i == idxInBlock) {
            if (p + len <= end) {
                return std::wstring(reinterpret_cast<const wchar_t*>(p), len);
            }
            return L"";
        }
        p += len;
    }
    return L"";
}

struct CtrlCheck {
    int ctrlId;
    UINT strId;
};

struct DialogSpec {
    int dlgId;
    const char* name;
    std::vector<CtrlCheck> ctrls;
};

INT_PTR CALLBACK DummyDlgProc(HWND, UINT msg, WPARAM, LPARAM) {
    return (msg == WM_INITDIALOG) ? TRUE : FALSE;
}

} // namespace

int main() {
    SetConsoleOutputCP(CP_UTF8);
    INITCOMMONCONTROLSEX icc = {sizeof(icc), ICC_PROGRESS_CLASS | ICC_LISTVIEW_CLASSES};
    InitCommonControlsEx(&icc);
    HMODULE hMod = GetModuleHandleW(nullptr);
    HWND hDummyParent = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 900, 700, nullptr, nullptr, hMod, nullptr);
    const std::vector<DialogSpec> dialogs = {
        {IDD_PAGE_WELCOME, "IDD_PAGE_WELCOME", {
            {IDC_LBL_WELCOME_STATUS_GRP, IDS_DLG_WELCOME_STATUS_GRP},
            {IDC_LBL_WELCOME_ACTION, IDS_DLG_WELCOME_ACTION},
            {IDC_RAD_ACTION_INSTALL, IDS_DLG_WELCOME_RAD_INSTALL},
            {IDC_RAD_ACTION_INI, IDS_DLG_WELCOME_RAD_INI},
            {IDC_RAD_ACTION_UNINST, IDS_DLG_WELCOME_RAD_UNINST},
            {IDC_RAD_ACTION_APPS, IDS_DLG_WELCOME_RAD_APPS},
            {IDC_RAD_ACTION_OPEN_OTVDM, IDS_DLG_WELCOME_RAD_OPEN_OTVDM},
            {IDC_RAD_ACTION_UNINST_APP, IDS_DLG_WELCOME_RAD_UNINST_APP},
        }},
        {IDD_PAGE_INSTALL_OPTS, "IDD_PAGE_INSTALL_OPTS", {
            {IDC_LBL_INSTALL_DIR, IDS_DLG_INSTALL_DIR},
            {IDC_BTN_BROWSE, IDS_BTN_BROWSE},
            {IDC_LBL_INSTALL_OPTS_GRP, IDS_DLG_INSTALL_OPTS_GRP},
            {IDC_CHK_HIDE_CONSOLE, IDS_DLG_CHK_HIDE_CONSOLE},
            {IDC_CHK_MERGE_INI, IDS_DLG_CHK_MERGE_INI},
            {IDC_CHK_PRESERVE_WIN, IDS_DLG_CHK_PRESERVE_WIN},
            {IDC_CHK_SHORTCUTS, IDS_DLG_CHK_SHORTCUTS},
            {IDC_CHK_ASSOC_HLP, IDS_DLG_CHK_ASSOC_HLP},
            {IDC_LBL_ASSOC_HLP_NOTE, IDS_DLG_CHK_ASSOC_HLP_NOTE},
        }},
        {IDD_PAGE_INI_EDITOR, "IDD_PAGE_INI_EDITOR", {
            {IDC_LBL_INI_CAT, IDS_DLG_INI_CAT},
            {IDC_BTN_INI_RESET_CUR, IDS_DLG_INI_RESET_CUR},
            {IDC_BTN_INI_RESET_ALL, IDS_DLG_INI_RESET_CAT},
            {IDC_BTN_INI_LOAD, IDS_DLG_INI_LOAD},
            {IDC_BTN_INI_SAVE, IDS_DLG_INI_SAVE},
        }},
        {IDD_PAGE_EXECUTE, "IDD_PAGE_EXECUTE", {
            {IDC_BTN_EXEC_ADD_APP, IDS_DLG_EXEC_ADD_APP},
            {IDC_BTN_EXEC_LOAD, IDS_DLG_EXEC_LOAD},
            {IDC_BTN_SAVE_PLAN, IDS_DLG_EXEC_SAVE},
            {IDC_BTN_SAVE_LOG, IDS_DLG_EXEC_SAVE_LOG},
        }},
        {IDD_PAGE_UNINSTALL, "IDD_PAGE_UNINSTALL", {
            {IDC_LBL_UNINST_GRP, IDS_DLG_UNINST_GRP},
            {IDC_CHK_DELETE_FILES, IDS_DLG_UNINST_DEL_FILES},
        }},
        {IDD_PAGE_UNINSTALL_APP, "IDD_PAGE_UNINSTALL_APP", {
            {IDC_LBL_UNINST_APP_LIST, IDS_DLG_UNINST_APP_LIST},
            {IDC_BTN_UNINST_APP_BROWSE, IDS_DLG_UNINST_APP_BROWSE},
            {IDC_CHK_UNINST_APP_FILES, IDS_DLG_UNINST_APP_FILES},
            {IDC_BTN_UNINST_SAVE_LOG, IDS_DLG_EXEC_SAVE_LOG},
        }},
        {IDD_INI_FIELD_EDIT, "IDD_INI_FIELD_EDIT", {
            {IDC_CHK_INI_DEFAULT, IDS_DLG_FIELD_DEFAULT},
            {IDC_BTN_FIELD_BROWSE, IDS_BTN_BROWSE},
            {IDC_BTN_MULTI_ADD, IDS_BTN_ADD},
            {IDC_BTN_MULTI_DEL, IDS_BTN_REMOVE},
            {IDC_BTN_MULTI_UP, IDS_BTN_MOVE_UP},
            {IDC_BTN_MULTI_DOWN, IDS_BTN_MOVE_DOWN},
            {IDC_STATIC_ISO_DRIVE, IDS_DLG_FIELD_DRIVE},
            {IDOK, IDS_BTN_OK},
            {IDCANCEL, IDS_BTN_CANCEL},
        }},
        {IDD_APP_EDIT, "IDD_APP_EDIT", {
            {IDC_LBL_APP_NAME, IDS_DLG_APP_NAME},
            {IDC_LBL_SRC_TYPE, IDS_DLG_APP_SRC_TYPE},
            {IDC_RAD_SRC_EXE, IDS_DLG_APP_RAD_EXE},
            {IDC_RAD_SRC_ISO, IDS_DLG_APP_RAD_ISO},
            {IDC_LBL_SRC_PATH, IDS_DLG_APP_SRC_PATH},
            {IDC_BTN_BROWSE_SRC, IDS_BTN_BROWSE},
            {IDC_LBL_ISO_GRP, IDS_DLG_APP_ISO_GRP},
            {IDC_RAD_ISO_MOUNT, IDS_DLG_APP_ISO_MOUNT},
            {IDC_RAD_ISO_COPY, IDS_DLG_APP_ISO_COPY},
            {IDC_CHK_ISO_TEMP, IDS_DLG_APP_ISO_TEMP},
            {IDC_BTN_BROWSE_ISOCOPY, IDS_BTN_BROWSE},
            {IDC_CHK_AUTORUN, IDS_DLG_APP_AUTORUN},
            {IDC_LBL_APP_EXE, IDS_DLG_APP_EXE},
            {IDC_LBL_APP_ARGS, IDS_DLG_APP_ARGS},
            {IDC_LBL_APP_TARGET, IDS_DLG_APP_TARGET},
            {IDC_BTN_BROWSE_TARGET, IDS_BTN_BROWSE},
            {IDC_CHK_32BIT_APP, IDS_DLG_APP_32BIT},
            {IDC_BTN_APP_SCRIPTS, IDS_DLG_APP_SCRIPTS_BTN},
            {IDC_BTN_APP_INI, IDS_DLG_APP_EDIT_INI},
            {IDC_BTN_CLEAR_APP_INI, IDS_DLG_APP_CLEAR_INI},
            {IDC_BTN_APP_RECORD, IDS_DLG_APP_RECORD},
            {IDC_BTN_CLEAR_STEPS, IDS_DLG_APP_CLEAR_STEPS},
            {IDC_STATIC_STEPS_INFO, IDS_DLG_APP_STEPS_INIT},
            {IDC_BTN_APP_SAVE_OTVDM, IDS_DLG_APP_SAVE_OTVDM},
            {IDOK, IDS_BTN_SAVE},
            {IDCANCEL, IDS_BTN_CANCEL},
        }},
        {IDD_APP_SCRIPTS, "IDD_APP_SCRIPTS", {
            {IDC_LBL_POST_SCRIPT_GRP, IDS_DLG_SCRIPTS_POST_GRP},
            {IDC_LBL_POST_SCRIPT, IDS_DLG_SCRIPTS_SCRIPT_LBL},
            {IDC_BTN_BROWSE_POST_SCRIPT, IDS_BTN_BROWSE},
            {IDC_CHK_POST_SCRIPT_CONSOLE, IDS_DLG_SCRIPTS_SHOW_CON},
            {IDC_LBL_POST_GRP, IDS_DLG_APP_POST_GRP},
            {IDC_LBL_POST_EXE, IDS_DLG_APP_POST_EXE},
            {IDC_BTN_BROWSE_POST, IDS_BTN_BROWSE},
            {IDC_LBL_POST_ARGS, IDS_DLG_APP_POST_ARGS},
            {IDC_CHK_POST_AUTOCLOSE, IDS_DLG_APP_POST_AUTOCLOSE},
            {IDC_LBL_PRE_UNINST_GRP, IDS_DLG_SCRIPTS_PRE_GRP},
            {IDC_LBL_PRE_UNINST_SCRIPT, IDS_DLG_SCRIPTS_SCRIPT_LBL},
            {IDC_BTN_BROWSE_PRE_UNINST, IDS_BTN_BROWSE},
            {IDC_CHK_PRE_UNINST_CONSOLE, IDS_DLG_SCRIPTS_SHOW_CON_UNINST},
            {IDC_LBL_SCRIPTS_HELP_GRP, IDS_DLG_SCRIPTS_HELP_GRP},
            {IDOK, IDS_BTN_OK},
            {IDCANCEL, IDS_BTN_CANCEL},
        }},
        {IDD_RECORD_STATUS, "IDD_RECORD_STATUS", {
            {IDC_STATIC_REC_STATE, IDS_RECORDING_ACTIVE},
            {IDC_STATIC_REC_COUNT, IDS_DLG_REC_COUNT_INIT},
            {IDC_BTN_REC_PAUSE, IDS_DLG_REC_PAUSE},
            {IDC_BTN_REC_STOP, IDS_DLG_REC_FINISH},
        }},
        {IDD_ISO_NONSTANDARD, "IDD_ISO_NONSTANDARD", {
            {IDC_BTN_ISO_TEMP, IDS_DLG_ISO_TEMP},
            {IDC_BTN_ISO_CONVERT, IDS_DLG_ISO_CONVERT},
            {IDC_BTN_ISO_COPYMODE, IDS_DLG_ISO_COPYMODE},
            {IDCANCEL, IDS_BTN_CANCEL},
        }},
        {IDD_ISO_PROGRESS, "IDD_ISO_PROGRESS", {
            {IDC_STATIC_ISO_PROG, IDS_DLG_ISOPROG_WORK},
        }},
    };

    int failures = 0;
    int checks = 0;
    int checkGap = GetSystemMetrics(SM_CXMENUCHECK) + 6;

    for (const auto& d : dialogs) {
        HWND hDlg = CreateDialogParamW(hMod, MAKEINTRESOURCEW(d.dlgId), hDummyParent, DummyDlgProc, 0);
        if (!hDlg) {
            std::printf("FAIL: CreateDialogParamW failed for %s\n", d.name);
            ++failures;
            continue;
        }
        HFONT hFont = reinterpret_cast<HFONT>(SendMessageW(hDlg, WM_GETFONT, 0, 0));
        HDC hdc = GetDC(hDlg);
        HGDIOBJ oldF = hFont ? SelectObject(hdc, hFont) : nullptr;

        RECT dlgRc = {};
        GetClientRect(hDlg, &dlgRc);

        for (const auto& c : d.ctrls) {
            HWND hCtrl = GetDlgItem(hDlg, c.ctrlId);
            if (!hCtrl) {
                std::printf("FAIL: %s missing control %d\n", d.name, c.ctrlId);
                ++failures;
                continue;
            }
            RECT rc = {};
            GetClientRect(hCtrl, &rc);
            int ctrlW = rc.right - rc.left;
            int ctrlH = rc.bottom - rc.top;

            RECT wr = {};
            GetWindowRect(hCtrl, &wr);
            MapWindowPoints(HWND_DESKTOP, hDlg, reinterpret_cast<LPPOINT>(&wr), 2);
            if (wr.left < 0 || wr.top < 0 || wr.right > dlgRc.right || wr.bottom > dlgRc.bottom) {
                std::printf("FAIL: %s ctrl %d out of dialog bounds (%ld,%ld,%ld,%ld vs %ld,%ld)\n",
                            d.name, c.ctrlId, wr.left, wr.top, wr.right, wr.bottom, dlgRc.right, dlgRc.bottom);
                ++failures;
            }

            wchar_t cls[64] = {};
            GetClassNameW(hCtrl, cls, 64);
            DWORD style = static_cast<DWORD>(GetWindowLongPtrW(hCtrl, GWL_STYLE));
            int availW = ctrlW;
            if (_wcsicmp(cls, L"Button") == 0) {
                DWORD btnType = style & BS_TYPEMASK;
                if (btnType == BS_AUTOCHECKBOX || btnType == BS_CHECKBOX ||
                    btnType == BS_AUTORADIOBUTTON || btnType == BS_RADIOBUTTON) {
                    availW -= checkGap;
                } else if (btnType == BS_GROUPBOX) {
                    availW -= 16;
                } else {
                    availW -= 8;
                }
            }

            for (const auto& lang : kLangs) {
                ++checks;
                std::wstring text = LoadStringForLang(hMod, c.strId, lang.langId);
                if (text.empty()) {
                    std::printf("FAIL: [%ls] %s ctrl %d missing string %u\n",
                                lang.tag, d.name, c.ctrlId, c.strId);
                    ++failures;
                    continue;
                }
                RECT calc = {0, 0, availW, 0};
                DrawTextW(hdc, text.c_str(), static_cast<int>(text.size()), &calc, DT_CALCRECT | DT_SINGLELINE);
                int textW = calc.right - calc.left;
                if (textW > availW) {
                    std::printf("FAIL: [%ls] %s ctrl %d (IDS=%u) overflow: textW=%d > availW=%d (\"%ls\")\n",
                                lang.tag, d.name, c.ctrlId, c.strId, textW, availW, text.c_str());
                    ++failures;
                }
            }
        }

        if (oldF) SelectObject(hdc, oldF);
        ReleaseDC(hDlg, hdc);
        DestroyWindow(hDlg);
    }

    DestroyWindow(hDummyParent);
    std::printf("Language layout check finished: %d checks, %d failures.\n", checks, failures);
    return (failures == 0) ? 0 : 1;
}
