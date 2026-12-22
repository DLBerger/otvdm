#include "ui_replayer.h"

#include <UIAutomation.h>
#include <algorithm>
#include <cwctype>

namespace {

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return L"";
    int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    if (len <= 0) return L"";
    std::wstring out(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), &out[0], len);
    return out;
}

std::wstring ToLowerW(std::wstring s) {
    for (wchar_t& ch : s) ch = static_cast<wchar_t>(towlower(ch));
    return s;
}

std::wstring StripAmpersands(const std::wstring& s) {
    std::wstring out;
    out.reserve(s.size());
    for (wchar_t ch : s) {
        if (ch != L'&') out.push_back(ch);
    }
    return out;
}

std::wstring GetWindowTextSafe(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) return L"";
    LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
    if ((style & WS_CHILD) != 0) {
        DWORD_PTR lenRes = 0;
        if (SendMessageTimeoutW(hwnd, WM_GETTEXTLENGTH, 0, 0, SMTO_ABORTIFHUNG, 200, &lenRes)) {
            if (lenRes == 0) return L"";
            if (lenRes > 4096) lenRes = 4096;
            std::wstring s(static_cast<size_t>(lenRes) + 1, L'\0');
            DWORD_PTR copied = 0;
            if (SendMessageTimeoutW(hwnd, WM_GETTEXT, static_cast<WPARAM>(lenRes + 1),
                                    reinterpret_cast<LPARAM>(&s[0]), SMTO_ABORTIFHUNG, 200, &copied)) {
                s.resize(wcsnlen(s.c_str(), static_cast<size_t>(lenRes)));
                return s;
            }
        }
    }
    int len = GetWindowTextLengthW(hwnd);
    if (len <= 0 || len > 4096) return L"";
    std::wstring s(static_cast<size_t>(len) + 1, L'\0');
    int copied = GetWindowTextW(hwnd, &s[0], len + 1);
    s.resize(static_cast<size_t>(copied));
    return s;
}

std::wstring GetClassNameSafe(HWND hwnd) {
    wchar_t buf[256] = {};
    int len = GetClassNameW(hwnd, buf, 256);
    return (len > 0) ? std::wstring(buf, static_cast<size_t>(len)) : L"";
}

std::wstring NormalizeClassNameForMatch(std::wstring clsLower) {
    if (clsLower.size() > 9 && clsLower.rfind(L"win16", 0) == 0 &&
        iswxdigit(clsLower[5]) && iswxdigit(clsLower[6]) && iswxdigit(clsLower[7]) && iswxdigit(clsLower[8])) {
        return L"win16*" + clsLower.substr(9);
    }
    return clsLower;
}

struct FindWindowCtx {
    const WatchedJob* job = nullptr;
    std::wstring titleLower;
    std::wstring classNameLower;
    HWND found = nullptr;
};

BOOL CALLBACK EnumTopWindowsProc(HWND hwnd, LPARAM lParam) {
    auto* ctx = reinterpret_cast<FindWindowCtx*>(lParam);
    if (!IsWindowVisible(hwnd)) return TRUE;

    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (!ctx->job->ContainsPid(pid)) return TRUE;

    if (!ctx->classNameLower.empty()) {
        if (NormalizeClassNameForMatch(ToLowerW(GetClassNameSafe(hwnd))) != ctx->classNameLower) return TRUE;
    }
    if (!ctx->titleLower.empty()) {
        std::wstring wTitle = ToLowerW(GetWindowTextSafe(hwnd));
        if (wTitle.find(ctx->titleLower) == std::wstring::npos) return TRUE;
    }

    ctx->found = hwnd;
    return FALSE;
}

