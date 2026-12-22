if(ESP_PLATFORM)
  idf_component_register(SRCS "src/micro_dsp.cpp" "src/micro_dsp_response.cpp" "src/micro_dsp_formats.cpp"
                              "src/micro_dsp_c.cpp"
                         INCLUDE_DIRS "include")
else()
  cmake_minimum_required(VERSION 3.16)
  project(micro_dsp CXX)
  add_library(micro_dsp src/micro_dsp.cpp src/micro_dsp_response.cpp src/micro_dsp_formats.cpp src/micro_dsp_c.cpp)
  target_include_directories(micro_dsp PUBLIC include)
  target_compile_features(micro_dsp PUBLIC cxx_std_20)
endif()
