set(SERVER_SOURCES
    authinfo.cpp
    config.cpp
    control_server.cpp
    control_requests.cpp
    control_session_tcp.cpp
    control_session_http.cpp
    control_session_ws.cpp
    # jwt.cpp
    server.cpp
    stream_server.cpp
    stream_session.cpp
    stream_session_tcp.cpp
    stream_session_ws.cpp
    encoder/encoder_factory.cpp
    encoder/pcm_encoder.cpp
    encoder/null_encoder.cpp
    streamreader/control_error.cpp
    streamreader/stream_control.cpp
    streamreader/stream_manager.cpp
    streamreader/pcm_stream.cpp
    streamreader/tcp_stream.cpp
    streamreader/pipe_stream.cpp
    streamreader/file_stream.cpp
    streamreader/meta_stream.cpp
    streamreader/properties.cpp
    streamreader/metadata.cpp)

if(BUILD_WITH_SUBPROCESS_STREAMS)
  list(
    APPEND
    SERVER_SOURCES
    streamreader/airplay_stream.cpp
    streamreader/librespot_stream.cpp
    streamreader/watchdog.cpp
    streamreader/process_stream.cpp)
endif()

set(SERVER_LIBRARIES ${CMAKE_THREAD_LIBS_INIT} ${ATOMIC_LIBRARY} common)