HWND WaitForMatchingWindow(const WatchedJob& job,
                           const std::string& titleUtf8,
                           const std::string& classUtf8,
                           int timeoutMs,
                           HWND holdWhileVisibleHwnd = nullptr,
                           const std::atomic<bool>* cancelFlag = nullptr) {
    FindWindowCtx ctx;
    ctx.job = &job;
    ctx.titleLower = ToLowerW(Utf8ToWide(titleUtf8));
    ctx.classNameLower = NormalizeClassNameForMatch(ToLowerW(Utf8ToWide(classUtf8)));

    constexpr ULONGLONG kMaxHoldMs = 900000; // 15 minutes max while a progress window stays visible
    ULONGLONG totalStart = GetTickCount64();
    ULONGLONG start = totalStart;
    ULONGLONG limit = static_cast<ULONGLONG>(timeoutMs > 0 ? timeoutMs : 30000);
    while (true) {
        if (cancelFlag && cancelFlag->load()) return nullptr;
        ctx.found = nullptr;
        EnumWindows(EnumTopWindowsProc, reinterpret_cast<LPARAM>(&ctx));
        if (ctx.found) return ctx.found;

        if (!job.IsRunning()) return nullptr;
        ULONGLONG now = GetTickCount64();
        if (holdWhileVisibleHwnd && IsWindow(holdWhileVisibleHwnd) && IsWindowVisible(holdWhileVisibleHwnd) &&
            (now - totalStart < kMaxHoldMs)) {
            start = now;
        }
        if (now - start >= limit) return nullptr;
        Sleep(100);
    }
}

struct ChildEnumCtx {
    std::vector<HWND> children;
};

BOOL CALLBACK EnumChildProc(HWND hwnd, LPARAM lParam) {
    auto* ctx = reinterpret_cast<ChildEnumCtx*>(lParam);
    ctx->children.push_back(hwnd);
    return TRUE;
}

HWND FindTargetControl(HWND topHwnd, int controlId, int childIndex, const std::string& classUtf8, const std::string& captionUtf8) {
    if (!topHwnd || !IsWindow(topHwnd)) return nullptr;

    ChildEnumCtx ctx;
    EnumChildWindows(topHwnd, EnumChildProc, reinterpret_cast<LPARAM>(&ctx));

    std::wstring targetClass = NormalizeClassNameForMatch(ToLowerW(Utf8ToWide(classUtf8)));
    std::wstring targetCap = ToLowerW(StripAmpersands(Utf8ToWide(captionUtf8)));

    auto classMatches = [&](HWND h) -> bool {
        return targetClass.empty() || NormalizeClassNameForMatch(ToLowerW(GetClassNameSafe(h))) == targetClass;
    };

    // 1. Match by controlId (+ className if given), preferring visible & exact childIndex on duplicate IDs
    if (controlId != 0) {
        if (childIndex >= 0 && childIndex < static_cast<int>(ctx.children.size())) {
            HWND indexed = ctx.children[static_cast<size_t>(childIndex)];
            if (GetDlgCtrlID(indexed) == controlId && classMatches(indexed) && IsWindowVisible(indexed)) {
                return indexed;
            }
        }
        HWND hiddenMatch = nullptr;
        for (HWND child : ctx.children) {
            if (GetDlgCtrlID(child) == controlId && classMatches(child)) {
                if (IsWindowVisible(child)) return child;
                if (!hiddenMatch) hiddenMatch = child;
            }
        }
        if (childIndex >= 0 && childIndex < static_cast<int>(ctx.children.size())) {
            HWND indexed = ctx.children[static_cast<size_t>(childIndex)];
            if (GetDlgCtrlID(indexed) == controlId && classMatches(indexed)) {
                return indexed;
            }
        }
        if (hiddenMatch) return hiddenMatch;
    }

    // 2. Match by caption (+ className if given), preferring visible
    if (!targetCap.empty()) {
        HWND hiddenMatch = nullptr;
        for (HWND child : ctx.children) {
            if (!classMatches(child)) continue;
            std::wstring cap = ToLowerW(StripAmpersands(GetWindowTextSafe(child)));
            if (cap == targetCap) {
                if (IsWindowVisible(child)) return child;
                if (!hiddenMatch) hiddenMatch = child;
            }
        }
        if (hiddenMatch) return hiddenMatch;
    }

    // 3. Match by deterministic childIndex (+ className if given) — resolution-independent numbered control
    if (childIndex >= 0 && childIndex < static_cast<int>(ctx.children.size())) {
        HWND indexed = ctx.children[static_cast<size_t>(childIndex)];
        if (classMatches(indexed)) {
            return indexed;
        }
    }

    // 4. Fallback: first visible control matching className
    if (!targetClass.empty()) {
        for (HWND child : ctx.children) {
            if (IsWindowVisible(child) && classMatches(child)) {
                return child;
            }
        }
    }

    return nullptr;
}

