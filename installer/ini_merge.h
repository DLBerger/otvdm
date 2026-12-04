#pragma once

#include <string>

struct IniMergeStats {
    int mergedKeys = 0;
    int preservedCustomKeys = 0;
    int addedSections = 0;
};

// Merges user settings from |oldContent| into the new template |newContent|.
// - Preserves all comments, formatting, and new keys/sections from |newContent|.
// - Uncomments and applies matching ;Key=Default template lines from |newContent|
//   when |oldContent| has an active Key=Value in the same section.
// - Updates active Key=Value lines in |newContent| with values from |oldContent|.
// - Preserves any custom keys or custom sections from |oldContent| that are not
//   present in |newContent|.
std::string MergeOtvdmIniContent(const std::string& oldContent,
                                 const std::string& newContent,
                                 IniMergeStats* stats = nullptr);

// Reads |oldIniPath| and |newIniPath|, merges them, and writes the result to
// |outIniPath|. Returns true on success.
bool MergeOtvdmIniFiles(const std::wstring& oldIniPath,
                        const std::wstring& newIniPath,
                        const std::wstring& outIniPath,
                        IniMergeStats* stats = nullptr);
