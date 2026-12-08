# SPDX-FileCopyrightText: 2026 Colin Wood
# SPDX-License-Identifier: GPL-3.0-or-later

cmake_minimum_required(VERSION 3.28)

project(kstream VERSION 0.1.0 LANGUAGES CXX)

set(QT_MIN_VERSION "6.10.0")
set(KF_MIN_VERSION "6.20.0")

# Must precede KDECompilerSettings, which otherwise pins C++20.
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(ECM ${KF_MIN_VERSION} REQUIRED NO_MODULE)
list(APPEND CMAKE_MODULE_PATH ${ECM_MODULE_PATH})

set(KDE_COMPILERSETTINGS_LEVEL 6.0)
include(KDEInstallDirs)
include(KDECMakeSettings)
include(KDECompilerSettings NO_POLICY_SCOPE)
include(KDEClangFormat)
include(KDEGitCommitHooks)
include(ECMSetupVersion)
include(ECMAddTests)
include(FeatureSummary)

ecm_setup_version(${PROJECT_VERSION}
    VARIABLE_PREFIX KSTREAM
    VERSION_HEADER "${CMAKE_CURRENT_BINARY_DIR}/src/kstream_version.h"
)

find_package(Qt6 ${QT_MIN_VERSION} REQUIRED COMPONENTS Core Gui Widgets Network NetworkAuth Test HttpServer WebEngineWidgets)
find_package(Qt6Keychain 0.14 REQUIRED)
find_package(QCoro6 0.10 REQUIRED COMPONENTS Core Network)
qcoro_enable_coroutines()
find_package(KF6 ${KF_MIN_VERSION} REQUIRED COMPONENTS
    Codecs
    ConfigWidgets
    CoreAddons
    Crash
    DBusAddons
    I18n
    IconThemes
    KIO
    Mime
    Notifications
    WidgetsAddons
    WindowSystem
    XmlGui
)
# The composer's editor: rich text, Sonnet spellcheck and formatting actions.
find_package(KPim6TextEdit REQUIRED)

# OAuth client baked into release builds. Google treats a desktop app's client
# secret as non-confidential, but it scans public repositories and revokes any
# secret it finds, so it is passed in at build time and never committed.
set(KSTREAM_GOOGLE_CLIENT_ID "" CACHE STRING "Google OAuth desktop client id")
set(KSTREAM_GOOGLE_CLIENT_SECRET "" CACHE STRING "Google OAuth desktop client secret")
# Developer builds read CLIENT_ID/CLIENT_SECRET from an untracked .env instead.
if(EXISTS "${CMAKE_SOURCE_DIR}/.env")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/.env")
    file(STRINGS "${CMAKE_SOURCE_DIR}/.env" _env_lines REGEX "^[A-Z_]+=")
    foreach(_line IN LISTS _env_lines)
        if(_line MATCHES "^(KSTREAM_GOOGLE_)?CLIENT_(ID|SECRET)=\"?([^\"]*)\"?$")
            set(KSTREAM_GOOGLE_CLIENT_${CMAKE_MATCH_2} "${CMAKE_MATCH_3}")
        endif()
    endforeach()
endif()

# QCoro's coroutine promises need exception support compiled in; KStream code
# itself still reports errors through std::expected.
kde_enable_exceptions()

add_subdirectory(src)

if(BUILD_TESTING)
    add_subdirectory(autotests)
endif()

file(GLOB_RECURSE ALL_CLANG_FORMAT_SOURCE_FILES CONFIGURE_DEPENDS
    src/*.cpp src/*.h autotests/*.cpp autotests/*.h)
kde_clang_format(${ALL_CLANG_FORMAT_SOURCE_FILES})
kde_configure_git_pre_commit_hook(CHECKS CLANG_FORMAT)

feature_summary(WHAT ALL INCLUDE_QUIET_PACKAGES FATAL_ON_MISSING_REQUIRED_PACKAGES)
