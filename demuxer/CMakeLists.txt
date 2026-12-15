# demuxer.library (LIBS:): a container file's streams and packets, FFmpeg's libavformat
# behind our own API (docs/architecture.md section 4).  Its sources are LGPL-2.1-or-later, as the
# FFmpeg in it; the library as a whole is LGPL-3.0-or-later, for the AmiSSL code (Apache-2.0) it
# links (README.md, Licences).

emu68_sfd_headers(demuxer_sfd_headers ALL
    OUTPUT_DIR ${CMAKE_BINARY_DIR}/generated/include
    SFD ${CMAKE_CURRENT_SOURCE_DIR}/sfd/demuxer_lib.sfd
)

# ---- libcurl, for the sources opened by URL (docs/architecture.md section 4) ----------
# external/curl, built by its own CMake into the build tree: HTTP and HTTPS only, static, over
# libnix and AmiSSL, every file with src/net_context.h first, so that its bsdsocket.library
# calls and errno are the network process's own.  The AmiSSL SDK comes from the build image:
# installed into the toolchain with its other SDKs (headers under m68k-amigaos/include, link
# libraries in m68k-amigaos/lib), or, in images before that, unpacked where AMISSL_SDK_DIR names
# its Developer drawer.
include(ExternalProject)
if(DEFINED ENV{AMISSL_SDK_DIR})
    set(KINORA_AMISSL_INCLUDE_DEFAULT "$ENV{AMISSL_SDK_DIR}/include")
    set(KINORA_AMISSL_LIBRARY_DEFAULT "$ENV{AMISSL_SDK_DIR}/lib/AmigaOS3")
else()
    set(KINORA_AMISSL_INCLUDE_DEFAULT "${TOOLCHAIN_PATH}/m68k-amigaos/include")
    set(KINORA_AMISSL_LIBRARY_DEFAULT "${TOOLCHAIN_PATH}/m68k-amigaos/lib")
endif()
set(KINORA_AMISSL_INCLUDE_DIR "${KINORA_AMISSL_INCLUDE_DEFAULT}" CACHE PATH "Where the AmiSSL SDK's proto/amissl.h and openssl/ are")
set(KINORA_AMISSL_LIBRARY_DIR "${KINORA_AMISSL_LIBRARY_DEFAULT}" CACHE PATH "Where the AmiSSL SDK's libamisslstubs.a and libamisslauto.a are")
if(NOT EXISTS "${KINORA_AMISSL_INCLUDE_DIR}/proto/amissl.h" OR NOT EXISTS "${KINORA_AMISSL_LIBRARY_DIR}/libamisslstubs.a")
    message(FATAL_ERROR "No AmiSSL SDK in '${KINORA_AMISSL_INCLUDE_DIR}' and '${KINORA_AMISSL_LIBRARY_DIR}': "
                        "set KINORA_AMISSL_INCLUDE_DIR and KINORA_AMISSL_LIBRARY_DIR, or build in the image")
endif()
set(KINORA_AMISSL_STUBS "${KINORA_AMISSL_LIBRARY_DIR}/libamisslstubs.a")
set(KINORA_CURL_BUILD "${CMAKE_BINARY_DIR}/curl")
# the toolchain file as scripts/docker-build.sh names it may be relative to the source tree
get_filename_component(KINORA_TOOLCHAIN_FILE "${CMAKE_TOOLCHAIN_FILE}" ABSOLUTE BASE_DIR "${CMAKE_SOURCE_DIR}")
set(KINORA_CURL_LIBRARY "${KINORA_CURL_BUILD}/lib/libcurl.a")
# curl's CMake links its checks with clib2's -lnet on AmigaOS; libnix has none, so an empty
# one stands in, for the checks only (the library does not link it).
set(KINORA_CURL_CHECK_LIBRARIES "${CMAKE_BINARY_DIR}/curl-check-libraries")
file(MAKE_DIRECTORY "${KINORA_CURL_CHECK_LIBRARIES}")
if(NOT EXISTS "${KINORA_CURL_CHECK_LIBRARIES}/libnet.a")
    execute_process(COMMAND "${CMAKE_AR}" rc "${KINORA_CURL_CHECK_LIBRARIES}/libnet.a" COMMAND_ERROR_IS_FATAL ANY)
