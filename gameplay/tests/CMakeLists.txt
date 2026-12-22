# The runtime's rules, without CNA: a failure here is never a driver's fault.
add_executable(cna-gameplay-tests
    ../../tests/TestMain.cpp
    WorldTests.cpp
    ComponentTests.cpp
    SceneInstanceTests.cpp
    PlaySessionTests.cpp
    SceneViewTests.cpp
    TextTests.cpp
    SceneCoordinatesTests.cpp)
target_include_directories(cna-gameplay-tests PRIVATE ../../tests)
# cna-studio-scene only for the command that converts a scene, which this checks by its picture.
target_link_libraries(cna-gameplay-tests PRIVATE cna-gameplay-core cna-studio-scene cna-studio-settings)
target_compile_definitions(cna-gameplay-tests PRIVATE CNA_STUDIO_SOURCE_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/../..")
add_test(NAME CnaGameplayTests COMMAND cna-gameplay-tests)
set_tests_properties(CnaGameplayTests PROPERTIES TIMEOUT 120)

# What is drawn, by both renderers that ship. Needs no display: the pictures are read back.
if(CNA_STUDIO_WITH_CNA)
    add_executable(cna-gameplay-picture-tests PictureTests.cpp)
    set_target_properties(cna-gameplay-picture-tests PROPERTIES POSITION_INDEPENDENT_CODE ON)
    target_compile_options(cna-gameplay-picture-tests PRIVATE -fPIC)
    target_compile_definitions(cna-gameplay-picture-tests PRIVATE CNA_STUDIO_SOURCE_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/../..")
    target_link_libraries(cna-gameplay-picture-tests PRIVATE cna-gameplay cna-studio-assets)
    foreach(_renderer OPENGLES3 SOFTWARE)
        add_test(NAME CnaGameplayPictures_${_renderer}
            COMMAND cna-gameplay-picture-tests ${_renderer}
                "${CMAKE_CURRENT_SOURCE_DIR}/../../examples/HelloSprites" "${CMAKE_CURRENT_BINARY_DIR}/pictures-${_renderer}")
        set_tests_properties(CnaGameplayPictures_${_renderer} PROPERTIES TIMEOUT 300
            ENVIRONMENT "SDL_VIDEODRIVER=offscreen;SDL_AUDIODRIVER=dummy")
    endforeach()
endif()
