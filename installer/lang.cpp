#include "lang.h"

#include <cwctype>

namespace {

struct LangEntry {
    const wchar_t* tag;
    LANGID langId;
    bool rtl;
};

constexpr LangEntry kSupportedLangs[] = {
    {L"en-US", MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US), false},
    {L"en-GB", MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_UK), false},
    {L"fr-FR", MAKELANGID(LANG_FRENCH, SUBLANG_FRENCH), false},
    {L"fr-CA", MAKELANGID(LANG_FRENCH, SUBLANG_FRENCH_CANADIAN), false},
    {L"it-IT", MAKELANGID(LANG_ITALIAN, SUBLANG_ITALIAN), false},
    {L"de-DE", MAKELANGID(LANG_GERMAN, SUBLANG_GERMAN), false},
    {L"es-ES", MAKELANGID(LANG_SPANISH, SUBLANG_SPANISH_MODERN), false},
    {L"es-MX", MAKELANGID(LANG_SPANISH, SUBLANG_SPANISH_MEXICAN), false},
    {L"ja-JP", MAKELANGID(LANG_JAPANESE, SUBLANG_JAPANESE_JAPAN), false},
    {L"zh-CN", MAKELANGID(LANG_CHINESE, SUBLANG_CHINESE_SIMPLIFIED), false},
    {L"zh-TW", MAKELANGID(LANG_CHINESE, SUBLANG_CHINESE_TRADITIONAL), false},
    {L"ko-KR", MAKELANGID(LANG_KOREAN, SUBLANG_KOREAN), false},
    {L"pt-BR", MAKELANGID(LANG_PORTUGUESE, SUBLANG_PORTUGUESE_BRAZILIAN), false},
    {L"pt-PT", MAKELANGID(LANG_PORTUGUESE, SUBLANG_PORTUGUESE), false},
    {L"ru-RU", MAKELANGID(LANG_RUSSIAN, SUBLANG_RUSSIAN_RUSSIA), false},
    {L"nl-NL", MAKELANGID(LANG_DUTCH, SUBLANG_DUTCH), false},
    {L"pl-PL", MAKELANGID(LANG_POLISH, SUBLANG_POLISH_POLAND), false},
    {L"tr-TR", MAKELANGID(LANG_TURKISH, SUBLANG_TURKISH_TURKEY), false},
    {L"nb-NO", MAKELANGID(LANG_NORWEGIAN, SUBLANG_NORWEGIAN_BOKMAL), false},
    {L"uk-UA", MAKELANGID(LANG_UKRAINIAN, SUBLANG_UKRAINIAN_UKRAINE), false},
    {L"vi-VN", MAKELANGID(LANG_VIETNAMESE, SUBLANG_VIETNAMESE_VIETNAM), false},
    {L"id-ID", MAKELANGID(LANG_INDONESIAN, SUBLANG_INDONESIAN_INDONESIA), false},
    {L"hi-IN", MAKELANGID(LANG_HINDI, SUBLANG_HINDI_INDIA), false},
    {L"sv-SE", MAKELANGID(LANG_SWEDISH, SUBLANG_SWEDISH), false},
    {L"da-DK", MAKELANGID(LANG_DANISH, SUBLANG_DANISH_DENMARK), false},
    {L"fi-FI", MAKELANGID(LANG_FINNISH, SUBLANG_FINNISH_FINLAND), false},
    {L"el-GR", MAKELANGID(LANG_GREEK, SUBLANG_GREEK_GREECE), false},
    {L"cs-CZ", MAKELANGID(LANG_CZECH, SUBLANG_CZECH_CZECH_REPUBLIC), false},
    {L"hu-HU", MAKELANGID(LANG_HUNGARIAN, SUBLANG_HUNGARIAN_HUNGARY), false},
    {L"ro-RO", MAKELANGID(LANG_ROMANIAN, SUBLANG_ROMANIAN_ROMANIA), false},
    {L"bg-BG", MAKELANGID(LANG_BULGARIAN, SUBLANG_BULGARIAN_BULGARIA), false},
    {L"hr-HR", MAKELANGID(LANG_CROATIAN, SUBLANG_CROATIAN_CROATIA), false},
    {L"sk-SK", MAKELANGID(LANG_SLOVAK, SUBLANG_SLOVAK_SLOVAKIA), false},
    {L"sl-SI", MAKELANGID(LANG_SLOVENIAN, SUBLANG_SLOVENIAN_SLOVENIA), false},
    {L"lt-LT", MAKELANGID(LANG_LITHUANIAN, SUBLANG_LITHUANIAN), false},
    {L"lv-LV", MAKELANGID(LANG_LATVIAN, SUBLANG_LATVIAN_LATVIA), false},
    {L"et-EE", MAKELANGID(LANG_ESTONIAN, SUBLANG_ESTONIAN_ESTONIA), false},
    {L"th-TH", MAKELANGID(LANG_THAI, SUBLANG_THAI_THAILAND), false},
    {L"he-IL", MAKELANGID(LANG_HEBREW, SUBLANG_HEBREW_ISRAEL), true},
    {L"ar-SA", MAKELANGID(LANG_ARABIC, SUBLANG_ARABIC_SAUDI_ARABIA), true},
};

} // namespace

void InitializeInstallerLanguage(const std::wstring& langTagOverride) {
    LANGID activeLang = GetUserDefaultUILanguage();
    bool isRtl = (PRIMARYLANGID(activeLang) == LANG_HEBREW || PRIMARYLANGID(activeLang) == LANG_ARABIC);

    if (!langTagOverride.empty()) {
        for (const auto& entry : kSupportedLangs) {
            if (_wcsicmp(langTagOverride.c_str(), entry.tag) == 0) {
                activeLang = entry.langId;
                isRtl = entry.rtl;
                SetThreadUILanguage(activeLang);
                break;
            }
        }
    }

    if (isRtl) {
        SetProcessDefaultLayout(LAYOUT_RTL);
    }
}

std::wstring LoadLocString(UINT id, const wchar_t* fallback) {
    const wchar_t* ptr = nullptr;
    int len = LoadStringW(GetModuleHandleW(nullptr), id, reinterpret_cast<LPWSTR>(&ptr), 0);
    if (len > 0 && ptr) {
        return std::wstring(ptr, static_cast<size_t>(len));
    }
    return fallback ? std::wstring(fallback) : L"";
}

std::wstring FormatLocString(UINT id, const wchar_t* fallback, const std::vector<std::wstring>& args) {
    std::wstring fmt = LoadLocString(id, fallback);
    if (args.empty()) return fmt;
    std::vector<DWORD_PTR> ptrs;
    ptrs.reserve(args.size());
    for (const auto& a : args) ptrs.push_back(reinterpret_cast<DWORD_PTR>(a.c_str()));
    LPWSTR buf = nullptr;
    DWORD len = FormatMessageW(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_STRING | FORMAT_MESSAGE_ARGUMENT_ARRAY,
        fmt.c_str(), 0, 0, reinterpret_cast<LPWSTR>(&buf), 0,
        reinterpret_cast<va_list*>(ptrs.data()));
    if (len == 0 || !buf) return fmt;
    std::wstring res(buf, len);
    LocalFree(buf);
    return res;
}
