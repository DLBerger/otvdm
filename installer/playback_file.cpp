#include "playback_file.h"
#include "json_lite.h"

#include <filesystem>
#include <fstream>
#include <sstream>
#include <windows.h>

namespace {

std::string StepTypeToString(RecordedStep::Type t) {
    switch (t) {
    case RecordedStep::Type::WaitWindow: return "WaitWindow";
    case RecordedStep::Type::SetText: return "SetText";
    case RecordedStep::Type::SetCheck: return "SetCheck";
    case RecordedStep::Type::SelectItem: return "SelectItem";
    case RecordedStep::Type::ClickButton: return "ClickButton";
    case RecordedStep::Type::ClickRelative: return "ClickRelative";
    case RecordedStep::Type::SendKeys: return "SendKeys";
    }
    return "WaitWindow";
}

bool StringToStepType(const std::string& s, RecordedStep::Type& out) {
    if (s == "WaitWindow") { out = RecordedStep::Type::WaitWindow; return true; }
    if (s == "SetText") { out = RecordedStep::Type::SetText; return true; }
    if (s == "SetCheck") { out = RecordedStep::Type::SetCheck; return true; }
    if (s == "SelectItem") { out = RecordedStep::Type::SelectItem; return true; }
    if (s == "ClickButton") { out = RecordedStep::Type::ClickButton; return true; }
    if (s == "ClickRelative") { out = RecordedStep::Type::ClickRelative; return true; }
    if (s == "SendKeys") { out = RecordedStep::Type::SendKeys; return true; }
    return false;
}

JsonValue SerializeIniOverrides(const std::vector<IniSectionOverrides>& overrides) {
    JsonValue obj = JsonValue::MakeObject();
    for (const auto& sec : overrides) {
        JsonValue secObj = JsonValue::MakeObject();
        for (const auto& kv : sec.entries) {
            secObj.Set(kv.first, JsonValue::MakeString(kv.second));
        }
        obj.Set(sec.section, std::move(secObj));
    }
    return obj;
}

void DeserializeIniOverrides(const JsonValue* obj, std::vector<IniSectionOverrides>& out) {
    out.clear();
    if (!obj || !obj->IsObject()) return;
    for (const auto& secKv : obj->objVal) {
        if (!secKv.second.IsObject()) continue;
        IniSectionOverrides sec;
        sec.section = secKv.first;
        for (const auto& entryKv : secKv.second.objVal) {
            if (entryKv.second.IsString()) {
                sec.entries.emplace_back(entryKv.first, entryKv.second.strVal);
            } else if (entryKv.second.IsInt()) {
                sec.entries.emplace_back(entryKv.first, std::to_string(entryKv.second.intVal));
            } else if (entryKv.second.IsBool()) {
                sec.entries.emplace_back(entryKv.first, entryKv.second.boolVal ? "1" : "0");
            }
        }
        out.push_back(std::move(sec));
    }
}

JsonValue SerializeStep(const RecordedStep& step) {
    JsonValue obj = JsonValue::MakeObject();
    obj.Set("type", JsonValue::MakeString(StepTypeToString(step.type)));
    switch (step.type) {
    case RecordedStep::Type::WaitWindow:
        obj.Set("title", JsonValue::MakeString(step.title));
        if (!step.className.empty()) obj.Set("className", JsonValue::MakeString(step.className));
        obj.Set("timeoutMs", JsonValue::MakeInt(step.timeoutMs));
        break;
    case RecordedStep::Type::SetText:
        if (step.controlId != 0) obj.Set("controlId", JsonValue::MakeInt(step.controlId));
        if (step.childIndex >= 0) obj.Set("childIndex", JsonValue::MakeInt(step.childIndex));
        if (!step.className.empty()) obj.Set("className", JsonValue::MakeString(step.className));
        obj.Set("text", JsonValue::MakeString(step.text));
        if (step.isMasked) obj.Set("isMasked", JsonValue::MakeBool(true));
        break;
    case RecordedStep::Type::SetCheck:
        if (step.controlId != 0) obj.Set("controlId", JsonValue::MakeInt(step.controlId));
        if (step.childIndex >= 0) obj.Set("childIndex", JsonValue::MakeInt(step.childIndex));
        if (!step.className.empty()) obj.Set("className", JsonValue::MakeString(step.className));
        if (!step.caption.empty()) obj.Set("caption", JsonValue::MakeString(step.caption));
        obj.Set("checked", JsonValue::MakeBool(step.checked));
        break;
    case RecordedStep::Type::SelectItem:
        if (step.controlId != 0) obj.Set("controlId", JsonValue::MakeInt(step.controlId));
        if (step.childIndex >= 0) obj.Set("childIndex", JsonValue::MakeInt(step.childIndex));
        if (!step.className.empty()) obj.Set("className", JsonValue::MakeString(step.className));
        if (!step.itemText.empty()) obj.Set("itemText", JsonValue::MakeString(step.itemText));
        if (step.index >= 0) obj.Set("index", JsonValue::MakeInt(step.index));
        break;
    case RecordedStep::Type::ClickButton:
        if (step.controlId != 0) obj.Set("controlId", JsonValue::MakeInt(step.controlId));
        if (step.childIndex >= 0) obj.Set("childIndex", JsonValue::MakeInt(step.childIndex));
        if (!step.className.empty()) obj.Set("className", JsonValue::MakeString(step.className));
        if (!step.caption.empty()) obj.Set("caption", JsonValue::MakeString(step.caption));
        if (!step.itemText.empty()) obj.Set("itemText", JsonValue::MakeString(step.itemText));
        if (!step.button.empty() && step.button != "left") obj.Set("button", JsonValue::MakeString(step.button));
        break;
    case RecordedStep::Type::ClickRelative:
        obj.Set("xPercent", JsonValue::MakeDouble(step.xPercent));
        obj.Set("yPercent", JsonValue::MakeDouble(step.yPercent));
        obj.Set("button", JsonValue::MakeString(step.button));
        break;
    case RecordedStep::Type::SendKeys:
        obj.Set("keys", JsonValue::MakeString(step.keys));
        break;
    }
    return obj;
}

bool DeserializeStep(const JsonValue& obj, RecordedStep& out, std::string& err) {
    if (!obj.IsObject()) {
        err = "Step must be a JSON object";
        return false;
    }
    std::string typeStr = obj.GetString("type");
    if (!StringToStepType(typeStr, out.type)) {
        err = "Unknown step type: " + typeStr;
        return false;
    }
    out.title = obj.GetString("title");
    out.className = obj.GetString("className");
    out.timeoutMs = static_cast<int>(obj.GetInt("timeoutMs", 30000));
    out.controlId = static_cast<int>(obj.GetInt("controlId", 0));
    out.childIndex = static_cast<int>(obj.GetInt("childIndex", -1));
    out.caption = obj.GetString("caption");
    out.text = obj.GetString("text");
    out.isMasked = obj.GetBool("isMasked", false);
    out.checked = obj.GetBool("checked", false);
    out.itemText = obj.GetString("itemText");
    out.index = static_cast<int>(obj.GetInt("index", -1));
    out.xPercent = obj.GetDouble("xPercent", 0.0);
    out.yPercent = obj.GetDouble("yPercent", 0.0);
    out.button = obj.GetString("button", "left");
    out.keys = obj.GetString("keys");
    return true;
}

} // namespace

