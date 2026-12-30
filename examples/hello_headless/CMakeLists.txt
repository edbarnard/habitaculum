cmake_minimum_required(VERSION 3.16)

# Uses the library from this repository. A project of your own pulls the components in
# with main/idf_component.yml instead (see the README).
set(EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/../../components")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(hello_headless)
