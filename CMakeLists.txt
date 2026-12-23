cmake_minimum_required(VERSION 3.30)

project(AtriNeuroIntegration LANGUAGES C CXX)

# Pinned rather than left to each compiler: MSVC builds this at C++14 by
# default while clang-cl, which clang-tidy runs, reads the same code as C++17.
set(CMAKE_CXX_STANDARD 14)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT WIN32)
    message(FATAL_ERROR "ATRI Neuro Integration targets Windows only.")
endif()

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
    message(FATAL_ERROR "ATRI requires a 32-bit (Win32/x86) build. Configure with -A Win32.")
endif()

option(ATRI_BUILD_PROTOTYPE "Build the legacy integration prototype" OFF)
option(ATRI_CONFIGURE_ALL_TARGETS "Configure clean and prototype targets together" OFF)
# AddressSanitizer for the prototype only, and only in its own build directory:
# the instrumented DLL is for hunting memory corruption inside the game, not for
# everyday runs. The x86 runtime lives beside the x86 compiler
# (VC/Tools/MSVC/<ver>/bin/Hostx64/x86/clang_rt.asan_dynamic-i386.dll) and has to
# sit next to the game executable, which Tools/deploy-asan-runtime.ps1 does.
option(ATRI_SANITIZE "Build the prototype with AddressSanitizer" OFF)

function(atri_add_version_resource target original_filename file_description product_name version)
	set(ATRI_ORIGINAL_FILENAME "${original_filename}")
	set(ATRI_FILE_DESCRIPTION "${file_description}")
	set(ATRI_PRODUCT_NAME "${product_name}")
	string(REPLACE "." "," ATRI_FILE_VERSION "${version}")
	set(ATRI_FILE_VERSION_STRING "${version}")
    set(resource_file "${CMAKE_CURRENT_BINARY_DIR}/resources/${target}.rc")
    configure_file(resources/windows-version.rc.in "${resource_file}" @ONLY)
    target_sources(${target} PRIVATE "${resource_file}")
endfunction()

