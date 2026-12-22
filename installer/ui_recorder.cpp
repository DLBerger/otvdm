#include "ui_recorder.h"

#include <UIAutomation.h>
#include <cwctype>
#include <vector>

namespace {

UiRecorder* g_activeRecorder = nullptr;

std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return "";
    int len = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()),
                                  nullptr, 0, nullptr, nullptr);
    if (len <= 0) return "";
    std::string out(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()),
                        &out[0], len, nullptr, nullptr);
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

std::wstring NormalizeRecordedClassName(const std::wstring& cls) {
    if (cls.size() > 9 && _wcsnicmp(cls.c_str(), L"WIN16", 5) == 0 &&
        iswxdigit(cls[5]) && iswxdigit(cls[6]) && iswxdigit(cls[7]) && iswxdigit(cls[8])) {
        return L"WIN16*" + cls.substr(9);
    }
    return cls;
}

int GetChildIndexInWindow(HWND top, HWND target) {
    if (!top || !target || top == target) return -1;
    struct Ctx {
        HWND target;
        int idx = 0;
        int found = -1;
    } ctx{target};
    EnumChildWindows(top, [](HWND child, LPARAM lp) -> BOOL {
        auto* c = reinterpret_cast<Ctx*>(lp);
        if (child == c->target) {
            c->found = c->idx;
            return FALSE;
        }
        ++c->idx;
        return TRUE;
    }, reinterpret_cast<LPARAM>(&ctx));
    return ctx.found;
}

HWND FindDeepestChildAtPoint(HWND top, POINT screenPt) {
    if (!top) return nullptr;
    struct Ctx {
        POINT pt;
        HWND best = nullptr;
        LONG bestArea = LONG_MAX;
    } ctx{screenPt};
    EnumChildWindows(top, [](HWND child, LPARAM lp) -> BOOL {
        auto* c = reinterpret_cast<Ctx*>(lp);
        if (!IsWindowVisible(child)) return TRUE;
        RECT rc = {};
        if (!GetWindowRect(child, &rc) || !PtInRect(&rc, c->pt)) return TRUE;
        LONG area = (rc.right - rc.left) * (rc.bottom - rc.top);
        if (area > 0 && area <= c->bestArea) {
            c->bestArea = area;
            c->best = child;
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&ctx));
    return ctx.best;
}

bool TryGetUiaElementInfo(POINT pt, std::wstring& outName, std::wstring& outAutoId) {
    outName.clear();
    outAutoId.clear();
    HRESULT coHr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    bool shouldUninit = SUCCEEDED(coHr);

    IUIAutomation* pUia = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_IUIAutomation, reinterpret_cast<void**>(&pUia));
    if (SUCCEEDED(hr) && pUia) {
        IUIAutomationElement* pElem = nullptr;
        if (SUCCEEDED(pUia->ElementFromPoint(pt, &pElem)) && pElem) {
            BSTR bName = nullptr;
            if (SUCCEEDED(pElem->get_CurrentName(&bName)) && bName) {
                outName = bName;
                SysFreeString(bName);
            }
            BSTR bId = nullptr;
            if (SUCCEEDED(pElem->get_CurrentAutomationId(&bId)) && bId) {
                outAutoId = bId;
                SysFreeString(bId);
            }
            pElem->Release();
        }
        pUia->Release();
    }
    if (shouldUninit) CoUninitialize();
    return !outName.empty() || !outAutoId.empty();
}

bool EqualsInsensitive(const std::wstring& a, const wchar_t* b) {
    return _wcsicmp(a.c_str(), b) == 0;
}

bool IsCheckOrRadioButton(HWND hwnd) {
    LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
    LONG_PTR btnType = style & BS_TYPEMASK;
    return btnType == BS_CHECKBOX || btnType == BS_AUTOCHECKBOX ||
           btnType == BS_3STATE || btnType == BS_AUTO3STATE ||
           btnType == BS_RADIOBUTTON || btnType == BS_AUTORADIOBUTTON;
}

std::string VkToKeyToken(DWORD vk) {
    switch (vk) {
    case VK_RETURN: return "{ENTER}";
    case VK_TAB: return "{TAB}";
    case VK_ESCAPE: return "{ESC}";
    case VK_SPACE: return " ";
    case VK_BACK: return "{BACKSPACE}";
    case VK_UP: return "{UP}";
    case VK_DOWN: return "{DOWN}";
    case VK_LEFT: return "{LEFT}";
    case VK_RIGHT: return "{RIGHT}";
    default: break;
    }
    if (vk >= VK_F1 && vk <= VK_F12) {
        return "{F" + std::to_string(vk - VK_F1 + 1) + "}";
    }
    return "";
}

} // namespace

