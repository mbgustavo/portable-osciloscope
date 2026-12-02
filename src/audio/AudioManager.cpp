#include "audio/AudioManager.h"

#include <portaudio.h>

#include <algorithm>
#include <cstring>
#include <optional>

namespace {

class PortAudioBackend final : public AudioManager::Backend {
public:
  // Initialize PortAudio's process-wide host API state.
  int initialize() override {
    return Pa_Initialize();
  }

  // Release PortAudio's process-wide host API state.
  int terminate() override {
    return Pa_Terminate();
  }

  // Translate backend error codes to readable diagnostics.
  [[nodiscard]] std::string errorText(int errorCode) const override {
    const char* const errorText = Pa_GetErrorText(static_cast<PaError>(errorCode));
    return errorText == nullptr ? "Unknown PortAudio error" : errorText;
  }

  [[nodiscard]] int deviceCount() const override {
    return Pa_GetDeviceCount();
  }

  [[nodiscard]] int defaultInputDevice() const override {
    return Pa_GetDefaultInputDevice();
  }

  // Return details only for devices that can accept input audio.
  [[nodiscard]] std::optional<AudioInputDevice> inputDevice(int index) const override {
    const PaDeviceInfo* const info = Pa_GetDeviceInfo(index);
    if (info == nullptr || info->maxInputChannels <= 0) {
      return std::nullopt;
    }
    return AudioInputDevice{.index = index,
                            .name = info->name == nullptr ? "" : info->name,
                            .max_input_channels = info->maxInputChannels,
                            .default_sample_rate = info->defaultSampleRate};
  }

  int openInputStream(void** stream, int deviceIndex, int channels, double sampleRate, unsigned long framesPerBuffer,
                      Callback callback, void* userData) override {
    PaStreamParameters inputParameters{};
    inputParameters.device = deviceIndex;
    inputParameters.channelCount = channels;
    inputParameters.sampleFormat = paFloat32;
    const PaDeviceInfo* const deviceInfo = Pa_GetDeviceInfo(deviceIndex);
    if (deviceInfo == nullptr) {
      return paInvalidDevice;
    }
    inputParameters.suggestedLatency = deviceInfo->defaultLowInputLatency;
    inputParameters.hostApiSpecificStreamInfo = nullptr;
    PaStream* openedStream = nullptr;
    const PaError errorCode = Pa_OpenStream(&openedStream, &inputParameters, nullptr, sampleRate, framesPerBuffer,
                                            paNoFlag, callback, userData);
    *stream = errorCode == paNoError ? openedStream : nullptr;
    return errorCode;
  }

  int startStream(void* stream) override {
    return Pa_StartStream(static_cast<PaStream*>(stream));
  }
  int stopStream(void* stream) override {
    return Pa_StopStream(static_cast<PaStream*>(stream));
  }
  int closeStream(void* stream) override {
    return Pa_CloseStream(static_cast<PaStream*>(stream));
  }
};

AudioManager::Backend& defaultBackend() {
  // Keep one backend instance alive for the default manager's reference lifetime.
  static PortAudioBackend backend;
  return backend;
}

} // namespace

bool AudioResult::succeeded() const {
  return error_code == AudioErrorCode::None;
}

AudioManager::AudioManager() : AudioManager(defaultBackend()) {}

AudioManager::AudioManager(Backend& backend) : backend_(backend) {}

AudioManager::~AudioManager() {
  // Release the stream while PortAudio is still initialized.
  static_cast<void>(stopCapture());
  static_cast<void>(shutdown());
}

AudioResult AudioManager::initialize() {
  if (state_ == AudioBackendState::Initialized) {
    return {};
  }

  const int errorCode = backend_.initialize();
  if (errorCode != paNoError) {
    state_ = AudioBackendState::InitializationFailed;
    return {.error_code = AudioErrorCode::InitializationFailed, .detail = backend_.errorText(errorCode)};
  }

  state_ = AudioBackendState::Initialized;
  return {};
}

AudioResult AudioManager::shutdown() {
  if (state_ != AudioBackendState::Initialized) {
    return {};
  }

  // A failed close leaves the handle owned by us; do not terminate its backend.
  AudioResult stopResult = stopCapture();
  if (stream_ != nullptr) {
    return stopResult;
  }
  const int errorCode = backend_.terminate();
  if (errorCode != paNoError) {
    return {.error_code = AudioErrorCode::TerminationFailed, .detail = backend_.errorText(errorCode)};
  }

  state_ = AudioBackendState::Uninitialized;
  return stopResult;
}

