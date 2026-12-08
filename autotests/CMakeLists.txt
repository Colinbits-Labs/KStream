# SPDX-FileCopyrightText: 2026 Colin Wood
# SPDX-License-Identifier: GPL-3.0-or-later

ecm_add_tests(
    threadlistmodeltest.cpp
    outgoingtest.cpp
    replytest.cpp
    quotetest.cpp
    gmailparsetest.cpp
    quotatest.cpp
    newmailnotifiertest.cpp
    LINK_LIBRARIES kstreamcore Qt6::Test
)

ecm_add_tests(
    gmailclienttest.cpp
    mailboxloadertest.cpp
    historysynctest.cpp
    mailviewtest.cpp
    mainwindowtest.cpp
    LINK_LIBRARIES kstreamcore Qt6::Test Qt6::HttpServer
)

# KXmlGui and the views need a platform, but never the user's display.
set_tests_properties(threadlistmodeltest outgoingtest replytest quotetest mainwindowtest gmailparsetest mailviewtest quotatest newmailnotifiertest gmailclienttest mailboxloadertest historysynctest PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
)