std::string SerializeOtvdmPlan(const OtvdmPlan& plan) {
    JsonValue root = JsonValue::MakeObject();
    root.Set("schemaVersion", JsonValue::MakeInt(plan.schemaVersion));

    JsonValue otvdmObj = JsonValue::MakeObject();
    otvdmObj.Set("action", JsonValue::MakeString(plan.otvdm.action));
    otvdmObj.Set("installDir", JsonValue::MakeString(plan.otvdm.installDir));
    otvdmObj.Set("hideConsole", JsonValue::MakeBool(plan.otvdm.hideConsole));
    otvdmObj.Set("mergeIni", JsonValue::MakeBool(plan.otvdm.mergeIni));
    otvdmObj.Set("preserveWindows", JsonValue::MakeBool(plan.otvdm.preserveWindows));
    otvdmObj.Set("createShortcuts", JsonValue::MakeBool(plan.otvdm.createShortcuts));
    otvdmObj.Set("associateHlp", JsonValue::MakeBool(plan.otvdm.associateHlp));
    root.Set("otvdm", std::move(otvdmObj));

    root.Set("mainIniOverrides", SerializeIniOverrides(plan.mainIniOverrides));

    JsonValue appsArr = JsonValue::MakeArray();
    for (const auto& app : plan.applications) {
        JsonValue appObj = JsonValue::MakeObject();
        appObj.Set("name", JsonValue::MakeString(app.name));
        appObj.Set("sourceType", JsonValue::MakeString(app.sourceType));
        if (!app.otvdmPath.empty()) appObj.Set("otvdmPath", JsonValue::MakeString(app.otvdmPath));
        if (!app.isoPath.empty()) appObj.Set("isoPath", JsonValue::MakeString(app.isoPath));
        if (app.sourceType == "iso") {
            appObj.Set("isoMode", JsonValue::MakeString(app.isoMode));
            if (!app.isoCopyDir.empty()) appObj.Set("isoCopyDir", JsonValue::MakeString(app.isoCopyDir));
            appObj.Set("cleanupIsoCopy", JsonValue::MakeBool(app.cleanupIsoCopy));
            appObj.Set("useAutorun", JsonValue::MakeBool(app.useAutorun));
        }
        if (app.sourceType != "otvdm") {
            appObj.Set("exePath", JsonValue::MakeString(app.exePath));
        }
        if (!app.exeArgs.empty()) appObj.Set("exeArgs", JsonValue::MakeString(app.exeArgs));
        if (!app.targetDir.empty()) appObj.Set("targetDir", JsonValue::MakeString(app.targetDir));
        if (app.is32BitWith16BitInstaller) appObj.Set("is32BitWith16BitInstaller", JsonValue::MakeBool(true));
        if (app.sourceType != "otvdm") {
            if (!app.postInstallExe.empty()) appObj.Set("postInstallExe", JsonValue::MakeString(app.postInstallExe));
            if (!app.postInstallArgs.empty()) appObj.Set("postInstallArgs", JsonValue::MakeString(app.postInstallArgs));
            if (app.postInstallAutoClose) appObj.Set("postInstallAutoClose", JsonValue::MakeBool(true));
            if (!app.postInstallScript.empty()) appObj.Set("postInstallScript", JsonValue::MakeString(app.postInstallScript));
            if (app.postInstallScriptShowConsole) appObj.Set("postInstallScriptShowConsole", JsonValue::MakeBool(true));
            if (!app.preUninstallScript.empty()) appObj.Set("preUninstallScript", JsonValue::MakeString(app.preUninstallScript));
            if (app.preUninstallScriptShowConsole) appObj.Set("preUninstallScriptShowConsole", JsonValue::MakeBool(true));
        }
        if (!app.perAppIniOverrides.empty()) {
            appObj.Set("perAppIniOverrides", SerializeIniOverrides(app.perAppIniOverrides));
        }

        if (app.sourceType != "otvdm") {
            JsonValue stepsArr = JsonValue::MakeArray();
            for (const auto& step : app.steps) {
                stepsArr.arrVal.push_back(SerializeStep(step));
            }
            appObj.Set("steps", std::move(stepsArr));
        }
        appsArr.arrVal.push_back(std::move(appObj));
    }
    root.Set("applications", std::move(appsArr));

    return DumpJson(root, 2);
}

