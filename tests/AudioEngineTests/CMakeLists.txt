add_executable(WaveBridge.Tests
    test_main.cpp
    RingBufferTests.cpp
    DspTests.cpp
    ProcessTreeTests.cpp
    JsonProtocolTests.cpp
    PipeIpcTests.cpp
)
target_link_libraries(WaveBridge.Tests PRIVATE wavebridge_engine_lib)
add_test(NAME AudioEngineTests COMMAND WaveBridge.Tests)