HWND WaitForTargetControl(const WatchedJob& job,
                          HWND topHwnd,
                          int controlId,
                          int childIndex,
                          const std::string& classUtf8,
                          const std::string& captionUtf8,
                          int timeoutMs = 10000,
                          const std::atomic<bool>* cancelFlag = nullptr) {
    if (!topHwnd || !IsWindow(topHwnd)) return nullptr;
    ULONGLONG start = GetTickCount64();
    ULONGLONG limit = static_cast<ULONGLONG>(timeoutMs > 0 ? timeoutMs : 10000);
    HWND lastAny = nullptr;
    while (true) {
        if (cancelFlag && cancelFlag->load()) return nullptr;
        HWND ctrl = FindTargetControl(topHwnd, controlId, childIndex, classUtf8, captionUtf8);
        if (ctrl) {
            if (IsWindowVisible(ctrl) && IsWindowEnabled(ctrl)) return ctrl;
            lastAny = ctrl;
        }
        if (!job.IsRunning() || !IsWindow(topHwnd)) return lastAny;
        if (GetTickCount64() - start >= limit) return lastAny;
        Sleep(100);
    }
}

void SendMouseClickAtScreenPoint(int x, int y, bool rightButton) {
    int screenW = GetSystemMetrics(SM_CXSCREEN);
    int screenH = GetSystemMetrics(SM_CYSCREEN);
    if (screenW <= 1 || screenH <= 1) return;

    LONG absX = static_cast<LONG>((static_cast<double>(x) * 65535.0) / static_cast<double>(screenW - 1));
    LONG absY = static_cast<LONG>((static_cast<double>(y) * 65535.0) / static_cast<double>(screenH - 1));

    INPUT inputs[3] = {};
    inputs[0].type = INPUT_MOUSE;
    inputs[0].mi.dx = absX;
    inputs[0].mi.dy = absY;
    inputs[0].mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE;

    inputs[1].type = INPUT_MOUSE;
    inputs[1].mi.dwFlags = rightButton ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_LEFTDOWN;

    inputs[2].type = INPUT_MOUSE;
    inputs[2].mi.dwFlags = rightButton ? MOUSEEVENTF_RIGHTUP : MOUSEEVENTF_LEFTUP;

    SendInput(3, inputs, sizeof(INPUT));
}

void SendVk(WORD vk) {
    INPUT inputs[2] = {};
    inputs[0].type = INPUT_KEYBOARD;
    inputs[0].ki.wVk = vk;
    inputs[1].type = INPUT_KEYBOARD;
    inputs[1].ki.wVk = vk;
    inputs[1].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(2, inputs, sizeof(INPUT));
}

void SendUnicodeString(const std::wstring& text) {
    for (wchar_t ch : text) {
        INPUT inputs[2] = {};
        inputs[0].type = INPUT_KEYBOARD;
        inputs[0].ki.wScan = ch;
        inputs[0].ki.dwFlags = KEYEVENTF_UNICODE;
        inputs[1].type = INPUT_KEYBOARD;
        inputs[1].ki.wScan = ch;
        inputs[1].ki.dwFlags = KEYEVENTF_UNICODE | KEYEVENTF_KEYUP;
        SendInput(2, inputs, sizeof(INPUT));
    }
}

void DispatchSendKeysString(const std::string& keysUtf8) {
    std::wstring w = Utf8ToWide(keysUtf8);
    for (size_t i = 0; i < w.size();) {
        if (w[i] == L'{') {
            size_t close = w.find(L'}', i + 1);
            if (close != std::wstring::npos) {
                std::wstring tok = ToLowerW(w.substr(i + 1, close - i - 1));
                if (tok == L"enter") SendVk(VK_RETURN);
                else if (tok == L"tab") SendVk(VK_TAB);
                else if (tok == L"esc") SendVk(VK_ESCAPE);
                else if (tok == L"backspace") SendVk(VK_BACK);
                else if (tok == L"up") SendVk(VK_UP);
                else if (tok == L"down") SendVk(VK_DOWN);
                else if (tok == L"left") SendVk(VK_LEFT);
                else if (tok == L"right") SendVk(VK_RIGHT);
                else if (tok.size() >= 2 && tok[0] == L'f') {
                    int fn = _wtoi(tok.substr(1).c_str());
                    if (fn >= 1 && fn <= 12) SendVk(static_cast<WORD>(VK_F1 + fn - 1));
                }
                i = close + 1;
                continue;
            }
        }
        SendUnicodeString(std::wstring(1, w[i]));
        ++i;
    }
}