set(NEURO_BUILD_STATIC ON CACHE BOOL "" FORCE)
set(NEURO_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(NEURO_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(ENABLE_PERMESSAGE_DEFLATE OFF CACHE BOOL "" FORCE)
add_subdirectory(lib/neurosdk EXCLUDE_FROM_ALL)

add_library(atri_version_proxy SHARED
    src/proxy/dllmain.cpp
    src/proxy/Source.def
    lib/krkr-sdk/tp_stub.cpp
)
set_target_properties(atri_version_proxy PROPERTIES
    OUTPUT_NAME version
)
target_compile_definitions(atri_version_proxy PRIVATE
    WIN32_LEAN_AND_MEAN
    UNICODE
    _UNICODE
)
target_include_directories(atri_version_proxy PRIVATE
    lib/krkr-sdk
)
target_link_options(atri_version_proxy PRIVATE
    "/DEF:${CMAKE_CURRENT_SOURCE_DIR}/src/proxy/Source.def"
)
atri_add_version_resource(
    atri_version_proxy
    "version.dll"
    "ATRI Neuro Bootstrap"
    "ATRI Neuro Bootstrap"
    "1.0.0.0"
)

if(NOT ATRI_BUILD_PROTOTYPE OR ATRI_CONFIGURE_ALL_TARGETS)
    add_library(atri_neuro_integration SHARED
        src/integration/dllmain.cpp
        src/integration/Logging.cpp
        src/integration/Logging.h
        src/integration/PluginConfig.cpp
        src/integration/PluginConfig.h
        src/integration/PluginLifecycle.cpp
        src/integration/PluginLifecycle.h
        src/integration/SelfLink.cpp
        src/integration/SelfLink.h
        src/integration/ThreadGuard.h
        src/integration/UtfConversion.cpp
        src/integration/UtfConversion.h
        src/integration/neuro.def
        src/integration/actions/ActionRouter.cpp
        src/integration/actions/ActionRouter.h
        src/integration/actions/common/ActionCommon.cpp
        src/integration/actions/common/ActionCommon.h
        src/integration/actions/common/ActionJson.cpp
        src/integration/actions/common/ActionJson.h
        src/integration/actions/common/ActionSchemas.h
        src/integration/actions/common/ActionSet.h
        src/integration/actions/common/ParseNumber.cpp
        src/integration/actions/common/ParseNumber.h
        src/integration/actions/common/SlotPayload.cpp
        src/integration/actions/common/SlotPayload.h
        src/integration/actions/notebook/NotebookGate.cpp
        src/integration/actions/notebook/NotebookGate.h
        src/integration/actions/notebook/NotebookStore.cpp
        src/integration/actions/notebook/NotebookStore.h
        src/integration/actions/notebook/ScreenNotebook.cpp
        src/integration/actions/notebook/ScreenNotebook.h
        src/integration/actions/probes/ActionProbes.cpp
        src/integration/actions/probes/ActionProbes.h
        src/integration/actions/probes/TJSQuery.cpp
        src/integration/actions/probes/TJSQuery.h
        src/integration/actions/screens/ScreenBacklog.cpp
        src/integration/actions/screens/ScreenBacklog.h
        src/integration/actions/screens/ScreenGallery.cpp
        src/integration/actions/screens/ScreenGallery.h
        src/integration/actions/screens/ScreenMenu.cpp
        src/integration/actions/screens/ScreenMenu.h
        src/integration/actions/screens/ScreenPlay.cpp
        src/integration/actions/screens/ScreenPlay.h
        src/integration/actions/screens/ScreenSlots.cpp
        src/integration/actions/screens/ScreenSlots.h
        src/integration/actions/screens/ScreenTitle.cpp
        src/integration/actions/screens/ScreenTitle.h
        src/integration/neuro/AudioContext.cpp
        src/integration/neuro/AudioContext.h
        src/integration/neuro/AutoPause.cpp
        src/integration/neuro/AutoPause.h
        src/integration/neuro/ContextPayload.cpp
        src/integration/neuro/ContextPayload.h
        src/integration/neuro/HeardLines.h
        src/integration/neuro/NeuroClient.cpp
        src/integration/neuro/NeuroClient.h
        src/integration/neuro/SongLyrics.cpp
        src/integration/neuro/SongLyrics.h
        src/integration/neuro/VoiceDescriptions.cpp
        src/integration/neuro/VoiceDescriptions.h
        src/integration/plugin/AssetMedia.cpp
        src/integration/plugin/AssetMedia.h
        src/integration/plugin/TJSBindings.cpp
        src/integration/plugin/TJSBindings.h
        src/integration/plugin/TJSExecutor.cpp
        src/integration/plugin/TJSExecutor.h
        src/integration/ui/ConnectionIndicator.cpp
        src/integration/ui/ConnectionIndicator.h
        src/integration/ui/TitleOverlay.cpp
        src/integration/ui/TitleOverlay.h
        lib/krkr-sdk/tp_stub.cpp
        lib/ncbind/ncbind_auto.cpp
    )
    set_target_properties(atri_neuro_integration PROPERTIES
        OUTPUT_NAME Neuro-Integration
    )
    target_compile_definitions(atri_neuro_integration PRIVATE
        WIN32
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
        _CRT_SECURE_NO_WARNINGS
    )
    target_include_directories(atri_neuro_integration PRIVATE
        src/integration
        src/integration/actions
        src/integration/actions/common
        src/integration/actions/notebook
        src/integration/actions/probes
        src/integration/actions/screens
        src/integration/neuro
        src/integration/plugin
        src/integration/ui
        lib/krkr-sdk
        lib/ncbind
    )
    target_link_libraries(atri_neuro_integration PRIVATE
        neurosdk
        shlwapi
    )
    target_link_options(atri_neuro_integration PRIVATE
        "/DEF:${CMAKE_CURRENT_SOURCE_DIR}/src/integration/neuro.def"
        /NODEFAULTLIB:LIBCMT
    )
    atri_add_version_resource(
        atri_neuro_integration
        "Neuro-Integration.dll"
        "ATRI Neuro Integration"
        "ATRI Neuro Integration"
        "1.0.0.0"
    )

    enable_testing()
    add_executable(atri_integration_tests
        src/integration/actions/common/ActionJson.cpp
        src/integration/actions/common/ParseNumber.cpp
        src/integration/actions/common/SlotPayload.cpp
        src/integration/actions/notebook/NotebookGate.cpp
        src/integration/actions/notebook/NotebookStore.cpp
        src/integration/PluginConfig.cpp
        src/integration/UtfConversion.cpp
        src/integration/neuro/AudioContext.cpp
        src/integration/neuro/AutoPause.cpp
        src/integration/neuro/AutoPause.h
        src/integration/neuro/ContextPayload.cpp
        src/integration/neuro/SongLyrics.cpp
        src/integration/neuro/SongLyrics.h
        src/integration/neuro/VoiceDescriptions.cpp
        src/integration/tests/ActionJsonTests.cpp
        src/integration/tests/AudioContextTests.cpp
        src/integration/tests/AutoPauseTests.cpp
        src/integration/tests/ContextPayloadTests.cpp
        src/integration/tests/NotebookGateTests.cpp
        src/integration/tests/NotebookStoreTests.cpp
        src/integration/tests/ParseNumberTests.cpp
        src/integration/tests/PluginConfigTests.cpp
        src/integration/tests/SlotPayloadTests.cpp
        src/integration/tests/SongLyricsTests.cpp
        src/integration/tests/TestMain.cpp
        src/integration/tests/TestMain.h
        src/integration/tests/VoiceDescriptionsTests.cpp
    )
    set_target_properties(atri_integration_tests PROPERTIES
        OUTPUT_NAME integration-tests
    )
    target_include_directories(atri_integration_tests PRIVATE
        src/integration
        src/integration/actions/common
        src/integration/actions/notebook
        src/integration/neuro
        src/integration/tests
    )
    add_test(NAME integration-units COMMAND atri_integration_tests)
endif()

if(ATRI_BUILD_PROTOTYPE)
    if(ATRI_SANITIZE AND MSVC)
        add_compile_options(/fsanitize=address /Zi)
        add_link_options(/DEBUG /INCREMENTAL:NO)
        message(STATUS "Prototype: AddressSanitizer enabled")
    endif()
	add_library(atri_neuro_prototype SHARED
        prototype/dllmain.cpp
        prototype/actions/ActionRouter.cpp
        prototype/actions/ActionRouter.h
        prototype/actions/common/ActionCommon.cpp
        prototype/actions/common/ActionCommon.h
        prototype/actions/common/ActionJson.cpp
        prototype/actions/common/ActionJson.h
        prototype/actions/common/ActionSchemas.h
        prototype/actions/common/ActionSet.h
        prototype/actions/common/ParseNumber.cpp
        prototype/actions/common/SlotPayload.cpp
        prototype/actions/common/ParseNumber.h
        prototype/actions/notebook/NotebookGate.cpp
        prototype/actions/notebook/NotebookGate.h
        prototype/actions/notebook/NotebookStore.cpp
        prototype/actions/notebook/NotebookStore.h
        prototype/actions/notebook/ScreenNotebook.cpp
        prototype/actions/notebook/ScreenNotebook.h
        prototype/actions/probes/ActionProbes.cpp
        prototype/actions/probes/ActionProbes.h
        prototype/actions/probes/TJSQuery.cpp
        prototype/actions/probes/TJSQuery.h
        prototype/actions/screens/ScreenBacklog.cpp
        prototype/actions/screens/ScreenBacklog.h
        prototype/actions/screens/ScreenGallery.cpp
        prototype/actions/screens/ScreenGallery.h
        prototype/actions/screens/ScreenMenu.cpp
        prototype/actions/screens/ScreenMenu.h
        prototype/actions/screens/ScreenPlay.cpp
        prototype/actions/screens/ScreenPlay.h
        prototype/actions/screens/ScreenSlots.cpp
        prototype/actions/screens/ScreenSlots.h
        prototype/actions/screens/ScreenTitle.cpp
        prototype/actions/screens/ScreenTitle.h
        prototype/diagnostics/D3DWatch.cpp
        prototype/diagnostics/D3DWatch.h
        prototype/plugin/PluginLifecycle.cpp
        prototype/neuro/AudioContext.cpp
        prototype/neuro/AutoPause.cpp
        prototype/neuro/AutoPause.h
        prototype/neuro/AudioContext.h
        prototype/neuro/SongLyrics.cpp
        prototype/neuro/SongLyrics.h
        prototype/neuro/GameErrorWatch.cpp
        prototype/neuro/GameErrorWatch.h
        prototype/neuro/ContextPayload.cpp
        prototype/neuro/ContextPayload.h
        prototype/neuro/VoiceDescriptions.cpp
        prototype/neuro/VoiceDescriptions.h
        prototype/Logging.cpp
        prototype/PluginConfig.cpp
        prototype/PluginConfig.h
        prototype/neuro/NeuroClient.cpp
        prototype/tooling/ActionTiming.cpp
        prototype/tooling/ActionTiming.h
        prototype/tooling/GameDebugLog.cpp
        prototype/tooling/NeuroConsole.cpp
        prototype/tooling/NeuroTCPServer.cpp
        prototype/plugin/AssetMedia.cpp
        prototype/plugin/AssetMedia.h
        prototype/plugin/TJSBindings.cpp
        prototype/plugin/TJSExecutor.cpp
        prototype/ui/ConnectionIndicator.cpp
        prototype/ui/ConnectionIndicator.h
        prototype/ui/TitleOverlay.cpp
        prototype/ui/TitleOverlay.h
        prototype/UtfConversion.cpp
        prototype/neuro.def
        lib/krkr-sdk/tp_stub.cpp
        lib/ncbind/ncbind_auto.cpp
    )
    set_target_properties(atri_neuro_prototype PROPERTIES
        OUTPUT_NAME Neuro-Integration
    )
    target_compile_definitions(atri_neuro_prototype PRIVATE
        WIN32
        WIN32_LEAN_AND_MEAN
        INTEGRATIONTEST_EXPORTS
        UNICODE
        _UNICODE
        # fopen and getenv are standard C; the deprecation is Microsoft's
        # opinion, and the _s replacements it names are neither standard nor
        # simpler. Set on the target so it does not drift into being a #define
        # in whichever file was edited last.
        _CRT_SECURE_NO_WARNINGS
    )
    target_include_directories(atri_neuro_prototype PRIVATE
        prototype
        prototype/actions
        prototype/actions/common
        prototype/actions/notebook
        prototype/actions/probes
        prototype/actions/screens
        prototype/plugin
        prototype/diagnostics
        prototype/neuro
        prototype/tooling
        prototype/ui
        lib/krkr-sdk
        lib/ncbind
    )
    target_link_libraries(atri_neuro_prototype PRIVATE
        neurosdk
        # The D3D watch reads the device's own table; creating the throwaway
        # device it reads from is the only thing d3d9 is needed for.
        d3d9
        # SHCreateStreamOnFileEx, for files served through neuro://.
        shlwapi
    )
    target_link_options(atri_neuro_prototype PRIVATE
        "/DEF:${CMAKE_CURRENT_SOURCE_DIR}/prototype/neuro.def"
        /NODEFAULTLIB:LIBCMT
    )
    atri_add_version_resource(
        atri_neuro_prototype
        "Neuro-Integration.dll"
        "ATRI Neuro Integration Prototype"
        "ATRI Neuro Integration Prototype"
        "0.1.0.0"
    )

    # Only the parts that need neither the game nor the engine are tested here.
    # That is the whole point of keeping them apart: these run in milliseconds
    # from a plain build, with no install, no window, and no waiting, which is
    # what makes it reasonable to run them on every change. Anything that talks
    # to the game is checked by prototype/tooling/neuro_harness_test.py against
    # a running install instead.
    enable_testing()
    add_executable(atri_prototype_tests
        prototype/actions/common/ActionJson.cpp
        prototype/actions/common/ParseNumber.cpp
        prototype/actions/common/SlotPayload.cpp
        prototype/actions/notebook/NotebookGate.cpp
        prototype/actions/notebook/NotebookStore.cpp
        prototype/PluginConfig.cpp
        prototype/UtfConversion.cpp
        prototype/neuro/AudioContext.cpp
        prototype/neuro/AutoPause.cpp
        prototype/neuro/AutoPause.h
        prototype/neuro/SongLyrics.cpp
        prototype/neuro/SongLyrics.h
        prototype/neuro/ContextPayload.cpp
        prototype/neuro/GameErrorWatch.cpp
        prototype/neuro/VoiceDescriptions.cpp
        prototype/tests/ActionJsonTests.cpp
        prototype/tests/AudioContextTests.cpp
        prototype/tests/SongLyricsTests.cpp
        prototype/tests/GameErrorWatchTests.cpp
        prototype/tests/NotebookGateTests.cpp
        prototype/tests/NotebookStoreTests.cpp
        prototype/tests/ContextPayloadTests.cpp
        prototype/tests/VoiceDescriptionsTests.cpp
        prototype/tests/AutoPauseTests.cpp
        prototype/tests/ParseNumberTests.cpp
        prototype/tests/PluginConfigTests.cpp
        prototype/tests/SlotPayloadTests.cpp
        prototype/tests/TestMain.cpp
        prototype/tests/TestMain.h
    )
    set_target_properties(atri_prototype_tests PROPERTIES
        OUTPUT_NAME prototype-tests
    )
    target_include_directories(atri_prototype_tests PRIVATE
        prototype
        prototype/actions/common
        prototype/actions/notebook
        prototype/neuro
        prototype/tests
    )
    add_test(NAME prototype-units COMMAND atri_prototype_tests)
endif()

enable_testing()
find_program(ATRI_TJSCHECK
    NAMES tjscheck
    PATHS "${CMAKE_CURRENT_SOURCE_DIR}/Tools"
)
if(ATRI_TJSCHECK)
    file(GLOB_RECURSE ATRI_TJS_SCRIPTS CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/integration-assets/*.tjs"
        "${CMAKE_CURRENT_SOURCE_DIR}/Tools/tjs/*.tjs"
    )
    foreach(script IN LISTS ATRI_TJS_SCRIPTS)
        file(RELATIVE_PATH name "${CMAKE_CURRENT_SOURCE_DIR}" "${script}")
        add_test(NAME "tjs-syntax: ${name}"
                 COMMAND "${ATRI_TJSCHECK}" "${script}")
    endforeach()
else()
    message(STATUS "tjscheck not found in Tools/, TJS syntax tests skipped")
endif()

find_program(ATRI_TJSBOX
    NAMES tjsbox
    PATHS "${CMAKE_CURRENT_SOURCE_DIR}/Tools"
)
find_program(ATRI_POWERSHELL NAMES pwsh powershell)
if(ATRI_TJSBOX AND ATRI_POWERSHELL)
    add_test(NAME "tjs-behaviour"
             COMMAND "${ATRI_POWERSHELL}" -NoProfile -File
                     "${CMAKE_CURRENT_SOURCE_DIR}/Tools/tjs/tests/Test-ToolsTjs.ps1"
                     -Sandbox "${ATRI_TJSBOX}")
elseif(NOT ATRI_TJSBOX)
    message(STATUS "tjsbox not found in Tools/, TJS behaviour tests skipped")
else()
    message(STATUS "PowerShell not found, TJS behaviour tests skipped")
endif()

find_program(ATRI_CLANG_FORMAT NAMES clang-format)
if(ATRI_CLANG_FORMAT AND ATRI_POWERSHELL)
    add_test(NAME "format-check"
             COMMAND "${ATRI_POWERSHELL}" -NoProfile -File
                     "${CMAKE_CURRENT_SOURCE_DIR}/Tools/quality/format.ps1"
                     -Check)
elseif(NOT ATRI_CLANG_FORMAT)
    message(STATUS "clang-format not found, formatting check skipped")
else()
    message(STATUS "PowerShell not found, formatting check skipped")
endif()
