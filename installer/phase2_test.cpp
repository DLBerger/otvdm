#include "iso_mount.h"
#include "process_watch.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

#define TEST_CHECK(cond) \
    do { if (!(cond)) { std::cerr << "TEST_CHECK failed at line " << __LINE__ << ": " << #cond << "\n"; std::exit(1); } } while (0)

namespace fs = std::filesystem;

static void TestAutorunParser() {
    const std::string inf1 =
        "; Sample autorun\r\n"
        "[AutoRun]\r\n"
        "open=SETUP.EXE /S\r\n"
        "icon=SETUP.EXE,0\r\n";
    AutorunCommand c1 = ParseAutorunInfContent(inf1);
    TEST_CHECK(c1.found);
    TEST_CHECK(c1.exeRelativePath == L"SETUP.EXE");
    TEST_CHECK(c1.arguments == L"/S");

    const std::string inf2 =
        "[autorun]\r\n"
        "shellexecute=\"Sub Dir\\My Setup.exe\" -arg1 -arg2\r\n";
    AutorunCommand c2 = ParseAutorunInfContent(inf2);
    TEST_CHECK(c2.found);
    TEST_CHECK(c2.exeRelativePath == L"Sub Dir\\My Setup.exe");
    TEST_CHECK(c2.arguments == L"-arg1 -arg2");

    const std::string inf3 = "[other]\r\nopen=IGNORED.EXE\r\n";
    AutorunCommand c3 = ParseAutorunInfContent(inf3);
    TEST_CHECK(!c3.found);
}

static void TestDirectoryDiff() {
    wchar_t tempBase[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, tempBase);
    fs::path root = fs::path(tempBase) / (L"otvdm-p2-test-" + std::to_wstring(GetCurrentProcessId()));
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root / L"ExistingApp", ec);

    std::vector<std::wstring> roots = {root.wstring()};
    DirectorySnapshot before = CaptureDirectorySnapshot(roots);

    fs::create_directories(root / L"EmptyNewDir", ec);
    fs::create_directories(root / L"NewWin16App", ec);
    {
        std::ofstream f((root / L"NewWin16App" / L"APP16.EXE").c_str(), std::ios::binary);
        f << "MZ";
    }

    auto foundWithExe = FindNewAppDirectories(roots, before, true);
    TEST_CHECK(foundWithExe.size() == 1);
    TEST_CHECK(fs::path(foundWithExe[0]).filename() == L"NewWin16App");

    auto foundAll = FindNewAppDirectories(roots, before, false);
    TEST_CHECK(foundAll.size() == 2);

    fs::remove_all(root, ec);
}

static void TestWatchedJob() {
    wchar_t cmdPath[MAX_PATH] = {};
    GetEnvironmentVariableW(L"ComSpec", cmdPath, MAX_PATH);
    if (!cmdPath[0]) wcscpy_s(cmdPath, L"C:\\Windows\\System32\\cmd.exe");

    WatchedJob job;
    std::wstring err;
    bool launched = job.Launch(cmdPath, L"/c \"cmd.exe /c echo ok > nul\"", L"", err);
    TEST_CHECK(launched);
    bool exited = job.WaitForAllExit(10000);
    TEST_CHECK(exited);
    TEST_CHECK(!job.IsRunning());
}

static void WriteLe32(uint8_t* p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v & 0xFF);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFF);
    p[2] = static_cast<uint8_t>((v >> 16) & 0xFF);
    p[3] = static_cast<uint8_t>((v >> 24) & 0xFF);
}

static size_t AppendDirRecord(uint8_t* buf, size_t offset, uint32_t lba, uint32_t size,
                              uint8_t flags, const std::string& name) {
    uint8_t len = static_cast<uint8_t>(33 + name.size());
    if (len % 2 != 0) ++len;
    buf[offset] = len;
    WriteLe32(buf + offset + 2, lba);
    WriteLe32(buf + offset + 10, size);
    buf[offset + 25] = flags;
    buf[offset + 32] = static_cast<uint8_t>(name.size());
    std::memcpy(buf + offset + 33, name.data(), name.size());
    return offset + len;
}