include_directories(${PROJECT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/server)

include_directories(SYSTEM ${Boost_INCLUDE_DIR})

if(ANDROID)
  list(APPEND SERVER_LIBRARIES boost::boost)
  if(BUILD_WITH_FLAC)
    list(APPEND SERVER_LIBRARIES flac::flac)
    list(APPEND SERVER_SOURCES encoder/flac_encoder.cpp)
  endif()
  if(BUILD_WITH_OPUS)
    list(APPEND SERVER_LIBRARIES opus::opus)
    list(APPEND SERVER_SOURCES encoder/opus_encoder.cpp)
  endif()
  # Note: vorbis-1.3.7.aar only ships libvorbis (decoder), not libvorbisenc (encoder),
  # so encoder/ogg_encoder.cpp is excluded on Android.

else()
  # Avahi
  if(AVAHI_FOUND)
    list(APPEND SERVER_SOURCES publishZeroConf/publish_avahi.cpp)
    list(APPEND SERVER_LIBRARIES ${AVAHI_LIBRARIES})
    include_directories(${AVAHI_INCLUDE_DIRS})
  endif(AVAHI_FOUND)

  if(BONJOUR_FOUND)
    list(APPEND SERVER_SOURCES publishZeroConf/publish_bonjour.cpp)
    # list(APPEND SERVER_LIBRARIES ${BONJOUR_LIBRARIES}) list(APPEND
    # SERVER_INCLUDE ${BONJOUR_INCLUDE_DIRS})
  endif(BONJOUR_FOUND)

  if(OGG_FOUND
     AND VORBIS_FOUND
     AND VORBISENC_FOUND)
    list(APPEND SERVER_SOURCES encoder/ogg_encoder.cpp)
    list(APPEND SERVER_LIBRARIES ${VORBIS_LIBRARIES} ${VORBISENC_LIBRARIES}
         ${OGG_LIBRARIES})
    include_directories(${OGG_INCLUDE_DIRS} ${VORBIS_INCLUDE_DIRS}
                        ${VORBISENC_INCLUDE_DIRS})
    link_directories(${VORBIS_LIBRARY_DIRS})
    link_directories(${VORBISENC_LIBRARY_DIRS})
    link_directories(${OGG_LIBRARY_DIRS})
  endif(
    OGG_FOUND
    AND VORBIS_FOUND
    AND VORBISENC_FOUND)

  if(FLAC_FOUND)
    list(APPEND SERVER_SOURCES encoder/flac_encoder.cpp)
    list(APPEND SERVER_LIBRARIES ${FLAC_LIBRARIES})
    include_directories(${FLAC_INCLUDE_DIRS})
    link_directories(${FLAC_LIBRARY_DIRS})
  endif(FLAC_FOUND)

  if(OPUS_FOUND)
    list(APPEND SERVER_SOURCES encoder/opus_encoder.cpp)
    list(APPEND SERVER_LIBRARIES ${OPUS_LIBRARIES})
    include_directories(${OPUS_INCLUDE_DIRS})
    link_directories(${OPUS_LIBRARY_DIRS})
  endif(OPUS_FOUND)

  if(ALSA_FOUND)
    list(APPEND SERVER_SOURCES streamreader/alsa_stream.cpp)
    list(APPEND SERVER_LIBRARIES ${ALSA_LIBRARIES})
    include_directories(${ALSA_INCLUDE_DIRS})
  endif(ALSA_FOUND)

  if(JACK_FOUND)
    list(APPEND SERVER_SOURCES streamreader/jack_stream.cpp)
    list(APPEND SERVER_LIBRARIES ${JACK_LINK_LIBRARIES})
    include_directories(${JACK_INCLUDE_DIRS})
  endif(JACK_FOUND)

  if(PIPEWIRE_FOUND)
    list(APPEND SERVER_SOURCES streamreader/pipewire_stream.cpp)
    list(APPEND SERVER_LIBRARIES ${PIPEWIRE_LIBRARIES})
    # Mark PipeWire includes as system headers to suppress warnings
    include_directories(SYSTEM ${PIPEWIRE_INCLUDE_DIRS})
    # Some systems have SPA headers in a separate directory
    if(EXISTS "${PIPEWIRE_INCLUDE_DIRS}/../spa-0.2")
      include_directories(SYSTEM ${PIPEWIRE_INCLUDE_DIRS}/../spa-0.2)
    endif()
    link_directories(${PIPEWIRE_LIBRARY_DIRS})
  endif(PIPEWIRE_FOUND)

  if(EXPAT_FOUND)
    list(APPEND SERVER_LIBRARIES ${EXPAT_LIBRARIES})
    include_directories(${EXPAT_INCLUDE_DIRS})
    link_directories(${EXPAT_LIBRARY_DIRS})
  endif(EXPAT_FOUND)

  if(SOXR_FOUND)
    list(APPEND SERVER_LIBRARIES ${SOXR_LIBRARIES})
    include_directories(${SOXR_INCLUDE_DIRS})
    link_directories(${SOXR_LIBRARY_DIRS})
  endif(SOXR_FOUND)
endif()

if(OPENSSL_FOUND)
  if(ANDROID)
    list(APPEND SERVER_LIBRARIES openssl::crypto openssl::ssl)
  else()
    list(APPEND SERVER_LIBRARIES OpenSSL::Crypto OpenSSL::SSL)
  endif()
endif()

if(BUILD_ANDROID_JNI)
  add_library(snapserver_core STATIC ${SERVER_SOURCES})
  get_directory_property(_snapserver_defs COMPILE_DEFINITIONS)
  target_compile_definitions(snapserver_core PUBLIC ${_snapserver_defs})
  target_include_directories(snapserver_core PUBLIC ${PROJECT_SOURCE_DIR}
                                                    ${PROJECT_SOURCE_DIR}/server)
  if(NOT ANDROID)
    if(Boost_INCLUDE_DIR)
      target_include_directories(snapserver_core SYSTEM PUBLIC ${Boost_INCLUDE_DIR})
    endif()
    set(_server_link_dirs
        ${VORBIS_LIBRARY_DIRS}
        ${VORBISENC_LIBRARY_DIRS}
        ${OGG_LIBRARY_DIRS}
        ${FLAC_LIBRARY_DIRS}
        ${OPUS_LIBRARY_DIRS}
        ${PIPEWIRE_LIBRARY_DIRS}
        ${EXPAT_LIBRARY_DIRS}
        ${SOXR_LIBRARY_DIRS})
    if(_server_link_dirs)
      list(REMOVE_DUPLICATES _server_link_dirs)
      target_link_directories(snapserver_core PUBLIC ${_server_link_dirs})
    endif()
    target_link_libraries(snapserver_core PUBLIC ${SERVER_LIBRARIES})
  else()
    target_link_libraries(snapserver_core PUBLIC ${SERVER_LIBRARIES} log)
  endif()
elseif(ANDROID)
  add_executable(libsnapserver.so snapserver.cpp ${SERVER_SOURCES})
  target_link_libraries(libsnapserver.so ${SERVER_LIBRARIES} log)
  target_link_options(libsnapserver.so PRIVATE "-Wl,-z,max-page-size=16384")
else()
  add_executable(snapserver snapserver.cpp ${SERVER_SOURCES})
  target_link_libraries(snapserver ${SERVER_LIBRARIES})

  install(
    TARGETS snapserver
    COMPONENT server
    DESTINATION ${CMAKE_INSTALL_BINDIR})
  install(
    FILES snapserver.1
    COMPONENT server
    DESTINATION ${CMAKE_INSTALL_MANDIR}/man1)
  install(
    FILES etc/snapserver.conf
    COMPONENT server
    DESTINATION ${CMAKE_INSTALL_SYSCONFDIR})
  install(DIRECTORY DESTINATION ${CMAKE_INSTALL_SYSCONFDIR}/snapserver/certs)
  install(
    FILES etc/index.html
    COMPONENT server
    DESTINATION ${CMAKE_INSTALL_DATADIR}/snapserver)
  if(SNAPWEB_DIR)
    install(DIRECTORY "${SNAPWEB_DIR}/"
            DESTINATION ${CMAKE_INSTALL_DATADIR}/snapserver/snapweb)
  else()
    install(DIRECTORY etc/snapweb/
            DESTINATION ${CMAKE_INSTALL_DATADIR}/snapserver/snapweb)
  endif()

  install(DIRECTORY DESTINATION ${CMAKE_INSTALL_DATADIR}/snapserver/sandbox/)

  install(
    FILES etc/plug-ins/meta_mpd.py etc/plug-ins/meta_mopidy.py
          etc/plug-ins/meta_librespot-java.py etc/plug-ins/meta_go-librespot.py
    PERMISSIONS
      OWNER_READ
      OWNER_WRITE
      OWNER_EXECUTE
      GROUP_READ
      GROUP_EXECUTE
      WORLD_READ
      WORLD_EXECUTE
    DESTINATION ${CMAKE_INSTALL_DATADIR}/snapserver/plug-ins/)
  # install(FILES ../debian/snapserver.service DESTINATION
  # ${SYSTEMD_SERVICES_INSTALL_DIR})
endif()
