add_executable(sender sender.cpp)
# "sender" alone would be too general once installed.
set_target_properties(sender PROPERTIES OUTPUT_NAME vergil-sender)
target_compile_features(sender PRIVATE cxx_std_20)
target_link_libraries(sender PRIVATE control netint streaming clocksync miniaudio::miniaudio asio::asio CLI11::CLI11)