static void TestBuiltInRawIsoExtractor() {
    wchar_t tempBase[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, tempBase);
    fs::path work = fs::path(tempBase) / (L"otvdm-iso-test-" + std::to_wstring(GetCurrentProcessId()));
    std::error_code ec;
    fs::remove_all(work, ec);
    fs::create_directories(work, ec);

    // Build a synthetic 2352-byte/sector Mode-1 raw ISO9660 image (20 sectors)
    // LBA 16: PVD, LBA 17: Terminator, LBA 18: Root Dir, LBA 19: AUTORUN.INF
    const std::string autorunData = "[autorun]\r\nopen=SETUP.EXE\r\n";
    std::vector<uint8_t> raw(20 * 2352, 0);
    auto sectorPtr = [&](uint32_t lba) -> uint8_t* {
        return raw.data() + static_cast<size_t>(lba) * 2352 + 16; // Mode 1 data offset = 16
    };

    // PVD at LBA 16
    uint8_t* pvd = sectorPtr(16);
    pvd[0] = 0x01;
    std::memcpy(pvd + 1, "CD001", 5);
    pvd[6] = 1;
    pvd[156] = 34;
    WriteLe32(pvd + 156 + 2, 18);   // root dir LBA
    WriteLe32(pvd + 156 + 10, 2048);
    pvd[156 + 25] = 0x02;

    // Terminator at LBA 17
    uint8_t* term = sectorPtr(17);
    term[0] = 0xFF;
    std::memcpy(term + 1, "CD001", 5);

    // Root directory at LBA 18
    uint8_t* rootDir = sectorPtr(18);
    size_t pos = 0;
    pos = AppendDirRecord(rootDir, pos, 18, 2048, 0x02, std::string(1, '\0'));
    pos = AppendDirRecord(rootDir, pos, 18, 2048, 0x02, std::string(1, '\x01'));
    AppendDirRecord(rootDir, pos, 19, static_cast<uint32_t>(autorunData.size()), 0x00, "AUTORUN.INF;1");

    // File data at LBA 19
    std::memcpy(sectorPtr(19), autorunData.data(), autorunData.size());

    fs::path isoPath = work / L"legacy_raw.iso";
    {
        std::ofstream out(isoPath.c_str(), std::ios::binary);
        out.write(reinterpret_cast<const char*>(raw.data()), static_cast<std::streamsize>(raw.size()));
    }

    fs::path outDir = work / L"extracted";
    MountedIso m;
    std::wstring srcRoot, err;
    TEST_CHECK(PrepareIsoSource(isoPath.wstring(), L"copy", outDir.wstring(), m, srcRoot, err));
    TEST_CHECK(srcRoot == outDir.wstring());
    TEST_CHECK(fs::exists(outDir / L"AUTORUN.INF"));

    AutorunCommand cmd = DetectInstallerInDirectory(srcRoot);
    TEST_CHECK(cmd.found);
    TEST_CHECK(cmd.exeRelativePath == L"SETUP.EXE");

    fs::remove_all(work, ec);
}

