cmake_minimum_required(VERSION 3.16)

project(rnode LANGUAGES C)
find_package(Threads REQUIRED)

add_executable(${PROJECT_NAME})
target_compile_features(${PROJECT_NAME} PRIVATE c_std_11)
target_include_directories(${PROJECT_NAME} PRIVATE src sx126x)
target_link_libraries(${PROJECT_NAME} PRIVATE gpiod m cyaml Threads::Threads)

add_subdirectory(src)
add_subdirectory(sx126x)

install(FILES rnode.yaml DESTINATION /mnt/rns)
install(TARGETS ${PROJECT_NAME} DESTINATION sbin)
