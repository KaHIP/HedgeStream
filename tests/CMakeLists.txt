# Unit tests, one executable per file.
foreach(name IN ITEMS components_test io_test partitioner_test)
  add_executable(${name} ${name}.cpp)
  target_link_libraries(${name} PRIVATE hedgestream_lib hedgestream_flags)
  add_test(NAME ${name} COMMAND ${name})
endforeach()

add_executable(library_example ${PROJECT_SOURCE_DIR}/examples/library_example.cpp)
target_link_libraries(library_example PRIVATE hedgestream_lib hedgestream_flags)
add_test(NAME library_example COMMAND library_example ${PROJECT_SOURCE_DIR}/examples/grid.hgr)

if(HEDGESTREAM_BUILD_APP)
  find_package(Python3 COMPONENTS Interpreter)
  if(Python3_FOUND)
    add_test(NAME cli_test
             COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/cli_test.py
                     $<TARGET_FILE:hedgestream>)
  endif()
endif()
