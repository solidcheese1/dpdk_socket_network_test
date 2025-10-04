

cmake_minimum_required(VERSION 3.25)
project(broker_project LANGUAGES CXX)

add_executable(ventilator_test  main.cpp)

find_package(PkgConfig REQUIRED)
pkg_check_modules(DPDK REQUIRED libdpdk)   
find_package(Boost REQUIRED COMPONENTS program_options log log_setup)

# include dirs
target_include_directories(ventilator_test PRIVATE ${Boost_INCLUDE_DIRS} ${DPDK_INCLUDE_DIRS})

if(DPDK_CFLAGS_OTHER)
  string(REPLACE ";" " " DPDK_CFLAGS_OTHER_STR "${DPDK_CFLAGS_OTHER}")
  target_compile_options(ventilator_test  PRIVATE ${DPDK_CFLAGS_OTHER})
endif()

if(DPDK_LIBRARIES)
  target_link_libraries(ventilator_test PRIVATE ${Boost_LIBRARIES} ${DPDK_LIBRARIES})
endif()

if(DPDK_LDFLAGS)
  string(REPLACE ";" " " DPDK_LDFLAGS_STR "${DPDK_LDFLAGS}")
  separate_arguments(DPDK_LDFLAGS_LIST UNIX_COMMAND "${DPDK_LDFLAGS_STR}")
  target_link_options(ventilator_test  PRIVATE ${DPDK_LDFLAGS_LIST})
endif()
