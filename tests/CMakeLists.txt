function(visionflow_add_test name)
    add_executable(${name} ${name}.cpp)
    target_link_libraries(${name} PRIVATE visionflow_core)
    visionflow_enable_warnings(${name})
    add_test(NAME ${name} COMMAND ${name})
    # A broken wakeup shows up as a hang; fail it instead of waiting forever.
    set_tests_properties(${name} PROPERTIES TIMEOUT 30)
endfunction()

visionflow_add_test(test_bounded_queue)
visionflow_add_test(test_pipeline)
