#pragma once

#include "playback_file.h"

#include <string>
#include <vector>

enum class IniCategory {
    Display,
    VmCpu,
    Directories,
    FontsCompat,
    DebugIso
};

enum class IniValueKind {
    Bool01,
    Int,
    Enum,
    String
};

enum class IniPathHint {
    None,
    Directory,
    File
};

struct IniOptionDef {
    const char* key;
    IniCategory category;
    IniValueKind kind;
    IniPathHint pathHint;
    const char* defaultValue;
    const char* description;
    std::vector<const char*> enumChoices;
    std::vector<const char*> enumLabels;
    bool allowMultiple = false;
    int minInt = 0;
    int maxInt = 0;
};

// Returns the full schema of known [otvdm] options matching otvdm.ini.
const std::vector<IniOptionDef>& GetOtvdmIniSchema();

// Parses active (uncommented) [Section] Key=Value entries from INI content.
std::vector<IniSectionOverrides> ExtractIniOverridesFromContent(const std::string& iniContent);

// Applies |overrides| onto |templateIniContent| via MergeOtvdmIniContent,
// preserving all comments and documentation in |templateIniContent|.
std::string ApplyIniOverridesToTemplate(const std::vector<IniSectionOverrides>& overrides,
                                        const std::string& templateIniContent);
