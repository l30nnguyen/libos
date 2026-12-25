cmake_minimum_required(VERSION 3.5)
# as a subdirectory, use the parent's compiler setup as is
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  project(libos C)
endif()

# LOS_PORT: linux (pthread), freertos (needs FreeRTOS + lwIP include dirs from
# the firmware, LOS_EXTRA_INCLUDES), or none (headers only: the firmware
# implements los.h itself).
set(LOS_PORT "linux" CACHE STRING "linux | freertos | none")
set(LOS_EXTRA_INCLUDES "" CACHE STRING "include dirs for the freertos port")

if(LOS_PORT STREQUAL "linux")
  set(LOS_PORT_INC ${CMAKE_CURRENT_SOURCE_DIR}/port/linux)
  set(LOS_SRC ${CMAKE_CURRENT_SOURCE_DIR}/port/linux/los_linux.c ${CMAKE_CURRENT_SOURCE_DIR}/port/linux/lnwk_linux.c ${CMAKE_CURRENT_SOURCE_DIR}/src/lnwk.c)
elseif(LOS_PORT STREQUAL "freertos")
  set(LOS_PORT_INC ${CMAKE_CURRENT_SOURCE_DIR}/port/rtos)
  set(LOS_SRC ${CMAKE_CURRENT_SOURCE_DIR}/port/freertos/los_freertos.c ${CMAKE_CURRENT_SOURCE_DIR}/port/lwip/lnwk_lwip.c ${CMAKE_CURRENT_SOURCE_DIR}/src/lnwk.c)
elseif(LOS_PORT STREQUAL "none")
  set(LOS_PORT_INC ${CMAKE_CURRENT_SOURCE_DIR}/port/rtos)
  set(LOS_SRC "")
else()
  message(FATAL_ERROR "LOS_PORT must be linux, freertos or none")
endif()

# headers for users of libos (los.h + the port's los_port.h)
set(LOS_INCLUDE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}/include ${LOS_PORT_INC} CACHE INTERNAL "")

if(LOS_SRC)
  add_library(os STATIC ${LOS_SRC})
  target_include_directories(os PUBLIC ${LOS_INCLUDE_DIRS} PRIVATE ${LOS_EXTRA_INCLUDES})
  target_compile_options(os PRIVATE -Wall -Wextra)
  if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    target_compile_options(os PRIVATE -Werror)	# own builds: no warning slips through
  endif()
  if(LOS_PORT STREQUAL "linux")
    target_link_libraries(os PUBLIC pthread)
  endif()
endif()

if(LOS_PORT STREQUAL "linux" AND CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  enable_testing()
  add_executable(los_test test/los_test.c)
  target_link_libraries(los_test os)
  target_compile_options(los_test PRIVATE -Wall -Wextra -Werror)
  add_test(NAME los_test COMMAND los_test)
  add_executable(lnwk_test test/lnwk_test.c)
  target_link_libraries(lnwk_test os)
  target_compile_options(lnwk_test PRIVATE -Wall -Wextra -Werror)
  add_test(NAME lnwk_test COMMAND lnwk_test)
endif()

# installed only when built on its own (a parent project ships what it needs)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  install(FILES include/los.h include/lnwk.h ${LOS_PORT_INC}/los_port.h ${LOS_PORT_INC}/lnwk_port.h DESTINATION include)
  if(TARGET os)
    install(TARGETS os ARCHIVE DESTINATION lib)
  endif()
endif()
