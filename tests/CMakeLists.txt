add_compile_options(-Wall -Wextra -Wunreachable-code -Wuninitialized)

if(USE_SHARED_GTEST_GMOCK)
  message("Using gtest, gmock from: SHARED LIB")
  pkg_check_modules(GTEST gtest REQUIRED)
  pkg_check_modules(GMOCK gmock REQUIRED)
else()
  message("Using gtest, gmock from: BUNDLED SRC")
  add_subdirectory(
    googletest
  )
endif()

include_directories(
  ${CMAKE_SOURCE_DIR}/src/ct
)

if(USE_SHARED_GTEST_GMOCK)
  include_directories(
    SYSTEM ${GTEST_INCLUDE_DIRS}
    SYSTEM ${GMOCK_INCLUDE_DIRS}
  )
else()
  mark_as_advanced(
    BUILD_GMOCK BUILD_GTEST BUILD_SHARED_LIBS
    gmock_build_tests gtest_build_samples gtest_build_tests
    gtest_disable_pthreads gtest_force_shared_crt gtest_hide_internal_symbols
  )

  set_target_properties(gtest PROPERTIES FOLDER extern)
  set_target_properties(gtest_main PROPERTIES FOLDER extern)
  set_target_properties(gmock PROPERTIES FOLDER extern)
  set_target_properties(gmock_main PROPERTIES FOLDER extern)
endif()

macro(package_add_test TESTNAME)
  # create an executable in which the tests will be stored
  add_executable(${TESTNAME} ${ARGN})

  if(USE_SHARED_GTEST_GMOCK)
    target_link_libraries(${TESTNAME}
      ${GTEST_LIBRARIES}
      ${GMOCK_LIBRARIES}
      cherrytree_shared
    )
  else()
    target_link_libraries(${TESTNAME}
      gtest
      gmock
      gtest_main
      cherrytree_shared
    )
  endif()

  gtest_discover_tests(${TESTNAME}
    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    PROPERTIES VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
  )
  set_target_properties(${TESTNAME} PROPERTIES FOLDER tests)
endmacro()

# some tests don't work in TRAVIS, so turn them off
if(DEFINED ENV{TRAVIS})
  add_definitions(-D_TRAVIS)
endif()

package_add_test(run_tests_no_x
  tests_main.cpp
  tests_clipboard.cpp
  tests_crypto.cpp
  tests_encoding.cpp
  tests_filesystem.cpp
  tests_imports.cpp
  tests_html_parse.cpp
  tests_menu_config.cpp
  tests_misc_utils.cpp
  tests_node_content.cpp
  tests_tmp_n_p7zip.cpp
  tests_types.cpp
  tests_lists.cpp
  tests_document_model.cpp
  tests_drawing.cpp
  tests_widget_timestamps.cpp
  tests_ocr.cpp
  tests_timeline.cpp
  tests_delta_engine.cpp
)

if(USE_NCNN)
  target_include_directories(run_tests_no_x SYSTEM PRIVATE
    ${CMAKE_SOURCE_DIR}/src/paddleocr_ncnn/src
    ${CMAKE_SOURCE_DIR}/src/paddleocr_ncnn/src/3rdparty
    ${CMAKE_SOURCE_DIR}/src/ncnn/src
    ${OpenCV_INCLUDE_DIRS}
  )
endif()

package_add_test(run_tests_with_x_1
  tests_main.cpp
  tests_exports.cpp
  ../src/ct/icons.gresource.cc
)

package_add_test(run_tests_with_x_2
  tests_main.cpp
  tests_read_write.cpp
  tests_command_undo_redo.cpp
  tests_protected_area.cpp
  tests_command_gui_simulation.cpp
  tests_all_command_descriptions.cpp
  tests_timeline_gui.cpp
  tests_agent_server.cpp
  tests_ocr_gui.cpp
  tests_drawing_gui.cpp
  tests_saving_gui.cpp
  ../src/ct/icons.gresource.cc
)
target_include_directories(run_tests_with_x_2 SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/src/json)

if(AUTO_RUN_TESTING)
  add_custom_command(TARGET run_tests_no_x POST_BUILD
    COMMAND ${CMAKE_BINARY_DIR}/run_tests_no_x
    # the OCR tests find their models and images relative to the source directory
    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
  )
  if(NOT DEFINED ENV{FLATPAK_BUILDER_BUILDDIR})
    # Run the GUI tests on a virtual X display when xvfb-run is available,
    # so their windows do not open on the user's screen.
    # GTK prefers Wayland when WAYLAND_DISPLAY is set, so force X11 to use that display.
    find_program(XVFB_RUN_EXECUTABLE xvfb-run)
    if(XVFB_RUN_EXECUTABLE)
      set(GUI_TESTS_LAUNCHER ${CMAKE_COMMAND} -E env GDK_BACKEND=x11 ${XVFB_RUN_EXECUTABLE} -a)
    else()
      set(GUI_TESTS_LAUNCHER "")
    endif()
    add_custom_command(TARGET run_tests_with_x_1 POST_BUILD
      COMMAND ${GUI_TESTS_LAUNCHER} ${CMAKE_BINARY_DIR}/run_tests_with_x_1
    )
    add_custom_command(TARGET run_tests_with_x_2 POST_BUILD
      COMMAND ${GUI_TESTS_LAUNCHER} ${CMAKE_BINARY_DIR}/run_tests_with_x_2
    )
  endif()
endif()

set_target_properties(run_tests_no_x PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
set_target_properties(run_tests_with_x_1 PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
set_target_properties(run_tests_with_x_2 PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")

# CLI write integration test: only register it where the necessary tools exist.
if(UNIX AND NOT APPLE)
  find_program(CHERRYTREE_PYTHON3_EXECUTABLE python3)
  find_program(DBUS_RUN_SESSION_EXECUTABLE dbus-run-session)
  if(CHERRYTREE_PYTHON3_EXECUTABLE AND DBUS_RUN_SESSION_EXECUTABLE)
    add_test(NAME cli_node_duplicate
      COMMAND "${CHERRYTREE_PYTHON3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/test_cli_node_duplicate.py"
        "${DBUS_RUN_SESSION_EXECUTABLE}"
        "$<TARGET_FILE:cherrytree-docmodel>"
        "${CMAKE_CURRENT_SOURCE_DIR}/data_данные/test_документ.ctb"
    )
    set_tests_properties(cli_node_duplicate PROPERTIES TIMEOUT 90)
  endif()
endif()
