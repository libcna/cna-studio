# SPDX-License-Identifier: MS-PL
#
# Jolt Physics as the static library `Jolt`, for cna-gameplay-core.
#
# In a function, so that what Jolt's scripts set for themselves ends with it. Its own warnings, its
# profiler and debug renderer, and link time optimisation, which would make an archive only this
# compiler can read, stay off. SSE 4.2 is asked of the processor and nothing newer, so that a game
# built here runs on a player's older computer.

if(NOT EXISTS "${CNA_STUDIO_JOLT_ROOT}/Build/CMakeLists.txt")
    message(FATAL_ERROR "Jolt Physics was not found at '${CNA_STUDIO_JOLT_ROOT}'. "
        "`tools/fetch-dependencies.sh jolt` gets it, or name a checkout with -DCNA_STUDIO_JOLT_ROOT=<path>.")
endif()

function(cna_studio_add_jolt)
    set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
    foreach(_off GENERATE_DEBUG_SYMBOLS OVERRIDE_CXX_FLAGS INTERPROCEDURAL_OPTIMIZATION ENABLE_ALL_WARNINGS
                 FLOATING_POINT_EXCEPTIONS_ENABLED DEBUG_RENDERER_IN_DEBUG_AND_RELEASE PROFILER_IN_DEBUG_AND_RELEASE
                 ENABLE_OBJECT_STREAM ENABLE_INSTALL USE_AVX USE_AVX2 USE_LZCNT USE_TZCNT USE_F16C USE_FMADD
                 JPH_USE_DX12 JPH_USE_VK JPH_USE_MTL JPH_USE_CPU_COMPUTE JPH_BUILD_SHARED_LIBS)
        set(${_off} OFF)
    endforeach()
    # As the code that uses it is compiled: classes of both sides derive from one another.
    set(CPP_RTTI_ENABLED ON)
    set(CPP_EXCEPTIONS_ENABLED ON)
    # A compiler cache cannot keep what is compiled with a precompiled header.
    set(CMAKE_DISABLE_PRECOMPILE_HEADERS ON)
    add_subdirectory("${CNA_STUDIO_JOLT_ROOT}/Build" "${CMAKE_BINARY_DIR}/jolt" EXCLUDE_FROM_ALL SYSTEM)
    set_target_properties(Jolt PROPERTIES POSITION_INDEPENDENT_CODE ON)
    # With it the archive is 100 MB, in every SDK and every package.
    if(NOT MSVC)
        target_compile_options(Jolt PRIVATE -g0)
    endif()
endfunction()
cna_studio_add_jolt()