endif()
ExternalProject_Add(kinora_curl_build
    SOURCE_DIR "${CMAKE_SOURCE_DIR}/external/curl"
    BINARY_DIR "${KINORA_CURL_BUILD}"
    DOWNLOAD_COMMAND ""
    UPDATE_COMMAND ""
    CMAKE_ARGS
        -DCMAKE_TOOLCHAIN_FILE=${KINORA_TOOLCHAIN_FILE}
        -DTOOLCHAIN_PATH=${TOOLCHAIN_PATH}
        -DM68K_CPU=${M68K_CPU}
        -DM68K_FPU=${M68K_FPU}
        -DM68K_CRT=${M68K_CRT}
        -DTOOLCHAIN_LDFLAGS=-L${KINORA_CURL_CHECK_LIBRARIES}
        -DCMAKE_BUILD_TYPE=Release
        "-DCMAKE_C_FLAGS_RELEASE=-O2 -DNDEBUG"
        "-DCMAKE_C_FLAGS=-include ${CMAKE_CURRENT_SOURCE_DIR}/src/net_context.h"
        -DPICKY_COMPILER=OFF
        -DBUILD_SHARED_LIBS=OFF -DBUILD_STATIC_LIBS=ON -DBUILD_CURL_EXE=OFF -DBUILD_TESTING=OFF -DBUILD_EXAMPLES=OFF
        -DBUILD_LIBCURL_DOCS=OFF -DBUILD_MISC_DOCS=OFF -DENABLE_CURL_MANUAL=OFF -DCURL_DISABLE_INSTALL=ON
        # what the library uses: HTTP and HTTPS through AmiSSL, curl's own name lookups, no threads
        -DAMISSL_INCLUDE_DIR=${KINORA_AMISSL_INCLUDE_DIR}
        -DAMISSL_STUBS_LIBRARY=${KINORA_AMISSL_STUBS}
        -DAMISSL_AUTO_LIBRARY=${KINORA_AMISSL_LIBRARY_DIR}/libamisslauto.a
        -DCURL_CA_BUNDLE=none -DCURL_CA_PATH=none
        -DENABLE_IPV6=OFF -DENABLE_THREADED_RESOLVER=OFF -DCMAKE_DISABLE_FIND_PACKAGE_Threads=ON -DENABLE_UNIX_SOCKETS=OFF
        # poll() off: curl then waits in select(), which it makes bsdsocket.library's WaitSelect()
        -DHAVE_POLL_H=OFF -DHAVE_SYS_POLL_H=OFF
        -DCURL_USE_LIBPSL=OFF -DCURL_ZLIB=OFF -DCURL_BROTLI=OFF -DCURL_ZSTD=OFF -DUSE_NGHTTP2=OFF -DUSE_LIBIDN2=OFF
        -DCURL_USE_LIBSSH2=OFF -DCURL_USE_LIBSSH=OFF -DCURL_USE_GSSAPI=OFF
        -DCURL_DISABLE_DICT=ON -DCURL_DISABLE_FILE=ON -DCURL_DISABLE_FTP=ON -DCURL_DISABLE_GOPHER=ON
        -DCURL_DISABLE_IMAP=ON -DCURL_DISABLE_LDAP=ON -DCURL_DISABLE_MQTT=ON -DCURL_DISABLE_POP3=ON
        -DCURL_DISABLE_RTSP=ON -DCURL_DISABLE_SMTP=ON -DCURL_DISABLE_TELNET=ON -DCURL_DISABLE_TFTP=ON
        -DCURL_DISABLE_IPFS=ON -DCURL_DISABLE_WEBSOCKETS=ON
        -DCURL_DISABLE_ALTSVC=ON -DCURL_DISABLE_COOKIES=ON -DCURL_DISABLE_DOH=ON -DCURL_DISABLE_PROXY=ON
        -DCURL_DISABLE_NETRC=ON -DCURL_DISABLE_MIME=ON -DCURL_DISABLE_AWS=ON -DCURL_DISABLE_BINDLOCAL=ON
        -DCURL_DISABLE_GETOPTIONS=ON -DCURL_DISABLE_BEARER_AUTH=ON -DCURL_DISABLE_KERBEROS_AUTH=ON
        -DCURL_DISABLE_NEGOTIATE_AUTH=ON -DCURL_DISABLE_PROGRESS_METER=ON -DCURL_DISABLE_SOCKETPAIR=ON
        -DCURL_DISABLE_VERBOSE_STRINGS=ON
    BUILD_COMMAND ${CMAKE_COMMAND} --build <BINARY_DIR> --target libcurl_static
    INSTALL_COMMAND ""
    BUILD_ALWAYS TRUE
    BUILD_BYPRODUCTS "${KINORA_CURL_LIBRARY}"
)
add_library(kinora_curl STATIC IMPORTED)
set_target_properties(kinora_curl PROPERTIES
    IMPORTED_LOCATION "${KINORA_CURL_LIBRARY}"
    INTERFACE_INCLUDE_DIRECTORIES "${CMAKE_SOURCE_DIR}/external/curl/include" # an imported target's: taken as system headers
)
add_dependencies(kinora_curl kinora_curl_build)

