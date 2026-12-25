cmake_minimum_required(VERSION 3.20)
project(opendesk_hevc_probe LANGUAGES CXX)

set(MINIRTC "${CMAKE_CURRENT_SOURCE_DIR}/../../deps/submodules/minirtc" CACHE PATH "MiniRTC checkout")
set(S "${MINIRTC}/src")
add_executable(hevc_probe
  probe.cpp
  "${S}/frame/video_frame.cpp"
  "${S}/rtp/rtp_packet/byte_buffer.cpp"
  "${S}/rtp/rtp_packet/obu.cpp"
  "${S}/rtp/rtp_packet/obu_parser.cpp"
  "${S}/rtp/rtp_packet/rtp_packet.cpp"
  "${S}/rtp/rtp_packet/rtp_packet_h264.cpp"
  "${S}/rtp/rtp_packet/rtp_packet_to_send.cpp"
  "${S}/rtp/rtp_packetizer/rtp_packetizer.cpp"
  "${S}/rtp/rtp_packetizer/rtp_packetizer_av1.cpp"
  "${S}/rtp/rtp_packetizer/rtp_packetizer_generic.cpp"
  "${S}/rtp/rtp_packetizer/rtp_packetizer_h264.cpp"
  "${S}/rtp/rtp_packetizer/rtp_packetizer_h265.cpp")
target_include_directories(hevc_probe PRIVATE
  test-include ../../libs/wire/include "${S}/common" "${S}/common/api/units"
  "${S}/frame" "${S}/rtp/rtp_packet" "${S}/rtp/rtp_packetizer")
target_compile_features(hevc_probe PRIVATE cxx_std_17)
if(MSVC)
  target_compile_options(hevc_probe PRIVATE /utf-8 /MP)
endif()

# Run the same checks twice. The second target only sees copies of the
# two rate tables under the build tree. Never edit either source checkout.
include(CTest)
if(BUILD_TESTING)
  set(WIRE "${CMAKE_CURRENT_SOURCE_DIR}/../../libs/wire/include")
  set(TRIAL "${CMAKE_CURRENT_BINARY_DIR}/trial")
  file(MAKE_DIRECTORY "${TRIAL}")
  function(trial_header path old new)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${path}")
    file(READ "${path}" text)
    string(REPLACE "${old}" "${new}" changed "${text}")
    if(changed STREQUAL text)
      message(FATAL_ERROR "Recheck the upstream rate list in ${path}")
    endif()
    get_filename_component(name "${path}" NAME)
    file(WRITE "${TRIAL}/${name}" "${changed}")
  endfunction()
  trial_header("${WIRE}/video_frame_rates.h"
    "array<int, 4> kVideoFrameRates{30, 60, 120, 144}"
    "array<int, 5> kVideoFrameRates{30, 60, 90, 120, 144}")
  trial_header("${S}/common/video_frame_rate.h"
    "fps == 60 || fps == 120" "fps == 60 || fps == 90 || fps == 120")
  foreach(test IN ITEMS baseline trial90)
    add_executable(${test} rates.cpp)
    target_compile_features(${test} PRIVATE cxx_std_17)
    if(test STREQUAL "trial90")
      target_compile_definitions(${test} PRIVATE EXPECT_90=1)
      target_include_directories(${test} PRIVATE "${TRIAL}")
    endif()
    target_include_directories(${test} PRIVATE "${WIRE}" "${S}/common")
    add_test(NAME ${test} COMMAND ${test})
  endforeach()
endif()

if(APPLE)
  add_executable(od-grab ../a16/grab.cpp)
  target_compile_features(od-grab PRIVATE cxx_std_17)
  target_link_libraries(od-grab PRIVATE "-framework IOKit" "-framework Accelerate")
  get_target_property(src hevc_probe SOURCES)
  list(REMOVE_ITEM src probe.cpp)
  add_executable(od-bench ../a16/bench.cpp ${src})
  target_include_directories(od-bench PRIVATE $<TARGET_PROPERTY:hevc_probe,INCLUDE_DIRECTORIES>)
  target_compile_features(od-bench PRIVATE cxx_std_17)
  target_link_libraries(od-bench PRIVATE "-framework CoreFoundation" "-framework CoreVideo" "-framework CoreMedia" "-framework VideoToolbox")
endif()
