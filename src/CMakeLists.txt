# SPDX-FileCopyrightText: 2026 Colin Wood
# SPDX-License-Identifier: GPL-3.0-or-later

add_library(kstreamcore STATIC)

target_sources(kstreamcore PRIVATE
    mail/labels.h
    mail/mailboxquery.cpp mail/mailboxquery.h
    mail/quote.cpp mail/quote.h
    mail/outgoing.cpp mail/outgoing.h
    mail/reply.cpp mail/reply.h
    mail/thread.cpp mail/thread.h
    demo/demomailbox.cpp demo/demomailbox.h
    gmail/account.cpp gmail/account.h
    gmail/client.cpp gmail/client.h
    gmail/clientcredentials.cpp gmail/clientcredentials.h
    gmail/error.h
    gmail/parse.cpp gmail/parse.h
    gmail/quota.cpp gmail/quota.h
    sync/historysync.cpp sync/historysync.h
    sync/mailboxloader.cpp sync/mailboxloader.h
    ui/composerwindow.cpp ui/composerwindow.h
    ui/mailview.cpp ui/mailview.h
    ui/mainwindow.cpp ui/mainwindow.h
    ui/readerview.cpp ui/readerview.h
    ui/remoteimages.cpp ui/remoteimages.h
    ui/sidebar.cpp ui/sidebar.h
    ui/threaddelegate.cpp ui/threaddelegate.h
    ui/mailboxbanner.cpp ui/mailboxbanner.h
    ui/newmailnotifier.cpp ui/newmailnotifier.h
    ui/threadlistmodel.cpp ui/threadlistmodel.h
    ui/threadlistview.cpp ui/threadlistview.h
    ui/welcomepage.cpp ui/welcomepage.h
)

configure_file(gmail/googleclient.h.in ${CMAKE_CURRENT_BINARY_DIR}/googleclient.h @ONLY)

# KXmlGuiWindow looks the .rc file up in resources under /kxmlgui5/<component>/.
qt_add_resources(kstreamcore "kxmlgui"
    PREFIX /kxmlgui5/kstream
    BASE ui
    FILES ui/kstreamui.rc ui/composerui.rc
)

target_include_directories(kstreamcore PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_BINARY_DIR}
)

# i18n() needs a catalog name at compile time; tests link this library too.
target_compile_definitions(kstreamcore PUBLIC TRANSLATION_DOMAIN="kstream")

target_link_libraries(kstreamcore PUBLIC
    Qt6::Widgets
    Qt6::Network
    Qt6::NetworkAuth
    Qt6::WebEngineWidgets
    QCoro6::Core
    QCoro6::Network
    qt6keychain
    KF6::Codecs
    KF6::ConfigWidgets
    KF6::CoreAddons
    KF6::I18n
    KF6::KIOWidgets
    KF6::Mime
    KF6::Notifications
    KF6::WidgetsAddons
    KF6::WindowSystem
    KF6::XmlGui
    KPim6::PimTextEdit
)

add_executable(kstream main.cpp)
target_link_libraries(kstream PRIVATE
    kstreamcore
    KF6::Crash
    KF6::DBusAddons
    KF6::IconThemes
)

install(TARGETS kstream ${KDE_INSTALL_TARGETS_DEFAULT_ARGS})
install(FILES kstream.notifyrc DESTINATION ${KDE_INSTALL_KNOTIFYRCDIR})
# Exec= holds the full path: launchers run it with the desktop session's PATH,
# which usually lacks home-directory prefixes such as ~/.local/bin. It is
# generated at install time because `cmake --install --prefix` only sets the
# prefix then; CMAKE_INSTALL_PREFIX is escaped so the install script reads it.
set(desktop_file ${CMAKE_CURRENT_BINARY_DIR}/io.github.colinbits_labs.kstream.desktop)
install(CODE "
    set(KSTREAM_EXECUTABLE \"\${CMAKE_INSTALL_PREFIX}/${KDE_INSTALL_BINDIR}/kstream\")
    configure_file(\"${CMAKE_CURRENT_SOURCE_DIR}/io.github.colinbits_labs.kstream.desktop.in\" \"${desktop_file}\" @ONLY)
")
install(PROGRAMS ${desktop_file} DESTINATION ${KDE_INSTALL_APPDIR})
