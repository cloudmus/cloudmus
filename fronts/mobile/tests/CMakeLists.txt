find_package(Qt6 REQUIRED COMPONENTS Test)

qt_add_executable(cloudmus-mobile-tests
    SharedCoreTest.cpp
)
target_link_libraries(cloudmus-mobile-tests PRIVATE cloudmus-core-test-support cloudmus-mobile-ui cloudmus-mobile-uiplugin Qt6::Test)
# More parts than processors: the long tests, which mostly wait, are then apart.
cloudmus_add_tests(cloudmus-mobile-tests CLASSES SharedCoreTest SPLIT SharedCoreTest 24
    ENVIRONMENT QT_QPA_PLATFORM=offscreen)

# Which of QML's errors are bugs worth a crash report (a plain Qt Test).
qt_add_executable(cloudmus-mobile-qmlerrors-tests
    QmlErrorsTest.cpp
)
target_link_libraries(cloudmus-mobile-qmlerrors-tests PRIVATE cloudmus-mobile-ui Qt6::Test)
add_test(NAME cloudmus-mobile-qmlerrors-tests COMMAND cloudmus-mobile-qmlerrors-tests)
set_tests_properties(cloudmus-mobile-qmlerrors-tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
