add_executable(vergil-ctl ctl.cpp)
target_compile_features(vergil-ctl PRIVATE cxx_std_20)
target_link_libraries(vergil-ctl PRIVATE control CLI11::CLI11)
