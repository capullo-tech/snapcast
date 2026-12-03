set(SOURCES resampler.cpp sample_format.cpp base64.cpp stream_uri.cpp
            utils/string_utils.cpp utils/file_utils.cpp)

if(NOT WIN32 AND NOT ANDROID)
  list(APPEND SOURCES daemon.cpp)
endif()

if(SOXR_FOUND)
  include_directories(${SOXR_INCLUDE_DIRS})
endif(SOXR_FOUND)

add_library(common STATIC ${SOURCES})

if(ANDROID)
  target_link_libraries(common PUBLIC soxr::soxr)
elseif(SOXR_FOUND)
  target_include_directories(common PUBLIC ${SOXR_INCLUDE_DIRS})
  if(SOXR_LIBRARY_DIRS)
    target_link_directories(common PUBLIC ${SOXR_LIBRARY_DIRS})
  endif()
  target_link_libraries(common PUBLIC ${SOXR_LIBRARIES})
endif()
