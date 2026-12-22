# The runtime's rules, without CNA: a failure here is never a driver's fault.
add_executable(cna-gameplay-tests
    ../../tests/TestMain.cpp
    WorldTests.cpp
    ComponentTests.cpp
    SceneInstanceTests.cpp
    PlaySessionTests.cpp
    SceneViewTests.cpp)
target_include_directories(cna-gameplay-tests PRIVATE ../../tests)
target_link_libraries(cna-gameplay-tests PRIVATE cna-gameplay-core cna-studio-settings)
add_test(NAME CnaGameplayTests COMMAND cna-gameplay-tests)
set_tests_properties(CnaGameplayTests PROPERTIES TIMEOUT 120)
