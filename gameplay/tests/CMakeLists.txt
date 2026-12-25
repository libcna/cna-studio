# The runtime's rules, without CNA: a failure here is never a driver's fault.
add_executable(cna-gameplay-tests
    ../../tests/TestMain.cpp
    WorldTests.cpp
    PhysicsTests.cpp
    ProfileTests.cpp
    NavigationTests.cpp
    ParticleTests.cpp
    ModelAnimationTests.cpp
    ComponentTests.cpp
    SceneInstanceTests.cpp
    PlaySessionTests.cpp
    SceneViewTests.cpp
    TextTests.cpp
    UiTests.cpp
    ProgressTests.cpp
    EnvironmentLightTests.cpp
    WavesTests.cpp
    SceneCoordinatesTests.cpp
    SequenceTests.cpp)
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

    # Mouse, gamepad and sound of a running game. SDL and X11 are there because CNA needs them.
    find_package(X11 QUIET)
    find_package(SDL3 CONFIG QUIET)  # Where CNA found it: SDL3_DIR is in the cache.
    find_program(CNA_STUDIO_XVFB_RUN xvfb-run)
    if(X11_XTest_FOUND AND CNA_STUDIO_XVFB_RUN AND TARGET SDL3::SDL3)
        add_executable(cna-gameplay-device-tests DeviceTests.cpp)
        target_link_libraries(cna-gameplay-device-tests PRIVATE cna-gameplay SDL3::SDL3 X11::X11 X11::Xtst)
        add_test(NAME CnaGameplayDevices
            COMMAND "${CNA_STUDIO_XVFB_RUN}" -a -s "-screen 0 1024x768x24"
                $<TARGET_FILE:cna-gameplay-device-tests> "${CMAKE_CURRENT_BINARY_DIR}/devices")
        set_tests_properties(CnaGameplayDevices PROPERTIES TIMEOUT 120)
    endif()
endif()
