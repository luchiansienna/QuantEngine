# CMakeList.txt : Top-level CMake project file, do global configuration
# and include sub-projects here.
#
#cmake_minimum_required (VERSION 3.10)

cmake_minimum_required(VERSION 3.20)
# Enable Hot Reload for MSVC compilers if supported.
if (POLICY CMP0141)
  cmake_policy(SET CMP0141 NEW)
  set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT "$<IF:$<AND:$<C_COMPILER_ID:MSVC>,$<CXX_COMPILER_ID:MSVC>>,$<$<CONFIG:Debug,RelWithDebInfo>:EditAndContinue>,$<$<CONFIG:Debug,RelWithDebInfo>:ProgramDatabase>>")
endif()

#project ("QuantEngine")

# Include sub-projects.
#add_subdirectory ("QuantEngine")


project(QuantEngine LANGUAGES CXX)
if(MSVC)
    add_compile_options(/EHsc)
endif()

add_subdirectory(QuantEngine)
add_subdirectory(apps/QuantConsole)
add_subdirectory(apps/QuantCli)
include(CTest)
if(BUILD_TESTING)
    add_subdirectory(tests)
endif()

option(QUANT_BUILD_IBKR_EXAMPLE "Build the IBKR market-data strategy example" OFF)
if(QUANT_BUILD_IBKR_EXAMPLE)
    add_subdirectory(apps/QuantIbkrExample)
endif()
