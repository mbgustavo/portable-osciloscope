#pragma once

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <vector>

class RingBuffer {
public:
  // Creates a fixed-size buffer whose snapshots are ordered from oldest to newest sample.
  explicit RingBuffer(std::size_t capacity = 4096);
  // Appends a sample, discarding the oldest one when the buffer is full.
  void push(float sample);
  // Removes the oldest sample, returning false when the buffer is empty.
  [[nodiscard]] bool pop(float& sample);
  // Copies up to count of the most recent samples, ordered oldest to newest.
  [[nodiscard]] std::vector<float> readRecentWindow(std::size_t count) const;
  [[nodiscard]] std::vector<float> snapshot() const;
  [[nodiscard]] std::size_t capacity() const;
  [[nodiscard]] std::size_t size() const;
  [[nodiscard]] std::uint64_t overflowCount() const;

private:
  std::vector<float> data_;
  mutable std::mutex mutex_;
  std::size_t read_position_{};
  std::size_t size_{};
  std::uint64_t overflow_count_{};
};
