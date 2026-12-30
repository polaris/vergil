add_library(latency_analysis STATIC latency_analysis.cpp)
target_include_directories(latency_analysis PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_compile_features(latency_analysis PUBLIC cxx_std_20)

add_executable(vergil-calibrate calibrate.cpp)
target_compile_features(vergil-calibrate PRIVATE cxx_std_20)
target_link_libraries(vergil-calibrate PRIVATE latency_analysis control netint streaming clocksync miniaudio::miniaudio asio::asio CLI11::CLI11)
