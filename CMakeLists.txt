cmake_minimum_required(VERSION 3.24)
project(aegix LANGUAGES CXX)

# ============================================================
# Global settings
# ============================================================
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# On MSVC, treat all source files as UTF-8 so that headers containing
# non-ASCII characters (e.g. Chinese comments) compile without C4819.
if(MSVC)
  add_compile_options(/utf-8)
endif()

# ============================================================
# Dependencies (managed via FetchContent, one file per dep)
# ============================================================
list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

include_directories(${CMAKE_CURRENT_SOURCE_DIR})

add_subdirectory(base)

if(WIN32)
  add_subdirectory(hooking)
endif()

include(GNUInstallDirs)

if(NOT CMAKE_INSTALL_PREFIX)
  set(CMAKE_INSTALL_PREFIX "${CMAKE_BINARY_DIR}/install" CACHE PATH "Installation Prefix" FORCE)
endif()

# Install libraries and archives
# install(TARGETS ${PROJECT_NAME} 
#   ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
#   LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
#   RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
#   OPTIONAL
# )