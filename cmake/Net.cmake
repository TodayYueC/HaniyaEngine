# ctx.net: HTTP and WebSocket through libcurl, with the encryption of Windows or, elsewhere, of Mbed TLS; reliable and
# unreliable messages between computers through ENet. Everything is linked statically and only used when a game asks for it.
FetchContent_Declare(curl
  URL https://github.com/curl/curl/releases/download/curl-8_24_0/curl-8.24.0.tar.xz
  URL_HASH SHA256=fc2186817a3966cc99567da5d7284bcd5ed0538d654a634f666ebeeeebe4b174)
FetchContent_Declare(enet
  URL https://raw.githubusercontent.com/zpl-c/enet/v2.7.3/include/enet.h
      https://cdn.jsdelivr.net/gh/zpl-c/enet@v2.7.3/include/enet.h
  URL_HASH SHA256=9e9ce53e0d43e35cd6ba8fd1593613fc270476a24fc95a25d754c9e9d10f00eb
  DOWNLOAD_NO_EXTRACT TRUE
  SOURCE_SUBDIR unused)
FetchContent_MakeAvailable(enet)

function(haniya_add_curl)  # A function, for its settings are not those of the rest.
  if(NOT WIN32)
    # Its messages name its source files; a shipped game must not tell where it was built.
    add_compile_options("-ffile-prefix-map=${FETCHCONTENT_BASE_DIR}/=")
    FetchContent_Declare(mbedtls
      URL https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-3.6.8/mbedtls-3.6.8.tar.bz2
      URL_HASH SHA256=bc54b818e87f49c0b3281dd85d24adaede0e63b4e822e3fbd49c005a38b9595b)
    set(ENABLE_PROGRAMS OFF CACHE BOOL "" FORCE)
    set(ENABLE_TESTING OFF CACHE BOOL "" FORCE)
    set(MBEDTLS_FATAL_WARNINGS OFF CACHE BOOL "" FORCE)
    set(DISABLE_PACKAGE_CONFIG_AND_INSTALL ON CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(mbedtls)
    set(mbedtls_SOURCE_DIR "${mbedtls_SOURCE_DIR}" PARENT_SCOPE)
    set(CURL_USE_MBEDTLS ON)
    # Where FindMbedTLS would look for an installed one: the targets above.
    set(MBEDTLS_INCLUDE_DIR "${mbedtls_SOURCE_DIR}/include" CACHE PATH "" FORCE)
    set(MBEDTLS_LIBRARY mbedtls CACHE STRING "" FORCE)
    set(MBEDX509_LIBRARY mbedx509 CACHE STRING "" FORCE)
    set(MBEDCRYPTO_LIBRARY mbedcrypto CACHE STRING "" FORCE)
    set(HAVE_MBEDTLS_DES_CRYPT_ECB 1 CACHE INTERNAL "")
    set(CURL_CA_BUNDLE none CACHE STRING "" FORCE)  # Engine/Net looks for it where the game runs.
    set(CURL_CA_PATH none CACHE STRING "" FORCE)
  else()
    set(CURL_USE_SCHANNEL ON)
    set(ENABLE_UNICODE ON)
  endif()
  set(BUILD_SHARED_LIBS OFF)
  set(BUILD_STATIC_LIBS ON)
  set(CURL_DISABLE_INSTALL ON)
  set(CURL_ENABLE_EXPORT_TARGET OFF)
  foreach(protocol DICT FILE FTP GOPHER IMAP IPFS LDAP LDAPS MQTT POP3 RTSP SMTP TELNET TFTP)
    set(CURL_DISABLE_${protocol} ON)
  endforeach()
  foreach(unused ALTSVC COOKIES DOH HSTS NETRC KERBEROS_AUTH NEGOTIATE_AUTH AWS FORM_API MIME)
    set(CURL_DISABLE_${unused} ON)
  endforeach()
  foreach(off BUILD_CURL_EXE BUILD_TESTING BUILD_EXAMPLES BUILD_LIBCURL_DOCS BUILD_MISC_DOCS ENABLE_CURL_MANUAL PICKY_COMPILER
          CURL_ZLIB CURL_BROTLI CURL_ZSTD USE_NGHTTP2 USE_LIBIDN2 CURL_USE_LIBPSL CURL_USE_LIBSSH2 CURL_USE_OPENSSL CURL_USE_PKGCONFIG
          CURL_USE_CMAKECONFIG USE_WIN32_LDAP ENABLE_UNIX_SOCKETS)
    set(${off} OFF)
  endforeach()
  set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
  set(CMAKE_POLICY_DEFAULT_CMP0126 NEW)
  FetchContent_MakeAvailable(curl)
  set(curl_SOURCE_DIR "${curl_SOURCE_DIR}" PARENT_SCOPE)
endfunction()
haniya_add_curl()

file(READ "${enet_SOURCE_DIR}/enet.h" enet_header)
string(FIND "${enet_header}" "Copyright (c) 2002-2016 Lee Salzman" start)
if(start EQUAL -1)
  message(FATAL_ERROR "Review the license in enet.h")
endif()
# This version knows ENET_PACKET_FLAG_UNTHROTTLED but never looks at it: whenever answers take longer than usual, it throws
# unreliable messages away instead of sending them. Upstream ENet spares those with the flag.
set(throttled "if (outgoingCommand->packet != NULL && outgoingCommand->fragmentOffset == 0) {")
string(FIND "${enet_header}" "${throttled}" start)
string(FIND "${enet_header}" "${throttled}" end REVERSE)
if(start EQUAL -1 OR NOT start EQUAL end)
  message(FATAL_ERROR "Review how enet.h throttles unreliable packets")
endif()
string(REPLACE "${throttled}" "if (outgoingCommand->packet != NULL && outgoingCommand->fragmentOffset == 0 && !(outgoingCommand->packet->flags & ENET_PACKET_FLAG_UNTHROTTLED)) {"
  enet_patched "${enet_header}")
file(CONFIGURE OUTPUT "${PROJECT_BINARY_DIR}/generated/enet/enet.h" CONTENT "${enet_patched}" @ONLY)
unset(enet_patched)
string(SUBSTRING "${enet_header}" 0 2048 enet_header)
string(FIND "${enet_header}" "*/" end)
string(SUBSTRING "${enet_header}" 0 ${end} enet_header)
file(CONFIGURE OUTPUT "${PROJECT_BINARY_DIR}/enet.txt" CONTENT "@enet_header@*/\n" @ONLY)
unset(enet_header)
function(haniya_net_notices component)
  install(FILES "${PROJECT_BINARY_DIR}/enet.txt" DESTINATION licenses COMPONENT ${component})
  install(FILES "${curl_SOURCE_DIR}/COPYING" DESTINATION licenses RENAME curl.txt COMPONENT ${component})
  if(NOT WIN32)
    install(FILES "${mbedtls_SOURCE_DIR}/LICENSE" DESTINATION licenses RENAME mbedtls.txt COMPONENT ${component})
  endif()
endfunction()

add_library(haniya_net STATIC Engine/Net/Network.cpp Engine/Net/Web.cpp Engine/Net/Links.cpp Engine/Net/Relay.cpp)
target_include_directories(haniya_net PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/Engine/Net/include")
target_include_directories(haniya_net SYSTEM PRIVATE "${PROJECT_BINARY_DIR}/generated/enet")
target_link_libraries(haniya_net PUBLIC haniya_script PRIVATE CURL::libcurl nlohmann_json::nlohmann_json)
if(WIN32)
  target_link_libraries(haniya_net PRIVATE ws2_32 winmm iphlpapi)
  target_compile_definitions(haniya_net PRIVATE NOMINMAX)
endif()
if(MSVC)
  target_compile_options(haniya_net PRIVATE /W4 /permissive- /utf-8)
else()
  target_compile_options(haniya_net PRIVATE -Wall -Wextra -Wpedantic)
endif()
