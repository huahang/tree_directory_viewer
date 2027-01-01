cmake_minimum_required(VERSION 3.16)
project(tree_directory_viewer VERSION 1.0.0 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

option(ENABLE_SANITIZERS "Enable AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(ENABLE_WERROR "Treat compiler warnings as errors" OFF)

set(TREE_VIEWER_WARNING_FLAGS "")
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang|AppleClang")
    list(APPEND TREE_VIEWER_WARNING_FLAGS
        -Wall
        -Wextra
        -Wpedantic
        -Wshadow
        -Wconversion
        -Wvla
    )
    if(ENABLE_WERROR)
        list(APPEND TREE_VIEWER_WARNING_FLAGS -Werror)
    endif()
endif()

add_library(tree_viewer_lib STATIC
    src/tree_viewer.c
)
target_include_directories(tree_viewer_lib
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
)
target_compile_options(tree_viewer_lib
    PRIVATE
        ${TREE_VIEWER_WARNING_FLAGS}
)

if(ENABLE_SANITIZERS AND CMAKE_C_COMPILER_ID MATCHES "GNU|Clang|AppleClang")
    target_compile_options(tree_viewer_lib
        PUBLIC
            -fsanitize=address,undefined
            -fno-omit-frame-pointer
    )
    target_link_options(tree_viewer_lib
        PUBLIC
            -fsanitize=address,undefined
    )
endif()

add_executable(tree_directory_viewer
    src/main.c
)
target_link_libraries(tree_directory_viewer
    PRIVATE
        tree_viewer_lib
)
target_compile_options(tree_directory_viewer
    PRIVATE
        ${TREE_VIEWER_WARNING_FLAGS}
)

include(CTest)

if(BUILD_TESTING)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_tree_viewer.c")
        add_executable(test_tree_viewer
            tests/test_tree_viewer.c
        )
        target_link_libraries(test_tree_viewer
            PRIVATE
                tree_viewer_lib
        )
        target_compile_options(test_tree_viewer
            PRIVATE
                ${TREE_VIEWER_WARNING_FLAGS}
        )
        add_test(NAME test_tree_viewer COMMAND test_tree_viewer)
    endif()

    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_cli.sh")
        find_program(BASH_EXECUTABLE bash REQUIRED)
        add_test(
            NAME test_cli
            COMMAND "${BASH_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_cli.sh"
                    "$<TARGET_FILE:tree_directory_viewer>"
        )
    endif()
endif()