AudioResult AudioManager::startCapture(int deviceIndex) {
  if (state_ != AudioBackendState::Initialized ||
      (stream_state_ != AudioStreamState::Idle && stream_state_ != AudioStreamState::Error)) {
    return {.error_code = AudioErrorCode::InvalidStreamState,
            .detail = "Capture cannot be started in the current state"};
  }
  if (stream_ != nullptr) {
    return {.error_code = AudioErrorCode::InvalidStreamState,
            .detail = "The previous capture stream must be closed before starting another"};
  }
  const auto devices = inputDevices();
  // Only indices from the current initialized device snapshot are valid to open.
  const auto device =
      std::ranges::find_if(devices, [deviceIndex](const auto& candidate) { return candidate.index == deviceIndex; });
  if (device == devices.end()) {
    return {.error_code = AudioErrorCode::InvalidDevice, .detail = "Selected input device is unavailable"};
  }
  if (device->max_input_channels < 1) {
    return {.error_code = AudioErrorCode::StreamOpenFailed, .detail = "Input device does not support mono capture"};
  }

  stream_state_ = AudioStreamState::Starting;
  // Discard stale samples so a restart begins at the new stream's first frame.
  callback_data_.read_index.store(0, std::memory_order_relaxed);
  callback_data_.write_index.store(0, std::memory_order_relaxed);
  const int channels = 1;
  const int openCode =
      backend_.openInputStream(&stream_, deviceIndex, channels, kCaptureSampleRate, kCaptureFramesPerBuffer,
                               &AudioManager::captureCallback, &callback_data_);
  if (openCode != paNoError) {
    stream_ = nullptr;
    stream_state_ = AudioStreamState::Error;
    return {.error_code = AudioErrorCode::StreamOpenFailed, .detail = backend_.errorText(openCode)};
  }
  active_device_ = deviceIndex;
  const int startCode = backend_.startStream(stream_);
  if (startCode != paNoError) {
    // Open succeeded but start failed, so close the partially acquired stream.
    const int closeCode = backend_.closeStream(stream_);
    stream_ = closeCode == paNoError ? nullptr : stream_;
    stream_started_ = false;
    active_device_ = -1;
    stream_state_ = AudioStreamState::Error;
    const int reportedCode = closeCode != paNoError ? closeCode : startCode;
    return {.error_code = AudioErrorCode::StreamStartFailed, .detail = backend_.errorText(reportedCode)};
  }
  stream_started_ = true;
  stream_state_ = AudioStreamState::Running;
  return {};
}

AudioResult AudioManager::stopCapture() {
  if (stream_ == nullptr) {
    if (stream_state_ != AudioStreamState::Error) {
      stream_state_ = AudioStreamState::Idle;
    }
    return {};
  }
  stream_state_ = AudioStreamState::Stopping;
  // Stop first, then close; preserve the handle if either cleanup call fails.
  const int stopCode = stream_started_ ? backend_.stopStream(stream_) : paNoError;
  if (stopCode == paNoError) {
    stream_started_ = false;
  }
  const int closeCode = backend_.closeStream(stream_);
  if (closeCode == paNoError) {
    stream_ = nullptr;
    active_device_ = -1;
  }
  if (stopCode != paNoError || closeCode != paNoError) {
    stream_state_ = AudioStreamState::Error;
    const int errorCode = stopCode != paNoError ? stopCode : closeCode;
    return {.error_code = stopCode != paNoError ? AudioErrorCode::StreamStopFailed : AudioErrorCode::StreamCloseFailed,
            .detail = backend_.errorText(errorCode)};
  }
  stream_state_ = AudioStreamState::Idle;
  return {};
}

AudioStreamState AudioManager::streamState() const {
  return stream_state_;
}

std::size_t AudioManager::readCapturedSamples(float* destination, std::size_t capacity) {
  if (destination == nullptr || capacity == 0) {
    return 0;
  }
  std::size_t count = 0;
  std::size_t read = callback_data_.read_index.load(std::memory_order_relaxed);
  // Acquire pairs with the callback's release-store so sample writes are visible.
  const std::size_t write = callback_data_.write_index.load(std::memory_order_acquire);
  while (read != write && count < capacity) {
    destination[count++] = callback_data_.samples[read];
    read = (read + 1) % kCaptureHandoffCapacity;
  }
  callback_data_.read_index.store(read, std::memory_order_release);
  return count;
}

int AudioManager::captureCallback(const void* input, void* output, unsigned long frameCount,
                                  const PaStreamCallbackTimeInfo* timeInfo, unsigned long statusFlags,
                                  void* userData) noexcept {
  static_cast<void>(output);
  static_cast<void>(timeInfo);
  static_cast<void>(statusFlags);
  auto* const data = static_cast<AudioCallbackData*>(userData);
  const auto* const samples = static_cast<const float*>(input);
  if (data == nullptr || samples == nullptr) {
    return paContinue;
  }
  std::size_t write = data->write_index.load(std::memory_order_relaxed);
  // Leave one slot empty to distinguish a full ring from an empty one.
  const std::size_t read = data->read_index.load(std::memory_order_acquire);
  for (unsigned long index = 0; index < frameCount; ++index) {
    const std::size_t next = (write + 1) % kCaptureHandoffCapacity;
    if (next == read) {
      break;
    }
    data->samples[write] = samples[index];
    write = next;
  }
  data->write_index.store(write, std::memory_order_release);
  return paContinue;
}

AudioBackendState AudioManager::state() const {
  return state_;
}

std::vector<AudioInputDevice> AudioManager::inputDevices() const {
  std::vector<AudioInputDevice> devices;
  if (state_ != AudioBackendState::Initialized) {
    return devices;
  }

  const int count = backend_.deviceCount();
  if (count <= 0) {
    return devices;
  }
  devices.reserve(static_cast<std::size_t>(count));
  for (int index = 0; index < count; ++index) {
    const auto device = backend_.inputDevice(index);
    if (device.has_value() && device->index == index && device->max_input_channels > 0 && !device->name.empty()) {
      devices.push_back(*device);
    }
  }
  return devices;
}

std::optional<int> AudioManager::defaultInputDevice() const {
  if (state_ != AudioBackendState::Initialized) {
    return std::nullopt;
  }
  const int index = backend_.defaultInputDevice();
  if (index < 0) {
    return std::nullopt;
  }
  // Only report a default that survived the same validation used for the visible device list.
  const auto devices = inputDevices();
  for (const auto& device : devices) {
    if (device.index == index) {
      return index;
    }
  }
  return std::nullopt;
}