bool DeserializeOtvdmPlan(const std::string& jsonText, OtvdmPlan& outPlan, std::string& errorOut) {
    JsonValue root;
    if (!ParseJson(jsonText, root, errorOut)) {
        return false;
    }
    if (!root.IsObject()) {
        errorOut = "Root JSON value must be an object";
        return false;
    }

    outPlan = OtvdmPlan{};
    outPlan.schemaVersion = static_cast<int>(root.GetInt("schemaVersion", 1));
    if (outPlan.schemaVersion < 1 || outPlan.schemaVersion > 1) {
        errorOut = "Unsupported .otvdm schemaVersion: " + std::to_string(outPlan.schemaVersion);
        return false;
    }

    if (const JsonValue* otvdmObj = root.Find("otvdm")) {
        if (!otvdmObj->IsObject()) {
            errorOut = "'otvdm' must be an object";
            return false;
        }
        outPlan.otvdm.action = otvdmObj->GetString("action", "install");
        outPlan.otvdm.installDir = otvdmObj->GetString("installDir");
        outPlan.otvdm.hideConsole = otvdmObj->GetBool("hideConsole", true);
        outPlan.otvdm.mergeIni = otvdmObj->GetBool("mergeIni", true);
        outPlan.otvdm.preserveWindows = otvdmObj->GetBool("preserveWindows", true);
        outPlan.otvdm.createShortcuts = otvdmObj->GetBool("createShortcuts", true);
        outPlan.otvdm.associateHlp = otvdmObj->GetBool("associateHlp", true);
    }

    DeserializeIniOverrides(root.Find("mainIniOverrides"), outPlan.mainIniOverrides);

    if (const JsonValue* appsArr = root.Find("applications")) {
        if (!appsArr->IsArray()) {
            errorOut = "'applications' must be an array";
            return false;
        }
        for (const auto& item : appsArr->arrVal) {
            if (!item.IsObject()) {
                errorOut = "Each application entry must be an object";
                return false;
            }
            AppInstallPlan app;
            app.name = item.GetString("name");
            app.sourceType = item.GetString("sourceType", "exe");
            app.otvdmPath = item.GetString("otvdmPath");
            app.isoPath = item.GetString("isoPath");
            app.isoMode = item.GetString("isoMode", "mount");
            app.isoCopyDir = item.GetString("isoCopyDir");
            app.cleanupIsoCopy = item.GetBool("cleanupIsoCopy", true);
            app.useAutorun = item.GetBool("useAutorun", true);
            app.exePath = item.GetString("exePath");
            app.exeArgs = item.GetString("exeArgs");
            app.targetDir = item.GetString("targetDir");
            app.is32BitWith16BitInstaller = item.GetBool("is32BitWith16BitInstaller", false);
            app.postInstallExe = item.GetString("postInstallExe");
            app.postInstallArgs = item.GetString("postInstallArgs");
            app.postInstallAutoClose = item.GetBool("postInstallAutoClose", false);
            app.postInstallScript = item.GetString("postInstallScript");
            app.postInstallScriptShowConsole = item.GetBool("postInstallScriptShowConsole", false);
            app.preUninstallScript = item.GetString("preUninstallScript");
            app.preUninstallScriptShowConsole = item.GetBool("preUninstallScriptShowConsole", false);
            DeserializeIniOverrides(item.Find("perAppIniOverrides"), app.perAppIniOverrides);

            if (const JsonValue* stepsArr = item.Find("steps")) {
                if (!stepsArr->IsArray()) {
                    errorOut = "'steps' must be an array";
                    return false;
                }
                for (const auto& stepVal : stepsArr->arrVal) {
                    RecordedStep step;
                    if (!DeserializeStep(stepVal, step, errorOut)) {
                        return false;
                    }
                    app.steps.push_back(std::move(step));
                }
            }
            outPlan.applications.push_back(std::move(app));
        }
    }

    return true;
}

