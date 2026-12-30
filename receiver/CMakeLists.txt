add_executable(receiver
    receiver.cpp
    format_probe.cpp
    packet_receiver.cpp
    playback.cpp
    playback_session.cpp
    receiver_agent.cpp
    status_reporter.cpp
)
# "receiver" alone would be too general once installed.
set_target_properties(receiver PROPERTIES OUTPUT_NAME vergil-receiver)
target_compile_features(receiver PRIVATE cxx_std_20)
target_include_directories(receiver PRIVATE ${PROJECT_SOURCE_DIR}/include)
target_link_libraries(receiver PRIVATE control netint streaming clocksync miniaudio::miniaudio asio::asio CLI11::CLI11)
