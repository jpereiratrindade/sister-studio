cmake_minimum_required(VERSION 3.20)
project(sister_audio VERSION 0.3.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(sister_audio_WARNINGS_AS_ERRORS "Treat warnings as errors" OFF)
option(sister_audio_ENABLE_SANITIZERS "Enable address and undefined sanitizers" OFF)

find_program(CLANG_FORMAT_EXE NAMES clang-format)
find_program(CLANG_TIDY_EXE NAMES clang-tidy)
find_package(OpenSSL REQUIRED)
find_package(Threads REQUIRED)
find_package(nlohmann_json 3.11 REQUIRED)
find_package(LibArchive REQUIRED)

function(configure_project_target target_name)
    if(MSVC)
        target_compile_options(${target_name} PRIVATE /W4)
        return()
    endif()

    target_compile_options(${target_name} PRIVATE -Wall -Wextra -Wpedantic)
    if(sister_audio_WARNINGS_AS_ERRORS)
        target_compile_options(${target_name} PRIVATE -Werror)
    endif()
    if(sister_audio_ENABLE_SANITIZERS)
        target_compile_options(${target_name} PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
        target_link_options(${target_name} PRIVATE -fsanitize=address,undefined)
    endif()
endfunction()

# Standalone, read-only observation; never linked into an active inference worker.
add_executable(sister_video_records src/video_records.cpp)
target_link_libraries(sister_video_records PRIVATE nlohmann_json::nlohmann_json)
configure_project_target(sister_video_records)
add_executable(sister_record_labels src/record_labels.cpp)
target_link_libraries(sister_record_labels PRIVATE nlohmann_json::nlohmann_json)
configure_project_target(sister_record_labels)
add_executable(sister_studio_health src/studio_health.cpp)
target_link_libraries(sister_studio_health PRIVATE nlohmann_json::nlohmann_json Threads::Threads)
configure_project_target(sister_studio_health)

add_executable(sister_gpu_observe src/gpu_observe.cpp)
target_link_libraries(sister_gpu_observe PRIVATE nlohmann_json::nlohmann_json Threads::Threads)
configure_project_target(sister_gpu_observe)

add_library(sister_gpu_control SHARED ../../packages/media/src/gpu_control.cpp)
target_include_directories(sister_gpu_control PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/../../packages/media/include)
configure_project_target(sister_gpu_control)

add_library(sister_media ../../packages/media/src/capabilities.cpp ../../packages/media/src/gpu_control.cpp)
target_include_directories(sister_media PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/../../packages/media/include)
target_link_libraries(sister_media PUBLIC nlohmann_json::nlohmann_json Threads::Threads)
target_compile_definitions(sister_media PRIVATE SISTER_MEDIA_DEFAULT_DATA="${CMAKE_CURRENT_SOURCE_DIR}/../../var/media")
configure_project_target(sister_media)
add_executable(sister_media_cli ../../packages/media/src/cli.cpp)
set_target_properties(sister_media_cli PROPERTIES OUTPUT_NAME sister_media)
target_link_libraries(sister_media_cli PRIVATE sister_media)
configure_project_target(sister_media_cli)

add_library(sister_audio_core
    src/music.cpp
    src/midi.cpp
    src/audio.cpp
    src/voice_quality.cpp
)
target_include_directories(sister_audio_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
configure_project_target(sister_audio_core)

add_library(sister_podcast src/podcast.cpp ../../services/video/src/podcast.cpp)
target_include_directories(sister_podcast PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include ${CMAKE_CURRENT_SOURCE_DIR}/../../services/video/include)
target_link_libraries(sister_podcast PUBLIC sister_media nlohmann_json::nlohmann_json OpenSSL::Crypto Threads::Threads)
configure_project_target(sister_podcast)

add_library(sister_animation_core
    ../../packages/animation/src/timeline.cpp
    ../../packages/animation/src/render_plan.cpp
    ../../packages/animation/src/package.cpp
    ../../services/video/src/animation.cpp
)
target_include_directories(sister_animation_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/../../packages/animation/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../../services/video/include
)
target_link_libraries(sister_animation_core PUBLIC
    sister_media
    nlohmann_json::nlohmann_json
    OpenSSL::Crypto
    LibArchive::LibArchive
    Threads::Threads
)
configure_project_target(sister_animation_core)
target_compile_definitions(sister_animation_core PUBLIC SISTER_ANIMATION_DEFAULT_DATA="${CMAKE_CURRENT_SOURCE_DIR}/../../var/media")
if(NOT MSVC)
    target_compile_options(sister_animation_core PRIVATE $<$<NOT:$<CONFIG:Debug>>:-O2>)
endif()

add_executable(sister_animation ../../packages/animation/src/cli.cpp)
target_link_libraries(sister_animation PRIVATE sister_animation_core)
configure_project_target(sister_animation)

add_executable(sister_audio
    src/main.cpp
    src/server.cpp
    src/sound_lab.cpp
)
target_link_libraries(sister_audio PRIVATE sister_audio_core sister_podcast)
target_include_directories(sister_audio PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_definitions(sister_audio PRIVATE SISTER_SOUND_LAB_DEFAULT_KITS="${CMAKE_CURRENT_SOURCE_DIR}/../../var/sound-lab-kits")
configure_project_target(sister_audio)

add_executable(sister_studio_gateway src/studio_gateway.cpp)
target_link_libraries(sister_studio_gateway PRIVATE OpenSSL::SSL OpenSSL::Crypto Threads::Threads)
configure_project_target(sister_studio_gateway)

add_executable(sister_voice_jobs src/voice_jobs.cpp)
configure_project_target(sister_voice_jobs)

add_executable(sister_voice_execution src/voice_execution.cpp)
target_link_libraries(sister_voice_execution PRIVATE nlohmann_json::nlohmann_json)
configure_project_target(sister_voice_execution)

add_library(sister_voice_fidelity_core src/voice_fidelity.cpp)
target_link_libraries(sister_voice_fidelity_core PUBLIC sister_audio_core nlohmann_json::nlohmann_json)
configure_project_target(sister_voice_fidelity_core)

add_executable(sister_voice_fidelity src/voice_fidelity_cli.cpp)
target_link_libraries(sister_voice_fidelity PRIVATE sister_voice_fidelity_core OpenSSL::Crypto)
configure_project_target(sister_voice_fidelity)

add_executable(sister_voice_reference src/voice_reference.cpp)
target_link_libraries(sister_voice_reference PRIVATE sister_audio_core nlohmann_json::nlohmann_json OpenSSL::Crypto)
configure_project_target(sister_voice_reference)

add_executable(sister_voice_fidelity_tests tests/VoiceFidelityTests.cpp)
target_link_libraries(sister_voice_fidelity_tests PRIVATE sister_voice_fidelity_core)
configure_project_target(sister_voice_fidelity_tests)

add_executable(sister_voice_quality src/voice_quality_cli.cpp)
target_link_libraries(sister_voice_quality PRIVATE sister_audio_core)
configure_project_target(sister_voice_quality)

add_library(sister_voice_speakers_core src/voice_speakers.cpp src/voice_turns.cpp src/voice_identity.cpp src/voice_context.cpp)
target_link_libraries(sister_voice_speakers_core PUBLIC sister_audio_core nlohmann_json::nlohmann_json)
configure_project_target(sister_voice_speakers_core)
target_link_libraries(sister_voice_jobs PRIVATE sister_voice_speakers_core)
add_executable(sister_voice_speakers src/voice_speakers_cli.cpp)
target_link_libraries(sister_voice_speakers PRIVATE sister_voice_speakers_core)
configure_project_target(sister_voice_speakers)
set(SISTER_DIARIZATION_RUNTIME "${CMAKE_CURRENT_SOURCE_DIR}/../../var/tools/diarization")
if(EXISTS "${SISTER_DIARIZATION_RUNTIME}/include/sherpa-onnx/c-api/c-api.h")
    add_executable(sister_voice_diarization src/voice_diarization.cpp)
    target_include_directories(sister_voice_diarization PRIVATE "${SISTER_DIARIZATION_RUNTIME}/include")
    target_link_libraries(sister_voice_diarization PRIVATE nlohmann_json::nlohmann_json "${SISTER_DIARIZATION_RUNTIME}/lib/libsherpa-onnx-c-api.so")
    set_target_properties(sister_voice_diarization PROPERTIES BUILD_RPATH "${SISTER_DIARIZATION_RUNTIME}/lib")
    configure_project_target(sister_voice_diarization)
    add_executable(sister_voice_reference_features src/voice_reference_features.cpp)
    target_include_directories(sister_voice_reference_features PRIVATE "${SISTER_DIARIZATION_RUNTIME}/include")
    target_link_libraries(sister_voice_reference_features PRIVATE nlohmann_json::nlohmann_json "${SISTER_DIARIZATION_RUNTIME}/lib/libsherpa-onnx-c-api.so")
    set_target_properties(sister_voice_reference_features PROPERTIES BUILD_RPATH "${SISTER_DIARIZATION_RUNTIME}/lib")
    configure_project_target(sister_voice_reference_features)
    add_dependencies(sister_voice_speakers sister_voice_diarization sister_voice_reference_features)
endif()
set(SISTER_NEURAL_RUNTIME "${CMAKE_CURRENT_SOURCE_DIR}/../../var/tools/nemo-speech")
if(EXISTS "${SISTER_NEURAL_RUNTIME}/include/nemo_speech/diar.h")
    add_executable(sister_voice_neural_diarization src/voice_neural_diarization.cpp)
    target_include_directories(sister_voice_neural_diarization PRIVATE "${SISTER_NEURAL_RUNTIME}/include")
    target_link_libraries(sister_voice_neural_diarization PRIVATE nlohmann_json::nlohmann_json "${SISTER_NEURAL_RUNTIME}/lib/libnemo_speech_asr_c.so")
    set_target_properties(sister_voice_neural_diarization PROPERTIES BUILD_RPATH "${SISTER_NEURAL_RUNTIME}/lib")
    configure_project_target(sister_voice_neural_diarization)
    add_dependencies(sister_voice_speakers sister_voice_neural_diarization)
endif()
add_executable(sister_voice_speakers_tests tests/VoiceSpeakersTests.cpp)
target_link_libraries(sister_voice_speakers_tests PRIVATE sister_voice_speakers_core)
configure_project_target(sister_voice_speakers_tests)

add_executable(sister_audio_tests
    tests/SmokeTests.cpp
)
target_link_libraries(sister_audio_tests PRIVATE sister_audio_core)
target_include_directories(sister_audio_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
configure_project_target(sister_audio_tests)

add_executable(sister_voice_quality_tests tests/VoiceQualityTests.cpp)
target_link_libraries(sister_voice_quality_tests PRIVATE sister_audio_core)
configure_project_target(sister_voice_quality_tests)

add_executable(sister_podcast_tests tests/PodcastTests.cpp)
target_link_libraries(sister_podcast_tests PRIVATE sister_podcast sister_audio_core)
target_compile_definitions(sister_podcast_tests PRIVATE PODCAST_TEST_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/../../var/tests")
configure_project_target(sister_podcast_tests)

add_executable(sister_animation_tests tests/AnimationTests.cpp)
target_link_libraries(sister_animation_tests PRIVATE sister_animation_core)
configure_project_target(sister_animation_tests)

if(CLANG_FORMAT_EXE)
    file(GLOB_RECURSE FORMAT_SOURCES CONFIGURE_DEPENDS
        ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/include/*.hpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/*.cpp
    )
    add_custom_target(format-check
        COMMAND ${CLANG_FORMAT_EXE} --dry-run --Werror ${FORMAT_SOURCES}
        COMMENT "Checking code format"
        VERBATIM
    )
endif()

include(CTest)
if(BUILD_TESTING)
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        add_test(NAME sister_studio_health_tests
            COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_studio_health.py
                $<TARGET_FILE:sister_studio_health>)
        add_test(NAME sister_sound_lab_tests
            COMMAND ${CMAKE_COMMAND} -E env
                "SISTER_STUDIO_TEST_SERVER=$<TARGET_FILE:sister_audio>"
                ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_sound_lab.py)
        add_test(NAME sister_composition_record_tests
            COMMAND ${CMAKE_COMMAND} -E env
                "SISTER_STUDIO_TEST_SERVER=$<TARGET_FILE:sister_audio>"
                ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/../../packages/ui/test_composition_records.py)
        add_test(NAME sister_studio_catalog_tests
            COMMAND ${CMAKE_COMMAND} -E env
                "SISTER_STUDIO_CATALOG_BIN_DIR=$<TARGET_FILE_DIR:sister_video_records>"
                ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/../../packages/ui/test_record_catalogs.py)
        add_test(NAME sister_gpu_api_tests
            COMMAND ${CMAKE_COMMAND} -E env
                "SISTER_GPU_TEST_SERVER=$<TARGET_FILE:sister_audio>"
                ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/../../packages/media/tests/test_gpu_api.py)
        add_test(NAME sister_gpu_control_tests
            COMMAND ${CMAKE_COMMAND} -E env
                "SISTER_GPU_CONTROL_LIBRARY=$<TARGET_FILE:sister_gpu_control>"
                ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/../../packages/media/tests/test_gpu_control.py)
        add_test(NAME sister_animation_pipeline_tests
            COMMAND ${CMAKE_COMMAND} -E env
                "SISTER_ANIMATION_BIN=$<TARGET_FILE:sister_animation>"
                "SISTER_VIDEO_RECORDS_BIN=$<TARGET_FILE:sister_video_records>"
                ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/../../packages/animation/tests/test_animation_pipeline.py)

        add_test(NAME sister_media_terminal_probe_tests
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/../../packages/media/tests/test_media_terminal_probe.py
                $<TARGET_FILE:sister_media_cli>)
        set_tests_properties(sister_media_terminal_probe_tests PROPERTIES TIMEOUT 120)
    endif()
    find_program(NODE_EXE NAMES node)
    if(NODE_EXE)
        add_test(NAME sister_sound_lab_theme_tests
            COMMAND ${NODE_EXE} --test ${CMAKE_CURRENT_SOURCE_DIR}/tests/sound_lab_themes.test.cjs)
        add_test(NAME sister_gpu_observe_tests
            COMMAND ${CMAKE_COMMAND} -E env
                "SISTER_GPU_OBSERVE=$<TARGET_FILE:sister_gpu_observe>"
                ${NODE_EXE} --test ${CMAKE_CURRENT_SOURCE_DIR}/tests/gpu_observe.test.cjs)
    endif()
    add_test(NAME sister_voice_speakers_tests COMMAND sister_voice_speakers_tests)
    add_test(NAME sister_voice_fidelity_tests COMMAND sister_voice_fidelity_tests)
    add_test(NAME sister_podcast_tests COMMAND sister_podcast_tests)
    set_tests_properties(sister_podcast_tests PROPERTIES TIMEOUT 900)
    add_test(NAME sister_audio_tests COMMAND sister_audio_tests)
    add_test(NAME sister_voice_quality_tests COMMAND sister_voice_quality_tests)
    add_test(NAME sister_animation_tests COMMAND sister_animation_tests)
endif()

target_link_libraries(sister_audio_core PUBLIC sister_media)
target_link_libraries(sister_voice_fidelity PRIVATE sister_media)
target_link_libraries(sister_voice_speakers PRIVATE sister_media)
add_dependencies(sister_audio sister_media_cli)
add_dependencies(sister_voice_speakers sister_media_cli)
