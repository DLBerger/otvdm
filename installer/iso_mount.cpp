#include "iso_mount.h"
#include "constants.h"

#include <windows.h>
#include <initguid.h>
#include <virtdisk.h>
#include <winioctl.h>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <vector>

#pragma comment(lib, "virtdisk.lib")

namespace fs = std::filesystem;

namespace {

std::string TrimA(const std::string& s) {
    size_t start = 0;
    while (start < s.size() && (s[start] == ' ' || s[start] == '\t' || s[start] == '\r' || s[start] == '\n')) {
        ++start;
    }
    size_t end = s.size();
    while (end > start && (s[end - 1] == ' ' || s[end - 1] == '\t' || s[end - 1] == '\r' || s[end - 1] == '\n')) {
        --end;
    }
    return s.substr(start, end - start);
}

std::string ToLowerA(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::wstring Utf8OrAnsiToWide(const std::string& s) {
    if (s.empty()) return L"";
    int len = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    UINT cp = CP_UTF8;
    if (len <= 0) {
        cp = CP_ACP;
        len = MultiByteToWideChar(cp, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    }
    if (len <= 0) return L"";
    std::wstring w(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(cp, 0, s.c_str(), static_cast<int>(s.size()), &w[0], len);
    return w;
}

void SplitCommandAndArgs(const std::string& raw, std::wstring& outExe, std::wstring& outArgs) {
    std::string t = TrimA(raw);
    if (t.empty()) return;

    std::string exePart;
    std::string argsPart;
    if (t.front() == '"') {
        size_t close = t.find('"', 1);
        if (close != std::string::npos) {
            exePart = t.substr(1, close - 1);
            argsPart = TrimA(t.substr(close + 1));
        } else {
            exePart = t.substr(1);
        }
    } else {
        size_t space = t.find_first_of(" \t");
        if (space != std::string::npos) {
            exePart = t.substr(0, space);
            argsPart = TrimA(t.substr(space + 1));
        } else {
            exePart = t;
        }
    }

    outExe = Utf8OrAnsiToWide(exePart);
    outArgs = Utf8OrAnsiToWide(argsPart);
}

bool RunHiddenProcess(const std::wstring& cmdLine, DWORD& exitCodeOut, std::wstring* stdOut = nullptr) {
    HANDLE hReadPipe = nullptr;
    HANDLE hWritePipe = nullptr;
    SECURITY_ATTRIBUTES sa = {sizeof(sa), nullptr, TRUE};
    if (stdOut) {
        CreatePipe(&hReadPipe, &hWritePipe, &sa, 0);
        SetHandleInformation(hReadPipe, HANDLE_FLAG_INHERIT, 0);
    }

    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    if (stdOut && hWritePipe) {
        si.dwFlags |= STARTF_USESTDHANDLES;
        si.hStdOutput = hWritePipe;
        si.hStdError = hWritePipe;
    }

    PROCESS_INFORMATION pi = {};
    std::vector<wchar_t> mutableCmd(cmdLine.begin(), cmdLine.end());
    mutableCmd.push_back(L'\0');

    BOOL created = CreateProcessW(nullptr, mutableCmd.data(), nullptr, nullptr,
                                  stdOut ? TRUE : FALSE, CREATE_NO_WINDOW,
                                  nullptr, nullptr, &si, &pi);
    if (hWritePipe) CloseHandle(hWritePipe);

    if (!created) {
        if (hReadPipe) CloseHandle(hReadPipe);
        return false;
    }

    if (stdOut && hReadPipe) {
        std::string bytes;
        char buf[1024];
        DWORD readBytes = 0;
        while (ReadFile(hReadPipe, buf, sizeof(buf), &readBytes, nullptr) && readBytes > 0) {
            bytes.append(buf, readBytes);
        }
        *stdOut = Utf8OrAnsiToWide(bytes);
        CloseHandle(hReadPipe);
    }

    WaitForSingleObject(pi.hProcess, INFINITE);
    GetExitCodeProcess(pi.hProcess, &exitCodeOut);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

bool GetStorageDeviceNumber(const std::wstring& devicePath, STORAGE_DEVICE_NUMBER& outNum) {
    HANDLE hDev = CreateFileW(devicePath.c_str(), FILE_READ_ATTRIBUTES,
                              FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                              OPEN_EXISTING, 0, nullptr);
    if (hDev == INVALID_HANDLE_VALUE) return false;
    DWORD returned = 0;
    BOOL ok = DeviceIoControl(hDev, IOCTL_STORAGE_GET_DEVICE_NUMBER, nullptr, 0,
                              &outNum, sizeof(outNum), &returned, nullptr);
    CloseHandle(hDev);
    return ok != FALSE;
}

std::wstring FindDriveLetterForPhysicalPath(const std::wstring& physicalPath) {
    STORAGE_DEVICE_NUMBER targetNum = {};
    if (!GetStorageDeviceNumber(physicalPath, targetNum)) {
        return L"";
    }

    wchar_t drives[512] = {};
    DWORD len = GetLogicalDriveStringsW(511, drives);
    for (DWORD i = 0; i < len;) {
        std::wstring root(&drives[i]);
        i += static_cast<DWORD>(root.size()) + 1;

        if (GetDriveTypeW(root.c_str()) != DRIVE_CDROM) continue;
        std::wstring volumePath = L"\\\\.\\" + root.substr(0, 2); // e.g. \\.\E:
        STORAGE_DEVICE_NUMBER volNum = {};
        if (GetStorageDeviceNumber(volumePath, volNum) &&
            volNum.DeviceType == targetNum.DeviceType &&
            volNum.DeviceNumber == targetNum.DeviceNumber) {
            return root;
        }
    }
    return L"";
}

struct IsoGeometry {
    uint64_t stride = 2048;
    uint64_t dataOffset = 0;
    uint32_t logicalBlockSize = 2048;
    uint64_t pvdFileOffset = 16ULL * 2048ULL;
};

uint16_t ReadLe16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

uint32_t ReadLe32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

bool ReadRawAtOffset(std::ifstream& f, uint64_t offset, void* out, size_t len) {
    f.clear();
    f.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
    if (!f) return false;
    f.read(reinterpret_cast<char*>(out), static_cast<std::streamsize>(len));
    return static_cast<size_t>(f.gcount()) == len;
}

bool ReadIsoSector(std::ifstream& f, const IsoGeometry& geom, uint32_t lba, uint8_t out[2048]) {
    uint64_t pos = static_cast<uint64_t>(lba) * geom.stride + geom.dataOffset;
    return ReadRawAtOffset(f, pos, out, 2048);
}

bool ReadLogicalData(std::ifstream& f, const IsoGeometry& geom, uint32_t lba, uint32_t byteCount, uint8_t* out) {
    if (geom.stride == 2048 || geom.stride == 1024 || geom.stride == 512) {
        if (geom.dataOffset == 0) {
            uint64_t pos = static_cast<uint64_t>(lba) * geom.logicalBlockSize;
            return ReadRawAtOffset(f, pos, out, byteCount);
        }
    }
    // Raw CD sector (2352 / 2336 / 2448): 2048 bytes of user data per physical sector
    uint64_t byteStart = static_cast<uint64_t>(lba) * geom.logicalBlockSize;
    uint32_t copied = 0;
    uint8_t secBuf[2048] = {};
    while (copied < byteCount) {
        uint64_t curByte = byteStart + copied;
        uint32_t physSec = static_cast<uint32_t>(curByte / 2048ULL);
        uint32_t intra = static_cast<uint32_t>(curByte % 2048ULL);
        if (!ReadIsoSector(f, geom, physSec, secBuf)) return false;
        uint32_t avail = 2048U - intra;
        uint32_t take = (byteCount - copied < avail) ? (byteCount - copied) : avail;
        std::memcpy(out + copied, secBuf + intra, take);
        copied += take;
    }
    return true;
}

bool DetectIsoGeometry(std::ifstream& f, IsoGeometry& outGeom) {
    struct Cand { uint64_t stride; uint64_t dataOffset; uint64_t pvdOffset; };
    const Cand candidates[] = {
        {2048, 0,  16ULL * 2048ULL},
        {1024, 0,  16ULL * 1024ULL},
        {512,  0,  16ULL * 512ULL},
        {2352, 16, 16ULL * 2352ULL + 16ULL},
        {2352, 24, 16ULL * 2352ULL + 24ULL},
        {2336, 8,  16ULL * 2336ULL + 8ULL},
        {2448, 16, 16ULL * 2448ULL + 16ULL},
    };
    uint8_t hdr[256] = {};
    for (const auto& cand : candidates) {
        if (ReadRawAtOffset(f, cand.pvdOffset, hdr, sizeof(hdr)) &&
            std::memcmp(hdr + 1, "CD001", 5) == 0) {
            uint16_t lbs = ReadLe16(hdr + 128);
            if (lbs != 512 && lbs != 1024 && lbs != 2048) {
                lbs = static_cast<uint16_t>(cand.stride == 2352 || cand.stride == 2336 || cand.stride == 2448 ? 2048 : cand.stride);
            }
            outGeom.stride = cand.stride;
            outGeom.dataOffset = cand.dataOffset;
            outGeom.logicalBlockSize = lbs;
            outGeom.pvdFileOffset = cand.pvdOffset;
            return true;
        }
    }
    return false;
}

bool IsJolietEscape(const uint8_t* esc) {
    // Joliet UCS-2 Level 1/2/3: %/@, %/C, %/E
    for (int i = 0; i <= 29; ++i) {
        if (esc[i] == 0x25 && esc[i + 1] == 0x2F &&
            (esc[i + 2] == 0x40 || esc[i + 2] == 0x43 || esc[i + 2] == 0x45)) {
            return true;
        }
    }
    return false;
}

std::wstring DecodeIsoName(const uint8_t* nameBytes, uint8_t nameLen, bool joliet) {
    std::wstring name;
    if (joliet) {
        for (uint8_t i = 0; i + 1 < nameLen; i += 2) {
            wchar_t ch = static_cast<wchar_t>((static_cast<uint16_t>(nameBytes[i]) << 8) | nameBytes[i + 1]);
            if (ch == L'\0') break;
            name.push_back(ch);
        }
    } else {
        for (uint8_t i = 0; i < nameLen; ++i) {
            if (nameBytes[i] == 0) break;
            name.push_back(static_cast<wchar_t>(nameBytes[i]));
        }
    }
    // Strip ISO9660 ";1" version suffix
    size_t semi = name.rfind(L';');
    if (semi != std::wstring::npos) {
        name.resize(semi);
    }
    while (!name.empty() && name.back() == L'.') {
        name.pop_back();
    }
    return name;
}

struct IsoExtractProgress {
    uint64_t totalBytes = 0;
    uint64_t writtenBytes = 0;
    int lastDecile = -1;
    IsoProgressCallback cb;

    void Report(uint64_t delta) {
        writtenBytes += delta;
        if (!cb || totalBytes == 0) return;
        int pct = static_cast<int>((writtenBytes * 100ULL) / totalBytes);
        if (pct > 100) pct = 100;
        if (pct > lastDecile) {
            lastDecile = pct;
            cb(pct);
        }
    }
};

uint64_t CountIsoDirectoryBytes(std::ifstream& f,
                                const IsoGeometry& geom,
                                uint32_t dirLba,
                                uint32_t dirSize,
                                bool joliet,
                                int depth) {
    if (depth > 64) return 0;
    uint32_t lbs = geom.logicalBlockSize ? geom.logicalBlockSize : 2048;
    uint32_t paddedSize = ((dirSize + lbs - 1) / lbs) * lbs;
    std::vector<uint8_t> dirBuf(paddedSize);
    if (!ReadLogicalData(f, geom, dirLba, paddedSize, dirBuf.data())) return 0;

    uint64_t total = 0;
    size_t offset = 0;
    while (offset < dirBuf.size()) {
        uint8_t recLen = dirBuf[offset];
        if (recLen == 0) {
            offset = ((offset / lbs) + 1) * lbs;
            continue;
        }
        if (offset + recLen > dirBuf.size() || recLen < 34) break;
        const uint8_t* rec = dirBuf.data() + offset;
        offset += recLen;
        uint32_t extentLba = ReadLe32(rec + 2);
        uint32_t dataLen = ReadLe32(rec + 10);
        uint8_t flags = rec[25];
        uint8_t nameLen = rec[32];
        if (33 + nameLen > recLen) continue;
        const uint8_t* nameBytes = rec + 33;
        if (nameLen == 1 && (nameBytes[0] == 0x00 || nameBytes[0] == 0x01)) continue;
        std::wstring entryName = DecodeIsoName(nameBytes, nameLen, joliet);
        if (entryName.empty() || entryName == L"." || entryName == L"..") continue;
        if (flags & 0x02) {
            total += CountIsoDirectoryBytes(f, geom, extentLba, dataLen, joliet, depth + 1);
        } else {
            total += dataLen;
        }
    }
    return total;
}

bool ExtractIsoDirectory(std::ifstream& f,
                         const IsoGeometry& geom,
                         uint32_t dirLba,
                         uint32_t dirSize,
                         bool joliet,
                         const fs::path& destDir,
                         int depth,
                         IsoExtractProgress& prog,
                         std::wstring& errorOut) {
    if (depth > 64) {
        errorOut = L"ISO directory nesting too deep.";
        return false;
    }

    std::error_code ec;
    fs::create_directories(destDir, ec);
    if (ec) {
        errorOut = L"Failed to create directory: " + destDir.wstring();
        return false;
    }

    uint32_t lbs = geom.logicalBlockSize ? geom.logicalBlockSize : 2048;
    uint32_t paddedSize = ((dirSize + lbs - 1) / lbs) * lbs;
    std::vector<uint8_t> dirBuf(paddedSize);
    if (!ReadLogicalData(f, geom, dirLba, paddedSize, dirBuf.data())) {
        errorOut = L"Failed to read ISO directory extent.";
        return false;
    }

    size_t offset = 0;
    while (offset < dirBuf.size()) {
        uint8_t recLen = dirBuf[offset];
        if (recLen == 0) {
            // Advance to next logical block boundary
            size_t nextSec = ((offset / lbs) + 1) * lbs;
            offset = nextSec;
            continue;
        }
        if (offset + recLen > dirBuf.size() || recLen < 34) {
            break;
        }

        const uint8_t* rec = dirBuf.data() + offset;
        offset += recLen;

        uint32_t extentLba = ReadLe32(rec + 2);
        uint32_t dataLen = ReadLe32(rec + 10);
        uint8_t flags = rec[25];
        uint8_t nameLen = rec[32];
        if (33 + nameLen > recLen) continue;

        const uint8_t* nameBytes = rec + 33;
        // Skip '.' (0x00) and '..' (0x01)
        if (nameLen == 1 && (nameBytes[0] == 0x00 || nameBytes[0] == 0x01)) {
            continue;
        }

        std::wstring entryName = DecodeIsoName(nameBytes, nameLen, joliet);
        if (entryName.empty() || entryName == L"." || entryName == L"..") continue;

        fs::path targetPath = destDir / entryName;
        if (flags & 0x02) {
            if (!ExtractIsoDirectory(f, geom, extentLba, dataLen, joliet, targetPath, depth + 1, prog, errorOut)) {
                return false;
            }
        } else {
            std::ofstream out(targetPath.c_str(), std::ios::binary | std::ios::trunc);
            if (!out) {
                errorOut = L"Failed to create extracted file: " + targetPath.wstring();
                return false;
            }
            uint32_t remaining = dataLen;
            uint32_t curLba = extentLba;
            std::vector<uint8_t> blkBuf(lbs);
            while (remaining > 0) {
                if (!ReadLogicalData(f, geom, curLba++, lbs, blkBuf.data())) {
                    errorOut = L"Failed to read ISO file data for: " + targetPath.wstring();
                    return false;
                }
                uint32_t toWrite = (remaining < lbs) ? remaining : lbs;
                out.write(reinterpret_cast<const char*>(blkBuf.data()), toWrite);
                if (!out.good()) {
                    errorOut = L"Failed writing extracted file: " + targetPath.wstring();
                    return false;
                }
                remaining -= toWrite;
                prog.Report(toWrite);
            }
        }
    }
    return true;
}

} // namespace

AutorunCommand ParseAutorunInfContent(const std::string& content) {
    AutorunCommand cmd;
    std::istringstream iss(content);
    std::string line;
    bool inAutorun = false;
    std::string openVal;
    std::string shellExecVal;

    while (std::getline(iss, line)) {
        std::string t = TrimA(line);
        if (t.empty() || t[0] == ';' || t[0] == '#') continue;

        if (t.front() == '[' && t.back() == ']') {
            std::string sec = ToLowerA(TrimA(t.substr(1, t.size() - 2)));
            inAutorun = (sec == "autorun");
            continue;
        }
        if (!inAutorun) continue;

        size_t eq = t.find('=');
        if (eq == std::string::npos || eq == 0) continue;
        std::string key = ToLowerA(TrimA(t.substr(0, eq)));
        std::string val = TrimA(t.substr(eq + 1));

        if (key == "open" && openVal.empty()) {
            openVal = val;
        } else if (key == "shellexecute" && shellExecVal.empty()) {
            shellExecVal = val;
        }
    }

    const std::string& chosen = !openVal.empty() ? openVal : shellExecVal;
    if (!chosen.empty()) {
        SplitCommandAndArgs(chosen, cmd.exeRelativePath, cmd.arguments);
        cmd.found = !cmd.exeRelativePath.empty();
    }
    return cmd;
}

AutorunCommand DetectInstallerInDirectory(const std::wstring& rootDir) {
    AutorunCommand cmd;
    fs::path root(rootDir);

    // 1. Check AUTORUN.INF (case-insensitive on NTFS/CDFS)
    fs::path autorunPath = root / otvdm_const::kAutorunInf;
    if (fs::exists(autorunPath)) {
        std::ifstream f(autorunPath.c_str(), std::ios::binary);
        if (f) {
            std::ostringstream ss;
            ss << f.rdbuf();
            cmd = ParseAutorunInfContent(ss.str());
            if (cmd.found) return cmd;
        }
    }

    // 2. Fallback to SETUP.EXE or INSTALL.EXE
    const wchar_t* candidates[] = {
        otvdm_const::kSetupFallbackExe,
        otvdm_const::kInstallFallbackExe,
        otvdm_const::kSubSetupExe
    };
    for (const wchar_t* cand : candidates) {
        if (fs::exists(root / cand)) {
            cmd.found = true;
            cmd.exeRelativePath = cand;
            return cmd;
        }
    }
    return cmd;
}

bool MountIsoImage(const std::wstring& isoPath, MountedIso& outMount, std::wstring& errorOut) {
    outMount = MountedIso{};
    outMount.isoPath = isoPath;

    if (!fs::exists(isoPath)) {
        errorOut = L"ISO file not found: " + isoPath;
        return false;
    }

    // Primary: native virtdisk.dll
    VIRTUAL_STORAGE_TYPE vst = {};
    vst.DeviceId = VIRTUAL_STORAGE_TYPE_DEVICE_ISO;
    vst.VendorId = VIRTUAL_STORAGE_TYPE_VENDOR_MICROSOFT;

    HANDLE hVhd = INVALID_HANDLE_VALUE;
    DWORD status = OpenVirtualDisk(&vst, isoPath.c_str(),
                                   VIRTUAL_DISK_ACCESS_ATTACH_RO | VIRTUAL_DISK_ACCESS_GET_INFO,
                                   OPEN_VIRTUAL_DISK_FLAG_NONE, nullptr, &hVhd);
    if (status == ERROR_SUCCESS && hVhd != INVALID_HANDLE_VALUE) {
        status = AttachVirtualDisk(hVhd, nullptr, ATTACH_VIRTUAL_DISK_FLAG_READ_ONLY, 0, nullptr, nullptr);
        if (status == ERROR_SUCCESS) {
            wchar_t physPath[MAX_PATH] = {};
            ULONG physSize = MAX_PATH;
            if (GetVirtualDiskPhysicalPath(hVhd, &physSize, physPath) == ERROR_SUCCESS) {
                // Brief retry loop while Windows assigns the drive letter
                for (int attempt = 0; attempt < 15; ++attempt) {
                    std::wstring drive = FindDriveLetterForPhysicalPath(physPath);
                    if (!drive.empty()) {
                        outMount.mounted = true;
                        outMount.driveRoot = drive;
                        outMount.vhdHandle = hVhd;
                        return true;
                    }
                    Sleep(200);
                }
            }
            DetachVirtualDisk(hVhd, DETACH_VIRTUAL_DISK_FLAG_NONE, 0);
        }
        CloseHandle(hVhd);
    }

    // Fallback: PowerShell Mount-DiskImage
    DWORD exitCode = 1;
    std::wstring psOutput;
    std::wstring psCmd =
        L"powershell.exe -NoProfile -ExecutionPolicy Bypass -Command \""
        L"$img = Mount-DiskImage -ImagePath '" + isoPath + L"' -PassThru; "
        L"($img | Get-Volume).DriveLetter\"";
    if (RunHiddenProcess(psCmd, exitCode, &psOutput) && exitCode == 0) {
        for (wchar_t ch : psOutput) {
            if (iswalpha(ch)) {
                outMount.mounted = true;
                outMount.usedPowerShell = true;
                outMount.driveRoot = std::wstring(1, static_cast<wchar_t>(towupper(ch))) + L":\\";
                return true;
            }
        }
    }

    errorOut = L"Failed to mount ISO image (Windows virtual disc driver could not attach it). "
               L"Try switching ISO mode to Copy/Extract.";
    return false;
}

void UnmountIsoImage(MountedIso& mount) {
    if (!mount.mounted) return;

    if (mount.usedPowerShell) {
        DWORD exitCode = 0;
        std::wstring psCmd =
            L"powershell.exe -NoProfile -ExecutionPolicy Bypass -Command \""
            L"Dismount-DiskImage -ImagePath '" + mount.isoPath + L"'\"";
        RunHiddenProcess(psCmd, exitCode);
    } else if (mount.vhdHandle) {
        HANDLE hVhd = static_cast<HANDLE>(mount.vhdHandle);
        DetachVirtualDisk(hVhd, DETACH_VIRTUAL_DISK_FLAG_NONE, 0);
        CloseHandle(hVhd);
    }

    mount.mounted = false;
    mount.vhdHandle = nullptr;
    mount.driveRoot.clear();
}

namespace {

void WriteLe16(uint8_t* p, uint16_t v) {
    p[0] = static_cast<uint8_t>(v & 0xFF);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFF);
}

void WriteBe16(uint8_t* p, uint16_t v) {
    p[0] = static_cast<uint8_t>((v >> 8) & 0xFF);
    p[1] = static_cast<uint8_t>(v & 0xFF);
}

void WriteBoth16(uint8_t* p, uint16_t v) {
    WriteLe16(p, v);
    WriteBe16(p + 2, v);
}

void WriteLe32(uint8_t* p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v & 0xFF);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFF);
    p[2] = static_cast<uint8_t>((v >> 16) & 0xFF);
    p[3] = static_cast<uint8_t>((v >> 24) & 0xFF);
}

void WriteBe32(uint8_t* p, uint32_t v) {
    p[0] = static_cast<uint8_t>((v >> 24) & 0xFF);
    p[1] = static_cast<uint8_t>((v >> 16) & 0xFF);
    p[2] = static_cast<uint8_t>((v >> 8) & 0xFF);
    p[3] = static_cast<uint8_t>(v & 0xFF);
}

void WriteBoth32(uint8_t* p, uint32_t v) {
    WriteLe32(p, v);
    WriteBe32(p + 4, v);
}

std::string MakeIso9660Name(const std::wstring& wname, bool isDir, int uniqIdx) {
    std::string raw;
    raw.reserve(wname.size());
    for (wchar_t wc : wname) {
        if (wc >= L'a' && wc <= L'z') {
            raw.push_back(static_cast<char>(wc - L'a' + L'A'));
        } else if ((wc >= L'A' && wc <= L'Z') || (wc >= L'0' && wc <= L'9') || wc == L'_' || wc == L'.') {
            raw.push_back(static_cast<char>(wc));
        } else {
            raw.push_back('_');
        }
    }
    if (isDir) {
        std::string clean;
        for (char c : raw) {
            clean.push_back(c == '.' ? '_' : c);
        }
        if (clean.empty()) clean = "DIR";
        if (clean.size() > 31) clean.resize(31);
        if (uniqIdx > 0) {
            std::string suf = "_" + std::to_string(uniqIdx);
            if (clean.size() + suf.size() > 31) clean.resize(31 - suf.size());
            clean += suf;
        }
        return clean;
    }

    size_t dot = raw.rfind('.');
    std::string base = (dot == std::string::npos) ? raw : raw.substr(0, dot);
    std::string ext = (dot == std::string::npos) ? "" : raw.substr(dot + 1);
    auto stripDots = [](std::string& s) {
        for (char& c : s) {
            if (c == '.') c = '_';
        }
    };
    stripDots(base);
    stripDots(ext);
    if (base.empty()) base = "FILE";
    if (uniqIdx > 0) {
        std::string suf = "_" + std::to_string(uniqIdx);
        if (base.size() + suf.size() > 24) base.resize(24 - suf.size());
        base += suf;
    }
    if (base.size() > 24) base.resize(24);
    if (ext.size() > 5) ext.resize(5);
    std::string out = ext.empty() ? base : (base + "." + ext);
    return out + ";1";
}

std::vector<uint8_t> EncodeJolietUtf16Be(const std::wstring& wname, size_t maxChars = 64) {
    size_t count = (std::min)(wname.size(), maxChars);
    std::vector<uint8_t> out(count * 2);
    for (size_t i = 0; i < count; ++i) {
        uint16_t ch = static_cast<uint16_t>(wname[i]);
        out[i * 2] = static_cast<uint8_t>((ch >> 8) & 0xFF);
        out[i * 2 + 1] = static_cast<uint8_t>(ch & 0xFF);
    }
    return out;
}

struct IsoBuildNode {
    bool isDir = false;
    std::wstring name;
    fs::path hostPath;
    uint64_t fileSize = 0;
    std::string isoName;
    std::vector<uint8_t> jolietName;
    uint32_t isoLba = 0;
    uint32_t isoSize = 0;
    uint32_t jolietLba = 0;
    uint32_t jolietSize = 0;
    uint32_t dataLba = 0;
    int parentIdx = 0;
    std::vector<IsoBuildNode> children;
};

void CollectIsoBuildTree(const fs::path& dir, IsoBuildNode& node) {
    std::error_code ec;
    for (fs::directory_iterator it(dir, ec); it != fs::directory_iterator(); it.increment(ec)) {
        if (ec) break;
        const fs::directory_entry& entry = *it;
        if (entry.is_symlink(ec)) continue;
        IsoBuildNode child;
        child.name = entry.path().filename().wstring();
        child.hostPath = entry.path();
        if (entry.is_directory(ec)) {
            child.isDir = true;
            child.jolietName = EncodeJolietUtf16Be(child.name);
            CollectIsoBuildTree(entry.path(), child);
            node.children.push_back(std::move(child));
        } else if (entry.is_regular_file(ec)) {
            child.isDir = false;
            child.fileSize = entry.file_size(ec);
            child.jolietName = EncodeJolietUtf16Be(child.name);
            node.children.push_back(std::move(child));
        }
    }
    std::sort(node.children.begin(), node.children.end(),
              [](const IsoBuildNode& a, const IsoBuildNode& b) {
                  return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0;
              });
    for (size_t i = 0; i < node.children.size(); ++i) {
        std::string cand = MakeIso9660Name(node.children[i].name, node.children[i].isDir, 0);
        int uniq = 1;
        while (true) {
            bool dup = false;
            for (size_t j = 0; j < i; ++j) {
                if (node.children[j].isoName == cand) {
                    dup = true;
                    break;
                }
            }
            if (!dup) break;
            cand = MakeIso9660Name(node.children[i].name, node.children[i].isDir, uniq++);
        }
        node.children[i].isoName = std::move(cand);
    }
}

struct IsoDateTime7 {
    uint8_t year = 0;
    uint8_t month = 1;
    uint8_t day = 1;
    uint8_t hour = 0;
    uint8_t minute = 0;
    uint8_t second = 0;
    int8_t gmtOffset = 0;
};

IsoDateTime7 GetCurrentIsoDateTime(SYSTEMTIME* outSysTime = nullptr) {
    SYSTEMTIME st = {};
    GetLocalTime(&st);
    if (outSysTime) *outSysTime = st;
    IsoDateTime7 dt;
    dt.year = static_cast<uint8_t>(st.wYear >= 1900 ? (std::min<WORD>)(st.wYear - 1900, 255) : 0);
    dt.month = static_cast<uint8_t>(st.wMonth);
    dt.day = static_cast<uint8_t>(st.wDay);
    dt.hour = static_cast<uint8_t>(st.wHour);
    dt.minute = static_cast<uint8_t>(st.wMinute);
    dt.second = static_cast<uint8_t>(st.wSecond);
    TIME_ZONE_INFORMATION tzi = {};
    DWORD tzRes = GetTimeZoneInformation(&tzi);
    LONG biasMin = tzi.Bias;
    if (tzRes == TIME_ZONE_ID_DAYLIGHT) biasMin += tzi.DaylightBias;
    else if (tzRes == TIME_ZONE_ID_STANDARD) biasMin += tzi.StandardBias;
    dt.gmtOffset = static_cast<int8_t>(-biasMin / 15);
    return dt;
}

void WriteIsoDateTime7(uint8_t* dst, const IsoDateTime7& dt) {
    dst[0] = dt.year;
    dst[1] = dt.month;
    dst[2] = dt.day;
    dst[3] = dt.hour;
    dst[4] = dt.minute;
    dst[5] = dt.second;
    dst[6] = static_cast<uint8_t>(dt.gmtOffset);
}

void WriteIsoDateTime17(uint8_t* dst, const SYSTEMTIME& st, int8_t gmtOffset) {
    char buf[17] = {};
    _snprintf_s(buf, sizeof(buf), _TRUNCATE, "%04u%02u%02u%02u%02u%02u%02u",
                static_cast<unsigned>(st.wYear),
                static_cast<unsigned>(st.wMonth),
                static_cast<unsigned>(st.wDay),
                static_cast<unsigned>(st.wHour),
                static_cast<unsigned>(st.wMinute),
                static_cast<unsigned>(st.wSecond),
                static_cast<unsigned>(st.wMilliseconds / 10));
    std::memcpy(dst, buf, 16);
    dst[16] = static_cast<uint8_t>(gmtOffset);
}

struct IsoVolumeLabels {
    uint8_t isoVolId[32];
    uint8_t jolietVolId[32];
    bool hasIsoVolId = false;
    bool hasJolietVolId = false;
};

IsoVolumeLabels ReadSourceVolumeLabels(const std::wstring& isoPath) {
    IsoVolumeLabels labels;
    std::memset(labels.isoVolId, ' ', 32);
    for (int i = 0; i < 32; i += 2) {
        labels.jolietVolId[i] = 0x00;
        labels.jolietVolId[i + 1] = 0x20;
    }

    std::ifstream f(isoPath.c_str(), std::ios::binary);
    IsoGeometry geom;
    if (!f || !DetectIsoGeometry(f, geom)) {
        return labels;
    }

    uint8_t vd[2048] = {};
    for (uint32_t idx = 0; idx < 32; ++idx) {
        if (!ReadRawAtOffset(f, geom.pvdFileOffset + static_cast<uint64_t>(idx) * geom.stride, vd, sizeof(vd))) {
            break;
        }
        if (std::memcmp(vd + 1, "CD001", 5) != 0) break;
        uint8_t vdType = vd[0];
        if (vdType == 255) break;
        if (vdType == 1 && !labels.hasIsoVolId) {
            std::memcpy(labels.isoVolId, vd + 40, 32);
            labels.hasIsoVolId = true;
        } else if (vdType == 2 && IsJolietEscape(vd + 88) && !labels.hasJolietVolId) {
            std::memcpy(labels.jolietVolId, vd + 40, 32);
            labels.hasJolietVolId = true;
        }
    }

    if (labels.hasIsoVolId && !labels.hasJolietVolId) {
        for (int i = 0; i < 16; ++i) {
            labels.jolietVolId[i * 2] = 0x00;
            labels.jolietVolId[i * 2 + 1] = labels.isoVolId[i];
        }
        labels.hasJolietVolId = true;
    }
    return labels;
}

void AppendDirRecord(std::vector<uint8_t>& buf,
                     uint32_t extentLba,
                     uint32_t dataLen,
                     bool isDir,
                     const IsoDateTime7& dt,
                     const uint8_t* fileId,
                     size_t fileIdLen) {
    uint8_t recLen = static_cast<uint8_t>(33 + fileIdLen + ((33 + fileIdLen) % 2));
    size_t remInSector = 2048 - (buf.size() % 2048);
    if (remInSector < recLen) {
        buf.resize(buf.size() + remInSector, 0);
    }
    size_t pos = buf.size();
    buf.resize(pos + recLen, 0);
    buf[pos + 0] = recLen;
    buf[pos + 1] = 0;
    WriteBoth32(&buf[pos + 2], extentLba);
    WriteBoth32(&buf[pos + 10], dataLen);
    WriteIsoDateTime7(&buf[pos + 18], dt);
    buf[pos + 25] = isDir ? 0x02 : 0x00;
    WriteBoth16(&buf[pos + 28], 1);
    buf[pos + 32] = static_cast<uint8_t>(fileIdLen);
    if (fileIdLen > 0) {
        std::memcpy(&buf[pos + 33], fileId, fileIdLen);
    }
}

std::vector<uint8_t> BuildDirExtent(const IsoBuildNode& dir,
                                    const IsoBuildNode& parent,
                                    bool joliet,
                                    const IsoDateTime7& dt) {
    std::vector<uint8_t> buf;
    const uint8_t dot = 0x00;
    const uint8_t dotdot = 0x01;
    uint32_t selfLba = joliet ? dir.jolietLba : dir.isoLba;
    uint32_t selfSize = joliet ? dir.jolietSize : dir.isoSize;
    uint32_t parLba = joliet ? parent.jolietLba : parent.isoLba;
    uint32_t parSize = joliet ? parent.jolietSize : parent.isoSize;

    AppendDirRecord(buf, selfLba, selfSize, true, dt, &dot, 1);
    AppendDirRecord(buf, parLba, parSize, true, dt, &dotdot, 1);

    for (const auto& ch : dir.children) {
        uint32_t lba = ch.isDir ? (joliet ? ch.jolietLba : ch.isoLba) : ch.dataLba;
        uint32_t sz = ch.isDir ? (joliet ? ch.jolietSize : ch.isoSize) : static_cast<uint32_t>(ch.fileSize);
        if (joliet) {
            AppendDirRecord(buf, lba, sz, ch.isDir, dt, ch.jolietName.data(), ch.jolietName.size());
        } else {
            AppendDirRecord(buf, lba, sz, ch.isDir, dt,
                            reinterpret_cast<const uint8_t*>(ch.isoName.data()),
                            ch.isoName.size());
        }
    }
    size_t rem = buf.size() % 2048;
    if (rem != 0) {
        buf.resize(buf.size() + (2048 - rem), 0);
    }
    if (buf.empty()) buf.resize(2048, 0);
    return buf;
}

void BuildPathTables(const std::vector<IsoBuildNode*>& dirs,
                     bool joliet,
                     bool bigEndian,
                     std::vector<uint8_t>& out) {
    out.clear();
    for (size_t i = 0; i < dirs.size(); ++i) {
        const IsoBuildNode* d = dirs[i];
        const uint8_t* nameBytes = nullptr;
        size_t nameLen = 0;
        const uint8_t rootId = 0x00;
        if (i == 0) {
            nameBytes = &rootId;
            nameLen = 1;
        } else if (joliet) {
            nameBytes = d->jolietName.data();
            nameLen = d->jolietName.size();
        } else {
            nameBytes = reinterpret_cast<const uint8_t*>(d->isoName.data());
            nameLen = d->isoName.size();
        }
        uint8_t idLen = static_cast<uint8_t>((std::min<size_t>)(nameLen, 254));
        size_t recLen = 8 + idLen + (idLen % 2);
        size_t pos = out.size();
        out.resize(pos + recLen, 0);
        out[pos + 0] = idLen;
        out[pos + 1] = 0;
        uint32_t lba = joliet ? d->jolietLba : d->isoLba;
        uint16_t parNum = static_cast<uint16_t>(i == 0 ? 1 : (d->parentIdx + 1));
        if (bigEndian) {
            WriteBe32(&out[pos + 2], lba);
            WriteBe16(&out[pos + 6], parNum);
        } else {
            WriteLe32(&out[pos + 2], lba);
            WriteLe16(&out[pos + 6], parNum);
        }
        std::memcpy(&out[pos + 8], nameBytes, idLen);
    }
}

bool WriteStandardIso2048FromDirectory(const fs::path& rootDir,
                                      const std::wstring& dstIsoPath,
                                      const IsoVolumeLabels& labels,
                                      std::wstring& errorOut,
                                      IsoProgressCallback onProgress,
                                      int progressBasePct,
                                      int progressSpanPct) {
    SYSTEMTIME nowSys = {};
    IsoDateTime7 nowDt = GetCurrentIsoDateTime(&nowSys);

    IsoBuildNode root;
    root.isDir = true;
    root.name = L"";
    root.parentIdx = 0;
    CollectIsoBuildTree(rootDir, root);

    // Breadth-first directory list for ISO9660 path table ordering.
    std::vector<IsoBuildNode*> dirs;
    dirs.push_back(&root);
    for (size_t i = 0; i < dirs.size(); ++i) {
        IsoBuildNode* cur = dirs[i];
        for (auto& ch : cur->children) {
            if (ch.isDir) {
                ch.parentIdx = static_cast<int>(i);
                dirs.push_back(&ch);
            }
        }
    }

    // Check total file sizes fit 32-bit ISO9660 limit (< 4 GiB per file).
    std::vector<IsoBuildNode*> files;
    for (IsoBuildNode* d : dirs) {
        for (auto& ch : d->children) {
            if (!ch.isDir) {
                if (ch.fileSize > 0xFFFFFFFFULL) {
                    errorOut = L"File exceeds 4 GiB ISO9660 limit: " + ch.name;
                    return false;
                }
                files.push_back(&ch);
            }
        }
    }

    // LBA 0..15: System Area; LBA 16: PVD; LBA 17: SVD; LBA 18: VDST; LBA 19+: Data.
    uint32_t nextLba = 19;

    // First compute path table sizes (independent of LBAs).
    std::vector<uint8_t> isoPtL, isoPtM, jolPtL, jolPtM;
    BuildPathTables(dirs, false, false, isoPtL);
    BuildPathTables(dirs, true, false, jolPtL);
    uint32_t isoPtSectors = static_cast<uint32_t>((isoPtL.size() + 2047) / 2048);
    if (isoPtSectors == 0) isoPtSectors = 1;
    uint32_t jolPtSectors = static_cast<uint32_t>((jolPtL.size() + 2047) / 2048);
    if (jolPtSectors == 0) jolPtSectors = 1;

    uint32_t isoPtLLba = nextLba; nextLba += isoPtSectors;
    uint32_t isoPtMLba = nextLba; nextLba += isoPtSectors;
    uint32_t jolPtLLba = nextLba; nextLba += jolPtSectors;
    uint32_t jolPtMLba = nextLba; nextLba += jolPtSectors;

    // Assign directory extent LBAs and sizes (two passes for size stability, though sizes depend only on record count).
    for (IsoBuildNode* d : dirs) {
        std::vector<uint8_t> tmpIso = BuildDirExtent(*d, *dirs[d->parentIdx], false, nowDt);
        d->isoLba = nextLba;
        d->isoSize = static_cast<uint32_t>(tmpIso.size());
        nextLba += static_cast<uint32_t>(tmpIso.size() / 2048);
    }
    for (IsoBuildNode* d : dirs) {
        std::vector<uint8_t> tmpJol = BuildDirExtent(*d, *dirs[d->parentIdx], true, nowDt);
        d->jolietLba = nextLba;
        d->jolietSize = static_cast<uint32_t>(tmpJol.size());
        nextLba += static_cast<uint32_t>(tmpJol.size() / 2048);
    }

    uint64_t totalFileBytes = 0;
    for (IsoBuildNode* fnode : files) {
        fnode->dataLba = nextLba;
        uint32_t sectors = static_cast<uint32_t>((fnode->fileSize + 2047) / 2048);
        nextLba += sectors;
        totalFileBytes += fnode->fileSize;
    }
    uint32_t totalSectors = nextLba;

    // Rebuild path tables now that directory LBAs are populated.
    BuildPathTables(dirs, false, false, isoPtL);
    BuildPathTables(dirs, false, true, isoPtM);
    BuildPathTables(dirs, true, false, jolPtL);
    BuildPathTables(dirs, true, true, jolPtM);

    std::ofstream out(dstIsoPath.c_str(), std::ios::binary | std::ios::trunc);
    if (!out) {
        errorOut = L"Failed to create output ISO file: " + dstIsoPath;
        return false;
    }

    // Write 16-sector System Area.
    std::vector<uint8_t> zeros(16 * 2048, 0);
    out.write(reinterpret_cast<const char*>(zeros.data()), static_cast<std::streamsize>(zeros.size()));

    // Write PVD (LBA 16) and SVD (LBA 17).
    auto writeVd = [&](bool joliet) {
        std::vector<uint8_t> vd(2048, 0);
        vd[0] = joliet ? 2 : 1;
        std::memcpy(&vd[1], "CD001", 5);
        vd[6] = 1;
        if (joliet) {
            for (int i = 8; i < 72; i += 2) {
                vd[i] = 0x00;
                vd[i + 1] = 0x20;
            }
            std::memcpy(&vd[40], labels.jolietVolId, 32);
            vd[88] = 0x25;
            vd[89] = 0x2F;
            vd[90] = 0x45; // Joliet UCS-2 Level 3
        } else {
            std::memset(&vd[8], ' ', 64);
            std::memcpy(&vd[40], labels.isoVolId, 32);
        }
        WriteBoth32(&vd[80], totalSectors);
        WriteBoth16(&vd[120], 1);
        WriteBoth16(&vd[124], 1);
        WriteBoth16(&vd[128], 2048);
        uint32_t ptSize = static_cast<uint32_t>(joliet ? jolPtL.size() : isoPtL.size());
        WriteBoth32(&vd[132], ptSize);
        WriteLe32(&vd[140], joliet ? jolPtLLba : isoPtLLba);
        WriteBe32(&vd[148], joliet ? jolPtMLba : isoPtMLba);

        // Root directory record at offset 156 (34 bytes).
        uint8_t* rr = &vd[156];
        rr[0] = 34;
        rr[1] = 0;
        WriteBoth32(&rr[2], joliet ? root.jolietLba : root.isoLba);
        WriteBoth32(&rr[10], joliet ? root.jolietSize : root.isoSize);
        WriteIsoDateTime7(&rr[18], nowDt);
        rr[25] = 0x02;
        WriteBoth16(&rr[28], 1);
        rr[32] = 1;
        rr[33] = 0x00;

        // Volume creation & modification timestamps (bytes 813..846), unspecified expiration/effective (847..880).
        WriteIsoDateTime17(&vd[813], nowSys, nowDt.gmtOffset);
        WriteIsoDateTime17(&vd[830], nowSys, nowDt.gmtOffset);
        std::memset(&vd[847], '0', 16);
        vd[863] = 0;
        std::memset(&vd[864], '0', 16);
        vd[880] = 0;

        vd[881] = 1;
        out.write(reinterpret_cast<const char*>(vd.data()), 2048);
    };

    writeVd(false);
    writeVd(true);

    // Write VDST (LBA 18).
    {
        std::vector<uint8_t> vdst(2048, 0);
        vdst[0] = 255;
        std::memcpy(&vdst[1], "CD001", 5);
        vdst[6] = 1;
        out.write(reinterpret_cast<const char*>(vdst.data()), 2048);
    }

    auto writePadded = [&](std::vector<uint8_t> data) {
        size_t rem = data.size() % 2048;
        if (rem != 0) data.resize(data.size() + (2048 - rem), 0);
        if (data.empty()) data.resize(2048, 0);
        out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    };

    writePadded(isoPtL);
    writePadded(isoPtM);
    writePadded(jolPtL);
    writePadded(jolPtM);

    for (IsoBuildNode* d : dirs) {
        writePadded(BuildDirExtent(*d, *dirs[d->parentIdx], false, nowDt));
    }
    for (IsoBuildNode* d : dirs) {
        writePadded(BuildDirExtent(*d, *dirs[d->parentIdx], true, nowDt));
    }

    std::vector<uint8_t> copyBuf(65536);
    uint64_t writtenFileBytes = 0;
    int lastPct = -1;
    for (IsoBuildNode* fnode : files) {
        std::ifstream in(fnode->hostPath.c_str(), std::ios::binary);
        if (!in) {
            errorOut = L"Failed to read extracted file: " + fnode->hostPath.wstring();
            return false;
        }
        uint64_t remaining = fnode->fileSize;
        while (remaining > 0) {
            size_t chunk = static_cast<size_t>((std::min<uint64_t>)(copyBuf.size(), remaining));
            in.read(reinterpret_cast<char*>(copyBuf.data()), static_cast<std::streamsize>(chunk));
            if (!in && in.gcount() != static_cast<std::streamsize>(chunk)) {
                errorOut = L"Read error while building ISO from: " + fnode->hostPath.wstring();
                return false;
            }
            out.write(reinterpret_cast<const char*>(copyBuf.data()), static_cast<std::streamsize>(chunk));
            remaining -= chunk;
            writtenFileBytes += chunk;
            if (onProgress && totalFileBytes > 0) {
                int pct = progressBasePct + static_cast<int>((writtenFileBytes * progressSpanPct) / totalFileBytes);
                if (pct != lastPct) {
                    lastPct = pct;
                    onProgress(pct);
                }
            }
        }
        uint64_t pad = (2048 - (fnode->fileSize % 2048)) % 2048;
        if (pad > 0) {
            out.write(reinterpret_cast<const char*>(zeros.data()), static_cast<std::streamsize>(pad));
        }
    }

    if (!out) {
        errorOut = L"Failed writing converted ISO file: " + dstIsoPath;
        return false;
    }
    if (onProgress) onProgress(100);
    return true;
}

} // namespace

bool AnalyzeIsoFile(const std::wstring& isoPath, IsoAnalysis& outAnalysis) {
    outAnalysis = IsoAnalysis{};
    std::ifstream f(isoPath.c_str(), std::ios::binary);
    if (!f) {
        outAnalysis.description = L"Unable to open ISO file.";
        return false;
    }
    IsoGeometry geom;
    if (!DetectIsoGeometry(f, geom)) {
        outAnalysis.description = L"Not a recognized ISO9660/Joliet image (CD001 signature not found).";
        return false;
    }
    outAnalysis.valid = true;
    outAnalysis.physicalStride = static_cast<uint32_t>(geom.stride);
    outAnalysis.dataOffset = static_cast<uint32_t>(geom.dataOffset);
    outAnalysis.logicalBlockSize = geom.logicalBlockSize;
    outAnalysis.isStandard2048 =
        (geom.stride == 2048 && geom.dataOffset == 0 && geom.logicalBlockSize == 2048);

    std::wostringstream ss;
    if (outAnalysis.isStandard2048) {
        ss << L"Standard 2048-byte sector ISO9660/Joliet image.";
    } else {
        ss << outAnalysis.physicalStride << L"-byte physical sector";
        if (outAnalysis.dataOffset > 0) {
            ss << L" (data offset " << outAnalysis.dataOffset << L")";
        }
        ss << L", " << outAnalysis.logicalBlockSize << L"-byte logical block size";
    }
    outAnalysis.description = ss.str();
    return true;
}

bool ConvertIsoToStandard2048(const std::wstring& srcIsoPath,
                              const std::wstring& dstIsoPath,
                              std::wstring& errorOut,
                              IsoProgressCallback onProgress) {
    wchar_t tempBase[MAX_PATH] = {};
    DWORD len = GetTempPathW(MAX_PATH, tempBase);
    if (len == 0 || len >= MAX_PATH) {
        errorOut = L"Failed to resolve temporary directory for ISO conversion.";
        return false;
    }
    std::wstring tempDir = std::wstring(tempBase) + L"otvdm-isoconv-" +
                           std::to_wstring(GetCurrentProcessId()) + L"-" +
                           std::to_wstring(GetTickCount64());
    struct TempCleanup {
        fs::path dir;
        ~TempCleanup() {
            std::error_code ec;
            fs::remove_all(dir, ec);
        }
    } cleanup{fs::path(tempDir)};

    IsoVolumeLabels labels = ReadSourceVolumeLabels(srcIsoPath);

    auto extractProg = [&](int pct) {
        if (onProgress) onProgress(pct / 2);
    };
    if (!ExtractIsoBuiltIn(srcIsoPath, tempDir, errorOut, extractProg)) {
        return false;
    }
    return WriteStandardIso2048FromDirectory(fs::path(tempDir), dstIsoPath, labels, errorOut, onProgress, 50, 50);
}

bool ExtractIsoBuiltIn(const std::wstring& isoPath,
                       const std::wstring& destDir,
                       std::wstring& errorOut,
                       IsoProgressCallback onProgress) {
    std::ifstream f(isoPath.c_str(), std::ios::binary);
    if (!f) {
        errorOut = L"Failed to open ISO file: " + isoPath;
        return false;
    }

    IsoGeometry geom;
    if (!DetectIsoGeometry(f, geom)) {
        errorOut = L"Not a recognized ISO9660/Joliet image (CD001 signature not found).";
        return false;
    }

    bool hasPvd = false;
    uint32_t pvdRootLba = 0;
    uint32_t pvdRootSize = 0;

    bool hasJoliet = false;
    uint32_t jolietRootLba = 0;
    uint32_t jolietRootSize = 0;

    uint8_t sec[2048] = {};
    for (uint32_t lba = 16; lba < 64; ++lba) {
        if (!ReadIsoSector(f, geom, lba, sec)) break;
        if (std::memcmp(sec + 1, "CD001", 5) != 0) break;

        uint8_t vdType = sec[0];
        if (vdType == 0xFF) break; // Volume Descriptor Set Terminator

        const uint8_t* rootRec = sec + 156;
        if (vdType == 0x01 && !hasPvd) {
            pvdRootLba = ReadLe32(rootRec + 2);
            pvdRootSize = ReadLe32(rootRec + 10);
            hasPvd = true;
        } else if (vdType == 0x02 && IsJolietEscape(sec + 88) && !hasJoliet) {
            jolietRootLba = ReadLe32(rootRec + 2);
            jolietRootSize = ReadLe32(rootRec + 10);
            hasJoliet = true;
        }
    }

    if (!hasPvd && !hasJoliet) {
        errorOut = L"ISO volume descriptor missing root directory.";
        return false;
    }

    bool useJoliet = hasJoliet;
    uint32_t rootLba = useJoliet ? jolietRootLba : pvdRootLba;
    uint32_t rootSize = useJoliet ? jolietRootSize : pvdRootSize;

    IsoExtractProgress prog;
    prog.cb = std::move(onProgress);
    prog.totalBytes = CountIsoDirectoryBytes(f, geom, rootLba, rootSize, useJoliet, 0);
    if (prog.cb) {
        prog.lastDecile = 0;
        prog.cb(0);
    }
    if (!ExtractIsoDirectory(f, geom, rootLba, rootSize, useJoliet, fs::path(destDir), 0, prog, errorOut)) {
        return false;
    }
    if (prog.cb && prog.lastDecile < 100) {
        prog.cb(100);
    }
    return true;
}

bool PrepareIsoSource(const std::wstring& isoPath,
                      const std::wstring& isoMode,
                      const std::wstring& copyDestDir,
                      MountedIso& outMount,
                      std::wstring& outSourceRoot,
                      std::wstring& errorOut,
                      IsoProgressCallback onProgress) {
    outMount = MountedIso{};
    outSourceRoot.clear();

    if (isoMode != otvdm_const::kIsoModeCopyW) {
        if (!MountIsoImage(isoPath, outMount, errorOut)) {
            return false;
        }
        outSourceRoot = outMount.driveRoot;
        return true;
    }

    if (copyDestDir.empty()) {
        errorOut = L"Copy destination folder cannot be empty.";
        return false;
    }

    std::error_code ec;
    fs::create_directories(copyDestDir, ec);
    if (ec) {
        errorOut = L"Failed to create ISO copy folder: " + copyDestDir;
        return false;
    }

    // 1. Primary: built-in ISO9660/Joliet extractor (works even on unmountable/2352-byte ISOs)
    std::wstring builtInErr;
    if (ExtractIsoBuiltIn(isoPath, copyDestDir, builtInErr, onProgress)) {
        outSourceRoot = copyDestDir;
        return true;
    }

    // 2. Fallback: Windows built-in tar.exe
    if (onProgress) onProgress(0);
    DWORD exitCode = 1;
    std::wstring tarCmd = L"tar.exe -xf \"" + isoPath + L"\" -C \"" + copyDestDir + L"\"";
    if (RunHiddenProcess(tarCmd, exitCode) && exitCode == 0) {
        if (onProgress) onProgress(100);
        outSourceRoot = copyDestDir;
        return true;
    }

    // 3. Fallback: mount and copy files recursively
    std::wstring mountErr;
    MountedIso tmpMount;
    if (MountIsoImage(isoPath, tmpMount, mountErr)) {
        fs::copy(fs::path(tmpMount.driveRoot), fs::path(copyDestDir),
                 fs::copy_options::recursive | fs::copy_options::overwrite_existing, ec);
        UnmountIsoImage(tmpMount);
        if (!ec) {
            for (const auto& entry : fs::recursive_directory_iterator(copyDestDir, ec)) {
                DWORD attrs = GetFileAttributesW(entry.path().c_str());
                if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_READONLY)) {
                    SetFileAttributesW(entry.path().c_str(), attrs & ~FILE_ATTRIBUTE_READONLY);
                }
            }
            outSourceRoot = copyDestDir;
            return true;
        }
        errorOut = L"Mounted ISO but failed while copying files to " + copyDestDir;
        return false;
    }

    errorOut = L"Built-in ISO extraction failed (" + builtInErr + L"), tar.exe failed, and mount failed (" + mountErr + L").";
    return false;
}
