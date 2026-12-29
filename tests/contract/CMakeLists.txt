# One program per subject of the README. Each runs in a folder of its own, and every case makes
# its files in a folder nobody else uses (scratch.hpp).
get_target_property(library_type power_topology TYPE)
if(WIN32 AND library_type STREQUAL "SHARED_LIBRARY")
  # Windows looks for the library beside the program.
  add_custom_target(power_topology_beside_contract
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/$<$<BOOL:${CMAKE_CONFIGURATION_TYPES}>:$<CONFIG>>"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:power_topology>"
      "${CMAKE_CURRENT_BINARY_DIR}/$<$<BOOL:${CMAKE_CONFIGURATION_TYPES}>:$<CONFIG>>"
    DEPENDS power_topology)
endif()
foreach(subject IN ITEMS store recovery fallback readers files encoding image identities text ports
                         structure redundancy precedence paths dependencies diffs model grammar
                         roundtrip bounds tool process examples report)
  set(contract_target test_contract_${subject})
  if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${contract_target}.cpp")
    continue()
  endif()
  if(subject STREQUAL "tool" AND NOT TARGET ptopctl)
    continue()
  endif()
  if(subject STREQUAL "examples" AND NOT TARGET power_topology_example_dual_feed)
    continue()
  endif()
  add_executable(${contract_target} ${contract_target}.cpp end_children.cpp)
  target_link_libraries(${contract_target} PRIVATE power_topology_test_support)
  target_include_directories(${contract_target} PRIVATE "${PROJECT_SOURCE_DIR}/src")
  set_target_properties(${contract_target} PROPERTIES CXX_EXTENSIONS OFF)
  foreach(program IN ITEMS ptopctl power_topology_benchmarks power_topology_example_dual_feed
                           power_topology_example_tie_loop power_topology_example_stale_update
                           power_topology_example_durable_store)
    if(TARGET ${program})
      string(REPLACE "power_topology_" "" program_name "${program}")
      string(TOUPPER "${program_name}" program_name)
      target_compile_definitions(${contract_target} PRIVATE
        "PROGRAM_${program_name}=\"$<TARGET_FILE:${program}>\"")
      add_dependencies(${contract_target} ${program})
    endif()
  endforeach()
  if(TARGET power_topology_beside_contract)
    add_dependencies(${contract_target} power_topology_beside_contract)
  endif()
  file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/run/${subject}")
  add_test(NAME ${contract_target} COMMAND ${contract_target}
           WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/run/${subject}")
endforeach()
