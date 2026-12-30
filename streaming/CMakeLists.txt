add_library(streaming STATIC audio_packet.cpp fec.cpp stream_assembler.cpp)
target_include_directories(streaming PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(streaming PUBLIC clocksync asio::asio miniaudio::miniaudio)
target_compile_features(streaming PUBLIC cxx_std_20)
