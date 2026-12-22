#include "playback_file.h"
#include "process_watch.h"
#include "ui_recorder.h"
#include "ui_replayer.h"

#include <windows.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#define TEST_CHECK(cond) \
    do { if (!(cond)) { std::cerr << "TEST_CHECK failed at line " << __LINE__ << ": " << #cond << "\n"; std::exit(1); } } while (0)

namespace fs = std::filesystem;

namespace {

constexpr int IDC_MOCK_EDIT = 1001;
constexpr int IDC_MOCK_CHECK = 1002;
constexpr int IDC_MOCK_COMBO = 1003;
constexpr int IDC_MOCK_FINISH = 1004;

struct MockState {
    std::wstring outFile;
    HWND hEdit = nullptr;
    HWND hCheck = nullptr;
    HWND hCombo = nullptr;
};

LRESULT CALLBACK MockWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    MockState* st = reinterpret_cast<MockState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
    case WM_CREATE: {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        st = reinterpret_cast<MockState*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));

        st->hEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                    WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                                    16, 16, 260, 24, hwnd,
                                    reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_MOCK_EDIT)),
                                    cs->hInstance, nullptr);
        st->hCheck = CreateWindowExW(0, L"BUTTON", L"Create Shortcut",
                                     WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
                                     16, 50, 200, 22, hwnd,
                                     reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_MOCK_CHECK)),
                                     cs->hInstance, nullptr);
        st->hCombo = CreateWindowExW(0, L"COMBOBOX", L"",
                                     WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST,
                                     16, 80, 180, 120, hwnd,
                                     reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_MOCK_COMBO)),
                                     cs->hInstance, nullptr);
        SendMessageW(st->hCombo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Typical"));
        SendMessageW(st->hCombo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Custom"));
        SendMessageW(st->hCombo, CB_SETCURSEL, 0, 0);

        CreateWindowExW(0, L"BUTTON", L"&Finish",
                        WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON,
                        196, 120, 80, 26, hwnd,
                        reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_MOCK_FINISH)),
                        cs->hInstance, nullptr);
        return 0;
    }
    case WM_COMMAND:
        if (LOWORD(wParam) == IDC_MOCK_FINISH && st) {
            wchar_t editBuf[256] = {};
            GetWindowTextW(st->hEdit, editBuf, 256);
            BOOL checked = (SendMessageW(st->hCheck, BM_GETCHECK, 0, 0) == BST_CHECKED);
            LRESULT sel = SendMessageW(st->hCombo, CB_GETCURSEL, 0, 0);
            wchar_t comboBuf[128] = {};
            if (sel != CB_ERR) {
                SendMessageW(st->hCombo, CB_GETLBTEXT, static_cast<WPARAM>(sel), reinterpret_cast<LPARAM>(comboBuf));
            }

            std::ofstream out(st->outFile.c_str(), std::ios::binary | std::ios::trunc);
            auto toUtf8 = [](const std::wstring& w) {
                if (w.empty()) return std::string();
                int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
                std::string s(static_cast<size_t>(n), '\0');
                WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), &s[0], n, nullptr, nullptr);
                return s;
            };
            out << toUtf8(editBuf) << "|" << (checked ? "1" : "0") << "|" << toUtf8(comboBuf);
            out.close();
            DestroyWindow(hwnd);
            return 0;
        }
        break;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

