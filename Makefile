CXX := g++
CXXFLAGS := -std=c++20 -O2 -Wall -Wextra -Wpedantic -D_UNICODE -DUNICODE -DNOMINMAX -DWIN32_LEAN_AND_MEAN -D_WIN32_WINNT=0x0A00 -Isrc/AudioEngine
LDFLAGS := -static -static-libgcc -static-libstdc++ -lole32 -loleaut32 -lmmdevapi -lavrt -luuid -lpropsys -lksuser -lpsapi

BUILD_DIR := build
OBJ_DIR := $(BUILD_DIR)/obj

ENGINE_SRCS := \
	src/AudioEngine/Core/WavWriter.cpp \
	src/AudioEngine/Core/StringUtil.cpp \
	src/AudioEngine/Discovery/ProcessTree.cpp \
	src/AudioEngine/Discovery/DeviceEnumerator.cpp \
	src/AudioEngine/Discovery/SessionEnumerator.cpp \
	src/AudioEngine/Capture/AppCapture.cpp \
	src/AudioEngine/Capture/MicCapture.cpp \
	src/AudioEngine/Mixer/Resampler.cpp \
	src/AudioEngine/Mixer/SoftLimiter.cpp \
	src/AudioEngine/Mixer/MeterCalculator.cpp \
	src/AudioEngine/Mixer/AudioMixer.cpp \
	src/AudioEngine/Output/WasapiRenderSink.cpp \
	src/AudioEngine/Output/VirtualOutput.cpp \
	src/AudioEngine/Output/MonitorOutput.cpp \
	src/AudioEngine/IPC/Json.cpp \
	src/AudioEngine/IPC/Protocol.cpp \
	src/AudioEngine/IPC/PipeServer.cpp \
	src/AudioEngine/EngineController.cpp

MAIN_SRC := src/AudioEngine/main.cpp

TEST_SRCS := \
	tests/AudioEngineTests/test_main.cpp \
	tests/AudioEngineTests/RingBufferTests.cpp \
	tests/AudioEngineTests/DspTests.cpp \
	tests/AudioEngineTests/ProcessTreeTests.cpp \
	tests/AudioEngineTests/JsonProtocolTests.cpp \
	tests/AudioEngineTests/PipeIpcTests.cpp

ENGINE_OBJS := $(patsubst %.cpp,$(OBJ_DIR)/%.o,$(ENGINE_SRCS))
MAIN_OBJ := $(patsubst %.cpp,$(OBJ_DIR)/%.o,$(MAIN_SRC))
TEST_OBJS := $(patsubst %.cpp,$(OBJ_DIR)/%.o,$(TEST_SRCS))

ENGINE_BIN := $(BUILD_DIR)/WaveBridge.Engine.exe
TEST_BIN := $(BUILD_DIR)/WaveBridge.Tests.exe

.PHONY: all engine tests test clean

all: engine tests

engine: $(ENGINE_BIN)

tests: $(TEST_BIN)

test: $(TEST_BIN)
	$(TEST_BIN)

$(ENGINE_BIN): $(ENGINE_OBJS) $(MAIN_OBJ)
	@if not exist "$(subst /,\,$(dir $@))" mkdir "$(subst /,\,$(dir $@))"
	$(CXX) $(CXXFLAGS) $^ -o $@ $(LDFLAGS)

$(TEST_BIN): $(ENGINE_OBJS) $(TEST_OBJS)
	@if not exist "$(subst /,\,$(dir $@))" mkdir "$(subst /,\,$(dir $@))"
	$(CXX) $(CXXFLAGS) $^ -o $@ $(LDFLAGS)

$(OBJ_DIR)/%.o: %.cpp
	@if not exist "$(subst /,\,$(dir $@))" mkdir "$(subst /,\,$(dir $@))"
	$(CXX) $(CXXFLAGS) -c $< -o $@

clean:
	@if exist $(BUILD_DIR) rmdir /s /q $(BUILD_DIR)