UiRecorder::~UiRecorder() {
    Stop();
}

bool UiRecorder::Start(const WatchedJob* job, StepCallback onStep) {
    Stop();
    if (!job) return false;

    job_ = job;
    onStep_ = std::move(onStep);
    paused_ = false;
    running_ = true;
    lastWaitHwnd_ = nullptr;
    pendingEditHwnd_ = nullptr;
    pendingEditTopHwnd_ = nullptr;
    pendingEditDirty_ = false;

    {
        std::lock_guard<std::mutex> lock(mu_);
        steps_.clear();
    }

    hReadyEvent_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    hookThread_ = std::thread(&UiRecorder::HookThreadProc, this);
    if (hReadyEvent_) {
        WaitForSingleObject(hReadyEvent_, 3000);
        CloseHandle(hReadyEvent_);
        hReadyEvent_ = nullptr;
    }
    return true;
}

void UiRecorder::Pause() {
    paused_ = true;
}

void UiRecorder::Resume() {
    paused_ = false;
}

bool UiRecorder::IsPaused() const {
    return paused_.load();
}

void UiRecorder::Stop() {
    if (!running_.exchange(false)) {
        if (hookThread_.joinable()) hookThread_.join();
        return;
    }

    FlushPendingEdit();

    if (hookThreadId_ != 0) {
        PostThreadMessageW(hookThreadId_, WM_QUIT, 0, 0);
    }
    if (hookThread_.joinable()) {
        hookThread_.join();
    }
    hookThreadId_ = 0;
}

std::vector<RecordedStep> UiRecorder::GetSteps() const {
    std::lock_guard<std::mutex> lock(mu_);
    return steps_;
}

void UiRecorder::RecordStep(RecordedStep step) {
    {
        std::lock_guard<std::mutex> lock(mu_);
        steps_.push_back(step);
    }
    if (onStep_) {
        onStep_(step);
    }
}

void UiRecorder::FlushPendingEdit() {
    if (!pendingEditDirty_ || !pendingEditHwnd_ || !IsWindow(pendingEditHwnd_)) {
        pendingEditDirty_ = false;
        pendingEditHwnd_ = nullptr;
        pendingEditTopHwnd_ = nullptr;
        return;
    }

    if (pendingEditTopHwnd_ && lastWaitHwnd_ != pendingEditTopHwnd_) {
        HandleWindowShown(pendingEditTopHwnd_);
    }

    RecordedStep step;
    step.type = RecordedStep::Type::SetText;
    step.controlId = GetDlgCtrlID(pendingEditHwnd_);
    step.childIndex = GetChildIndexInWindow(pendingEditTopHwnd_, pendingEditHwnd_);
    step.className = WideToUtf8(NormalizeRecordedClassName(GetClassNameSafe(pendingEditHwnd_)));
    step.text = WideToUtf8(GetWindowTextSafe(pendingEditHwnd_));
    LONG_PTR style = GetWindowLongPtrW(pendingEditHwnd_, GWL_STYLE);
    step.isMasked = ((style & ES_PASSWORD) != 0);

    pendingEditDirty_ = false;
    pendingEditHwnd_ = nullptr;
    pendingEditTopHwnd_ = nullptr;
    RecordStep(std::move(step));
}

void UiRecorder::HandleWindowShown(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd) || !IsWindowVisible(hwnd)) return;

    HWND top = GetAncestor(hwnd, GA_ROOT);
    if (!top || top == lastWaitHwnd_) return;

    DWORD pid = 0;
    GetWindowThreadProcessId(top, &pid);
    if (!job_ || !job_->ContainsPid(pid)) return;

    std::wstring title = GetWindowTextSafe(top);
    if (title.empty()) return;

    lastWaitHwnd_ = top;

    RecordedStep step;
    step.type = RecordedStep::Type::WaitWindow;
    step.title = WideToUtf8(title);
    step.className = WideToUtf8(NormalizeRecordedClassName(GetClassNameSafe(top)));
    step.timeoutMs = 30000;
    RecordStep(std::move(step));
}