void TestIso1024AnalysisAndConvert2048() {
    fs::path work = fs::temp_directory_path() / L"otvdm-phase2-iso1024-test";
    std::error_code ec;
    fs::remove_all(work, ec);
    fs::create_directories(work, ec);

    // Build a synthetic 1024-byte sector / 1024-byte logical block ISO9660 image.
    const size_t kSec = 1024;
    const size_t totalSectors = 24;
    std::vector<uint8_t> raw(totalSectors * kSec, 0);
    auto sectorPtr = [&](size_t lba) -> uint8_t* {
        return raw.data() + lba * kSec;
    };

    // PVD at sector 16 (offset 16 * 1024)
    uint8_t* pvd = sectorPtr(16);
    pvd[0] = 1;
    std::memcpy(pvd + 1, "CD001", 5);
    pvd[6] = 1;
    std::memset(pvd + 40, ' ', 32);
    std::memcpy(pvd + 40, "MY_1024_DISC", 12);
    // Logical block size = 1024 at offset 128 (LE)
    pvd[128] = 0x00;
    pvd[129] = 0x04;
    pvd[130] = 0x04;
    pvd[131] = 0x00;

    uint8_t* rr = pvd + 156;
    rr[0] = 34;
    auto writeLe32 = [](uint8_t* p, uint32_t v) {
        p[0] = static_cast<uint8_t>(v & 0xFF);
        p[1] = static_cast<uint8_t>((v >> 8) & 0xFF);
        p[2] = static_cast<uint8_t>((v >> 16) & 0xFF);
        p[3] = static_cast<uint8_t>((v >> 24) & 0xFF);
    };
    writeLe32(rr + 2, 18);     // Root dir LBA 18
    writeLe32(rr + 10, kSec);  // Root dir size 1024
    rr[25] = 0x02;
    rr[32] = 1;

    // VDST at sector 17
    uint8_t* vdst = sectorPtr(17);
    vdst[0] = 255;
    std::memcpy(vdst + 1, "CD001", 5);
    vdst[6] = 1;

    const std::string autorunData = "[autorun]\r\nopen=INSTALL.EXE\r\n";
    const std::string readmeData = "Hello from 1024-byte sector ISO!\r\n";

    // Root dir at LBA 18: '.', '..', DOCS dir (LBA 19), AUTORUN.INF (LBA 20)
    uint8_t* rootDir = sectorPtr(18);
    size_t pos = 0;
    pos = AppendDirRecord(rootDir, pos, 18, kSec, 0x02, std::string(1, '\0'));
    pos = AppendDirRecord(rootDir, pos, 18, kSec, 0x02, std::string(1, '\x01'));
    pos = AppendDirRecord(rootDir, pos, 19, kSec, 0x02, "DOCS");
    AppendDirRecord(rootDir, pos, 20, static_cast<uint32_t>(autorunData.size()), 0x00, "AUTORUN.INF;1");

    // DOCS dir at LBA 19: '.', '..', README.TXT (LBA 21)
    uint8_t* docsDir = sectorPtr(19);
    pos = 0;
    pos = AppendDirRecord(docsDir, pos, 19, kSec, 0x02, std::string(1, '\0'));
    pos = AppendDirRecord(docsDir, pos, 18, kSec, 0x02, std::string(1, '\x01'));
    AppendDirRecord(docsDir, pos, 21, static_cast<uint32_t>(readmeData.size()), 0x00, "README.TXT;1");

    // File payloads
    std::memcpy(sectorPtr(20), autorunData.data(), autorunData.size());
    std::memcpy(sectorPtr(21), readmeData.data(), readmeData.size());

    fs::path iso1024 = work / L"legacy_1024.iso";
    {
        std::ofstream out(iso1024.c_str(), std::ios::binary);
        out.write(reinterpret_cast<const char*>(raw.data()), static_cast<std::streamsize>(raw.size()));
    }

    IsoAnalysis info1024;
    TEST_CHECK(AnalyzeIsoFile(iso1024.wstring(), info1024));
    TEST_CHECK(info1024.valid);
    TEST_CHECK(info1024.physicalStride == 1024);
    TEST_CHECK(info1024.logicalBlockSize == 1024);
    TEST_CHECK(!info1024.isStandard2048);

    fs::path iso2048 = work / L"converted_2048.iso";
    std::wstring err;
    TEST_CHECK(ConvertIsoToStandard2048(iso1024.wstring(), iso2048.wstring(), err));
    TEST_CHECK(fs::exists(iso2048));

    IsoAnalysis info2048;
    TEST_CHECK(AnalyzeIsoFile(iso2048.wstring(), info2048));
    TEST_CHECK(info2048.valid);
    TEST_CHECK(info2048.physicalStride == 2048);
    TEST_CHECK(info2048.dataOffset == 0);
    TEST_CHECK(info2048.logicalBlockSize == 2048);
    TEST_CHECK(info2048.isStandard2048);

    {
        std::ifstream conv(iso2048.c_str(), std::ios::binary);
        std::vector<uint8_t> convPvd(2048, 0);
        conv.seekg(16ULL * 2048ULL, std::ios::beg);
        conv.read(reinterpret_cast<char*>(convPvd.data()), 2048);
        TEST_CHECK(std::memcmp(&convPvd[40], "MY_1024_DISC                    ", 32) == 0);
        SYSTEMTIME st = {};
        GetLocalTime(&st);
        TEST_CHECK(convPvd[156 + 18] == static_cast<uint8_t>(st.wYear - 1900));
        TEST_CHECK(convPvd[156 + 19] == static_cast<uint8_t>(st.wMonth));
        TEST_CHECK(convPvd[156 + 20] == static_cast<uint8_t>(st.wDay));
    }

    fs::path extracted = work / L"extracted_2048";
    TEST_CHECK(ExtractIsoBuiltIn(iso2048.wstring(), extracted.wstring(), err));
    TEST_CHECK(fs::exists(extracted / L"AUTORUN.INF"));
    TEST_CHECK(fs::exists(extracted / L"DOCS" / L"README.TXT"));

    {
        std::ifstream f((extracted / L"DOCS" / L"README.TXT").c_str(), std::ios::binary);
        std::string got((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        TEST_CHECK(got == readmeData);
    }

    fs::remove_all(work, ec);
}

int main() {
    TestAutorunParser();
    TestDirectoryDiff();
    TestWatchedJob();
    TestBuiltInRawIsoExtractor();
    TestIso1024AnalysisAndConvert2048();
    std::cout << "All Phase 2 tests passed!\n";
    return 0;
}
