cmake_minimum_required(VERSION 3.20)
project(RifleXEssentials LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# Static CRT -> one standalone exe, no VC++ redist needed
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# WebView2 SDK: nuget install Microsoft.Web.WebView2 -OutputDirectory packages -ExcludeVersion
set(WEBVIEW2_DIR "" CACHE PATH "Path to the Microsoft.Web.WebView2 NuGet package")
if(NOT WEBVIEW2_DIR)
  file(GLOB _wv2 "${CMAKE_SOURCE_DIR}/packages/Microsoft.Web.WebView2*")
  list(LENGTH _wv2 _n)
  if(_n EQUAL 0)
    message(FATAL_ERROR "WebView2 SDK not found. Run: nuget install Microsoft.Web.WebView2 -OutputDirectory packages -ExcludeVersion")
  endif()
  list(GET _wv2 0 WEBVIEW2_DIR)
endif()

if(CMAKE_SIZEOF_VOID_P EQUAL 8)
  set(_arch x64)
else()
  set(_arch x86)
endif()

# Version is injected by CI from the git tag (v1.2.3 -> 1.2.3) so the exe's own version
# always matches its GitHub release; otherwise auto-update would loop on a mismatch.
set(APP_VERSION "1.0.0" CACHE STRING "Application version (x.y.z)")
if(NOT APP_VERSION MATCHES "^[0-9]+\\.[0-9]+\\.[0-9]+$")
  message(FATAL_ERROR "APP_VERSION must look like 1.2.3, got '${APP_VERSION}'")
endif()
string(REPLACE "." "," APP_VERSION_COMMA "${APP_VERSION},0")
configure_file(src/version.h.in ${CMAKE_BINARY_DIR}/version.h @ONLY)

set(UI_HTML  "${CMAKE_SOURCE_DIR}/ui/index.html")
set(APP_ICON "${CMAKE_SOURCE_DIR}/src/app.ico")
configure_file(src/app.rc.in ${CMAKE_BINARY_DIR}/app.rc @ONLY)
set_source_files_properties(${CMAKE_BINARY_DIR}/app.rc PROPERTIES OBJECT_DEPENDS "${UI_HTML};${APP_ICON}")

add_executable(RifleXEssentials WIN32
  src/main.cpp
  ${CMAKE_BINARY_DIR}/app.rc
  src/app.manifest)

target_include_directories(RifleXEssentials PRIVATE src "${CMAKE_BINARY_DIR}" "${WEBVIEW2_DIR}/build/native/include")
target_compile_definitions(RifleXEssentials PRIVATE UNICODE _UNICODE NOMINMAX _WIN32_WINNT=0x0A00)
target_compile_options(RifleXEssentials PRIVATE /utf-8 /W3 /permissive- /EHsc)
# The UAC level comes only from src/app.manifest; stop the linker adding its own asInvoker entry
target_link_options(RifleXEssentials PRIVATE /MANIFESTUAC:NO)
target_link_libraries(RifleXEssentials PRIVATE
  "${WEBVIEW2_DIR}/build/native/${_arch}/WebView2LoaderStatic.lib"
  wbemuuid dwmapi shlwapi ole32 oleaut32 advapi32 shell32 user32 version winhttp comdlg32)
