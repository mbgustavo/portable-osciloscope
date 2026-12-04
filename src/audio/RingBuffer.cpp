#include "audio/RingBuffer.h"

RingBuffer::RingBuffer(std::size_t capacity) : data_(capacity, 0.0f) {}

void RingBuffer::push(float sample) {
  const std::lock_guard lock(mutex_);
  if (data_.empty()) {
    return;
  }
  const std::size_t write_position = (read_position_ + size_) % data_.size();
  data_[write_position] = sample;
  if (size_ == data_.size()) {
    read_position_ = (read_position_ + 1) % data_.size();
    ++overflow_count_;
  } else {
    ++size_;
  }
}

bool RingBuffer::pop(float& sample) {
  const std::lock_guard lock(mutex_);
  if (size_ == 0) {
    return false;
  }
  sample = data_[read_position_];
  read_position_ = (read_position_ + 1) % data_.size();
  --size_;
  return true;
}

std::vector<float> RingBuffer::readRecentWindow(std::size_t count) const {
  const std::lock_guard lock(mutex_);
  const std::size_t result_size = count < size_ ? count : size_;
  if (result_size == 0) {
    return {};
  }
  const std::size_t start = (read_position_ + size_ - result_size) % data_.size();
  std::vector<float> result;
  result.reserve(result_size);
  for (std::size_t index = 0; index < result_size; ++index) {
    result.push_back(data_[(start + index) % data_.size()]);
  }
  return result;
}

std::vector<float> RingBuffer::snapshot() const {
  const std::lock_guard lock(mutex_);
  std::vector<float> result;
  result.reserve(size_);
  for (std::size_t index = 0; index < size_; ++index) {
    result.push_back(data_[(read_position_ + index) % data_.size()]);
  }
  return result;
}

std::size_t RingBuffer::capacity() const {
  const std::lock_guard lock(mutex_);
  return data_.size();
}

std::size_t RingBuffer::size() const {
  const std::lock_guard lock(mutex_);
  return size_;
}

std::uint64_t RingBuffer::overflowCount() const {
  const std::lock_guard lock(mutex_);
  return overflow_count_;
}
