add_library(sx126x STATIC linux.c sx126x.c)
target_compile_features(sx126x PUBLIC c_std_11)
target_include_directories(sx126x PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(sx126x PRIVATE gpiod m)
