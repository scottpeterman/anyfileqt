# cmake/ThirdParty.cmake
#
# libarchive and the compression libraries it needs -- zlib, bzip2, xz
# (liblzma) and zstd -- built from pinned, hash-checked release tarballs as
# static libraries, and exposed as one target: anyfile::archive.
#
# WHY A CONFIGURE-TIME BUILD rather than FetchContent: libarchive finds its
# codecs with find_package() and try_compile() checks, which need real library
# FILES. Targets from the same build are not files yet when it configures. So
# each library is configured, built and installed into a prefix here, in
# dependency order, before the project's own targets exist.
#
# WHERE: a per-user cache, keyed by the versions and the toolchain, so a clean
# build -- or deleting and replacing the whole source tree -- does not rebuild
# them. The first configure takes a few minutes; later ones take none.
#   macOS    ~/Library/Caches/anyfileqt/thirdparty/<key>
#   Linux    ${XDG_CACHE_HOME:-~/.cache}/anyfileqt/thirdparty/<key>
#   Windows  %LOCALAPPDATA%/anyfileqt/thirdparty/<key>
# -DANYFILE_THIRDPARTY_DIR=<dir> puts it elsewhere.
#
# Everything in libarchive that would pull in another library is off: no
# OpenSSL, no libxml2, no lz4, no ACL library. What stays is reading every
# format libarchive knows and writing the ones this project creates.

include_guard(GLOBAL)

set(_tp_libs
    "zlib|1.3.2|https://github.com/madler/zlib/releases/download/v1.3.2/zlib-1.3.2.tar.gz|bb329a0a2cd0274d05519d61c667c062e06990d72e125ee2dfa8de64f0119d16"
    "bzip2|1.0.8|https://sourceware.org/pub/bzip2/bzip2-1.0.8.tar.gz|ab5a03176ee106d3f0fa90e381da478ddae405918153cca248e682cd0c4a2269"
    "xz|5.8.5|https://github.com/tukaani-project/xz/releases/download/v5.8.5/xz-5.8.5.tar.gz|7393bd41ebac79c9817547f27b599a55db5574978f5902453f5a9e6665fec789"
    "zstd|1.5.7|https://github.com/facebook/zstd/releases/download/v1.5.7/zstd-1.5.7.tar.gz|eb33e51f49a15e023950cd7825ca74a4a2b43db8354825ac24fc1b7ee09e6fa3"
    "libarchive|3.8.11|https://github.com/libarchive/libarchive/releases/download/v3.8.11/libarchive-3.8.11.tar.gz|900fe9fc7237c2b04f090f3c3648de8fe597525771f5035016537ce2d667d12b"
)

# --- where ----------------------------------------------------------------------

if(NOT ANYFILE_THIRDPARTY_DIR)
    if(APPLE)
        set(_tp_root "$ENV{HOME}/Library/Caches/anyfileqt/thirdparty")
    elseif(WIN32)
        file(TO_CMAKE_PATH "$ENV{LOCALAPPDATA}" _tp_local)
        set(_tp_root "${_tp_local}/anyfileqt/thirdparty")
    elseif(DEFINED ENV{XDG_CACHE_HOME} AND NOT "$ENV{XDG_CACHE_HOME}" STREQUAL "")
        set(_tp_root "$ENV{XDG_CACHE_HOME}/anyfileqt/thirdparty")
    else()
        set(_tp_root "$ENV{HOME}/.cache/anyfileqt/thirdparty")
    endif()
    set(ANYFILE_THIRDPARTY_DIR "${_tp_root}" CACHE PATH
        "Where libarchive and its codecs are built and kept between builds")
endif()

# The key: anything that makes a library built here unusable by another build.
set(_tp_forward)
foreach(_v CMAKE_OSX_ARCHITECTURES CMAKE_OSX_DEPLOYMENT_TARGET CMAKE_OSX_SYSROOT
           CMAKE_GENERATOR_PLATFORM CMAKE_MSVC_RUNTIME_LIBRARY)
    if(DEFINED ${_v} AND NOT "${${_v}}" STREQUAL "")
        list(APPEND _tp_forward "-D${_v}=${${_v}}")
    endif()