void UiRecorder::HandleMouseClick(POINT pt, const char* buttonName) {
    if (paused_ || !job_) return;

    HWND hit = WindowFromPoint(pt);
    if (!hit) return;

    HWND top = GetAncestor(hit, GA_ROOT);
    if (!top) return;

    DWORD pid = 0;
    GetWindowThreadProcessId(top, &pid);
    if (!job_->ContainsPid(pid)) return;

    // Resolve deepest child control under pt (handles nested panels / GroupBoxes)
    HWND child = FindDeepestChildAtPoint(top, pt);
    if (!child) {
        POINT clientPt = pt;
        ScreenToClient(top, &clientPt);
        child = RealChildWindowFromPoint(top, clientPt);
    }
    HWND target = (child && child != top) ? child : hit;

    if (target != pendingEditHwnd_) {
        FlushPendingEdit();
    }

    if (top != lastWaitHwnd_) {
        HandleWindowShown(top);
    }

    std::wstring cls = GetClassNameSafe(target);
    int ctrlId = GetDlgCtrlID(target);
    int childIdx = GetChildIndexInWindow(top, target);

    if (EqualsInsensitive(cls, L"Edit")) {
        pendingEditHwnd_ = target;
        pendingEditTopHwnd_ = top;
        return;
    }

    if (EqualsInsensitive(cls, L"Button")) {
        if (IsCheckOrRadioButton(target)) {
            LRESULT cur = SendMessageW(target, BM_GETCHECK, 0, 0);
            // Low-level mouse hook fires before the button processes the click,
            // so a checkbox toggles from its pre-click state.
            LONG_PTR style = GetWindowLongPtrW(target, GWL_STYLE) & BS_TYPEMASK;
            bool nextChecked = (style == BS_RADIOBUTTON || style == BS_AUTORADIOBUTTON)
                                   ? true
                                   : (cur != BST_CHECKED);
            RecordedStep step;
            step.type = RecordedStep::Type::SetCheck;
            step.controlId = ctrlId;
            step.childIndex = childIdx;
            step.className = "Button";
            step.caption = WideToUtf8(GetWindowTextSafe(target));
            step.checked = nextChecked;
            RecordStep(std::move(step));
            return;
        }

        RecordedStep step;
        step.type = RecordedStep::Type::ClickButton;
        step.controlId = ctrlId;
        step.childIndex = childIdx;
        step.className = "Button";
        step.caption = WideToUtf8(GetWindowTextSafe(target));
        step.button = buttonName;
        RecordStep(std::move(step));
        return;
    }

    if (EqualsInsensitive(cls, L"ComboBox") || EqualsInsensitive(cls, L"ListBox")) {
        bool isCombo = EqualsInsensitive(cls, L"ComboBox");
        LRESULT sel = SendMessageW(target, isCombo ? CB_GETCURSEL : LB_GETCURSEL, 0, 0);
        if (sel != CB_ERR) {
            LRESULT len = SendMessageW(target, isCombo ? CB_GETLBTEXTLEN : LB_GETTEXTLEN, static_cast<WPARAM>(sel), 0);
            std::wstring text;
            if (len > 0 && len < 4096) {
                text.resize(static_cast<size_t>(len) + 1, L'\0');
                SendMessageW(target, isCombo ? CB_GETLBTEXT : LB_GETTEXT,
                             static_cast<WPARAM>(sel), reinterpret_cast<LPARAM>(&text[0]));
                text.resize(wcslen(text.c_str()));
            }
            RecordedStep step;
            step.type = RecordedStep::Type::SelectItem;
            step.controlId = ctrlId;
            step.childIndex = childIdx;
            step.className = WideToUtf8(cls);
            step.itemText = WideToUtf8(text);
            step.index = static_cast<int>(sel);
            RecordStep(std::move(step));
            return;
        }
    }

    // Custom / non-standard child control: record resolution-independent controlId + childIndex + caption/UIA
    if (target && target != top && (ctrlId != 0 || childIdx >= 0)) {
        std::wstring cap = GetWindowTextSafe(target);
        std::wstring uiaName, uiaAutoId;
        if (cap.empty()) {
            TryGetUiaElementInfo(pt, uiaName, uiaAutoId);
            cap = uiaName;
        }
        RecordedStep step;
        step.type = RecordedStep::Type::ClickButton;
        step.controlId = ctrlId;
        step.childIndex = childIdx;
        step.className = WideToUtf8(NormalizeRecordedClassName(cls));
        step.caption = WideToUtf8(cap);
        step.itemText = WideToUtf8(uiaAutoId);
        step.button = buttonName;
        RecordStep(std::move(step));
        return;
    }

    // Single-HWND custom painted UI: try UI Automation element at point before falling back to ClickRelative
    {
        std::wstring uiaName, uiaAutoId;
        if (TryGetUiaElementInfo(pt, uiaName, uiaAutoId)) {
            RecordedStep step;
            step.type = RecordedStep::Type::ClickButton;
            step.caption = WideToUtf8(uiaName);
            step.itemText = WideToUtf8(uiaAutoId);
            step.button = buttonName;
            RecordStep(std::move(step));
            return;
        }
    }

    // Fallback for custom-drawn controls: relative coordinates inside top-level window
    RECT rc = {};
    if (GetWindowRect(top, &rc) && (rc.right > rc.left) && (rc.bottom > rc.top)) {
        RecordedStep step;
        step.type = RecordedStep::Type::ClickRelative;
        step.xPercent = static_cast<double>(pt.x - rc.left) / static_cast<double>(rc.right - rc.left);
        step.yPercent = static_cast<double>(pt.y - rc.top) / static_cast<double>(rc.bottom - rc.top);
        step.button = buttonName;
        RecordStep(std::move(step));
    }
}

