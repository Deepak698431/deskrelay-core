#ifndef DESKRELAY_BRAND_CONFIG_HPP
#define DESKRELAY_BRAND_CONFIG_HPP

namespace brand {

inline constexpr wchar_t APP_DISPLAY_NAME[] = L"DeskRelay Core";
inline constexpr char APP_NAME_UTF8[] = "DeskRelay";
inline constexpr wchar_t APP_DATA_DIR_NAME[] = L"DeskRelay";
inline constexpr wchar_t APP_LEGACY_DATA_DIR_NAME[] = L"LocalClipboardBridge";
inline constexpr char APP_VERSION[] = "1.0.0";
inline constexpr wchar_t APP_MUTEX_NAME[] = L"Local\\DeskRelay_SingleInstance";

} // namespace brand

#endif // DESKRELAY_BRAND_CONFIG_HPP