void FocusWindow(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) return;
    if (IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE);
    AllowSetForegroundWindow(ASFW_ANY);
    DWORD curTid = GetCurrentThreadId();
    HWND hFg = GetForegroundWindow();
    DWORD fgTid = hFg ? GetWindowThreadProcessId(hFg, nullptr) : 0;
    DWORD targetTid = GetWindowThreadProcessId(hwnd, nullptr);
    bool attachedFg = (fgTid != 0 && fgTid != curTid) && AttachThreadInput(curTid, fgTid, TRUE);
    bool attachedTarget = (targetTid != 0 && targetTid != curTid && targetTid != fgTid) &&
                          AttachThreadInput(curTid, targetTid, TRUE);
    SetForegroundWindow(hwnd);
    BringWindowToTop(hwnd);
    if (attachedTarget) AttachThreadInput(curTid, targetTid, FALSE);
    if (attachedFg) AttachThreadInput(curTid, fgTid, FALSE);
}

} // namespace

bool UiReplayer::Replay(const WatchedJob& job,
                        const std::vector<RecordedStep>& steps,
                        std::wstring& errorOut,
                        LogCallback onLog,
                        const std::atomic<bool>* cancelFlag) {
    auto isCancelled = [&]() { return cancelFlag && cancelFlag->load(); };
    HWND currentTop = nullptr;

    for (size_t idx = 0; idx < steps.size(); ++idx) {
        if (isCancelled()) {
            errorOut = L"Cancelled by user.";
            return false;
        }
        const RecordedStep& step = steps[idx];

        switch (step.type) {
        case RecordedStep::Type::WaitWindow: {
            if (onLog) onLog(L"Waiting for window: " + Utf8ToWide(step.title));
            HWND holdHwnd = (idx > 0 && steps[idx - 1].type == RecordedStep::Type::WaitWindow)
                                ? currentTop
                                : nullptr;
            HWND hwnd = WaitForMatchingWindow(job, step.title, step.className, step.timeoutMs, holdHwnd, cancelFlag);
            if (!hwnd) {
                errorOut = isCancelled()
                               ? L"Cancelled by user."
                               : (L"Timed out waiting for window: " + Utf8ToWide(step.title));
                return false;
            }
            currentTop = hwnd;
            FocusWindow(currentTop);
            Sleep(80);
            break;
        }

        case RecordedStep::Type::SetText: {
            HWND ctrl = WaitForTargetControl(job, currentTop, step.controlId, step.childIndex, step.className, "", 10000, cancelFlag);
            if (!ctrl) {
                errorOut = isCancelled()
                               ? L"Cancelled by user."
                               : (L"Could not find Edit control (id=" + std::to_wstring(step.controlId) + L")");
                return false;
            }
            std::wstring wText = Utf8ToWide(step.text);
            if (onLog) {
                onLog(L"Setting text (id=" + std::to_wstring(step.controlId) + L"): " +
                      (step.isMasked ? L"****" : wText));
            }
            FocusWindow(currentTop);
            DWORD_PTR setRes = 0;
            SendMessageTimeoutW(ctrl, WM_SETTEXT, 0, reinterpret_cast<LPARAM>(wText.c_str()),
                                SMTO_ABORTIFHUNG, 1000, &setRes);
            HWND parent = GetParent(ctrl);
            if (parent) {
                PostMessageW(parent, WM_COMMAND,
                             MAKEWPARAM(GetDlgCtrlID(ctrl), EN_CHANGE),
                             reinterpret_cast<LPARAM>(ctrl));
            }
            if (GetWindowTextSafe(ctrl) != wText) {
                RECT rc = {};
                if (GetWindowRect(ctrl, &rc) && rc.right > rc.left && rc.bottom > rc.top) {
                    SendMouseClickAtScreenPoint((rc.left + rc.right) / 2, (rc.top + rc.bottom) / 2, false);
                    Sleep(50);
                }
                DWORD_PTR selRes = 0;
                SendMessageTimeoutW(ctrl, EM_SETSEL, 0, static_cast<LPARAM>(-1),
                                    SMTO_ABORTIFHUNG, 500, &selRes);
                SendUnicodeString(wText);
            }
            Sleep(50);
            break;
        }

        case RecordedStep::Type::SetCheck: {
            HWND ctrl = WaitForTargetControl(job, currentTop, step.controlId, step.childIndex, step.className, step.caption, 10000, cancelFlag);
            if (!ctrl) {
                errorOut = isCancelled()
                               ? L"Cancelled by user."
                               : (L"Could not find CheckBox/Radio control: " + Utf8ToWide(step.caption));
                return false;
            }
            if (onLog) {
                onLog(L"Setting check: " + Utf8ToWide(step.caption) +
                      (step.checked ? L" = checked" : L" = unchecked"));
            }
            FocusWindow(currentTop);
            DWORD_PTR cur = 0;
            SendMessageTimeoutW(ctrl, BM_GETCHECK, 0, 0, SMTO_ABORTIFHUNG, 500, &cur);
            bool isChecked = (cur == BST_CHECKED);
            if (isChecked != step.checked) {
                PostMessageW(ctrl, BM_CLICK, 0, 0);
            }
            Sleep(50);
            break;
        }

        case RecordedStep::Type::SelectItem: {
            HWND ctrl = WaitForTargetControl(job, currentTop, step.controlId, step.childIndex, step.className, "", 10000, cancelFlag);
            if (!ctrl) {
                errorOut = isCancelled()
                               ? L"Cancelled by user."
                               : (L"Could not find ComboBox/ListBox control (id=" + std::to_wstring(step.controlId) + L")");
                return false;
            }
            if (onLog) onLog(L"Selecting item: " + Utf8ToWide(step.itemText));
            FocusWindow(currentTop);
            bool isCombo = (_wcsicmp(GetClassNameSafe(ctrl).c_str(), L"ComboBox") == 0);
            std::wstring wItem = Utf8ToWide(step.itemText);
            DWORD_PTR sel = static_cast<DWORD_PTR>(CB_ERR);
            if (!wItem.empty()) {
                if (!SendMessageTimeoutW(ctrl, isCombo ? CB_FINDSTRINGEXACT : LB_FINDSTRINGEXACT,
                                         static_cast<WPARAM>(-1), reinterpret_cast<LPARAM>(wItem.c_str()),
                                         SMTO_ABORTIFHUNG, 500, &sel)) {
                    sel = static_cast<DWORD_PTR>(CB_ERR);
                }
            }
            if (sel == static_cast<DWORD_PTR>(CB_ERR) && step.index >= 0) {
                sel = static_cast<DWORD_PTR>(step.index);
            }
            if (sel != static_cast<DWORD_PTR>(CB_ERR)) {
                DWORD_PTR setSelRes = 0;
                SendMessageTimeoutW(ctrl, isCombo ? CB_SETCURSEL : LB_SETCURSEL,
                                    static_cast<WPARAM>(sel), 0, SMTO_ABORTIFHUNG, 500, &setSelRes);
                HWND parent = GetParent(ctrl);
                if (parent) {
                    PostMessageW(parent, WM_COMMAND,
                                 MAKEWPARAM(GetDlgCtrlID(ctrl), isCombo ? CBN_SELCHANGE : LBN_SELCHANGE),
                                 reinterpret_cast<LPARAM>(ctrl));
                }
            }
            Sleep(50);
            break;
        }

        case RecordedStep::Type::ClickButton: {
            int waitMs = (step.controlId == 0 && step.childIndex < 0) ? 3000 : 10000;
            HWND ctrl = WaitForTargetControl(job, currentTop, step.controlId, step.childIndex, step.className, step.caption, waitMs, cancelFlag);
            if (isCancelled()) {
                errorOut = L"Cancelled by user.";
                return false;
            }
            if (ctrl) {
                if (onLog) onLog(L"Clicking control: " + Utf8ToWide(step.caption));
                FocusWindow(currentTop);
                if (step.button != "right" && _wcsicmp(GetClassNameSafe(ctrl).c_str(), L"Button") == 0) {
                    PostMessageW(ctrl, BM_CLICK, 0, 0);
                } else {
                    RECT rc = {};
                    GetWindowRect(ctrl, &rc);
                    SendMouseClickAtScreenPoint((rc.left + rc.right) / 2, (rc.top + rc.bottom) / 2, step.button == "right");
                }
                Sleep(250);
                break;
            }

            // Fallback: try UI Automation element by AutomationId or Name (for single-HWND custom UIs)
            bool uiaClicked = false;
            if (currentTop && (!step.itemText.empty() || !step.caption.empty())) {
                HRESULT coHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
                bool shouldUninit = SUCCEEDED(coHr);
                IUIAutomation* pUia = nullptr;
                if (SUCCEEDED(CoCreateInstance(CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER,
                                               IID_IUIAutomation, reinterpret_cast<void**>(&pUia))) && pUia) {
                    IUIAutomationElement* pRoot = nullptr;
                    if (SUCCEEDED(pUia->ElementFromHandle(currentTop, &pRoot)) && pRoot) {
                        IUIAutomationCondition* pCond = nullptr;
                        std::wstring wProp = !step.itemText.empty() ? Utf8ToWide(step.itemText) : Utf8ToWide(step.caption);
                        PROPERTYID propId = !step.itemText.empty() ? UIA_AutomationIdPropertyId : UIA_NamePropertyId;
                        VARIANT var = {};
                        var.vt = VT_BSTR;
                        var.bstrVal = SysAllocString(wProp.c_str());
                        if (SUCCEEDED(pUia->CreatePropertyCondition(propId, var, &pCond)) && pCond) {
                            IUIAutomationElement* pFound = nullptr;
                            if (SUCCEEDED(pRoot->FindFirst(TreeScope_Descendants, pCond, &pFound)) && pFound) {
                                FocusWindow(currentTop);
                                IUIAutomationInvokePattern* pInvoke = nullptr;
                                if (step.button != "right" &&
                                    SUCCEEDED(pFound->GetCurrentPatternAs(UIA_InvokePatternId, IID_IUIAutomationInvokePattern,
                                                                          reinterpret_cast<void**>(&pInvoke))) && pInvoke) {
                                    uiaClicked = SUCCEEDED(pInvoke->Invoke());
                                    pInvoke->Release();
                                }
                                if (!uiaClicked) {
                                    RECT rc = {};
                                    if (SUCCEEDED(pFound->get_CurrentBoundingRectangle(&rc)) && rc.right > rc.left && rc.bottom > rc.top) {
                                        SendMouseClickAtScreenPoint((rc.left + rc.right) / 2, (rc.top + rc.bottom) / 2, step.button == "right");
                                        uiaClicked = true;
                                    }
                                }
                                pFound->Release();
                            }
                            pCond->Release();
                        }
                        VariantClear(&var);
                        pRoot->Release();
                    }
                    pUia->Release();
                }
                if (shouldUninit) CoUninitialize();
            }
            if (!uiaClicked) {
                errorOut = L"Could not find control: " + Utf8ToWide(step.caption);
                return false;
            }
            if (onLog) onLog(L"Clicked UIA element: " + Utf8ToWide(step.caption));
            Sleep(120);
            break;
        }

        case RecordedStep::Type::ClickRelative: {
            if (!currentTop || !IsWindow(currentTop)) {
                errorOut = L"No active window for ClickRelative";
                return false;
            }
            if (onLog) onLog(L"Clicking relative position...");
            FocusWindow(currentTop);
            RECT rc = {};
            GetWindowRect(currentTop, &rc);
            int x = rc.left + static_cast<int>(step.xPercent * static_cast<double>(rc.right - rc.left));
            int y = rc.top + static_cast<int>(step.yPercent * static_cast<double>(rc.bottom - rc.top));
            SendMouseClickAtScreenPoint(x, y, step.button == "right");
            Sleep(100);
            break;
        }

        case RecordedStep::Type::SendKeys: {
            if (onLog) onLog(L"Sending keys: " + Utf8ToWide(step.keys));
            if (currentTop && IsWindow(currentTop)) {
                FocusWindow(currentTop);
            }
            DispatchSendKeysString(step.keys);
            Sleep(80);
            break;
        }
        }
    }

    return true;
}