void UiRecorder::HandleKeyDown(DWORD vkCode, DWORD /*scanCode*/, DWORD flags) {
    if (paused_ || !job_) return;

    HWND fg = GetForegroundWindow();
    if (!fg) return;

    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    if (!job_->ContainsPid(pid)) return;

    DWORD fgTid = GetWindowThreadProcessId(fg, nullptr);
    GUITHREADINFO gti = {};
    gti.cbSize = sizeof(gti);
    HWND focused = nullptr;
    if (GetGUIThreadInfo(fgTid, &gti)) {
        focused = gti.hwndFocus;
    }

    bool altDown = (flags & LLKHF_ALTDOWN) != 0;
    if (focused && EqualsInsensitive(GetClassNameSafe(focused), L"Edit")) {
        if (vkCode == VK_RETURN || vkCode == VK_TAB || altDown) {
            pendingEditHwnd_ = focused;
            pendingEditTopHwnd_ = fg;
            pendingEditDirty_ = true;
            FlushPendingEdit();
            if (altDown) return;
        } else {
            pendingEditHwnd_ = focused;
            pendingEditTopHwnd_ = fg;
            pendingEditDirty_ = true;
            return;
        }
    }

    std::string token = VkToKeyToken(vkCode);
    if (!token.empty()) {
        if (fg != lastWaitHwnd_) {
            HandleWindowShown(fg);
        }
        RecordedStep step;
        step.type = RecordedStep::Type::SendKeys;
        step.keys = token;
        RecordStep(std::move(step));
    }
}

void CALLBACK UiRecorder::WinEventProc(HWINEVENTHOOK, DWORD event, HWND hwnd,
                                       LONG idObject, LONG, DWORD, DWORD) {
    if (!g_activeRecorder || g_activeRecorder->paused_ || idObject != OBJID_WINDOW) return;
    if (event == EVENT_SYSTEM_DIALOGSTART || event == EVENT_OBJECT_SHOW || event == EVENT_OBJECT_FOCUS) {
        g_activeRecorder->HandleWindowShown(hwnd);
    }
}

LRESULT CALLBACK UiRecorder::LowLevelMouseProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode == HC_ACTION && g_activeRecorder) {
        const MSLLHOOKSTRUCT* ms = reinterpret_cast<const MSLLHOOKSTRUCT*>(lParam);
        if (wParam == WM_LBUTTONDOWN) {
            g_activeRecorder->HandleMouseClick(ms->pt, "left");
        } else if (wParam == WM_RBUTTONDOWN) {
            g_activeRecorder->HandleMouseClick(ms->pt, "right");
        }
    }
    return CallNextHookEx(nullptr, nCode, wParam, lParam);
}

LRESULT CALLBACK UiRecorder::LowLevelKeyboardProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode == HC_ACTION && g_activeRecorder && (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN)) {
        const KBDLLHOOKSTRUCT* kb = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lParam);
        g_activeRecorder->HandleKeyDown(kb->vkCode, kb->scanCode, kb->flags);
    }
    return CallNextHookEx(nullptr, nCode, wParam, lParam);
}

void UiRecorder::HookThreadProc() {
    hookThreadId_ = GetCurrentThreadId();
    g_activeRecorder = this;

    HWINEVENTHOOK hWinEvent = SetWinEventHook(
        EVENT_SYSTEM_DIALOGSTART, EVENT_OBJECT_FOCUS,
        nullptr, WinEventProc, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    HHOOK hMouse = SetWindowsHookExW(WH_MOUSE_LL, LowLevelMouseProc, GetModuleHandleW(nullptr), 0);
    HHOOK hKbd = SetWindowsHookExW(WH_KEYBOARD_LL, LowLevelKeyboardProc, GetModuleHandleW(nullptr), 0);

    if (hReadyEvent_) {
        SetEvent(hReadyEvent_);
    }

    MSG msg = {};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (hKbd) UnhookWindowsHookEx(hKbd);
    if (hMouse) UnhookWindowsHookEx(hMouse);
    if (hWinEvent) UnhookWinEvent(hWinEvent);
    g_activeRecorder = nullptr;
}
