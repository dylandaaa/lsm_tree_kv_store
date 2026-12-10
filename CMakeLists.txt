cmake_minimum_required(VERSION 3.24) project(
    LSM_Tree_KV_Store DESCRIPTION "An LSM-tree storage engine, built using Cpp" LANGUAGES CXX)

    set(CMAKE_CXX_STANDARD 17) set(CMAKE_CXX_STANDARD_REQUIRED ON) set(
        CMAKE_EXPORT_COMPILE_COMMANDS ON)

        add_compile_options(
            $<$<CONFIG : Debug> : -fsanitize = address, undefined>
                $<$<CONFIG : Debug> : -fno - omit - frame - pointer> -
            Wall - Wextra) add_link_options($<$<CONFIG : Debug> : -fsanitize = address, undefined>)

            include(FetchContent) FetchContent_Declare(
                googletest URL https
                :  //github.com/google/googletest/archive/988ea2c1798de7779f656df2281dd36d6039a17a.zip
                )
#For Windows : Prevent overriding the parent project's compiler/linker settings
                set(gtest_force_shared_crt ON CACHE BOOL
                    "" FORCE) FetchContent_MakeAvailable(googletest)

                    enable_testing()

                        add_library(lsm STATIC src / db.cpp src / wal.cpp src / coding.cpp src /
                                    io.cpp) target_include_directories(lsm PUBLIC include)
                            add_executable(lsm_cli apps /
                                           main.cpp) target_link_libraries(lsm_cli PRIVATE lsm)

#Standalone helper process for the real kill - 9 crash - recovery test
#(tests / db_crash_test.cpp forks and execs this, then SIGKILLs it mid - run).
                                add_executable(
                                    crash_writer apps /
                                    crash_writer.cpp) target_link_libraries(crash_writer PRIVATE
                                                                                lsm)

                                    add_executable(lsm_tests tests / db_test.cpp tests /
                                                   db_crash_test.cpp tests / wal_test.cpp)
                                        target_link_libraries(
                                            lsm_tests PRIVATE lsm GTest::gtest_main)
#Hand the test binary crash_writer's absolute build path as a string macro,
#via a generator expression($<TARGET_FILE : ...>) rather than hardcoding a
#path — this resolves correctly regardless of build directory or config.
                                            target_compile_definitions(
                                                lsm_tests PRIVATE
                                                "CRASH_WRITER_PATH=\"$<TARGET_FILE:crash_writer>\"")

                                                include(GoogleTest) gtest_discover_tests(lsm_tests)
