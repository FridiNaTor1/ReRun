add_library(rerun_net STATIC
  net/endpoint.cpp
  net/memory.cpp
)
target_link_libraries(rerun_net PUBLIC rerun_game)

if(RERUN_BUILD_TESTS)
  add_executable(test_link ${PROJECT_SOURCE_DIR}/tests/test_link.cpp)
  target_link_libraries(test_link PRIVATE rerun_net)
  add_test(NAME test_link COMMAND test_link)
endif()

add_library(rerun_lobby STATIC lobby/lobby.cpp lobby/lots.cpp lobby/series.cpp lobby/teams.cpp)
target_link_libraries(rerun_lobby PUBLIC rerun_net)
if(RERUN_BUILD_TESTS)
  add_executable(test_lobby ${PROJECT_SOURCE_DIR}/tests/test_lobby.cpp)
  target_link_libraries(test_lobby PRIVATE rerun_lobby)
  add_test(NAME test_lobby COMMAND test_lobby)
  add_executable(test_divide ${PROJECT_SOURCE_DIR}/tests/test_divide.cpp)
  target_link_libraries(test_divide PRIVATE rerun_lobby)
  add_test(NAME test_divide COMMAND test_divide)
  add_executable(test_lots ${PROJECT_SOURCE_DIR}/tests/test_lots.cpp)
  target_link_libraries(test_lots PRIVATE rerun_lobby)
  add_test(NAME test_lots COMMAND test_lots)
endif()

# The memory link stays available when the target SDK lacks OpenSSL.
option(RERUN_REQUIRE_ONLINE "Stop without OpenSSL, for packages" OFF)
find_package(OpenSSL QUIET COMPONENTS Crypto)
if(OpenSSL_FOUND)
  add_library(rerun_udp STATIC
    ${PROJECT_SOURCE_DIR}/engine/platform/datagram.cpp
    net/relay.cpp
    net/udp.cpp
  )
  target_link_libraries(rerun_udp PUBLIC rerun_net OpenSSL::Crypto)
  if(WIN32)
    target_link_libraries(rerun_udp PRIVATE ws2_32 crypt32)
  endif()
  if(RERUN_BUILD_TESTS)
    add_executable(test_udp ${PROJECT_SOURCE_DIR}/tests/test_udp.cpp)
    target_link_libraries(test_udp PRIVATE rerun_udp)
    add_test(NAME test_udp COMMAND test_udp)
  endif()
elseif(RERUN_REQUIRE_ONLINE)
  message(FATAL_ERROR "OpenSSL Crypto unavailable, Online games would be missing")
else()
  message(STATUS "OpenSSL Crypto unavailable, online UDP disabled")
endif()

if(TARGET rerun_udp)
  add_library(rerun_spy STATIC
    ${PROJECT_SOURCE_DIR}/engine/platform/tcp.cpp
    spy/account.cpp
    spy/achievements.cpp
    spy/browser.cpp
    spy/chat.cpp
    spy/client.cpp
    spy/party.cpp
    spy/config.cpp
    spy/desk.cpp
    spy/news.cpp
  )
  target_link_libraries(rerun_spy PUBLIC rerun_udp rerun_lobby rerun_profile)
endif()

