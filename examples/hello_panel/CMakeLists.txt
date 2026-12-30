cmake_minimum_required(VERSION 3.16)

# Uses the library and its boards from this repository. A project of your own pulls them in
# with main/idf_component.yml instead (see the README).
set(EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/../../components" "${CMAKE_CURRENT_LIST_DIR}/../../boards")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(hello_panel)
