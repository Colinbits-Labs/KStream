# SPDX-FileCopyrightText: 2026 Colin Wood
# SPDX-License-Identifier: GPL-3.0-or-later

add_library(kstreamcore STATIC)

target_sources(kstreamcore PRIVATE
    mail/labels.h
    mail/mailboxquery.cpp mail/mailboxquery.h
    mail/thread.cpp mail/thread.h
    demo/demomailbox.cpp demo/demomailbox.h
    ui/mainwindow.cpp ui/mainwindow.h
    ui/readerview.cpp ui/readerview.h
    ui/sidebar.cpp ui/sidebar.h
    ui/threaddelegate.cpp ui/threaddelegate.h
    ui/threadlistmodel.cpp ui/threadlistmodel.h
)

# KXmlGuiWindow looks the .rc file up in resources under /kxmlgui5/<component>/.
qt_add_resources(kstreamcore "kxmlgui"
    PREFIX /kxmlgui5/kstream
    BASE ui
    FILES ui/kstreamui.rc
)

target_include_directories(kstreamcore PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_BINARY_DIR}
)

# i18n() needs a catalog name at compile time; tests link this library too.
target_compile_definitions(kstreamcore PUBLIC TRANSLATION_DOMAIN="kstream")

target_link_libraries(kstreamcore PUBLIC
    Qt6::Widgets
    KF6::ConfigWidgets
    KF6::CoreAddons
    KF6::I18n
    KF6::WidgetsAddons
    KF6::XmlGui
)

add_executable(kstream main.cpp)
target_link_libraries(kstream PRIVATE
    kstreamcore
    KF6::Crash
    KF6::IconThemes
)

install(TARGETS kstream ${KDE_INSTALL_TARGETS_DEFAULT_ARGS})