if(RERUN_BUILD_TESTS AND TARGET rerun_spy)
  add_executable(test_spy ${PROJECT_SOURCE_DIR}/tests/test_spy.cpp)
  target_link_libraries(test_spy PRIVATE rerun_spy)
  add_test(NAME test_spy COMMAND test_spy)
  add_executable(test_party ${PROJECT_SOURCE_DIR}/tests/test_party.cpp)
  target_link_libraries(test_party PRIVATE rerun_spy)
  add_test(NAME test_party COMMAND test_party)
  add_executable(test_journal ${PROJECT_SOURCE_DIR}/tests/test_journal.cpp spy/journal.cpp)
  target_link_libraries(test_journal PRIVATE rerun_session)
  add_test(NAME test_journal COMMAND test_journal)
  set(RERUN_SPY_SERVER "" CACHE FILEPATH "WarriorSpy executable for private loopback tests")
  if(RERUN_SPY_SERVER)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    foreach(route direct relay migration impaired desk)
      add_test(NAME spy_${route} COMMAND Python3::Interpreter -B ${PROJECT_SOURCE_DIR}/tests/private_spy.py
               ${RERUN_SPY_SERVER} $<TARGET_FILE:test_spy> ${route})
      set_tests_properties(spy_${route} PROPERTIES TIMEOUT 120)
    endforeach()
    if(RERUN_DATA AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
      add_test(NAME spy_accounts COMMAND Python3::Interpreter -B ${PROJECT_SOURCE_DIR}/tests/private_spy.py
               ${RERUN_SPY_SERVER} $<TARGET_FILE:rerun> accounts ${RERUN_DATA})
      add_test(NAME spy_news COMMAND Python3::Interpreter -B ${PROJECT_SOURCE_DIR}/tests/private_spy.py
               ${RERUN_SPY_SERVER} $<TARGET_FILE:rerun> news ${RERUN_DATA})
      add_test(NAME spy_blackout COMMAND Python3::Interpreter -B ${PROJECT_SOURCE_DIR}/tests/private_spy.py
               ${RERUN_SPY_SERVER} $<TARGET_FILE:rerun> pages ${RERUN_DATA} 2 relay --rtt 100 --blackout)
      add_test(NAME spy_replays COMMAND Python3::Interpreter -B ${PROJECT_SOURCE_DIR}/tests/private_spy.py
               ${RERUN_SPY_SERVER} $<TARGET_FILE:rerun> pages ${RERUN_DATA} 2 auto --replays)
      set_tests_properties(spy_replays PROPERTIES TIMEOUT 600)
      foreach(story play restart)
        add_test(NAME spy_party_${story} COMMAND Python3::Interpreter -B ${PROJECT_SOURCE_DIR}/tests/private_spy.py
                 ${RERUN_SPY_SERVER} $<TARGET_FILE:rerun> party ${RERUN_DATA} ${story} 3)
      endforeach()
      foreach(story drop_in slow)
        add_test(NAME spy_party_${story} COMMAND Python3::Interpreter -B ${PROJECT_SOURCE_DIR}/tests/private_spy.py
                 ${RERUN_SPY_SERVER} $<TARGET_FILE:rerun> party ${RERUN_DATA} ${story} 2)
      endforeach()
      set_tests_properties(spy_accounts spy_news spy_blackout spy_party_play spy_party_restart spy_party_drop_in spy_party_slow PROPERTIES TIMEOUT 150)
    endif()
  endif()
endif()

add_library(rerun_session STATIC service.cpp session/stream.cpp session/timeline.cpp session/session.cpp session/effects.cpp session/migration.cpp session/glide.cpp session/authority.cpp session/retrace.cpp
  ${PROJECT_SOURCE_DIR}/game/play/replayer.cpp)
target_link_libraries(rerun_session PUBLIC rerun_memory rerun_lobby)

if(TARGET rerun_udp)
  target_sources(rerun PRIVATE local.cpp crowd.cpp spy/directory.cpp spy/journal.cpp ${PROJECT_SOURCE_DIR}/engine/platform/device_login.cpp)
  target_compile_definitions(rerun PRIVATE RERUN_SPY_VERSION="${PROJECT_VERSION}")
  target_link_libraries(rerun PRIVATE rerun_spy)
  if(WIN32)
    target_link_libraries(rerun PRIVATE advapi32)
  elseif(APPLE)
    target_link_libraries(rerun PRIVATE "-framework Security" "-framework CoreFoundation")
  endif()
  target_compile_definitions(rerun PRIVATE RERUN_LOCAL_PLAY)
  target_link_libraries(rerun PRIVATE rerun_session rerun_udp)
endif()
