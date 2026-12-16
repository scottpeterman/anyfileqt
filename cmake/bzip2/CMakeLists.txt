# bzip2 1.0.8 ships a Makefile and no CMake build. This builds libbz2 the way
# its Makefile does, static, and installs bzlib.h and the library. Copied into
# the unpacked bzip2 source by cmake/ThirdParty.cmake.
cmake_minimum_required(VERSION 3.21)
project(bzip2 VERSION 1.0.8 LANGUAGES C)
add_library(bz2 STATIC
    blocksort.c huffman.c crctable.c randtable.c compress.c decompress.c bzlib.c)
set_target_properties(bz2 PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(MSVC)
    target_compile_definitions(bz2 PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()
install(TARGETS bz2 ARCHIVE DESTINATION lib)
install(FILES bzlib.h DESTINATION include)
