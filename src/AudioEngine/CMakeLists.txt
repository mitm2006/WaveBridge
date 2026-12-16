set(ENGINE_LIB_SOURCES
    Core/WavWriter.cpp
    Core/StringUtil.cpp
    Discovery/ProcessTree.cpp
    Discovery/DeviceEnumerator.cpp
    Discovery/SessionEnumerator.cpp
    Capture/AppCapture.cpp
    Capture/MicCapture.cpp
    Mixer/Resampler.cpp
    Mixer/SoftLimiter.cpp
    Mixer/MeterCalculator.cpp
    Mixer/AudioMixer.cpp
    Output/WasapiRenderSink.cpp
    Output/VirtualOutput.cpp
    Output/MonitorOutput.cpp
    IPC/Json.cpp
    IPC/Protocol.cpp
    IPC/PipeServer.cpp
    EngineController.cpp
)

add_library(wavebridge_engine_lib STATIC ${ENGINE_LIB_SOURCES})
target_include_directories(wavebridge_engine_lib PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(wavebridge_engine_lib PUBLIC
    ole32
    oleaut32
    mmdevapi
    avrt
    uuid
    propsys
    ksuser
    psapi
)

add_executable(WaveBridge.Engine main.cpp)
target_link_libraries(WaveBridge.Engine PRIVATE wavebridge_engine_lib)