endforeach()
string(SHA256 _tp_key
    "${_tp_libs}|${CMAKE_SYSTEM_NAME}|${CMAKE_SYSTEM_PROCESSOR}|${CMAKE_CXX_COMPILER_ID}|${CMAKE_CXX_COMPILER_VERSION}|${CMAKE_GENERATOR}|${_tp_forward}|recipe-2")
string(SUBSTRING "${_tp_key}" 0 16 _tp_key)
set(_tp_dir "${ANYFILE_THIRDPARTY_DIR}/${_tp_key}")
set(_tp_prefix "${_tp_dir}/prefix")

# --- the build, once -----------------------------------------------------------

function(_tp_build name srcdir)
    set(bld "${_tp_dir}/build/${name}")
    file(REMOVE_RECURSE "${bld}")
    file(MAKE_DIRECTORY "${_tp_dir}/build")
    set(gen -G "${CMAKE_GENERATOR}")
    if(CMAKE_GENERATOR_PLATFORM)
        list(APPEND gen -A "${CMAKE_GENERATOR_PLATFORM}")
    endif()
    if(CMAKE_MAKE_PROGRAM AND CMAKE_GENERATOR MATCHES "Ninja|Makefiles")
        list(APPEND gen "-DCMAKE_MAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}")
    endif()
    cmake_host_system_information(RESULT _jobs QUERY NUMBER_OF_LOGICAL_CORES)
    set(log "${_tp_dir}/build/${name}.log")
    message(STATUS "anyfileqt third party: building ${name} (log: ${log})")
    execute_process(
        COMMAND "${CMAKE_COMMAND}" -S "${srcdir}" -B "${bld}" ${gen}
                -DCMAKE_BUILD_TYPE=Release
                "-DCMAKE_INSTALL_PREFIX=${_tp_prefix}"
                "-DCMAKE_PREFIX_PATH=${_tp_prefix}"
                -DCMAKE_INSTALL_LIBDIR=lib
                -DCMAKE_POSITION_INDEPENDENT_CODE=ON
                -DCMAKE_POLICY_DEFAULT_CMP0091=NEW
                ${_tp_forward} ${ARGN}
        OUTPUT_FILE "${log}" ERROR_FILE "${log}.err" RESULT_VARIABLE rc)
    if(rc EQUAL 0)
        execute_process(
            COMMAND "${CMAKE_COMMAND}" --build "${bld}" --config Release --target install
                    --parallel ${_jobs}
            OUTPUT_FILE "${log}.build" ERROR_FILE "${log}.build.err" RESULT_VARIABLE rc)
    endif()
    if(NOT rc EQUAL 0)
        foreach(f "${log}.err" "${log}" "${log}.build.err" "${log}.build")
            if(EXISTS "${f}")
                file(READ "${f}" _out)
                string(LENGTH "${_out}" _n)
                if(_n GREATER 4000)
                    math(EXPR _from "${_n} - 4000")
                    string(SUBSTRING "${_out}" ${_from} 4000 _out)
                endif()
                message("---- ${f} (end)\n${_out}")
            endif()
        endforeach()
        message(FATAL_ERROR "anyfileqt third party: ${name} failed to build. Logs in ${_tp_dir}/build")
    endif()
endfunction()

function(_tp_find var)
    find_library(_found NAMES ${ARGN} PATHS "${_tp_prefix}/lib" NO_DEFAULT_PATH NO_CACHE)
    if(NOT _found)
        message(FATAL_ERROR "anyfileqt third party: none of ${ARGN} in ${_tp_prefix}/lib")
    endif()
    set(${var} "${_found}" PARENT_SCOPE)
endfunction()

# Static archives only: the prefix holds nothing else, but on Unix a .a and a
# .so of the same name would otherwise be a coin toss.
if(WIN32)
    set(_tp_z_names zs zlibstatic z zlib)
else()
    set(_tp_z_names libz.a)
endif()
if(WIN32)
    set(_tp_names_bz2 bz2)
    set(_tp_names_lzma lzma liblzma)
    set(_tp_names_zstd zstd_static zstd)
    set(_tp_names_archive archive_static archive)
