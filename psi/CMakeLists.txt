set(target_lib "psi-sm")

add_library(${target_lib} INTERFACE)
add_library(psi::sm ALIAS ${target_lib})

target_include_directories(${target_lib}
    INTERFACE
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)
psi_config_target(${target_lib})

set(TEST_SRC
    tests/BaseContextTests.cpp
    tests/BaseStateTests.cpp
    tests/LongRowTests.cpp
    tests/TraceTests.cpp
)
psi_make_tests("Sm" "${TEST_SRC}" "${target_lib}")

set(EXAMPLE_SRC
    examples/1.0_Simple_StateMachine/EntryPoint.cpp
    examples/1.0_Simple_StateMachine/SomeContext.cpp
    examples/1.0_Simple_StateMachine/states/SomeState1.cpp
    examples/1.0_Simple_StateMachine/states/SomeState2.cpp
)
psi_make_examples("1.0_Simple_StateMachine" "${EXAMPLE_SRC}" "${target_lib}")

set(EXAMPLE_SRC examples/2.0_Benchmark/EntryPoint.cpp)
psi_make_examples("2.0_Sm_Benchmark" "${EXAMPLE_SRC}" "${target_lib}")

# The same benchmark without the line a transition prints: what the library itself costs.
psi_make_examples("2.1_Sm_Benchmark_NoTrace" "${EXAMPLE_SRC}" "${target_lib}")
if(TARGET PSI_EXAMPLE_2.1_Sm_Benchmark_NoTrace)
    target_compile_definitions(PSI_EXAMPLE_2.1_Sm_Benchmark_NoTrace PRIVATE PSI_SM_BENCH_NO_TRACE)
endif()