int RunMockInstaller(const std::wstring& outFile) {
    HINSTANCE hInst = GetModuleHandleW(nullptr);
    WNDCLASSW wc = {};
    wc.lpfnWndProc = MockWndProc;
    wc.hInstance = hInst;
    wc.lpszClassName = L"WIN161234OtvdmMockSetupClass";
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    RegisterClassW(&wc);

    MockState st;
    st.outFile = outFile;
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"Mock Win16 Setup",
                                WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                                CW_USEDEFAULT, CW_USEDEFAULT, 320, 200,
                                nullptr, nullptr, hInst, &st);
    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);

    MSG msg = {};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        const std::string prefix = "--mock-installer=";
        if (arg.rfind(prefix, 0) == 0) {
            std::string p = arg.substr(prefix.size());
            int n = MultiByteToWideChar(CP_UTF8, 0, p.c_str(), static_cast<int>(p.size()), nullptr, 0);
            std::wstring wp(static_cast<size_t>(n), L'\0');
            MultiByteToWideChar(CP_UTF8, 0, p.c_str(), static_cast<int>(p.size()), &wp[0], n);
            return RunMockInstaller(wp);
        }
    }

    wchar_t selfPath[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, selfPath, MAX_PATH);

    wchar_t tempBase[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, tempBase);
    fs::path outFile = fs::path(tempBase) / (L"otvdm-p3-mock-" + std::to_wstring(GetCurrentProcessId()) + L".txt");
    std::error_code ec;
    fs::remove(outFile, ec);

    WatchedJob job;
    std::wstring err;
    TEST_CHECK(job.Launch(selfPath, L"--mock-installer=\"" + outFile.wstring() + L"\"", L"", err));

    // Verify UiRecorder lifecycle doesn't interfere
    UiRecorder recorder;
    TEST_CHECK(recorder.Start(&job));
    recorder.Pause();
    TEST_CHECK(recorder.IsPaused());
    recorder.Resume();
    TEST_CHECK(!recorder.IsPaused());

    std::vector<RecordedStep> preSteps;
    RecordedStep s1;
    s1.type = RecordedStep::Type::WaitWindow;
    s1.title = "Mock Win16 Setup";
    s1.className = "WIN16ABCDOtvdmMockSetupClass"; // Different 4-hex hModule prefix
    s1.timeoutMs = 10000;
    preSteps.push_back(s1);

    RecordedStep s2;
    s2.type = RecordedStep::Type::SetText;
    s2.controlId = IDC_MOCK_EDIT;
    s2.className = "Edit";
    s2.text = "C:\\MYAPP16";
    preSteps.push_back(s2);

    UiReplayer replayer;
    TEST_CHECK(replayer.Replay(job, preSteps, err));

    // Verify cross-process Edit text can be read via WM_GETTEXT / SendMessageTimeoutW
    HWND mockTop = FindWindowW(L"WIN161234OtvdmMockSetupClass", L"Mock Win16 Setup");
    TEST_CHECK(mockTop != nullptr);
    HWND mockEdit = GetDlgItem(mockTop, IDC_MOCK_EDIT);
    TEST_CHECK(mockEdit != nullptr);
    DWORD_PTR editLen = 0;
    TEST_CHECK(SendMessageTimeoutW(mockEdit, WM_GETTEXTLENGTH, 0, 0, SMTO_ABORTIFHUNG, 200, &editLen));
    TEST_CHECK(editLen == 10);
    std::wstring editBuf(static_cast<size_t>(editLen) + 1, L'\0');
    DWORD_PTR editCopied = 0;
    TEST_CHECK(SendMessageTimeoutW(mockEdit, WM_GETTEXT, static_cast<WPARAM>(editLen + 1),
                                   reinterpret_cast<LPARAM>(&editBuf[0]), SMTO_ABORTIFHUNG, 200, &editCopied));
    TEST_CHECK(std::wstring(editBuf.c_str()) == L"C:\\MYAPP16");

    std::vector<RecordedStep> finishSteps;
    finishSteps.push_back(s1);

    RecordedStep s3;
    s3.type = RecordedStep::Type::SetCheck;
    s3.controlId = IDC_MOCK_CHECK;
    s3.className = "Button";
    s3.caption = "Create Shortcut";
    s3.checked = true;
    finishSteps.push_back(s3);

    RecordedStep s4;
    s4.type = RecordedStep::Type::SelectItem;
    s4.controlId = IDC_MOCK_COMBO;
    s4.className = "ComboBox";
    s4.itemText = "Custom";
    finishSteps.push_back(s4);

    RecordedStep s5;
    s5.type = RecordedStep::Type::ClickButton;
    s5.controlId = 0;
    s5.childIndex = 3;
    s5.className = "Button";
    s5.caption = "";
    finishSteps.push_back(s5);

    TEST_CHECK(replayer.Replay(job, finishSteps, err));
    TEST_CHECK(job.WaitForAllExit(10000));
    recorder.Stop();

    TEST_CHECK(fs::exists(outFile));
    std::ifstream in(outFile.c_str(), std::ios::binary);
    std::ostringstream ss;
    ss << in.rdbuf();
    in.close();
    fs::remove(outFile, ec);

    TEST_CHECK(ss.str() == "C:\\MYAPP16|1|Custom");
    std::cout << "All Phase 3 tests passed!\n";
    return 0;
}
