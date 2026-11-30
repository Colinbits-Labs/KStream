ecm_add_tests(
    threadlistmodeltest.cpp
    mainwindowtest.cpp
    LINK_LIBRARIES kstreamcore Qt6::Test
)

# KXmlGui and the views need a platform, but never the user's display.
set_tests_properties(threadlistmodeltest mainwindowtest PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
)