else()
    set(_tp_names_bz2 libbz2.a)
    set(_tp_names_lzma liblzma.a)
    set(_tp_names_zstd libzstd.a)
    set(_tp_names_archive libarchive.a)
endif()

file(MAKE_DIRECTORY "${_tp_dir}")
# Two build directories configuring at once (build/ and build-asan/) share the
# cache; the second waits for the first.
file(LOCK "${_tp_dir}/.lock" GUARD FILE TIMEOUT 1800)

if(NOT EXISTS "${_tp_prefix}/.complete")
    file(REMOVE_RECURSE "${_tp_prefix}" "${_tp_dir}/src")
    foreach(entry IN LISTS _tp_libs)
        string(REPLACE "|" ";" f "${entry}")
        list(GET f 0 name)
        list(GET f 1 ver)
        list(GET f 2 url)
        list(GET f 3 sha)
        get_filename_component(tarball "${url}" NAME)
        set(dl "${ANYFILE_THIRDPARTY_DIR}/downloads/${tarball}")
        if(EXISTS "${dl}")
            file(SHA256 "${dl}" _have)
            if(NOT _have STREQUAL sha)
                file(REMOVE "${dl}")
            endif()
        endif()
        if(NOT EXISTS "${dl}")
            message(STATUS "anyfileqt third party: downloading ${tarball}")
            file(DOWNLOAD "${url}" "${dl}" EXPECTED_HASH SHA256=${sha} TLS_VERIFY ON
                 STATUS st)
            list(GET st 0 code)
            if(NOT code EQUAL 0)
                file(REMOVE "${dl}")
                message(FATAL_ERROR "anyfileqt third party: download of ${url} failed: ${st}")
            endif()
        endif()
        file(ARCHIVE_EXTRACT INPUT "${dl}" DESTINATION "${_tp_dir}/src")
        set(_tp_src_${name} "${_tp_dir}/src/${name}-${ver}")
    endforeach()

    _tp_build(zlib "${_tp_src_zlib}"
        -DZLIB_BUILD_TESTING=OFF -DZLIB_BUILD_SHARED=OFF -DZLIB_BUILD_STATIC=ON)

    configure_file("${CMAKE_CURRENT_LIST_DIR}/bzip2/CMakeLists.txt"
                   "${_tp_src_bzip2}/CMakeLists.txt" COPYONLY)
    _tp_build(bzip2 "${_tp_src_bzip2}")

    _tp_build(xz "${_tp_src_xz}"
        -DBUILD_SHARED_LIBS=OFF -DBUILD_TESTING=OFF -DXZ_NLS=OFF -DXZ_DOC=OFF
        -DXZ_TOOL_XZ=OFF -DXZ_TOOL_XZDEC=OFF -DXZ_TOOL_LZMADEC=OFF -DXZ_TOOL_LZMAINFO=OFF
        -DXZ_TOOL_SCRIPTS=OFF)

    _tp_build(zstd "${_tp_src_zstd}/build/cmake"
        -DZSTD_BUILD_PROGRAMS=OFF -DZSTD_BUILD_TESTS=OFF -DZSTD_BUILD_CONTRIB=OFF
        -DZSTD_BUILD_SHARED=OFF -DZSTD_BUILD_STATIC=ON -DZSTD_MULTITHREAD_SUPPORT=OFF)

    _tp_find(_z ${_tp_z_names})
    _tp_find(_bz2 ${_tp_names_bz2})
    _tp_find(_lzma ${_tp_names_lzma})
    _tp_find(_zstd ${_tp_names_zstd})
    _tp_build(libarchive "${_tp_src_libarchive}"
        -DBUILD_SHARED_LIBS=OFF -DENABLE_TEST=OFF -DENABLE_INSTALL=ON
        -DENABLE_TAR=OFF -DENABLE_CPIO=OFF -DENABLE_CAT=OFF -DENABLE_UNZIP=OFF
        -DENABLE_OPENSSL=OFF -DENABLE_MBEDTLS=OFF -DENABLE_NETTLE=OFF -DENABLE_MD=OFF
        -DENABLE_LIBB2=OFF -DENABLE_LZ4=OFF -DENABLE_LZO=OFF -DENABLE_CNG=OFF
        -DENABLE_LIBXML2=OFF -DENABLE_BSDXML=OFF -DENABLE_EXPAT=OFF -DENABLE_WIN32_XMLLITE=OFF
        -DENABLE_PCREPOSIX=OFF -DENABLE_PCRE2POSIX=OFF -DENABLE_LIBGCC=OFF
        # No regex library at all. Only libarchive's pattern-matching API
        # (archive_match) uses one, and AnyFile does not. Left on AUTO, Windows
        # has no POSIX regex in its C library, libarchive falls through to its
        # PCRE search, and with libgcc off that ends in "libgcc not found".
        -DPOSIX_REGEX_LIB=NONE
        -DENABLE_ACL=OFF -DENABLE_XATTR=ON -DENABLE_ICONV=ON
        -DENABLE_ZLIB=ON -DENABLE_BZip2=ON -DENABLE_LZMA=ON -DENABLE_ZSTD=ON
        "-DZLIB_INCLUDE_DIR=${_tp_prefix}/include" "-DZLIB_LIBRARY=${_z}"
        "-DZLIB_LIBRARY_RELEASE=${_z}"
        "-DBZIP2_INCLUDE_DIR=${_tp_prefix}/include" "-DBZIP2_LIBRARIES=${_bz2}"
        "-DBZIP2_LIBRARY_RELEASE=${_bz2}"
        "-DLIBLZMA_INCLUDE_DIR=${_tp_prefix}/include" "-DLIBLZMA_LIBRARY=${_lzma}"
        "-DLIBLZMA_LIBRARY_RELEASE=${_lzma}"
        "-DZSTD_INCLUDE_DIR=${_tp_prefix}/include" "-DZSTD_LIBRARY=${_zstd}")

    file(WRITE "${_tp_prefix}/.complete" "${_tp_libs}\n")
    file(REMOVE_RECURSE "${_tp_dir}/src")
