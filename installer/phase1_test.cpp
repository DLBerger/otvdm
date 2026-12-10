#include "ini_merge.h"
#include "ini_model.h"
#include "json_lite.h"
#include "playback_file.h"

#include <cstdlib>
#include <iostream>
#include <string>

#define TEST_CHECK(cond) \
    do { if (!(cond)) { std::cerr << "TEST_CHECK failed at line " << __LINE__ << ": " << #cond << "\n"; std::exit(1); } } while (0)

static void TestJsonLite() {
    const std::string src =
        "{\n"
        "  \"name\": \"Test \\\"App\\\"\\nLine2\",\n"
        "  \"unicode\": \"\\u65E5\\u672C\\u8A9E\",\n"
        "  \"count\": 42,\n"
        "  \"ratio\": 0.75,\n"
        "  \"flag\": true,\n"
        "  \"empty\": null,\n"
        "  \"arr\": [1, 2, 3]\n"
        "}\n";
    JsonValue val;
    std::string err;
    TEST_CHECK(ParseJson(src, val, err));
    TEST_CHECK(val.IsObject());
    TEST_CHECK(val.GetString("name") == "Test \"App\"\nLine2");
    TEST_CHECK(val.GetString("unicode") == "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E");
    TEST_CHECK(val.GetInt("count") == 42);
    TEST_CHECK(val.GetDouble("ratio") == 0.75);
    TEST_CHECK(val.GetBool("flag") == true);
    TEST_CHECK(val.Find("empty") && val.Find("empty")->IsNull());
    TEST_CHECK(val.Find("arr") && val.Find("arr")->arrVal.size() == 3);

    std::string dumped = DumpJson(val, 2);
    JsonValue val2;
    TEST_CHECK(ParseJson(dumped, val2, err));
    TEST_CHECK(val2.GetString("name") == "Test \"App\"\nLine2");
    TEST_CHECK(val2.GetString("unicode") == "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E");
}

static void TestPlaybackFileRoundTrip() {
    OtvdmPlan plan;
    plan.otvdm.action = "install";
    plan.otvdm.installDir = "C:\\Program Files (x86)\\otvdm";
    plan.otvdm.hideConsole = true;

    IniSectionOverrides mainSec;
    mainSec.section = "otvdm";
    mainSec.entries.emplace_back("FixScreenSize", "1");
    mainSec.entries.emplace_back("WindowMode", "normal");
    plan.mainIniOverrides.push_back(mainSec);

    AppInstallPlan app;
    app.name = "EJ";
    app.sourceType = "iso";
    app.isoPath = ".\\EJ.iso";
    app.isoMode = "copy";
    app.isoCopyDir = "C:\\Program Files (x86)\\otvdm\\sources\\EJ";
    app.cleanupIsoCopy = true;
    app.useAutorun = true;
    app.exePath = "SETUP.EXE";
    app.targetDir = "C:\\EJ";

    IniSectionOverrides appSec;
    appSec.section = "otvdm";
    appSec.entries.emplace_back("AdjustDPI", "120");
    app.perAppIniOverrides.push_back(appSec);

    RecordedStep s1;
    s1.type = RecordedStep::Type::WaitWindow;
    s1.title = "EJ Setup";
    s1.timeoutMs = 15000;

    RecordedStep s2;
    s2.type = RecordedStep::Type::SetText;
    s2.controlId = 1001;
    s2.className = "Edit";
    s2.text = "C:\\EJ";

    RecordedStep s3;
    s3.type = RecordedStep::Type::ClickButton;
    s3.controlId = 1;
    s3.caption = "&Next >";

    app.steps = {s1, s2, s3};
    plan.applications.push_back(app);

    std::string json = SerializeOtvdmPlan(plan);
    OtvdmPlan decoded;
    std::string err;
    TEST_CHECK(DeserializeOtvdmPlan(json, decoded, err));

    TEST_CHECK(decoded.schemaVersion == 1);
    TEST_CHECK(decoded.otvdm.installDir == "C:\\Program Files (x86)\\otvdm");
    TEST_CHECK(decoded.mainIniOverrides.size() == 1);
    TEST_CHECK(decoded.mainIniOverrides[0].entries[0].first == "FixScreenSize");
    TEST_CHECK(decoded.mainIniOverrides[0].entries[0].second == "1");

    TEST_CHECK(decoded.applications.size() == 1);
    const auto& a = decoded.applications[0];
    TEST_CHECK(a.name == "EJ");
    TEST_CHECK(a.sourceType == "iso");
    TEST_CHECK(a.isoMode == "copy");
    TEST_CHECK(a.isoCopyDir == "C:\\Program Files (x86)\\otvdm\\sources\\EJ");
    TEST_CHECK(a.cleanupIsoCopy == true);
    TEST_CHECK(a.perAppIniOverrides.size() == 1);
    TEST_CHECK(a.perAppIniOverrides[0].entries[0].second == "120");
    TEST_CHECK(a.steps.size() == 3);
    TEST_CHECK(a.steps[0].type == RecordedStep::Type::WaitWindow);
    TEST_CHECK(a.steps[1].type == RecordedStep::Type::SetText);
    TEST_CHECK(a.steps[1].text == "C:\\EJ");
    TEST_CHECK(a.steps[2].type == RecordedStep::Type::ClickButton);
    TEST_CHECK(a.steps[2].caption == "&Next >");
}

static void TestIniModel() {
    const auto& schema = GetOtvdmIniSchema();
    TEST_CHECK(!schema.empty());

    const std::string tmpl =
        "; Header comment\r\n"
        "[otvdm]\r\n"
        "; Fix screen size\r\n"
        ";FixScreenSize=0\r\n"
        ";AdjustDPI=120\r\n";

    std::vector<IniSectionOverrides> overrides = {
        {"otvdm", {{"FixScreenSize", "1"}}},
        {"EnumFontLimitation", {{"MS Serif", "1"}}}
    };

    std::string applied = ApplyIniOverridesToTemplate(overrides, tmpl);
    TEST_CHECK(applied.find("; Fix screen size\r\nFixScreenSize=1\r\n") != std::string::npos);
    TEST_CHECK(applied.find(";AdjustDPI=120\r\n") != std::string::npos);
    TEST_CHECK(applied.find("[EnumFontLimitation]\r\nMS Serif=1\r\n") != std::string::npos);

    auto extracted = ExtractIniOverridesFromContent(applied);
    TEST_CHECK(extracted.size() == 2);
    TEST_CHECK(extracted[0].section == "otvdm");
    TEST_CHECK(extracted[0].entries.size() == 1);
    TEST_CHECK(extracted[0].entries[0].first == "FixScreenSize");
    TEST_CHECK(extracted[0].entries[0].second == "1");
    TEST_CHECK(extracted[1].section == "EnumFontLimitation");

    // Multi-value ISO= lines should be preserved in order
    const std::string isoTmpl = "[otvdm]\r\n;ISO=\r\n;UnmountISO=1\r\n";
    std::vector<IniSectionOverrides> isoOverrides = {
        {"otvdm", {{"ISO", "disc1.iso,E"}, {"ISO", "disc2.iso,F"}}}
    };
    std::string isoApplied = ApplyIniOverridesToTemplate(isoOverrides, isoTmpl);
    TEST_CHECK(isoApplied.find("ISO=disc1.iso,E\r\nISO=disc2.iso,F\r\n") != std::string::npos);

    // Integer min/max bounds are populated for Int options
    bool checkedRgb = false;
    for (const auto& def : schema) {
        if (std::string(def.key) == "DWMDesktopDCFixBackgroundColorR") {
            TEST_CHECK(def.kind == IniValueKind::Int);
            TEST_CHECK(def.minInt == 0 && def.maxInt == 255);
            checkedRgb = true;
        }
    }
    TEST_CHECK(checkedRgb);
}

int main() {
    TestJsonLite();
    TestPlaybackFileRoundTrip();
    TestIniModel();
    std::cout << "All Phase 1 tests passed!\n";
    return 0;
}
