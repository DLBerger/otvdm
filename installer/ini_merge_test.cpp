#include "ini_merge.h"

#include <cstdlib>
#include <iostream>
#include <string>

#define TEST_CHECK(cond) \
    do { if (!(cond)) { std::cerr << "TEST_CHECK failed at line " << __LINE__ << ": " << #cond << "\n"; std::exit(1); } } while (0)

int main() {
    // 1. Test uncommenting template keys, updating active keys, and preserving new options/comments
    const std::string newIni =
        ";Comment header\r\n"
        "[otvdm]\r\n"
        "; Enable visual style.\r\n"
        ";EnableVisualStyle=0\r\n"
        ";WINDIR=WINDOWS\r\n"
        "; Example: ISO=disc1.iso,E:\r\n"
        ";ISO=\r\n"
        ";UnmountISO=1\r\n"
        ";[EnumFontLimitation]\r\n"
        ";MS Serif=1\r\n";

    const std::string oldIni =
        "[otvdm]\r\n"
        "EnableVisualStyle=1\r\n"
        "WINDIR=C:\\Win16\r\n"
        "CustomKey=abc\r\n"
        "\r\n"
        "[EnumFontLimitation]\r\n"
        "MS Serif=1\r\n"
        "Arial=1\r\n";

    IniMergeStats stats;
    std::string merged = MergeOtvdmIniContent(oldIni, newIni, &stats);

    TEST_CHECK(stats.mergedKeys == 2);
    TEST_CHECK(stats.preservedCustomKeys == 3); // CustomKey + MS Serif + Arial
    TEST_CHECK(stats.addedSections == 1);       // [EnumFontLimitation]

    TEST_CHECK(merged.find("; Enable visual style.\r\nEnableVisualStyle=1\r\n") != std::string::npos);
    TEST_CHECK(merged.find("WINDIR=C:\\Win16\r\n") != std::string::npos);
    // Prose example comment must NOT be uncommented
    TEST_CHECK(merged.find("; Example: ISO=disc1.iso,E:\r\n") != std::string::npos);
    // New option must remain available
    TEST_CHECK(merged.find(";UnmountISO=1\r\n") != std::string::npos);
    // Custom key in [otvdm] preserved
    TEST_CHECK(merged.find("CustomKey=abc\r\n") != std::string::npos);
    // Active [EnumFontLimitation] section appended
    TEST_CHECK(merged.find("[EnumFontLimitation]\r\nMS Serif=1\r\nArial=1\r\n") != std::string::npos);

    // 2. Test case-insensitive matching and active-to-active overwrite
    const std::string oldIni2 = "[OTVDM]\r\nisO=game.iso,D:\r\n";
    const std::string newIni2 = "[otvdm]\r\nISO=other.iso,E:\r\n";
    IniMergeStats stats2;
    std::string merged2 = MergeOtvdmIniContent(oldIni2, newIni2, &stats2);
    TEST_CHECK(stats2.mergedKeys == 1);
    TEST_CHECK(merged2.find("isO=game.iso,D:\r\n") != std::string::npos);

    std::cout << "All otvdm.ini merge tests passed!\n";
    return 0;
}
