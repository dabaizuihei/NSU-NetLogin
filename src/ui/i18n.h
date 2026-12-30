#pragma once
#include <wx/string.h>
#include <wx/intl.h>

/* Language mode: 0 = follow system (default), 1 = Chinese, 2 = English */
extern int g_nsu_lang_mode;

inline bool NsuUseEnglish() {
    if (g_nsu_lang_mode == 1) return false;
    if (g_nsu_lang_mode == 2) return true;
    static const bool sys_english = []() {
        int l = wxLocale::GetSystemLanguage();
        switch (l) {
            case wxLANGUAGE_CHINESE:
            case wxLANGUAGE_CHINESE_CHINA:
            case wxLANGUAGE_CHINESE_HONGKONG:
            case wxLANGUAGE_CHINESE_MACAO:
            case wxLANGUAGE_CHINESE_SINGAPORE:
            case wxLANGUAGE_CHINESE_TAIWAN:
            case wxLANGUAGE_CHINESE_SIMPLIFIED_HONGKONG:
            case wxLANGUAGE_CHINESE_SIMPLIFIED_MACAO:
            case wxLANGUAGE_CHINESE_SIMPLIFIED_EXPLICIT:
            case wxLANGUAGE_CHINESE_TRADITIONAL_EXPLICIT:
                return false;
            default:
                return true;
        }
    }();
    return sys_english;
}

inline wxString Tr(const char *zh, const char *en) {
    return wxString::FromUTF8(NsuUseEnglish() ? (en ? en : "") : (zh ? zh : ""));
}
