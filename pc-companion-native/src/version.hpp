#ifndef NOMI_VERSION_HPP
#define NOMI_VERSION_HPP

#define NOMI_VERSION_MAJOR 1
#define NOMI_VERSION_MINOR 6
#define NOMI_VERSION_PATCH 0
#define NOMI_VERSION_BUILD 0

#define NOMI_VERSION_STR "1.6.0"
#define NOMI_VERSION_STR_4 "1.6.0.0"
#define NOMI_VERSION_WSTR L"1.6.0"

#define NOMI_GITHUB_REPO "sanwecn/Micwatch"
#define NOMI_RELEASES_URL L"https://github.com/sanwecn/Micwatch/releases/latest"
#define NOMI_UPDATE_API_HOST L"api.github.com"
#define NOMI_UPDATE_API_PATH L"/repos/sanwecn/Micwatch/releases/latest"

#ifdef __cplusplus
#include <cstdint>

namespace nomi {

inline constexpr uint8_t STREAM_PROTOCOL_VERSION = 2;
inline constexpr uint8_t STREAM_PROTOCOL_MIN_VERSION = 1;

} // namespace nomi
#endif

#endif // NOMI_VERSION_HPP
