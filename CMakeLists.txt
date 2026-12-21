cmake_minimum_required(VERSION 3.16)

project(rnode LANGUAGES C)

add_subdirectory(sx126x)

add_executable(${PROJECT_NAME})
target_compile_features(${PROJECT_NAME} PRIVATE c_std_11)
target_link_libraries(${PROJECT_NAME} PRIVATE sx126x cyaml)

add_subdirectory(src)

install(FILES rnode.yaml DESTINATION /mnt/rns)
install(TARGETS ${PROJECT_NAME} DESTINATION sbin)

if(OPENWRT)
    install(PROGRAMS openwrt/rnode.init DESTINATION /etc/init.d RENAME rnode)
endif()