bool SaveOtvdmPlanFile(const std::wstring& path, const OtvdmPlan& plan, std::string& errorOut) {
    std::string content = SerializeOtvdmPlan(plan);
    std::ofstream out(path.c_str(), std::ios::binary | std::ios::trunc);
    if (!out) {
        errorOut = "Failed to open .otvdm file for writing";
        return false;
    }
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
    if (!out.good()) {
        errorOut = "Failed while writing .otvdm file";
        return false;
    }
    return true;
}

bool LoadOtvdmPlanFile(const std::wstring& path, OtvdmPlan& outPlan, std::string& errorOut) {
    std::ifstream in(path.c_str(), std::ios::binary);
    if (!in) {
        errorOut = "Failed to open .otvdm file for reading";
        return false;
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    return DeserializeOtvdmPlan(ss.str(), outPlan, errorOut);
}

std::string IniOverridesToIniText(const std::vector<IniSectionOverrides>& overrides) {
    std::ostringstream oss;
    for (const auto& sec : overrides) {
        if (sec.entries.empty()) continue;
        oss << "[" << sec.section << "]\r\n";
        for (const auto& kv : sec.entries) {
            oss << kv.first << "=" << kv.second << "\r\n";
        }
        oss << "\r\n";
    }
    return oss.str();
}

bool IsRelativeOtvdmPath(const std::wstring& p) {
    if (p.empty()) return false;
    if (p[0] == L'\\' || p[0] == L'/') return false;
    if (p.size() >= 2 && p[1] == L':') return false;
    return true;
}

std::wstring MakeRelativeOtvdmPath(const std::wstring& baseDir, const std::wstring& fullPath) {
    if (fullPath.empty() || IsRelativeOtvdmPath(fullPath)) return fullPath;
    namespace fs = std::filesystem;
    if (!baseDir.empty()) {
        std::error_code ec;
        fs::path rel = fs::relative(fs::path(fullPath), fs::path(baseDir), ec);
        if (!ec && !rel.empty()) {
            std::wstring s = rel.wstring();
            while (!s.empty() && (s[0] == L'\\' || s[0] == L'/')) s.erase(s.begin());
            if (!s.empty() && IsRelativeOtvdmPath(s)) return s;
        }
    }
    std::wstring s = fullPath;
    if (s.size() >= 2 && s[1] == L':') s.erase(0, 2);
    while (!s.empty() && (s[0] == L'\\' || s[0] == L'/')) s.erase(s.begin());
    return s;
}

std::wstring ResolvePathRelativeToOtvdmDir(const std::wstring& otvdmDir, const std::wstring& storedPath) {
    if (storedPath.empty()) return L"";
    namespace fs = std::filesystem;
    std::wstring expanded = storedPath;
    if (expanded.find(L'%') != std::wstring::npos) {
        wchar_t buf[MAX_PATH] = {};
        DWORD n = ExpandEnvironmentStringsW(expanded.c_str(), buf, MAX_PATH);
        if (n > 0 && n < MAX_PATH) expanded = buf;
    }

    std::error_code ec;
    bool isRel = IsRelativeOtvdmPath(expanded);
    if (!isRel && fs::exists(fs::path(expanded), ec)) {
        return expanded;
    }

    if (!otvdmDir.empty()) {
        fs::path base(otvdmDir);
        if (isRel) {
            fs::path cand = (base / expanded).lexically_normal();
            if (fs::exists(cand, ec)) return cand.wstring();
        }
        std::wstring tail = expanded;
        if (tail.size() >= 2 && tail[1] == L':') tail.erase(0, 2);
        while (!tail.empty() && (tail[0] == L'\\' || tail[0] == L'/')) tail.erase(tail.begin());
        while (!tail.empty()) {
            fs::path cand = (base / tail).lexically_normal();
            if (fs::exists(cand, ec)) return cand.wstring();
            size_t sep = tail.find_first_of(L"\\/");
            if (sep == std::wstring::npos) break;
            tail.erase(0, sep + 1);
            while (!tail.empty() && (tail[0] == L'\\' || tail[0] == L'/')) tail.erase(tail.begin());
        }
    }
    return L"";
}