endif()
file(LOCK "${_tp_dir}/.lock" RELEASE)

# --- the target -----------------------------------------------------------------

_tp_find(_tp_z ${_tp_z_names})
_tp_find(_tp_bz2 ${_tp_names_bz2})
_tp_find(_tp_lzma ${_tp_names_lzma})
_tp_find(_tp_zstd ${_tp_names_zstd})
_tp_find(_tp_archive ${_tp_names_archive})

# What libarchive itself linked against beyond the four codecs (iconv on
# macOS, bcrypt on Windows...), read from the pkg-config file it wrote.
set(_tp_extra)
if(EXISTS "${_tp_prefix}/lib/pkgconfig/libarchive.pc")
    file(STRINGS "${_tp_prefix}/lib/pkgconfig/libarchive.pc" _pc REGEX "^Libs.private:")
    string(REGEX REPLACE "^Libs.private:" "" _pc "${_pc}")
    separate_arguments(_pc)
    foreach(t IN LISTS _pc)
        if(t MATCHES "^-l(.+)$")
            set(l "${CMAKE_MATCH_1}")
            if(NOT l MATCHES "^(z|zs|zlib|zlibstatic|bz2|lzma|zstd|zstd_static)$")
                list(APPEND _tp_extra "${l}")
            endif()
        endif()
    endforeach()
endif()

add_library(anyfile_archive INTERFACE)
add_library(anyfile::archive ALIAS anyfile_archive)
target_include_directories(anyfile_archive SYSTEM INTERFACE "${_tp_prefix}/include")
# Without it, archive.h declares every function dllimport on Windows.
target_compile_definitions(anyfile_archive INTERFACE LIBARCHIVE_STATIC)
target_link_libraries(anyfile_archive INTERFACE
    "${_tp_archive}" "${_tp_zstd}" "${_tp_lzma}" "${_tp_bz2}" "${_tp_z}" ${_tp_extra})
message(STATUS "anyfileqt third party: libarchive ready in ${_tp_prefix} (extra libs: ${_tp_extra})")
