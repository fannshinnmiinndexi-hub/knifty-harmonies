cmake_minimum_required(VERSION 3.25)

# Path to Steinberg's VST3 SDK (https://github.com/steinbergmedia/vst3sdk)
set(VST3_SDK "${CMAKE_CURRENT_SOURCE_DIR}/../../vocoder-build/vst3sdk" CACHE PATH "VST3 SDK folder")

set(SMTG_ENABLE_VST3_PLUGIN_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SMTG_ENABLE_VST3_HOSTING_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SMTG_ENABLE_VSTGUI_SUPPORT OFF CACHE BOOL "" FORCE)
set(SMTG_CREATE_PLUGIN_LINK OFF CACHE BOOL "" FORCE)

project(KniftyHarmonies VERSION 1.2.0 LANGUAGES C CXX)

add_subdirectory(${VST3_SDK} ${PROJECT_BINARY_DIR}/vst3sdk)
smtg_enable_vst3_sdk()

smtg_add_vst3plugin(KniftyHarmonies
    source/plugin.cpp
    source/harmonizer.h
    source/fx.h
    source/page_out.h
    source/webpanel.h
    source/json.h
    ${VST3_SDK}/public.sdk/source/vst/vstsinglecomponenteffect.cpp
)
target_link_libraries(KniftyHarmonies PRIVATE sdk)
target_compile_features(KniftyHarmonies PRIVATE cxx_std_17)

# The window: WebView2 (Microsoft's SDK, unpacked beside the guitar's build; see README) showing the page itself.
set(WEBVIEW2_SDK "${CMAKE_CURRENT_SOURCE_DIR}/../../guitar-build/webview2/pkg" CACHE PATH "WebView2 SDK folder (the unpacked NuGet package)")
target_include_directories(KniftyHarmonies PRIVATE "${WEBVIEW2_SDK}/build/native/include")
target_link_libraries(KniftyHarmonies PRIVATE shlwapi ole32 shell32)
# the page, unchanged, with ui/host.js beside it; the loader DLL beside the plugin.
set(UI_DIR "$<TARGET_FILE_DIR:KniftyHarmonies>/../Resources/ui")
add_custom_target(KniftyHarmoniesWindow ALL
    COMMAND ${CMAKE_COMMAND} -E make_directory "${UI_DIR}"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/../index.html" "${CMAKE_CURRENT_SOURCE_DIR}/ui/host.js" "${UI_DIR}"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${WEBVIEW2_SDK}/build/native/x64/WebView2Loader.dll" "$<TARGET_FILE_DIR:KniftyHarmonies>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${WEBVIEW2_SDK}/LICENSE.txt" "$<TARGET_FILE_DIR:KniftyHarmonies>/../Resources/WebView2-LICENSE.txt"
    VERBATIM)
add_dependencies(KniftyHarmoniesWindow KniftyHarmonies)

if(MINGW)
    # Steinberg's validator starts at wmain, which MinGW only links with -municode
    target_link_options(validator PRIVATE -municode -static)
    # the SDK's module info tool too, so it doesn't pick up another program's MinGW runtime DLLs
    target_link_options(moduleinfotool PRIVATE -static)
    # one self-contained DLL: no MinGW runtime files needed next to Cubase
    target_link_options(KniftyHarmonies PRIVATE -static -static-libgcc -static-libstdc++)
endif()

# Test host: runs a recording through the built plugin (see test/offline_host.cpp)
add_executable(offline_host test/offline_host.cpp ${VST3_SDK}/public.sdk/source/vst/hosting/module_win32.cpp)
target_link_libraries(offline_host PRIVATE sdk_hosting)
target_compile_features(offline_host PRIVATE cxx_std_17)
if(MINGW)
    target_link_options(offline_host PRIVATE -static)
endif()

# The page's output stage alone, for test/page_chain_test.mjs
add_executable(out_stage_test test/out_stage_test.cpp)
target_compile_features(out_stage_test PRIVATE cxx_std_17)
if(MINGW)
    target_link_options(out_stage_test PRIVATE -static)
endif()

# Live host for trying the window outside Cubase (see test/editor_host.cpp)
add_executable(editor_host test/editor_host.cpp ${VST3_SDK}/public.sdk/source/vst/hosting/module_win32.cpp)
target_link_libraries(editor_host PRIVATE sdk_hosting ole32 user32)
target_compile_features(editor_host PRIVATE cxx_std_17)
if(MINGW)
    target_link_options(editor_host PRIVATE -static -mwindows)
endif()
