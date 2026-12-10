#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shlobj.h>
#include <objbase.h>

#include <atomic>
#include <cwchar>
#include <cwctype>
#include <new>

// {7E5A9B21-4C3D-4F8A-9B12-16B1707D0002}
static const CLSID CLSID_OtvdmOverlay16 = {
    0x7e5a9b21, 0x4c3d, 0x4f8a, {0x9b, 0x12, 0x16, 0xb1, 0x70, 0x7d, 0x00, 0x02}
};

static HINSTANCE g_hInst = nullptr;
static std::atomic<LONG> g_lockCount{0};

static bool HasExeExtension(const wchar_t* path) {
    if (!path) return false;
    size_t len = wcslen(path);
    if (len < 4) return false;
    return _wcsicmp(path + len - 4, L".exe") == 0;
}

static bool Is16BitNeExe(const wchar_t* path) {
    if (!HasExeExtension(path)) return false;
    HANDLE hFile = CreateFileW(path, GENERIC_READ,
                               FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                               nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return false;

    LARGE_INTEGER fileSize = {};
    if (!GetFileSizeEx(hFile, &fileSize) ||
        fileSize.QuadPart < static_cast<LONGLONG>(sizeof(IMAGE_DOS_HEADER))) {
        CloseHandle(hFile);
        return false;
    }

    IMAGE_DOS_HEADER dos = {};
    DWORD read = 0;
    if (!ReadFile(hFile, &dos, sizeof(dos), &read, nullptr) || read != sizeof(dos)) {
        CloseHandle(hFile);
        return false;
    }
    if (dos.e_magic != IMAGE_DOS_SIGNATURE) {
        CloseHandle(hFile);
        return false;
    }
    if (dos.e_lfanew < static_cast<LONG>(sizeof(IMAGE_DOS_HEADER)) ||
        static_cast<LONGLONG>(dos.e_lfanew) + 4 > fileSize.QuadPart) {
        CloseHandle(hFile);
        return false;
    }

    LARGE_INTEGER off = {};
    off.QuadPart = dos.e_lfanew;
    if (!SetFilePointerEx(hFile, off, nullptr, FILE_BEGIN)) {
        CloseHandle(hFile);
        return false;
    }

    DWORD sig = 0;
    if (!ReadFile(hFile, &sig, sizeof(sig), &read, nullptr) || read != sizeof(sig)) {
        CloseHandle(hFile);
        return false;
    }
    CloseHandle(hFile);

    if (sig == IMAGE_NT_SIGNATURE) return false;
    return (sig & 0xFFFFu) == IMAGE_OS2_SIGNATURE;
}

class OtvdmOverlayHandler final : public IShellIconOverlayIdentifier {
public:
    OtvdmOverlayHandler() { ++g_lockCount; }
    ~OtvdmOverlayHandler() { --g_lockCount; }

    IFACEMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        *ppv = nullptr;
        if (riid == IID_IUnknown || riid == IID_IShellIconOverlayIdentifier) {
            *ppv = static_cast<IShellIconOverlayIdentifier*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }

    IFACEMETHODIMP_(ULONG) AddRef() override {
        return static_cast<ULONG>(++m_ref);
    }

    IFACEMETHODIMP_(ULONG) Release() override {
        LONG r = --m_ref;
        if (r == 0) delete this;
        return static_cast<ULONG>(r);
    }

    IFACEMETHODIMP IsMemberOf(LPCWSTR pwszPath, DWORD dwAttrib) override {
        if (dwAttrib & FILE_ATTRIBUTE_DIRECTORY) return S_FALSE;
        return Is16BitNeExe(pwszPath) ? S_OK : S_FALSE;
    }

    IFACEMETHODIMP GetOverlayInfo(LPWSTR pwszIconFile, int cchMax, int* pIndex, DWORD* pdwFlags) override {
        if (!pwszIconFile || !pIndex || !pdwFlags || cchMax <= 0) return E_INVALIDARG;
        DWORD len = GetModuleFileNameW(g_hInst, pwszIconFile, static_cast<DWORD>(cchMax));
        if (len == 0 || len >= static_cast<DWORD>(cchMax)) return E_FAIL;
        *pIndex = 0;
        *pdwFlags = ISIOI_ICONFILE | ISIOI_ICONINDEX;
        return S_OK;
    }

    IFACEMETHODIMP GetPriority(int* pPriority) override {
        if (!pPriority) return E_POINTER;
        *pPriority = 0;
        return S_OK;
    }

private:
    std::atomic<LONG> m_ref{1};
};

class OtvdmOverlayFactory final : public IClassFactory {
public:
    OtvdmOverlayFactory() { ++g_lockCount; }
    ~OtvdmOverlayFactory() { --g_lockCount; }

    IFACEMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        *ppv = nullptr;
        if (riid == IID_IUnknown || riid == IID_IClassFactory) {
            *ppv = static_cast<IClassFactory*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }

    IFACEMETHODIMP_(ULONG) AddRef() override {
        return static_cast<ULONG>(++m_ref);
    }

    IFACEMETHODIMP_(ULONG) Release() override {
        LONG r = --m_ref;
        if (r == 0) delete this;
        return static_cast<ULONG>(r);
    }

    IFACEMETHODIMP CreateInstance(IUnknown* pUnkOuter, REFIID riid, void** ppv) override {
        if (pUnkOuter) return CLASS_E_NOAGGREGATION;
        auto* obj = new (std::nothrow) OtvdmOverlayHandler();
        if (!obj) return E_OUTOFMEMORY;
        HRESULT hr = obj->QueryInterface(riid, ppv);
        obj->Release();
        return hr;
    }

    IFACEMETHODIMP LockServer(BOOL fLock) override {
        if (fLock) ++g_lockCount;
        else --g_lockCount;
        return S_OK;
    }

private:
    std::atomic<LONG> m_ref{1};
};

BOOL APIENTRY DllMain(HINSTANCE hInst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_hInst = hInst;
        DisableThreadLibraryCalls(hInst);
    }
    return TRUE;
}

STDAPI DllCanUnloadNow() {
    return g_lockCount.load() == 0 ? S_OK : S_FALSE;
}

STDAPI DllGetClassObject(REFCLSID rclsid, REFIID riid, void** ppv) {
    if (!ppv) return E_POINTER;
    *ppv = nullptr;
    if (rclsid != CLSID_OtvdmOverlay16) return CLASS_E_CLASSNOTAVAILABLE;
    auto* factory = new (std::nothrow) OtvdmOverlayFactory();
    if (!factory) return E_OUTOFMEMORY;
    HRESULT hr = factory->QueryInterface(riid, ppv);
    factory->Release();
    return hr;
}
