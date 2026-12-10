#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

using IsoProgressCallback = std::function<void(int percent)>;

struct IsoAnalysis {
    bool valid = false;
    uint32_t physicalStride = 2048;
    uint32_t dataOffset = 0;
    uint32_t logicalBlockSize = 2048;
    bool isStandard2048 = true;
    std::wstring description;
};

struct AutorunCommand {
    bool found = false;
    std::wstring exeRelativePath;
    std::wstring arguments;
};

struct MountedIso {
    bool mounted = false;
    bool usedPowerShell = false;
    std::wstring isoPath;
    std::wstring driveRoot;   // e.g., L"E:\\"
    void* vhdHandle = nullptr; // HANDLE from OpenVirtualDisk
};

// Parses AUTORUN.INF content for [autorun] open= or shellexecute=.
AutorunCommand ParseAutorunInfContent(const std::string& content);

// Reads AUTORUN.INF from |rootDir| or falls back to SETUP.EXE / INSTALL.EXE.
AutorunCommand DetectInstallerInDirectory(const std::wstring& rootDir);

// Mounts an ISO image read-only using virtdisk.dll (with PowerShell fallback).
bool MountIsoImage(const std::wstring& isoPath, MountedIso& outMount, std::wstring& errorOut);

// Unmounts a previously mounted ISO image.
void UnmountIsoImage(MountedIso& mount);

// Analyzes an ISO file's sector geometry and logical block size.
bool AnalyzeIsoFile(const std::wstring& isoPath, IsoAnalysis& outAnalysis);

// Converts any supported ISO (e.g. 1024-byte or 2352-byte sectors) into a
// standard 2048-byte-sector ISO9660+Joliet image mountable by Windows.
bool ConvertIsoToStandard2048(const std::wstring& srcIsoPath,
                              const std::wstring& dstIsoPath,
                              std::wstring& errorOut,
                              IsoProgressCallback onProgress = nullptr);

// Directly extracts an ISO9660/Joliet image (512, 1024, 2048, or 2352-byte sectors)
// without relying on Windows' virtual disc driver or external tools.
bool ExtractIsoBuiltIn(const std::wstring& isoPath,
                       const std::wstring& destDir,
                       std::wstring& errorOut,
                       IsoProgressCallback onProgress = nullptr);

// Prepares an ISO in either "mount" or "copy" mode.
// - In "mount" mode: mounts the ISO and sets |outSourceRoot| to the drive root (e.g. E:\).
// - In "copy" mode: extracts/copies the ISO contents into |copyDestDir| (creating it
//   if needed) and sets |outSourceRoot| to |copyDestDir|.
//   Tries built-in ISO9660/Joliet extraction first, then tar.exe, then mount+copy.
bool PrepareIsoSource(const std::wstring& isoPath,
                      const std::wstring& isoMode,
                      const std::wstring& copyDestDir,
                      MountedIso& outMount,
                      std::wstring& outSourceRoot,
                      std::wstring& errorOut,
                      IsoProgressCallback onProgress = nullptr);
