#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

struct AudioInputDevice {
  // Index is the backend's device identifier and is stored in the UI selector.
  int index{};
  std::string name;
  int max_input_channels{};
  double default_sample_rate{};
};

enum class AudioBackendState : std::uint8_t {
  Uninitialized,
  Initialized,
  InitializationFailed,
};

enum class AudioErrorCode : std::uint8_t {
  None,
  InitializationFailed,
  TerminationFailed,
  InvalidDevice,
  InvalidStreamState,
  StreamOpenFailed,
  StreamStartFailed,
  StreamStopFailed,
  StreamCloseFailed,
};

enum class AudioStreamState : std::uint8_t { Idle, Starting, Running, Stopping, Error };

// The stream policy is intentionally fixed for the first capture milestone.
inline constexpr double kCaptureSampleRate = 44100.0;
inline constexpr unsigned long kCaptureFramesPerBuffer = 256;
inline constexpr std::size_t kCaptureHandoffCapacity = 16384;

struct AudioCallbackData {
  // Single-producer/single-consumer indices let PortAudio hand samples to the
  // application without taking a lock in the real-time callback.
  std::atomic<std::size_t> write_index{0};
  std::atomic<std::size_t> read_index{0};
  std::array<float, kCaptureHandoffCapacity> samples{};
};

struct PaStreamCallbackTimeInfo;

struct AudioResult {
  AudioErrorCode error_code{AudioErrorCode::None};
  std::string detail;

  [[nodiscard]] bool succeeded() const;
};

class AudioManager {
public:
  class Backend {
  public:
    using Callback = int (*)(const void*, void*, unsigned long, const PaStreamCallbackTimeInfo*, unsigned long, void*);
    virtual ~Backend() = default;

    virtual int initialize() = 0;
    virtual int terminate() = 0;
    [[nodiscard]] virtual std::string errorText(int error_code) const = 0;
    [[nodiscard]] virtual int deviceCount() const = 0;
    [[nodiscard]] virtual int defaultInputDevice() const = 0;
    [[nodiscard]] virtual std::optional<AudioInputDevice> inputDevice(int index) const = 0;
    virtual int openInputStream(void** stream, int deviceIndex, int channels, double sampleRate,
                                unsigned long framesPerBuffer, Callback callback, void* userData) = 0;
    virtual int startStream(void* stream) = 0;
    virtual int stopStream(void* stream) = 0;
    virtual int closeStream(void* stream) = 0;
  };

  AudioManager();
  explicit AudioManager(Backend& backend);
  ~AudioManager();

  AudioManager(const AudioManager&) = delete;
  AudioManager& operator=(const AudioManager&) = delete;
  AudioManager(AudioManager&&) = delete;
  AudioManager& operator=(AudioManager&&) = delete;

  [[nodiscard]] AudioResult initialize();
  [[nodiscard]] AudioResult shutdown();
  [[nodiscard]] AudioBackendState state() const;
  [[nodiscard]] std::vector<AudioInputDevice> inputDevices() const;
  [[nodiscard]] std::optional<int> defaultInputDevice() const;
  [[nodiscard]] AudioResult startCapture(int deviceIndex);
  [[nodiscard]] AudioResult stopCapture();
  [[nodiscard]] AudioStreamState streamState() const;
  [[nodiscard]] std::size_t readCapturedSamples(float* destination, std::size_t capacity);

private:
  Backend& backend_;
  AudioBackendState state_{AudioBackendState::Uninitialized};
  AudioStreamState stream_state_{AudioStreamState::Idle};
  void* stream_{};
  AudioCallbackData callback_data_{};
  // Track ownership separately from the public state so failed cleanup can be retried.
  int active_device_{-1};
  bool stream_started_{false};
  static int captureCallback(const void* input, void* output, unsigned long frameCount,
                             const PaStreamCallbackTimeInfo* timeInfo, unsigned long statusFlags,
                             void* userData) noexcept;
};
