#include "ini_merge.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <map>
#include <sstream>
#include <vector>

namespace {

std::string Trim(const std::string& s) {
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

std::string ToLower(std::string s) {
    for (char& ch : s) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return s;
}

std::vector<std::string> SplitLines(const std::string& content) {
    std::vector<std::string> lines;
    std::string current;
    for (size_t i = 0; i < content.size(); ++i) {
        if (content[i] == '\r') {
            if (i + 1 < content.size() && content[i + 1] == '\n') {
                ++i;
            }
            lines.push_back(current);
            current.clear();
        } else if (content[i] == '\n') {
            lines.push_back(current);
            current.clear();
        } else {
            current.push_back(content[i]);
        }
    }
    if (!current.empty() || (!content.empty() && content.back() != '\n' && content.back() != '\r')) {
        lines.push_back(current);
    }
    return lines;
}

bool TryParseSectionHeader(const std::string& line, std::string& outSection) {
    std::string t = Trim(line);
    if (t.size() >= 2 && t.front() == '[' && t.back() == ']') {
        outSection = Trim(t.substr(1, t.size() - 2));
        return !outSection.empty();
    }
    return false;
}

bool TryParseKeyValue(const std::string& line, std::string& outKey, std::string& outValue) {
    std::string t = Trim(line);
    if (t.empty() || t[0] == ';' || t[0] == '#' || t[0] == '[') {
        return false;
    }
    size_t eq = t.find('=');
    if (eq == std::string::npos || eq == 0) {
        return false;
    }
    outKey = Trim(t.substr(0, eq));
    // Preserve leading/trailing spaces in value only if needed; Windows INI trims leading spaces after '='.
    outValue = t.substr(eq + 1);
    return !outKey.empty();
}

// Matches commented-out setting templates in otvdm.ini like ";EnableVisualStyle=0"
// or ";ISO=" or ";MS Serif=1", while ignoring prose comments like "; Example: ISO=..."
bool TryParseCommentedTemplateKey(const std::string& line, std::string& outKey) {
    if (line.size() < 3 || line[0] != ';') {
        return false;
    }
    // Prose comments in otvdm.ini have a space after ';' (e.g. "; Example: ISO=...")
    if (line[1] == ' ' || line[1] == '\t' || line[1] == '[') {
        return false;
    }
    size_t eq = line.find('=', 1);
    if (eq == std::string::npos || eq <= 1) {
        return false;
    }
    std::string candidate = Trim(line.substr(1, eq - 1));
    if (candidate.empty() || candidate.find(':') != std::string::npos) {
        return false;
    }
    outKey = candidate;
    return true;
}

struct OldEntry {
    std::string key;
    std::string keyLower;
    std::string value;
    bool merged = false;
};

struct OldSection {
    std::string name;
    std::string nameLower;
    std::vector<OldEntry> entries;
};

OldSection* FindSection(std::vector<OldSection>& sections, const std::string& nameLower) {
    for (auto& sec : sections) {
        if (sec.nameLower == nameLower) {
            return &sec;
        }
    }
    return nullptr;
}

OldEntry* FindEntry(OldSection* sec, const std::string& keyLower) {
    if (!sec) return nullptr;
    for (auto& e : sec->entries) {
        if (e.keyLower == keyLower) {
            return &e;
        }
    }
    return nullptr;
}

bool IsMultiValueKey(const std::string& keyLower) {
    return keyLower == "iso";
}

std::vector<OldSection> ParseOldIni(const std::string& oldContent) {
    std::vector<OldSection> sections;
    std::string currentSection;
    std::string currentSectionLower;

    for (const std::string& line : SplitLines(oldContent)) {
        std::string secName;
        if (TryParseSectionHeader(line, secName)) {
            currentSection = secName;
            currentSectionLower = ToLower(secName);
            if (!FindSection(sections, currentSectionLower)) {
                sections.push_back({currentSection, currentSectionLower, {}});
            }
            continue;
        }

        std::string key, value;
        if (TryParseKeyValue(line, key, value)) {
            OldSection* sec = FindSection(sections, currentSectionLower);
            if (!sec) {
                sections.push_back({currentSection, currentSectionLower, {}});
                sec = &sections.back();
            }
            std::string keyLower = ToLower(key);
            // Match Windows GetPrivateProfileString behavior for single-value keys,
            // while preserving repeated keys (such as ISO) in order.
            if (IsMultiValueKey(keyLower) || !FindEntry(sec, keyLower)) {
                sec->entries.push_back({key, keyLower, value, false});
            }
        }
    }
    return sections;
}

void FlushUnmergedKeysForSection(OldSection* sec,
                                 std::vector<std::string>& outLines,
                                 IniMergeStats* stats) {
    if (!sec) return;
    std::vector<std::string> extra;
    for (auto& e : sec->entries) {
        if (!e.merged) {
            extra.push_back(e.key + "=" + e.value);
            e.merged = true;
            if (stats) {
                ++stats->preservedCustomKeys;
            }
        }
    }
    if (extra.empty()) return;

    // Insert before trailing blank lines of the section so formatting stays clean.
    size_t insertPos = outLines.size();
    while (insertPos > 0 && Trim(outLines[insertPos - 1]).empty()) {
        --insertPos;
    }
    outLines.insert(outLines.begin() + static_cast<ptrdiff_t>(insertPos), extra.begin(), extra.end());
}

} // namespace

std::string MergeOtvdmIniContent(const std::string& oldContent,
                                 const std::string& newContent,
                                 IniMergeStats* stats) {
    if (stats) {
        *stats = IniMergeStats{};
    }

    std::vector<OldSection> oldSections = ParseOldIni(oldContent);
    std::vector<std::string> newLines = SplitLines(newContent);
    std::vector<std::string> outLines;
    outLines.reserve(newLines.size() + 16);

    std::string currentSectionLower;
    bool inAnySection = false;

    for (const std::string& line : newLines) {
        std::string secName;
        if (TryParseSectionHeader(line, secName)) {
            if (inAnySection) {
                FlushUnmergedKeysForSection(FindSection(oldSections, currentSectionLower), outLines, stats);
            }
            currentSectionLower = ToLower(secName);
            inAnySection = true;
            outLines.push_back(line);
            continue;
        }

        OldSection* sec = FindSection(oldSections, currentSectionLower);
        std::string key, value;
        auto emitMatchingEntries = [&](const std::string& keyLower) -> bool {
            OldEntry* first = FindEntry(sec, keyLower);
            if (!first || first->merged) return false;
            if (!IsMultiValueKey(keyLower)) {
                outLines.push_back(first->key + "=" + first->value);
                first->merged = true;
                if (stats) ++stats->mergedKeys;
                return true;
            }
            bool any = false;
            for (auto& e : sec->entries) {
                if (e.keyLower == keyLower && !e.merged) {
                    outLines.push_back(e.key + "=" + e.value);
                    e.merged = true;
                    if (stats) ++stats->mergedKeys;
                    any = true;
                }
            }
            return any;
        };
        if (TryParseKeyValue(line, key, value)) {
            if (emitMatchingEntries(ToLower(key))) {
                continue;
            }
        } else if (TryParseCommentedTemplateKey(line, key)) {
            if (emitMatchingEntries(ToLower(key))) {
                continue;
            }
        }

        outLines.push_back(line);
    }

    if (inAnySection) {
        FlushUnmergedKeysForSection(FindSection(oldSections, currentSectionLower), outLines, stats);
    }

    // Append any custom or previously-commented sections (e.g. [EnumFontLimitation])
    for (auto& sec : oldSections) {
        bool hasUnmerged = false;
        for (const auto& e : sec.entries) {
            if (!e.merged) {
                hasUnmerged = true;
                break;
            }
        }
        if (!hasUnmerged) continue;

        if (!outLines.empty() && !Trim(outLines.back()).empty()) {
            outLines.push_back("");
        }
        if (!sec.name.empty()) {
            outLines.push_back("[" + sec.name + "]");
            if (stats) {
                ++stats->addedSections;
            }
        }
        for (auto& e : sec.entries) {
            if (!e.merged) {
                outLines.push_back(e.key + "=" + e.value);
                e.merged = true;
                if (stats) {
                    ++stats->preservedCustomKeys;
                }
            }
        }
    }

    std::ostringstream oss;
    for (size_t i = 0; i < outLines.size(); ++i) {
        oss << outLines[i] << "\r\n";
    }
    return oss.str();
}

bool MergeOtvdmIniFiles(const std::wstring& oldIniPath,
                        const std::wstring& newIniPath,
                        const std::wstring& outIniPath,
                        IniMergeStats* stats) {
    auto readFile = [](const std::wstring& path, std::string& out) -> bool {
        std::ifstream f(path.c_str(), std::ios::binary);
        if (!f) return false;
        std::ostringstream ss;
        ss << f.rdbuf();
        out = ss.str();
        return true;
    };

    std::string oldContent;
    std::string newContent;
    if (!readFile(oldIniPath, oldContent)) return false;
    if (!readFile(newIniPath, newContent)) return false;

    std::string merged = MergeOtvdmIniContent(oldContent, newContent, stats);

    std::ofstream out(outIniPath.c_str(), std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out.write(merged.data(), static_cast<std::streamsize>(merged.size()));
    return out.good();
}