add_executable(demuxer_library
    $<TARGET_OBJECTS:kinora_ffmpeg_library>
    src/demuxer_lib.c
    src/demuxer_source.c
    src/demuxer_describe.c
    src/demuxer_packets.c
    src/demuxer_move.c
    src/demuxer_order.c
    src/demuxer_timeline.c
    src/demuxer_codecs.c
    src/demuxer_url.c
    src/demuxer_hls.c
    src/demuxer_io.c
    src/demuxer_file.c
    src/demuxer_net.c
    src/demuxer_net_channel.c
    src/demuxer_net_process.c
    src/demuxer_net_transfer.c
    src/demuxer_net_answer.c
    src/demuxer_net_shims.c
    ${CMAKE_SOURCE_DIR}/parsers/icy.c
    ${CMAKE_SOURCE_DIR}/parsers/playlist.c
    ${CMAKE_SOURCE_DIR}/parsers/text.c
    ${CMAKE_SOURCE_DIR}/parsers/utf8.c
    ${CMAKE_SOURCE_DIR}/parsers/hls.c
    ${CMAKE_SOURCE_DIR}/parsers/hls_codecs.c
)
target_compile_options(demuxer_library PRIVATE ${KINORA_COMPILE_OPTIONS})
target_include_directories(demuxer_library PRIVATE
    ${CMAKE_SOURCE_DIR}/include
    ${CMAKE_SOURCE_DIR}/ffmpeg
    ${CMAKE_SOURCE_DIR}/parsers
)
# The AmiSSL SDK's headers (CMake leaves the flag out when they are on the toolchain's own path)
target_include_directories(demuxer_library SYSTEM PRIVATE "${KINORA_AMISSL_INCLUDE_DIR}")
# The network process's file reaches its socket base as libcurl does (src/net_context.h)
set_source_files_properties(src/demuxer_net_process.c PROPERTIES
    COMPILE_OPTIONS "-include;${CMAKE_CURRENT_SOURCE_DIR}/src/net_context.h")
# libcurl before what it uses: AmiSSL's stubs (the OpenSSL calls curl passes by address), libatomic
# (its global lock), which FFmpeg's target brings
target_link_libraries(demuxer_library PRIVATE kinora_curl "${KINORA_AMISSL_STUBS}" Kinora::ffmpeg_demuxer)
kinora_libnix_library(demuxer_library)
kinora_ffmpeg_binary(demuxer_library)
set_target_properties(demuxer_library PROPERTIES
    OUTPUT_NAME demuxer
    SUFFIX ".library"
)

install(TARGETS demuxer_library RUNTIME DESTINATION LIBS)
install(FILES ${CMAKE_SOURCE_DIR}/include/libraries/demuxer.h ${CMAKE_SOURCE_DIR}/include/libraries/audiocodec.h
        DESTINATION Developer/include/libraries)
