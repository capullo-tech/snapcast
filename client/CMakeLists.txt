set(CLIENT_SOURCES
    client_connection.cpp
    controller.cpp
    stream.cpp
    time_provider.cpp
    decoder/pcm_decoder.cpp
    decoder/null_decoder.cpp
    player/player.cpp
    player/file_player.cpp)

set(CLIENT_LIBRARIES ${CMAKE_THREAD_LIBS_INIT} ${ATOMIC_LIBRARY} common)

include_directories(${PROJECT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/client)

include_directories(SYSTEM ${Boost_INCLUDE_DIR})

if(MACOSX)
  # Bonjour
  if(BONJOUR_FOUND)
    list(APPEND CLIENT_SOURCES browseZeroConf/browse_bonjour.cpp)
  endif(BONJOUR_FOUND)

  # CoreAudio
  add_compile_definitions(HAS_COREAUDIO)
  list(APPEND CLIENT_SOURCES player/coreaudio_player.cpp)
  find_library(COREAUDIO_LIB CoreAudio)
  find_library(COREFOUNDATION_LIB CoreFoundation)
  find_library(IOKIT_LIB IOKit)
  find_library(AUDIOTOOLBOX_LIB AudioToolbox)
  list(APPEND CLIENT_LIBRARIES ${COREAUDIO_LIB} ${COREFOUNDATION_LIB}
       ${IOKIT_LIB} ${AUDIOTOOLBOX_LIB})
elseif(WIN32)
  list(APPEND CLIENT_SOURCES player/wasapi_player.cpp)
  list(
    APPEND
    CLIENT_LIBRARIES
    wsock32
    ws2_32
    avrt
    ksuser
    iphlpapi)
elseif(NOT ANDROID)
  # Avahi
  if(AVAHI_FOUND)
    list(APPEND CLIENT_SOURCES browseZeroConf/browse_avahi.cpp)
    list(APPEND CLIENT_LIBRARIES ${AVAHI_LIBRARIES})
    include_directories(${AVAHI_INCLUDE_DIRS})
  endif(AVAHI_FOUND)

  # ALSA
  if(ALSA_FOUND)
    list(APPEND CLIENT_SOURCES player/alsa_player.cpp)
    list(APPEND CLIENT_LIBRARIES ${ALSA_LIBRARIES})
    include_directories(${ALSA_INCLUDE_DIRS})
  endif(ALSA_FOUND)

  if(PULSE_FOUND)
    list(APPEND CLIENT_SOURCES player/pulse_player.cpp)
    list(APPEND CLIENT_LIBRARIES ${PULSE_LIBRARIES})
    include_directories(${PULSE_INCLUDE_DIRS})
  endif(PULSE_FOUND)

  if(PIPEWIRE_FOUND)
    list(APPEND CLIENT_SOURCES player/pipewire_player.cpp)
    list(APPEND CLIENT_LIBRARIES ${PIPEWIRE_LIBRARIES})
    # Mark PipeWire includes as system headers to suppress warnings
    include_directories(SYSTEM ${PIPEWIRE_INCLUDE_DIRS})
    # Some systems have SPA headers in a separate directory
    if(EXISTS "${PIPEWIRE_INCLUDE_DIRS}/../spa-0.2")
      include_directories(SYSTEM ${PIPEWIRE_INCLUDE_DIRS}/../spa-0.2)
    endif()
    link_directories(${PIPEWIRE_LIBRARY_DIRS})
  endif(PIPEWIRE_FOUND)
endif(MACOSX)

if(OPENSSL_FOUND)
  if(ANDROID)
    list(APPEND CLIENT_LIBRARIES openssl::crypto openssl::ssl)
  else()
    list(APPEND CLIENT_LIBRARIES OpenSSL::Crypto OpenSSL::SSL)
  endif()
endif()

if(ANDROID)
  list(APPEND CLIENT_LIBRARIES oboe::oboe boost::boost OpenSLES)
  list(APPEND CLIENT_SOURCES player/oboe_player.cpp player/opensl_player.cpp)
  if(BUILD_WITH_FLAC)
    list(APPEND CLIENT_LIBRARIES flac::flac)
    list(APPEND CLIENT_SOURCES decoder/flac_decoder.cpp)
  endif()
  if(BUILD_WITH_VORBIS)
    list(APPEND CLIENT_LIBRARIES vorbis::vorbis ogg::ogg)
    list(APPEND CLIENT_SOURCES decoder/ogg_decoder.cpp)
  endif()
  if(BUILD_WITH_OPUS)
    list(APPEND CLIENT_LIBRARIES opus::opus)
    list(APPEND CLIENT_SOURCES decoder/opus_decoder.cpp)
  endif()

else()
  # Tremor (fixed-point) or libvorbis (floating-point)
  if(TREMOR_FOUND)
    list(APPEND CLIENT_LIBRARIES ${TREMOR_LIBRARIES})
    include_directories(${TREMOR_INCLUDE_DIRS})
  elseif(VORBIS_FOUND)
    list(APPEND CLIENT_LIBRARIES ${VORBIS_LIBRARIES})
    include_directories(${VORBIS_INCLUDE_DIRS})
    link_directories(${VORBIS_LIBRARY_DIRS})
  endif(TREMOR_FOUND)

  # if OGG then tremor or vorbis
  if(OGG_FOUND)
    list(APPEND CLIENT_SOURCES decoder/ogg_decoder.cpp)
    list(APPEND CLIENT_LIBRARIES ${OGG_LIBRARIES})
    include_directories(${OGG_INCLUDE_DIRS})
    link_directories(${OGG_LIBRARY_DIRS})
  endif(OGG_FOUND)

  if(FLAC_FOUND)
    list(APPEND CLIENT_SOURCES decoder/flac_decoder.cpp)
    list(APPEND CLIENT_LIBRARIES ${FLAC_LIBRARIES})
    include_directories(${FLAC_INCLUDE_DIRS})
    link_directories(${FLAC_LIBRARY_DIRS})
  endif(FLAC_FOUND)

  if(OPUS_FOUND)
    list(APPEND CLIENT_SOURCES decoder/opus_decoder.cpp)
    list(APPEND CLIENT_LIBRARIES ${OPUS_LIBRARIES})
    include_directories(${OPUS_INCLUDE_DIRS})
    link_directories(${OPUS_LIBRARY_DIRS})
  endif(OPUS_FOUND)

  if(SOXR_FOUND)
    list(APPEND CLIENT_LIBRARIES ${SOXR_LIBRARIES})
    include_directories(${SOXR_INCLUDE_DIRS})
    link_directories(${SOXR_LIBRARY_DIRS})
  endif(SOXR_FOUND)
endif()

if(BUILD_ANDROID_JNI)
  add_library(snapclient_core STATIC ${CLIENT_SOURCES})
  get_directory_property(_snapclient_defs COMPILE_DEFINITIONS)
  target_compile_definitions(snapclient_core PUBLIC ${_snapclient_defs})
  target_include_directories(snapclient_core PUBLIC ${PROJECT_SOURCE_DIR}
                                                    ${PROJECT_SOURCE_DIR}/client)
  if(NOT ANDROID)
    if(Boost_INCLUDE_DIR)
      target_include_directories(snapclient_core SYSTEM PUBLIC ${Boost_INCLUDE_DIR})
    endif()
    set(_client_link_dirs
        ${VORBIS_LIBRARY_DIRS}
        ${OGG_LIBRARY_DIRS}
        ${FLAC_LIBRARY_DIRS}
        ${OPUS_LIBRARY_DIRS}
        ${PIPEWIRE_LIBRARY_DIRS}
        ${SOXR_LIBRARY_DIRS})
    if(_client_link_dirs)
      list(REMOVE_DUPLICATES _client_link_dirs)
      target_link_directories(snapclient_core PUBLIC ${_client_link_dirs})
    endif()
    target_link_libraries(snapclient_core PUBLIC ${CLIENT_LIBRARIES})
  else()
    target_link_libraries(snapclient_core PUBLIC ${CLIENT_LIBRARIES} log OpenSLES)
  endif()
elseif(ANDROID)
  add_executable(libsnapclient.so snapclient.cpp ${CLIENT_SOURCES})
  target_link_libraries(libsnapclient.so ${CLIENT_LIBRARIES} log OpenSLES)
  target_link_options(libsnapclient.so PRIVATE "-Wl,-z,max-page-size=16384")
else()
  add_executable(snapclient snapclient.cpp ${CLIENT_SOURCES})
  target_link_libraries(snapclient ${CLIENT_LIBRARIES})

  install(
    TARGETS snapclient
    COMPONENT client
    DESTINATION "${CMAKE_INSTALL_BINDIR}")
  install(
    FILES snapclient.1
    COMPONENT client
    DESTINATION "${CMAKE_INSTALL_MANDIR}/man1")
  install(
    FILES etc/snapcast.svg
    COMPONENT client
    DESTINATION ${CMAKE_INSTALL_DATADIR}/pixmaps)
endif()
