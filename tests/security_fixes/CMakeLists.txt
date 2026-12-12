monero_add_minimal_executable(fix_main_security_tests
  fix_main_security.cpp)

target_link_libraries(fix_main_security_tests
  PRIVATE
    ringct
    carrot_core
    carrot_impl
    cryptonote_protocol
    cryptonote_core
    blockchain_db
    rpc
    net
    serialization
    wallet
    p2p
    version
    ${Boost_CHRONO_LIBRARY}
    ${Boost_THREAD_LIBRARY}
    ${GTEST_LIBRARIES}
    ${CMAKE_THREAD_LIBS_INIT}
    ${EXTRA_LIBRARIES}
    ${ZMQ_LIB})

set_property(TARGET fix_main_security_tests PROPERTY FOLDER "tests")

add_test(
  NAME fix_main_security_tests
  COMMAND fix_main_security_tests)
set_tests_properties(fix_main_security_tests PROPERTIES TIMEOUT 180)

add_test(
  NAME fixed_difficulty_production_rejection
  COMMAND ${PYTHON_EXECUTABLE}
    ${CMAKE_CURRENT_SOURCE_DIR}/fixed_difficulty_production_rejection.py
    $<TARGET_FILE:daemon>)
set_tests_properties(fixed_difficulty_production_rejection PROPERTIES TIMEOUT 45)

