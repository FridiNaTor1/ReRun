# Look into the game's files and install them without the launcher
add_executable(rerun_files files.cpp)
target_link_libraries(rerun_files PRIVATE rerun_game)
add_executable(rerun_install_cli install.cpp)
target_link_libraries(rerun_install_cli PRIVATE rerun_install rerun_engine)
set_target_properties(rerun_install_cli PROPERTIES OUTPUT_NAME rerun_install)
include(development.cmake OPTIONAL)
