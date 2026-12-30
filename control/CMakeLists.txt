add_library(control STATIC control_message.cpp control_channel.cpp control_client.cpp)
target_include_directories(control PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(control PUBLIC netint streaming asio::asio)
target_compile_features(control PUBLIC cxx_std_20)
